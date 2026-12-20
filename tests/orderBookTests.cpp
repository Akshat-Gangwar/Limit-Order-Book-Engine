#include "orderBook.hpp"
#include <iostream>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <vector>

static_assert(!std::is_copy_constructible_v<OrderBook>, "OrderBook must not be copyable");
static_assert(!std::is_copy_assignable_v<OrderBook>, "OrderBook must not be copyable");

namespace {

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// Records every trade the book reports, in order.
struct TradeLog {
    std::vector<Trade> trades;

    void operator()(const Trade& trade) {
        trades.push_back(trade);
    }
};

// Returns the IDs queued at a level, oldest first.
std::vector<OrderID> queue_ids(const PriceLevel& level) {
    std::vector<OrderID> ids;
    for (const Order* order = level.head; order; order = order->next) {
        ids.push_back(order->id);
    }
    return ids;
}

// --- Adding orders that do not cross ---

void test_empty_book_has_no_best_prices() {
    OrderBook book(90, 21, 16);
    require(book.best_bid() == std::nullopt, "an empty book should have no best bid");
    require(book.best_ask() == std::nullopt, "an empty book should have no best ask");
}

void test_orders_rest_at_their_price() {
    OrderBook book(90, 21, 16);
    TradeLog log;
    require(book.add(1, Side::Buy, 99, 10, log) == Status::Ok, "bid was rejected");
    require(book.add(2, Side::Sell, 101, 20, log) == Status::Ok, "ask was rejected");

    require(log.trades.empty(), "orders that do not cross should not trade");
    require(book.bid_level(99).total_volume == 10, "bid volume is incorrect");
    require(book.ask_level(101).total_volume == 20, "ask volume is incorrect");
    require(book.ask_level(99).empty(), "a bid should not join the ask side");
    require(book.bid_level(101).empty(), "an ask should not join the bid side");
    require(book.best_bid() == 99, "best bid is incorrect");
    require(book.best_ask() == 101, "best ask is incorrect");
}

void test_best_bid_is_the_highest_bid() {
    OrderBook book(90, 21, 16);
    TradeLog log;
    require(book.add(1, Side::Buy, 97, 10, log) == Status::Ok, "bid was rejected");
    require(book.best_bid() == 97, "first bid should be the best");

    require(book.add(2, Side::Buy, 99, 10, log) == Status::Ok, "bid was rejected");
    require(book.best_bid() == 99, "a higher bid should become the best");

    require(book.add(3, Side::Buy, 95, 10, log) == Status::Ok, "bid was rejected");
    require(book.best_bid() == 99, "a lower bid should not change the best");
}

void test_best_ask_is_the_lowest_ask() {
    OrderBook book(90, 21, 16);
    TradeLog log;
    require(book.add(1, Side::Sell, 103, 10, log) == Status::Ok, "ask was rejected");
    require(book.best_ask() == 103, "first ask should be the best");

    require(book.add(2, Side::Sell, 101, 10, log) == Status::Ok, "ask was rejected");
    require(book.best_ask() == 101, "a lower ask should become the best");

    require(book.add(3, Side::Sell, 105, 10, log) == Status::Ok, "ask was rejected");
    require(book.best_ask() == 101, "a higher ask should not change the best");
}

void test_orders_at_one_price_queue_in_arrival_order() {
    OrderBook book(90, 21, 16);
    TradeLog log;
    require(book.add(1, Side::Sell, 100, 5, log) == Status::Ok, "ask was rejected");
    require(book.add(2, Side::Sell, 100, 6, log) == Status::Ok, "ask was rejected");
    require(book.add(3, Side::Sell, 100, 7, log) == Status::Ok, "ask was rejected");

    require(queue_ids(book.ask_level(100)) == std::vector<OrderID>{1, 2, 3},
            "orders should queue in arrival order");
    require(book.ask_level(100).total_volume == 18, "level volume is incorrect");
}

void test_range_edges_are_valid() {
    OrderBook book(90, 21, 16);
    TradeLog log;
    require(book.add(1, Side::Buy, 90, 5, log) == Status::Ok, "lowest price was rejected");
    require(book.add(2, Side::Sell, 110, 5, log) == Status::Ok, "highest price was rejected");
    require(book.best_bid() == 90, "best bid is incorrect");
    require(book.best_ask() == 110, "best ask is incorrect");
}

// --- Rejections ---

void test_invalid_orders_are_rejected_without_changes() {
    OrderBook book(90, 21, 16);
    TradeLog log;
    require(book.add(1, Side::Buy, 99, 10, log) == Status::Ok, "bid was rejected");

    require(book.add(2, Side::Buy, 99, 0, log) == Status::ZeroQuantity, "zero quantity was accepted");
    require(book.add(3, Side::Buy, 89, 5, log) == Status::PriceOutOfRange, "price below range was accepted");
    require(book.add(4, Side::Sell, 111, 5, log) == Status::PriceOutOfRange, "price above range was accepted");
    require(book.add(1, Side::Buy, 98, 5, log) == Status::DuplicateId, "duplicate bid ID was accepted");
    require(book.add(1, Side::Sell, 99, 5, log) == Status::DuplicateId,
            "a crossing order with a duplicate ID was accepted");

    require(log.trades.empty(), "rejected orders should not trade");
    require(queue_ids(book.bid_level(99)) == std::vector<OrderID>{1}, "rejected orders changed the queue");
    require(book.bid_level(99).total_volume == 10, "rejected orders changed the volume");
    require(book.bid_level(98).empty(), "a duplicate ID should not rest");
    require(book.best_bid() == 99, "rejected orders changed the best bid");
    require(book.best_ask() == std::nullopt, "rejected orders created an ask");
}

void test_checks_run_in_a_fixed_order() {
    OrderBook book(90, 21, 1);
    TradeLog log;
    require(book.add(1, Side::Buy, 99, 10, log) == Status::Ok, "bid was rejected");

    // Each order below breaks several rules, so the first check decides the status.
    require(book.add(1, Side::Buy, 200, 0, log) == Status::ZeroQuantity, "zero quantity should be checked first");
    require(book.add(1, Side::Buy, 200, 5, log) == Status::PriceOutOfRange, "price should be checked before the ID");
    require(book.add(1, Side::Buy, 99, 5, log) == Status::DuplicateId, "the ID should be checked before capacity");
    require(book.add(2, Side::Buy, 99, 5, log) == Status::PoolFull, "a full pool should be reported last");
}

void test_full_pool_rejects_without_changes() {
    OrderBook book(90, 21, 2);
    TradeLog log;
    require(book.add(1, Side::Buy, 99, 10, log) == Status::Ok, "first order was rejected");
    require(book.add(2, Side::Sell, 101, 10, log) == Status::Ok, "second order was rejected");

    require(book.add(3, Side::Buy, 100, 5, log) == Status::PoolFull, "a full pool accepted an order");
    require(book.bid_level(100).empty(), "a rejected order should not rest");
    require(book.best_bid() == 99, "a rejected order changed the best bid");
}

void test_full_pool_rejects_a_crossing_order_without_trading() {
    OrderBook book(90, 21, 1);
    TradeLog log;
    require(book.add(1, Side::Sell, 100, 10, log) == Status::Ok, "ask was rejected");

    // This order would fill completely, but it needs a slot before it can match.
    require(book.add(2, Side::Buy, 100, 10, log) == Status::PoolFull, "a full pool accepted an order");
    require(log.trades.empty(), "a rejected order should not trade");
    require(book.ask_level(100).total_volume == 10, "a rejected order changed the book");
}

void test_zero_capacity_rejects_every_order() {
    OrderBook book(90, 21, 0);
    TradeLog log;
    require(book.add(1, Side::Buy, 99, 10, log) == Status::PoolFull, "a zero-capacity book accepted an order");
    require(book.best_bid() == std::nullopt, "a rejected order changed the best bid");
}

// --- Matching ---

void test_full_fill_empties_the_book() {
    OrderBook book(90, 21, 16);
    TradeLog log;
    require(book.add(1, Side::Sell, 100, 10, log) == Status::Ok, "ask was rejected");
    require(book.add(2, Side::Buy, 100, 10, log) == Status::Ok, "bid was rejected");

    require(log.trades == std::vector<Trade>{{1, 2, 100, 10}}, "trade is incorrect");
    require(book.ask_level(100).empty(), "the filled maker should leave the book");
    require(book.bid_level(100).empty(), "the filled taker should not rest");
    require(book.best_bid() == std::nullopt, "no bids should remain");
    require(book.best_ask() == std::nullopt, "no asks should remain");
}

void test_partial_fill_leaves_maker_remainder() {
    OrderBook book(90, 21, 16);
    TradeLog log;
    require(book.add(1, Side::Sell, 100, 10, log) == Status::Ok, "ask was rejected");
    require(book.add(2, Side::Buy, 100, 4, log) == Status::Ok, "bid was rejected");

    require(log.trades == std::vector<Trade>{{1, 2, 100, 4}}, "trade is incorrect");
    require(queue_ids(book.ask_level(100)) == std::vector<OrderID>{1}, "the maker should stay queued");
    require(book.ask_level(100).total_volume == 6, "maker remainder is incorrect");
    require(book.best_ask() == 100, "best ask should stay on the partly filled level");
    require(book.best_bid() == std::nullopt, "the filled taker should not rest");
}

void test_partial_fill_rests_taker_remainder() {
    OrderBook book(90, 21, 16);
    TradeLog log;
    require(book.add(1, Side::Sell, 100, 4, log) == Status::Ok, "ask was rejected");
    require(book.add(2, Side::Buy, 102, 10, log) == Status::Ok, "bid was rejected");

    require(log.trades == std::vector<Trade>{{1, 2, 100, 4}}, "trade should happen at the maker's price");
    require(book.best_ask() == std::nullopt, "the filled maker should leave the book");
    require(book.best_bid() == 102, "the remainder should rest at the taker's own price");
    require(book.bid_level(102).total_volume == 6, "taker remainder is incorrect");
}

void test_equal_prices_cross() {
    OrderBook book(90, 21, 16);
    TradeLog log;
    require(book.add(1, Side::Buy, 100, 5, log) == Status::Ok, "bid was rejected");
    require(book.add(2, Side::Sell, 100, 5, log) == Status::Ok, "ask was rejected");
    require(log.trades == std::vector<Trade>{{1, 2, 100, 5}}, "a sell at the bid price should trade");
}

void test_buy_sweeps_asks_from_the_lowest_price() {
    OrderBook book(90, 21, 16);
    TradeLog log;
    require(book.add(1, Side::Sell, 103, 5, log) == Status::Ok, "ask was rejected");
    require(book.add(2, Side::Sell, 101, 5, log) == Status::Ok, "ask was rejected");
    require(book.add(3, Side::Sell, 105, 5, log) == Status::Ok, "ask was rejected");

    require(book.add(4, Side::Buy, 103, 8, log) == Status::Ok, "bid was rejected");
    require(log.trades == std::vector<Trade>{{2, 4, 101, 5}, {1, 4, 103, 3}},
            "the buy should fill 101 first, then 103");
    require(book.ask_level(101).empty(), "the 101 level should be empty");
    require(book.ask_level(103).total_volume == 2, "the 103 remainder is incorrect");
    require(book.ask_level(105).total_volume == 5, "the 105 level is beyond the limit and should be untouched");
    require(book.best_ask() == 103, "best ask should move to 103");
    require(book.best_bid() == std::nullopt, "the filled taker should not rest");
}

void test_sell_sweeps_bids_from_the_highest_price() {
    OrderBook book(90, 21, 16);
    TradeLog log;
    require(book.add(1, Side::Buy, 97, 5, log) == Status::Ok, "bid was rejected");
    require(book.add(2, Side::Buy, 99, 5, log) == Status::Ok, "bid was rejected");
    require(book.add(3, Side::Buy, 95, 5, log) == Status::Ok, "bid was rejected");

    require(book.add(4, Side::Sell, 97, 8, log) == Status::Ok, "ask was rejected");
    require(log.trades == std::vector<Trade>{{2, 4, 99, 5}, {1, 4, 97, 3}},
            "the sell should fill 99 first, then 97");
    require(book.bid_level(95).total_volume == 5, "the 95 level is beyond the limit and should be untouched");
    require(book.best_bid() == 97, "best bid should move to 97");
}

void test_sweep_through_every_level_rests_the_remainder() {
    OrderBook book(90, 21, 16);
    TradeLog log;
    require(book.add(1, Side::Sell, 100, 5, log) == Status::Ok, "ask was rejected");
    require(book.add(2, Side::Sell, 102, 5, log) == Status::Ok, "ask was rejected");

    require(book.add(3, Side::Buy, 110, 15, log) == Status::Ok, "bid was rejected");
    require(log.trades == std::vector<Trade>{{1, 3, 100, 5}, {2, 3, 102, 5}}, "trades are incorrect");
    require(book.best_ask() == std::nullopt, "every ask should be filled");
    require(book.best_bid() == 110, "the remainder should rest");
    require(book.bid_level(110).total_volume == 5, "the remainder is incorrect");
}

void test_oldest_order_at_a_price_fills_first() {
    OrderBook book(90, 21, 16);
    TradeLog log;
    require(book.add(1, Side::Sell, 100, 5, log) == Status::Ok, "ask was rejected");
    require(book.add(2, Side::Sell, 100, 5, log) == Status::Ok, "ask was rejected");
    require(book.add(3, Side::Sell, 100, 5, log) == Status::Ok, "ask was rejected");

    require(book.add(4, Side::Buy, 100, 7, log) == Status::Ok, "bid was rejected");
    require(log.trades == std::vector<Trade>{{1, 4, 100, 5}, {2, 4, 100, 2}},
            "fills should follow arrival order");
    require(queue_ids(book.ask_level(100)) == std::vector<OrderID>{2, 3},
            "the partly filled order should keep its place at the front");
}

void test_best_bid_moves_past_empty_levels_after_a_fill() {
    OrderBook book(90, 21, 16);
    TradeLog log;
    require(book.add(1, Side::Buy, 99, 5, log) == Status::Ok, "bid was rejected");
    require(book.add(2, Side::Buy, 92, 5, log) == Status::Ok, "bid was rejected");

    require(book.add(3, Side::Sell, 99, 5, log) == Status::Ok, "ask was rejected");
    require(book.best_bid() == 92, "best bid should skip the empty levels between 99 and 92");

    require(book.add(4, Side::Sell, 92, 5, log) == Status::Ok, "ask was rejected");
    require(book.best_bid() == std::nullopt, "no bids should remain");
}

void test_filled_ids_can_be_reused() {
    OrderBook book(90, 21, 16);
    TradeLog log;
    require(book.add(1, Side::Sell, 100, 5, log) == Status::Ok, "ask was rejected");
    require(book.add(2, Side::Buy, 100, 5, log) == Status::Ok, "bid was rejected");

    require(book.add(1, Side::Buy, 95, 5, log) == Status::Ok, "a filled maker's ID should be free");
    require(book.add(2, Side::Sell, 105, 5, log) == Status::Ok, "a filled taker's ID should be free");
}

void test_fills_free_pool_slots() {
    OrderBook book(90, 21, 2);
    TradeLog log;
    for (OrderID id = 1; id <= 2000; id += 2) {
        require(book.add(id, Side::Sell, 100, 1, log) == Status::Ok, "ask was rejected");
        require(book.add(id + 1, Side::Buy, 100, 1, log) == Status::Ok, "bid was rejected");
    }
    require(log.trades.size() == 1000, "every pair should trade");
    require(book.best_bid() == std::nullopt, "the book should be empty");
    require(book.best_ask() == std::nullopt, "the book should be empty");
}

void test_callback_can_be_a_lambda() {
    OrderBook book(90, 21, 16);
    Volume traded = 0;
    require(book.add(1, Side::Sell, 100, 10, [](const Trade&) {}) == Status::Ok, "ask was rejected");
    require(book.add(2, Side::Buy, 100, 4, [&](const Trade& trade) { traded += trade.quantity; }) == Status::Ok,
            "bid was rejected");
    require(traded == 4, "the lambda should see the trade");
}

} // namespace

int main() {
    try {
        test_empty_book_has_no_best_prices();
        test_orders_rest_at_their_price();
        test_best_bid_is_the_highest_bid();
        test_best_ask_is_the_lowest_ask();
        test_orders_at_one_price_queue_in_arrival_order();
        test_range_edges_are_valid();
        test_invalid_orders_are_rejected_without_changes();
        test_checks_run_in_a_fixed_order();
        test_full_pool_rejects_without_changes();
        test_full_pool_rejects_a_crossing_order_without_trading();
        test_zero_capacity_rejects_every_order();
        test_full_fill_empties_the_book();
        test_partial_fill_leaves_maker_remainder();
        test_partial_fill_rests_taker_remainder();
        test_equal_prices_cross();
        test_buy_sweeps_asks_from_the_lowest_price();
        test_sell_sweeps_bids_from_the_highest_price();
        test_sweep_through_every_level_rests_the_remainder();
        test_oldest_order_at_a_price_fills_first();
        test_best_bid_moves_past_empty_levels_after_a_fill();
        test_filled_ids_can_be_reused();
        test_fills_free_pool_slots();
        test_callback_can_be_a_lambda();
    } catch (const std::exception& error) {
        std::cerr << "order_book_tests: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
