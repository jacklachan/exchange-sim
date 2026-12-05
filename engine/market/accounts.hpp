// Trader accounts (spec 5.7). Cash is in tick units (price ticks x shares), so all money math
// is exact integer arithmetic. Reservations hold back cash for open buys (qty x reserved price)
// and shares for open sells, so an order is only accepted if it can always settle:
// no negative cash, no short selling.
#pragma once
#include <cstdint>
#include <vector>

namespace es {

struct Account {
    int64_t cash = 0, reservedCash = 0;
    std::vector<int64_t> shares, reservedShares;  // per symbol

    int64_t availableCash() const { return cash - reservedCash; }
    int64_t availableShares(uint32_t sym) const { return shares[sym] - reservedShares[sym]; }
};

}  // namespace es
