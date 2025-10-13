#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>
#include <iomanip>
#include <iostream>
#include <optional>
#include <random>
#include <string>
#include <tuple>

struct MarketTick {
    double timestamp;      // seconds since start of simulation
    double bid_price;
    double ask_price;
    double bid_size;
    double ask_size;

    double mid_price() const {
        return (bid_price + ask_price) * 0.5;
    }
};

enum class Side { Buy = 1, Sell = -1 };

struct OrderSignal {
    Side side;
    int quantity;
    double limit_price;
    std::string reason;
};

struct Trade {
    Side side;
    int quantity;
    double price;
};

class MarketDataFeed {
  public:
    MarketDataFeed(
        size_t total_ticks,
        double initial_price,
        double spread,
        double volatility,
        double mean_reversion_speed)
        : total_ticks_(total_ticks),
          dt_(1.0 / 1000.0),
          price_(initial_price),
          spread_(spread),
          volatility_(volatility),
          mean_reversion_speed_(mean_reversion_speed),
          generator_(std::random_device{}()),
          normal_dist_(0.0, 1.0),
          size_dist_(50.0, 10.0) {}

    bool has_next() const { return ticks_generated_ < total_ticks_; }

    MarketTick next() {
        double shock = volatility_ * std::sqrt(dt_) * normal_dist_(generator_);
        double drift = -mean_reversion_speed_ * (price_ - fundamental_price_);
        price_ = std::max(0.01, price_ + drift * dt_ + shock);

        double bid = price_ - spread_ * 0.5;
        double ask = price_ + spread_ * 0.5;

        MarketTick tick{};
        tick.timestamp = ticks_generated_ * dt_;
        tick.bid_price = bid;
        tick.ask_price = ask;
        tick.bid_size = std::max(1.0, size_dist_(generator_));
        tick.ask_size = std::max(1.0, size_dist_(generator_));

        ++ticks_generated_;
        return tick;
    }

  private:
    size_t total_ticks_;
    double dt_;
    double price_;
    double spread_;
    double volatility_;
    double mean_reversion_speed_;
    const double fundamental_price_ = 100.0;

    size_t ticks_generated_ = 0;
    mutable std::mt19937_64 generator_;
    std::normal_distribution<double> normal_dist_;
    std::normal_distribution<double> size_dist_;
};

class MovingAverageStrategy {
  public:
    MovingAverageStrategy(size_t fast_window,
                          size_t slow_window,
                          double threshold_bp)
        : fast_window_(fast_window),
          slow_window_(slow_window),
          threshold_(threshold_bp / 10000.0) {}

    std::optional<OrderSignal> on_tick(const MarketTick &tick) {
        double mid = tick.mid_price();
        push_price(mid);

        if (fast_prices_.size() < fast_window_ || slow_prices_.size() < slow_window_) {
            return std::nullopt;
        }

        double fast_ma = average(fast_prices_);
        double slow_ma = average(slow_prices_);
        double diff = (fast_ma - slow_ma) / slow_ma;

        if (diff > threshold_) {
            return OrderSignal{Side::Sell, base_quantity_, tick.bid_price, "Fast MA above slow"};
        }
        if (diff < -threshold_) {
            return OrderSignal{Side::Buy, base_quantity_, tick.ask_price, "Fast MA below slow"};
        }

        return std::nullopt;
    }

  private:
    void push_price(double price) {
        fast_prices_.push_back(price);
        if (fast_prices_.size() > fast_window_) {
            fast_prices_.pop_front();
        }
        slow_prices_.push_back(price);
        if (slow_prices_.size() > slow_window_) {
            slow_prices_.pop_front();
        }
    }

    static double average(const std::deque<double> &prices) {
        double sum = 0.0;
        for (double p : prices) {
            sum += p;
        }
        return sum / static_cast<double>(prices.size());
    }

    size_t fast_window_;
    size_t slow_window_;
    double threshold_;
    int base_quantity_ = 10;
    std::deque<double> fast_prices_;
    std::deque<double> slow_prices_;
};

class RiskManager {
  public:
    RiskManager(int max_inventory, double max_notional)
        : max_inventory_(max_inventory), max_notional_(max_notional) {}

