# Yukai

This repository contains a self-contained example of a high-frequency trading (HFT) model implemented in C++17. The demo simulates a market data feed, a moving-average-based trading strategy, risk controls, and an execution engine capable of producing fills while managing inventory and cash.

## Building

```bash
cmake -S . -B build
cmake --build build
```

## Running

```bash
./build/hft_demo
```

The program prints periodic progress updates along with a final performance report that includes key metrics such as PnL, inventory, and risk statistics.
