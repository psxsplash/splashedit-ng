#pragma once

// Helpers shared by the relay files. Not part of the public API.

#include <cstdint>

namespace editor::relay {

uint16_t get16(const uint8_t* p);
uint32_t get32(const uint8_t* p);

}  // namespace editor::relay
