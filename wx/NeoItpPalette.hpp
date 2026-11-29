#pragma once

#include <gff/GFFFile.hpp>
#include <neoshared/ResourceDocument.hpp>
#include <neotlk/TlkLookup.hpp>
#include <array>
#include <functional>
#include <map>
#include <set>

namespace neoitp {

struct Kind { std::uint16_t type; const char* stem; const char* label; };
inline constexpr std::array<Kind, 9> kinds{{
    {2027, "creature", "Creatures"}, {2042, "door", "Doors"},
    {2040, "encounter", "Encounters"}, {2025, "item", "Items"},
    {2044, "placeable", "Placeables"}, {2035, "sound", "Sounds"},
    {2051, "store", "Stores"}, {2032, "trigger", "Triggers"},
    {2058, "waypoint", "Waypoints"}
}};
using Path = std::vector<std::string>;
struct Entry { Path category; std::string name; };
struct Catalog {
    std::map<std::pair<std::uint16_t, std::string>, Entry> entries;
    std::vector<std::string> issues;
    std::size_t files{};

    const Entry* find(std::uint16_t type, const std::string& resref) const {
        const auto found = entries.find({type, neogff::ToLowerAscii(resref)});
        return found == entries.end() ? nullptr : &found->second;
    }
    Path category(std::uint16_t type, const std::string& resref) const {
        if (const auto* entry = find(type, resref)) return entry->category;
        for (const auto& kind : kinds)
            if (kind.type == type) return {kind.label, "Uncategorized"};
        return {};
    }
};

template<class T> const T* field(const neogff::GffStruct& record, const char* label) {
    const auto* value = record.GetFieldByLabel(label);
    if (!value) return nullptr;
    const auto* typed = dynamic_cast<const T*>(value);
    if (!typed) throw std::runtime_error(std::string("Invalid ITP field type: ") + label);
    return typed;
}

// Read the palette's explicit template listings. Resource discovery remains the
// caller's responsibility: unlisted templates must stay visible as Uncategorized.
// Standard and module/custom palettes are complementary; custom entries take
// precedence. Repeated references identify one template, not extra resources.
template<class Resolve> Catalog load(const Resolve& resolve,
                                    const std::filesystem::path& talkTable,
                                    const std::set<std::uint16_t>& types) {
    Catalog result;
    neotlk::TlkLookup tlk;
    const auto label = [&](const neogff::GffStruct& node) {
        const auto* ref = field<neogff::GffUInt32Field>(node, "STRREF");
        if (ref && ref->value != 0xffffffffu) {
            if (!tlk.loaded()) {
                if (talkTable.empty()) throw std::runtime_error("dialog.tlk is required to resolve ITP category names.");
                tlk.load(talkTable);
            }
            const auto text = tlk.resolveEntry(ref->value);
            if (!text.text) throw std::runtime_error("ITP string reference " + std::to_string(ref->value) + ": " + text.problem());
            return *text.text;
        }
        if (const auto* name = field<neogff::GffExoStringField>(node, "NAME")) return name->GetString();
        if (const auto* name = field<neogff::GffExoStringField>(node, "DELETE_ME")) return name->GetString();
        throw std::runtime_error("ITP node has no NAME, STRREF or DELETE_ME label.");
    };
    for (const auto& kind : kinds) {
        if (!types.count(kind.type)) continue;
        for (const auto* suffix : {"palstd", "palcus"}) {
            const std::string name = std::string(kind.stem) + suffix;
            std::string source = name + ".itp";
            try {
                const auto document = resolve(name, 2030);
                if (!document) continue;
                source = document->sourceDescription;
                neogff::GffFile file;
                file.LoadBytes(document->bytes);
                if (file.filetype() != "ITP ") throw std::runtime_error("Expected an ITP palette.");
                const auto* main = field<neogff::GffList>(*file.root(), "MAIN");
                if (!main) throw std::runtime_error("ITP palette has no MAIN list.");
                std::map<std::pair<std::uint16_t, std::string>, Entry> entries;
                std::function<void(const neogff::GffList&, const Path&)> visit;
                visit = [&](const neogff::GffList& list, const Path& path) {
                    for (const auto& node : list.allStructs()) {
                        if (const auto* ref = field<neogff::GffResRefField>(*node, "RESREF")) {
                            entries.emplace(std::make_pair(kind.type, neogff::ToLowerAscii(ref->GetString())),
                                            Entry{path, label(*node)});
                        } else if (const auto* children = field<neogff::GffList>(*node, "LIST")) {
                            auto category = path;
                            category.push_back(label(*node));
                            visit(*children, category);
                        }
                    }
                };
                visit(*main, {kind.label});
                for (auto& [key, entry] : entries) result.entries.insert_or_assign(key, std::move(entry));
                ++result.files;
            } catch (const std::exception& error) {
                result.issues.push_back(source + ": " + error.what());
            }
        }
    }
    return result;
}

} // namespace neoitp
