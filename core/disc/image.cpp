#include "disc_internal.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iterator>
#include <map>
#include <stdexcept>
#include <system_error>

namespace fs = std::filesystem;

namespace splash {

using namespace disc_detail;

std::string cueTime(uint32_t lba) {
    char b[16];
    std::snprintf(b, sizeof b, "%02u:%02u:%02u", unsigned(lba / (60 * kSectorsPerSecond)),
                  unsigned((lba / kSectorsPerSecond) % 60), unsigned(lba % kSectorsPerSecond));
    return b;
}

namespace disc_detail {

void checkTrackCount(size_t tracks) {
    if (tracks + 1 > kMaxDiscTracks)
        throw std::runtime_error("A disc holds at most " + std::to_string(kMaxDiscTracks) + " tracks; this one has " +
                                 std::to_string(tracks + 1) + " (the data and " + std::to_string(tracks) + " music)");
}

}  // namespace disc_detail

}  // namespace splash
