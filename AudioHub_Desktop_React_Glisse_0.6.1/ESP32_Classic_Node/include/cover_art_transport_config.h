#pragma once

#include <stdint.h>

namespace CoverArtTransport {

// AlbumArtChunk payload layout: 2-byte transfer ID + 4-byte byte offset + data.
// Fill the complete 256-byte protocol payload to reduce per-image frame count.
// At 115200 baud a full frame occupies about 23 ms; keep a 24 ms interval.
constexpr uint16_t CHUNK_HEADER_BYTES = 6;
constexpr uint16_t CHUNK_DATA_BYTES = 250;
constexpr uint32_t CHUNK_INTERVAL_MS = 24;
constexpr uint32_t TRANSFER_TIMEOUT_MS = 30000;

} // namespace CoverArtTransport
