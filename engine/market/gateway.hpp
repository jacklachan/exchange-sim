// Gateway validation: everything that can be checked from the request alone (spec section 3:
// "validate symbol/tick/qty"). Margin and market-status checks follow in Exchange::submit.
#pragma once
#include <cstddef>
#include <cstdint>

#include "engine/book/order_types.hpp"

namespace es {

struct OrderRequest {
    uint32_t account = 0;
    uint32_t symbol = 0;
    Side side = Side::Buy;
    OrderType type = OrderType::Limit;
    Tif tif = Tif::Gtc;
    int32_t price = 0;      // Limit / StopLimit only (must be 0 otherwise)
    int32_t stopPrice = 0;  // Stop / StopLimit only
    uint32_t qty = 0;
    uint32_t peak = 0;      // iceberg slice; Limit GTC only, < qty
};

struct GatewayLimits {
    uint32_t symbols;
    int32_t maxTicks;
    uint32_t maxQty;
};

inline Reason validateRequest(const OrderRequest& r, const GatewayLimits& g, size_t accounts) {
    if (r.account >= accounts) return Reason::UnknownAccount;
    if (r.symbol >= g.symbols) return Reason::UnknownSymbol;
    if ((uint8_t)r.side > 1 || (uint8_t)r.type > 3 || (uint8_t)r.tif > 2) return Reason::BadOrderType;
    if (r.qty == 0 || r.qty > g.maxQty) return Reason::BadQty;
    bool hasLimit = r.type == OrderType::Limit || r.type == OrderType::StopLimit;
    bool isStop = r.type == OrderType::Stop || r.type == OrderType::StopLimit;
    if (hasLimit ? (r.price < 1 || r.price > g.maxTicks) : r.price != 0) return Reason::BadPrice;
    if (isStop ? (r.stopPrice < 1 || r.stopPrice > g.maxTicks) : r.stopPrice != 0) return Reason::BadPrice;
    if (isStop && r.tif != Tif::Gtc) return Reason::BadOrderType;
    if (r.peak && (r.type != OrderType::Limit || r.tif != Tif::Gtc || r.peak >= r.qty)) return Reason::BadOrderType;
    return Reason::None;
}

}  // namespace es
