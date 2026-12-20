#pragma once
#include <cstdint>

enum class Side : std::uint8_t{
    Buy = 1,
    Sell = 0
};

using Price = std::uint32_t;
using OrderID = std::uint64_t;
using Quantity = std::uint32_t;
using Volume = std::uint64_t;

enum class Status : std::uint8_t{
    Ok,
    DuplicateId,
    PriceOutOfRange,
    ZeroQuantity,
    PoolFull
};

// The maker is the resting order, the taker the incoming one. A trade always
// happens at the maker's price.
struct Trade{
    OrderID maker_id;
    OrderID taker_id;
    Price price;
    Quantity quantity;

    bool operator==(const Trade&) const = default;
};
