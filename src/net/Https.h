#pragma once
// One small https GET, used by the updater and the song search.
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace pebble {

// Follows redirects (https only). Body capped at maxBytes. True only for a complete 200 answer; status
// gets the HTTP code, or 0 when the server couldn't be reached. Blocks: call it on a worker thread.
bool HttpsGet(const std::wstring& url, std::vector<uint8_t>& body, size_t maxBytes, int* status);

}  // namespace pebble
