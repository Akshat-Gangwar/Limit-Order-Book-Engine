#pragma once

#include "orderIndex.hpp"
#include "orderPool.hpp"
#include "priceLevel.hpp"
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <vector>

class OrderBook {
public:
    OrderBook(Price first_price, std::size_t level_count, std::size_t max_orders)
        : first_price_(first_price),
          level_count_(validated_level_count(first_price, level_count)),
          pool_(max_orders),
          index_(max_orders),
          bids_(level_count_),
          asks_(level_count_) {
        for (std::size_t i = 0; i < level_count_; ++i) {
            const Price price = static_cast<Price>(
                static_cast<std::uint64_t>(first_price_) + i);
            bids_[i].price = price;
            bids_[i].side = Side::Buy;
            asks_[i].price = price;
            asks_[i].side = Side::Sell;
        }
    }

    OrderBook(const OrderBook&) = delete;
    OrderBook& operator=(const OrderBook&) = delete;

    // Trades against the opposite side, best price first and oldest order first,
    // then queues any remainder. A rejected order returns its reason and leaves the
    // book unchanged. The order takes a pool slot before matching, so PoolFull means
    // no trades happened. on_trade receives each Trade as it happens; it must not
    // throw or call back into the book.
    template <typename OnTrade>
    Status add(OrderID id, Side side, Price price, Quantity quantity, OnTrade&& on_trade) {
        if (quantity == 0) {
            return Status::ZeroQuantity;
        }
        if (!in_range(price)) {
            return Status::PriceOutOfRange;
        }
        if (index_.find(id)) {
            return Status::DuplicateId;
        }

        Order* order = pool_.acquire(id, price, quantity, side);
        if (!order) {
            return Status::PoolFull;
        }

        match(*order, on_trade);
        if (order->count == 0) {
            must_succeed(pool_.release(order));
        } else {
            rest(order);
        }
        return Status::Ok;
    }

    std::optional<Price> best_bid() const {
        if (best_bid_ == no_level) {
            return std::nullopt;
        }
        return bids_[best_bid_].price;
    }

    std::optional<Price> best_ask() const {
        if (best_ask_ == no_level) {
            return std::nullopt;
        }
        return asks_[best_ask_].price;
    }

    const PriceLevel& bid_level(Price price) const {
        return bids_[index_for(price)];
    }

    const PriceLevel& ask_level(Price price) const {
        return asks_[index_for(price)];
    }

    Price first_price() const {
        return first_price_;
    }

    std::size_t level_count() const {
        return level_count_;
    }

private:
    static constexpr std::size_t no_level = std::numeric_limits<std::size_t>::max();

    static std::size_t validated_level_count(Price first_price, std::size_t level_count) {
        if (level_count == 0) {
            throw std::invalid_argument("OrderBook must have at least one price level");
        }

        const std::uint64_t available_levels =
            static_cast<std::uint64_t>(std::numeric_limits<Price>::max()) - first_price + 1;
        if (level_count > available_levels) {
            throw std::invalid_argument("OrderBook price range exceeds the Price type");
        }
        return level_count;
    }

    // A failure here means the book's own bookkeeping is wrong, not bad input.
    static void must_succeed([[maybe_unused]] bool succeeded) {
        assert(succeeded);
    }

    bool in_range(Price price) const {
        return price >= first_price_ && price - first_price_ < level_count_;
    }

    std::size_t index_for(Price price) const {
        if (price < first_price_) {
            throw std::out_of_range("Price is below the OrderBook range");
        }

        const std::uint64_t index =
            static_cast<std::uint64_t>(price) - first_price_;
        if (index >= level_count_) {
            throw std::out_of_range("Price is above the OrderBook range");
        }
        return static_cast<std::size_t>(index);
    }

    // Returns the best opposite level if the taker's price reaches it, else null.
    PriceLevel* crossing_level(const Order& taker) {
        if (taker.side == Side::Buy) {
            if (best_ask_ != no_level && asks_[best_ask_].price <= taker.price) {
                return &asks_[best_ask_];
            }
        } else if (best_bid_ != no_level && bids_[best_bid_].price >= taker.price) {
            return &bids_[best_bid_];
        }
        return nullptr;
    }

    template <typename OnTrade>
    void match(Order& taker, OnTrade& on_trade) {
        while (taker.count > 0) {
            PriceLevel* level = crossing_level(taker);
            if (!level) {
                return;
            }

            Order* maker = level->head;
            const Quantity fill = std::min(taker.count, maker->count);
            const Trade trade{maker->id, taker.id, maker->price, fill};

            taker.count -= fill;
            must_succeed(level->reduce_quantity(maker, fill));
            if (maker->count == 0) {
                retire(*level, maker);
            }
            on_trade(trade);
        }
    }

    void rest(Order* order) {
        const std::size_t index = order->price - first_price_;
        if (order->side == Side::Buy) {
            must_succeed(bids_[index].push_back(order));
            if (best_bid_ == no_level || index > best_bid_) {
                best_bid_ = index;
            }
        } else {
            must_succeed(asks_[index].push_back(order));
            if (best_ask_ == no_level || index < best_ask_) {
                best_ask_ = index;
            }
        }
        must_succeed(index_.insert(order->id, order));
    }

    // Takes a queued order out of the book and frees its slot and ID.
    void retire(PriceLevel& level, Order* order) {
        must_succeed(level.remove(order));
        must_succeed(index_.erase(order->id));
        must_succeed(pool_.release(order));
        if (level.empty()) {
            update_best_after_emptying(level);
        }
    }

    // If the emptied level was the best, scan outward to the next non-empty one.
    void update_best_after_emptying(const PriceLevel& level) {
        const std::size_t index = level.price - first_price_;
        if (level.side == Side::Buy) {
            if (index != best_bid_) {
                return;
            }
            best_bid_ = no_level;
            for (std::size_t i = index; i > 0; --i) {
                if (!bids_[i - 1].empty()) {
                    best_bid_ = i - 1;
                    return;
                }
            }
        } else {
            if (index != best_ask_) {
                return;
            }
            best_ask_ = no_level;
            for (std::size_t i = index + 1; i < level_count_; ++i) {
                if (!asks_[i].empty()) {
                    best_ask_ = i;
                    return;
                }
            }
        }
    }

    Price first_price_;
    std::size_t level_count_;
    OrderPool pool_;
    OrderIndex index_;
    std::vector<PriceLevel> bids_;
    std::vector<PriceLevel> asks_;
    std::size_t best_bid_ = no_level;
    std::size_t best_ask_ = no_level;
};
