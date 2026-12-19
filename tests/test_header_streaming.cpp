#include <opx/streaming.hpp>

#include <memory>
#include <string>
#include <vector>

bool test_streaming_header() {
    opx::CloudLayoutReport report;
    report.satisfies_cloud_optimized = true;
    std::shared_ptr<opx::RangeReader> reader;
    opx::RangeCache cache(opx::CachePolicy{16});
    cache.put(0, 2, std::vector<std::uint8_t>{1, 2});
    const auto cached = cache.get(0, 2);
    return opx::layout_profile_name(opx::LayoutProfile::CloudOptimized) ==
               std::string("cloud") &&
           cached.has_value() &&
           cached->size() == 2 &&
           cache.stats().hit_count == 1 &&
           !reader;
}
