# Limit Order Book Engine

## Build and test

For regular correctness checks, configure a Debug build with the optional
full-queue invariant scan enabled:

```powershell
cmake -G "MinGW Makefiles" -S . -B build-debug -DCMAKE_BUILD_TYPE=Debug -DLOB_PARANOID=ON
cmake --build build-debug
ctest --test-dir build-debug --output-on-failure
```

For benchmarks, use a Release build so assertions and debug instrumentation
are not included:

```powershell
cmake -G "MinGW Makefiles" -S . -B build-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-release
```

`LOB_PARANOID` is off by default. When enabled, each `PriceLevel` mutation
recomputes the queue volume in O(n); it is intended for small correctness runs,
not benchmarks.

## OrderBook

`OrderBook` covers a fixed range of consecutive prices and allocates all its
memory in the constructor:

```cpp
OrderBook book(first_price, level_count, max_orders);

book.add(id, side, price, quantity, on_trade);  // returns a Status
book.best_bid();                                // std::optional<Price>
book.best_ask();
```

`add` checks the quantity, the price range, the ID and the pool's capacity, in
that order. A rejected order returns the reason as a `Status` and leaves the
book unchanged.

An accepted order trades against the opposite side with price-time priority:
the best price first, and the oldest order first within a price. Each trade
happens at the resting order's price and is passed to `on_trade`, which must not
throw or call back into the book. Any quantity left over joins the back of the
queue at the order's own price.

An incoming order takes a pool slot before it matches, so a full pool returns
`PoolFull` with no trades, even for an order that would fill completely.

Cancel and modify are not yet implemented.