    bool check_order(const OrderSignal &signal, double current_price, int inventory) const {
        int projected_inventory = inventory + static_cast<int>(signal.quantity) * side_multiplier(signal.side);
        if (std::abs(projected_inventory) > max_inventory_) {
            return false;
        }

        double projected_notional = std::abs(projected_inventory * current_price);
        if (projected_notional > max_notional_) {
            return false;
        }
        return true;
    }

  private:
    static int side_multiplier(Side side) {
        return side == Side::Buy ? 1 : -1;
    }

    int max_inventory_;
    double max_notional_;
};

class ExecutionEngine {
  public:
    ExecutionEngine(RiskManager risk_manager)
        : risk_manager_(risk_manager) {}

    std::optional<Trade> on_signal(const OrderSignal &signal, const MarketTick &tick) {
        double reference_price = tick.mid_price();
        if (!risk_manager_.check_order(signal, reference_price, inventory_)) {
            rejected_signals_++;
            return std::nullopt;
        }

        double execution_price = signal.side == Side::Buy ? std::min(signal.limit_price, tick.ask_price)
                                                          : std::max(signal.limit_price, tick.bid_price);
        Trade trade{signal.side, signal.quantity, execution_price};
        fill(trade);
        return trade;
    }

    void fill(const Trade &trade) {
        int direction = trade.side == Side::Buy ? 1 : -1;
        inventory_ += direction * trade.quantity;
        cash_ -= direction * trade.quantity * trade.price;
        trades_executed_++;
        notional_traded_ += trade.quantity * trade.price;
    }

    void mark_to_market(double mid_price) {
        double pnl = cash_ + inventory_ * mid_price;
        peak_pnl_ = std::max(peak_pnl_, pnl);
        trough_pnl_ = std::min(trough_pnl_, pnl);
    }

    void report(double final_mid_price) const {
        double final_pnl = cash_ + inventory_ * final_mid_price;
        std::cout << "================ Strategy Report ================\n";
        std::cout << "Final PnL: " << std::fixed << std::setprecision(2) << final_pnl << "\n";
        std::cout << "Inventory: " << inventory_ << "\n";
        std::cout << "Trades Executed: " << trades_executed_ << "\n";
        std::cout << "Rejected Signals: " << rejected_signals_ << "\n";
        std::cout << "Total Notional Traded: " << std::fixed << std::setprecision(2) << notional_traded_ << "\n";
        std::cout << "Peak PnL: " << std::fixed << std::setprecision(2) << peak_pnl_ << "\n";
        std::cout << "Trough PnL: " << std::fixed << std::setprecision(2) << trough_pnl_ << "\n";
        std::cout << "================================================\n";
    }

  private:
    RiskManager risk_manager_;
    int inventory_ = 0;
    double cash_ = 0.0;
    size_t trades_executed_ = 0;
    size_t rejected_signals_ = 0;
    double notional_traded_ = 0.0;
    double peak_pnl_ = 0.0;
    double trough_pnl_ = 0.0;
};

int main() {
    constexpr size_t kTotalTicks = 50'000;          // simulate 50k micro-second ticks
    constexpr double kInitialPrice = 100.0;
    constexpr double kSpread = 0.02;                // 2 cents
    constexpr double kVolatility = 0.5;             // annualized ~50% for demo
    constexpr double kMeanReversionSpeed = 1.5;     // reversion strength

    MarketDataFeed feed(kTotalTicks, kInitialPrice, kSpread, kVolatility, kMeanReversionSpeed);
    MovingAverageStrategy strategy(20, 200, 5.0);    // 5 basis point threshold
    RiskManager risk_manager(1'000, 250'000.0);      // inventory and notional limits
    ExecutionEngine engine(risk_manager);

    size_t tick_counter = 0;
    double last_mid_price = kInitialPrice;
    while (feed.has_next()) {
        MarketTick tick = feed.next();
        last_mid_price = tick.mid_price();
        auto signal = strategy.on_tick(tick);
        if (signal) {
            auto trade = engine.on_signal(*signal, tick);
            if (trade) {
                engine.mark_to_market(tick.mid_price());
            }
        }
        if (++tick_counter % 10'000 == 0) {
            std::cout << "Processed " << tick_counter << " ticks, mid price: "
                      << std::fixed << std::setprecision(4) << tick.mid_price() << "\n";
        }
    }

    engine.report(last_mid_price);
    return 0;
}
