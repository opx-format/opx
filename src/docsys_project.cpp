#include <opx/docsys_project.hpp>
#include <opx/block_directory.hpp>
#include <opx/integrity.hpp>
#include "docsys_sha.hpp"
#include <opx/superblock.hpp>
#include "third_party/nlohmann/json.hpp"
#include <algorithm>
#include <set>
#include <sstream>

namespace opx {
namespace {
using Bytes = std::vector<std::uint8_t>;
using Json = nlohmann::json;
constexpr auto profile = "docsys.cloudview.project/1";
constexpr std::uint64_t capacity = 4194304, archive = 296 + 2 * capacity;
constexpr std::array<std::string_view, 3> roles{
    "a07b186753b15e8a99f5d286f5ab4951", "876c0e37e09d565e82328be2c1b1a471",
    "acda08b642fc5d0e8942c2ebb8b5f995"};

void check(bool valid, const char* message) {
    if (!valid) throw std::runtime_error(std::string("DocSys project: ") + message);
}
std::uint64_t number(const Bytes& data, std::size_t pos, unsigned width) {
    std::uint64_t value = 0;
    for (unsigned i = 0; i < width; ++i)
        value |= std::uint64_t(data.at(pos + i)) << (8 * i);
    return value;
}
std::string uuid_text(const BlockDescriptor& block) {
    constexpr auto hex = "0123456789abcdef";
    std::string result;
    for (auto byte : block.uuid) {
        result += hex[byte >> 4];
        result += hex[byte & 15];
    }
    return result;
}
Bytes read(RangeReader& source, std::uint64_t pos, std::uint64_t count) {
    const auto size = source.size();
    check(pos <= size && count <= size - pos, "invalid range");
    auto data = source.read_range(pos, count);
    check(data.size() == count, "short read");
    return data;
}

// ZIP64 fields appear only for saturated legacy fields, in specification order.
void expand(const Bytes& extra, std::initializer_list<std::uint64_t*> fields) {
    for (std::size_t pos = 0; pos < extra.size();) {
        auto tag = number(extra, pos, 2);
        auto length = number(extra, pos + 2, 2);
        pos += 4;
        check(length <= extra.size() - pos, "bad ZIP extra field");
        if (tag == 1) {
            for (auto field : fields) {
                if (*field != 0xffffffffU) continue;
                check(length >= 8, "truncated ZIP64 value");
                *field = number(extra, pos, 8);
                length -= 8;
                pos += 8;
            }
            return;
        }
        pos += length;
    }
    for (auto field : fields) check(*field != 0xffffffffU, "missing ZIP64 value");
}

void index_archive(RangeReader& source, std::map<std::string, DocSysMember>& members) {
    auto end = source.size() - 22;
    const auto tail = read(source, end, 22);
    check(number(tail, 0, 4) == 0x06054b50 && !number(tail, 4, 4) &&
          !number(tail, 20, 2) && number(tail, 8, 2) == number(tail, 10, 2), "bad ZIP end");
    auto count = number(tail, 10, 2);
    auto length = number(tail, 12, 4);
    auto offset = number(tail, 16, 4);
    const auto locator = read(source, end - 20, 20);
    if (number(locator, 0, 4) == 0x07064b50) {
        end -= 76;
        check(number(locator, 8, 8) == end - archive && !number(locator, 4, 4) &&
              number(locator, 16, 4) == 1, "invalid ZIP64 locator");
        const auto record = read(source, end, 56);
        check(number(record, 0, 4) == 0x06064b50 && number(record, 4, 8) == 44 &&
              !number(record, 16, 8) && number(record, 24, 8) == number(record, 32, 8), "bad ZIP64 end");
        count = number(record, 32, 8);
        length = number(record, 40, 8);
        offset = number(record, 48, 8);
    }
    check(count && count <= 100000 && end >= archive && offset <= end - archive &&
          length == end - archive - offset && length <= 64 * 1024 * 1024, "invalid ZIP directory");
    const auto directory = read(source, archive + offset, length);
    std::set<std::string> names;
    std::uint64_t expected = 0;
    std::size_t pos = 0;
    for (std::uint64_t i = 0; i < count; ++i) {
        check(number(directory, pos, 4) == 0x02014b50 && !(number(directory, pos+8, 2) & ~2048ULL)
              && !number(directory, pos+10, 2) && !number(directory, pos+34, 2), "unsupported ZIP entry");
        const auto crc = static_cast<std::uint32_t>(number(directory, pos+16, 4));
        auto compressed = number(directory, pos+20, 4), size = number(directory, pos+24, 4);
        auto start = number(directory, pos+42, 4);
        const auto n = number(directory, pos+28, 2), extra = number(directory, pos+30, 2);
        const auto next = pos + 46 + n + extra + number(directory, pos+32, 2);
        check(next <= directory.size() && n > 0, "truncated ZIP name");
        const auto first = directory.data() + pos + 46;
        std::string name(first, first+n);
        expand(Bytes(first+n, first+n+extra), {&size, &compressed, &start});
        const auto path = "/" + name + "/";
        check((name == "docsys-project.json" || name.starts_with("cache/") || name.starts_with("sources/")
              || name.starts_with("surface/") || name.starts_with("revit/")) &&
              name.find_first_of("\\:") == name.npos && name.find('\0') == name.npos &&
              path.find("//") == path.npos && path.find("/../") == path.npos &&
              path.find("/./") == path.npos, "unsafe member path");
        auto folded = name;
        for (auto& c : folded) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
        check(names.insert(folded).second && start == expected && size == compressed,
              "duplicate, compressed or misplaced member");
        auto local = read(source, archive + start, 30);
        const auto x = number(local, 28, 2);
        check(number(local, 0, 4) == 0x04034b50 && number(local, 6, 4) == number(directory, pos+8, 4)
              && number(local, 14, 4) == crc && number(local, 26, 2) == n, "local ZIP mismatch");
        auto fields = read(source, archive + start + 30, n+x);
        check(std::equal(first, first+n, fields.begin()), "local ZIP name mismatch");
        auto raw = number(local, 22, 4), stored = number(local, 18, 4);
        expand(Bytes(fields.data()+n, fields.data()+n+x), {&raw, &stored});
        const auto payload = start + 30 + n + x;
        check(raw == size && stored == size && payload <= offset && size <= offset-payload, "bad member extent");
        members.emplace(name, DocSysMember{archive + payload, size, crc});
        expected = payload + size;
        pos = static_cast<std::size_t>(next);
    }
    check(pos == length && expected == offset, "ZIP directory coverage mismatch");
}
}

DocSysProject::DocSysProject(RangeReader& source) : source_(source) {
    auto bytes = read(source, 0, 296);
    check(number(bytes, 144, 4) == 3, "invalid root size");
    std::istringstream input(std::string(bytes.begin(), bytes.end()));
    auto header = read_superblock(input, source.size());
    check(header.root_directory_offset == 136 && !header.spatial_index_offset && !header.metadata_offset &&
          !header.feature_flags && source.size() > archive + 22, "invalid header");
    auto root = read_root_directory(input, source.size(), 136);
    check(root.descriptors.size() == 3, "expected three roles");
    for (std::size_t i = 0; i < 3; ++i) {
        const auto& d = root.descriptors[i];
        check(d.block_type == 255 && d.version_major == 1 && !d.version_minor && !d.flags &&
              uuid_text(d) == roles[i] && d.payload_offset == 296 + i * capacity &&
              d.payload_size == (i == 2 ? source.size()-archive : capacity), "invalid role");
        if (i == 2) break;
        auto slot = read(source, d.payload_offset, 56);
        auto gen = number(slot, 8, 8), length = number(slot, 16, 8);
        if (!std::equal(slot.begin(), slot.begin()+8, "DSSTATE1") || !length || length > capacity-56) continue;
        auto body = read(source, d.payload_offset+56, length);
        Sha256 sha;
        sha.update({slot.data()+8, 16});
        sha.update(body);
        const auto digest = sha.checksum();
        if (!std::equal(digest.begin(), digest.end(), slot.begin()+24)) continue;
        auto doc = Json::parse(body, nullptr, false);
        if (!doc.contains("profile") || doc.at("profile") != profile ||
            !doc.contains("state") || !doc.at("state").is_object()) continue;
        if (state_.empty() || gen > generation_) {
            generation_ = gen;
            state_ = doc.at("state").dump();
        }
    }
    check(!state_.empty(), "no intact state");
    index_archive(source, members_);
    auto manifest = read_member("docsys-project.json", 1048576);
    auto doc = Json::parse(manifest);
    check(doc.at("profile") == profile && doc.at("sources").is_array(), "invalid manifest");
    const auto state = Json::parse(state_);
    std::set<std::string> ids;
    for (const auto& item : doc.at("sources")) {
        const auto id = item.at("id").get<std::string>();
        check(!id.empty() && id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-_") == id.npos &&
              ids.insert(id).second, "invalid source");
        for (auto file : {"manifest.json", "potree2/metadata.json", "potree2/hierarchy.bin", "potree2/octree.bin"})
            check(members_.contains("cache/"+id+"/"+file), "incomplete point cache");
        const std::string base = "cache/" + id + "/";
        const auto cache = Json::parse(read_member(base + "manifest.json", 64 * 1024 * 1024));
        const auto edited = item.value("edited", false);
        check(cache.at("cacheVersion") == 3 && cache.value("edited", false) == edited, "bad cache version or role");
        DocSysCloud cloud{id, edited, 0, {}, {}};
        if (cache.contains("tiles")) {
            check(cache.at("tiles").is_array() && cache.at("origin").size() == 3, "invalid tile manifest");
            cloud.origin = cache.at("origin").get<std::array<double, 3>>();
            std::set<std::string> keys;
            for (const auto& tile : cache.at("tiles")) {
                const auto key = tile.at("key").get<std::string>();
                const auto name = base + "tiles/" + key + ".bin";
                check(!key.empty() && key.find('/') == key.npos && keys.insert(key).second &&
                      tile.at("count").is_number_unsigned(), "bad tile record");
                const auto count = tile.at("count").get<std::uint64_t>();
                const auto size = members_.at(name).size;
                check(size % 16 == 0 && size / 16 == count && count > 0, "invalid XYZ/RGBA tile");
                cloud.points += count;
                cloud.tiles.push_back(name);
            }
            check(cache.at("validPoints") == cloud.points, "point count mismatch");
        }
        clouds_.push_back(std::move(cloud));
        if (edited) check(id.starts_with("edit-") && cache.at("images") == Json::array(), "invalid edited cloud");
        else {
            auto path = "sources/"+id+".e57";
            check(item.at("source") == path && item.at("size") == members_.at(path).size, "invalid E57 binding");
        }
    }
    for (auto key : {"revitModel", "surfaceMesh"}) {
        const bool present = state.contains(key) && !state.at(key).is_null();
        check(present == (doc.contains(key) && !doc.at(key).is_null()), "missing model binding");
        if (!present) continue;
        const auto& model = state.at(key);
        auto token = model.at("token").get<std::string>();
        check(token.size() == 32 && token.find_first_not_of("0123456789abcdef") == token.npos &&
              doc.at(key).at("token") == token, "invalid model token");
        auto base = "revit/" + token + "/";
        if (std::string_view(key) == "surfaceMesh") {
            check(members_.contains("surface/project.json"), "missing Surface manifest");
            continue;
        }
        check(members_.contains(base+"model.json"), "missing model");
        model_base_ = base;
        if (model.contains("ifc") && !model.at("ifc").is_null()) {
            const auto& ifc = model.at("ifc");
            check(members_.contains(base+"elements.json"), "missing element table");
            for (const bool original : {true, false}) {
                const auto digest = ifc.at(original ? "sha256" : "index").get<std::string>();
                const auto name = base + (original ? "source-" : "ifc-") + digest + (original ? ".ifc" : ".json");
                check(digest.size() == 64 && digest.find_first_not_of("0123456789abcdef") == digest.npos &&
                      members_.contains(name), "invalid IFC binding");
                ifc_digests_.emplace(name, digest);
            }
        }
    }
    manifest_.assign(manifest.begin(), manifest.end());
}

std::string DocSysProject::component_json(const std::string& owner) const {
    check(!model_base_.empty() && !owner.empty(), "missing model or owner");
    constexpr auto limit = 256 * 1024 * 1024;
    Json result;
    {
        const auto table = Json::parse(read_member(model_base_ + "elements.json", limit));
        check(table.at("version") == 1, "unknown element table version");
        const auto& row = table.at("elements").at(owner);
        result["instance"] = row;
        if (row.contains("typeKey") && !row.at("typeKey").is_null())
            result["type"] = table.at("types").at(row.at("typeKey").get<std::string>());
    }
    for (const auto& [name, digest] : ifc_digests_) {
        if (!name.ends_with(".json")) continue;
        const auto bytes = read_member(name, limit);
        Sha256 hash;
        hash.update(bytes);
        check(sha256_hex(hash.checksum()) == digest, "IFC index digest mismatch");
        const auto index = Json::parse(bytes);
        check(index.at("version") == 1, "unknown IFC index version");
        if (!index.at("objects").contains(owner)) continue;
        const auto& object = index.at("objects").at(owner);
        result["ifc"] = object;
        for (const auto& group : object.at("groups")) {
            const auto key = std::to_string(group.at(1).get<std::uint64_t>());
            result["definitions"][key] = index.at("definitions").at(key);
        }
    }
    return result.dump();
}

void DocSysProject::verify_ifc() const {
    check(!ifc_digests_.empty(), "no linked IFC");
    for (const auto& [name, digest] : ifc_digests_) {
        const auto size = members_.at(name).size;
        Sha256 hash;
        while (hash.byte_count() < size) {
            const auto count = std::min<std::uint64_t>(1 << 20, size - hash.byte_count());
            hash.update(read_slice(name, hash.byte_count(), count));
        }
        check(sha256_hex(hash.checksum()) == digest, "IFC digest mismatch");
    }
}

Bytes DocSysProject::read_slice(const std::string& name, std::uint64_t offset, std::uint64_t count) const {
    const auto& member = members_.at(name);
    check(offset <= member.size && count <= member.size-offset, "slice exceeds member");
    return read(source_, member.offset+offset, count);
}

Bytes DocSysProject::read_member(const std::string& name, std::uint64_t limit) const {
    const auto& member = members_.at(name);
    check(member.size <= limit, "member exceeds limit");
    auto data = read_slice(name, 0, member.size);
    check(crc32_bytes(data) == member.crc32, "member CRC mismatch");
    return data;
}
}
