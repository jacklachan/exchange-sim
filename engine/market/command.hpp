// Input records: every public Exchange call is appended as one fixed 56-byte Command.
// Replaying the command list into a fresh Exchange with the same config reproduces the event
// log byte for byte (the determinism guarantee); the ring buffer also carries Commands.
#pragma once
#include <cstdint>
#include <type_traits>

#include "engine/book/order_types.hpp"

namespace es {

enum class CmdType : uint8_t { OpenAccount = 0, Submit, Cancel, Modify, AdvanceTime, BeginAuction, EndAuction };

struct Command {
    uint8_t type;       // CmdType
    uint8_t side;       // Side
    uint8_t orderType;  // OrderType
    uint8_t tif;        // Tif
    uint32_t account;
    uint32_t symbol;
    int32_t price;
    int32_t stopPrice;
    uint32_t qty;
    uint32_t peak;
    uint32_t flag;      // EndAuction: closeAfter
    uint64_t orderId;   // Cancel / Modify
    int64_t value;      // OpenAccount: cash; AdvanceTime: dt ns
    int64_t value2;     // OpenAccount: shares per symbol
};
static_assert(sizeof(Command) == 56);
static_assert(std::has_unique_object_representations_v<Command>);

}  // namespace es
