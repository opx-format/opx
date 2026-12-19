#pragma once
#include <opx/streaming.hpp>
#include <array>
#include <map>
#include <string>

namespace opx {
struct DocSysCloud {
    std::string id;
    bool edited;
    std::uint64_t points;
    std::array<double, 3> origin;
    std::vector<std::string> tiles;
};

struct DocSysMember {
    std::uint64_t offset, size;
    std::uint32_t crc32;
};

// The backing source must stay immutable and alive throughout use.
class DocSysProject {
public:
    explicit DocSysProject(RangeReader& source);
    [[nodiscard]] const auto& clouds() const noexcept { return clouds_; }
    // Hash both the original IFC and its property index without loading the entire source.
    void verify_ifc() const;
    // Resolve a document-scoped triangle owner to instance, type and optional IFC groups.
    [[nodiscard]] std::string component_json(const std::string& owner) const;
    [[nodiscard]] const auto& members() const noexcept { return members_; }
    [[nodiscard]] const std::string& state_json() const noexcept { return state_; }
    [[nodiscard]] const std::string& manifest_json() const noexcept { return manifest_; }
    [[nodiscard]] std::uint64_t generation() const noexcept { return generation_; }
    // Slice reads are relative to one member. Only read_member checks its CRC.
    [[nodiscard]] std::vector<std::uint8_t> read_slice(const std::string& name,
        std::uint64_t offset, std::uint64_t count) const;
    [[nodiscard]] std::vector<std::uint8_t> read_member(const std::string& name,
        std::uint64_t limit) const;
private:
    RangeReader& source_;
    std::map<std::string, DocSysMember> members_;
    std::vector<DocSysCloud> clouds_;
    std::map<std::string, std::string> ifc_digests_;
    std::string state_, manifest_, model_base_;
    std::uint64_t generation_ = 0;
};
}
