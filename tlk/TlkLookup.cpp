#include "neoshared/PathUtf8.hpp"
#include "neotlk/TlkLookup.hpp"
#include "neotlk/TlkFile.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>
#include <unordered_map>

namespace neotlk {
namespace {

struct Gff4FieldTemplate {
    std::uint32_t label = 0;
    std::uint16_t type = 0;
    std::uint16_t flags = 0;
    std::uint32_t offset = 0;
};

struct Gff4StructTemplate {
    std::uint32_t typeidValue = 0;
    std::uint32_t size = 0;
    std::vector<Gff4FieldTemplate> fields;
};

void requireRange(const std::vector<std::uint8_t>& data, std::uint64_t offset, std::uint64_t size, const char* context) {
    if (offset > data.size() || size > data.size() || data.size() - static_cast<std::size_t>(offset) < size) {
        throw std::runtime_error(std::string("Malformed GFF TLK file: ") + context + " points outside the file.");
    }
}

std::uint32_t readU32At(const std::vector<std::uint8_t>& data, std::size_t offset, const char* context) {
    requireRange(data, offset, 4u, context);
    return static_cast<std::uint32_t>(data[offset]) |
           (static_cast<std::uint32_t>(data[offset + 1u]) << 8u) |
           (static_cast<std::uint32_t>(data[offset + 2u]) << 16u) |
           (static_cast<std::uint32_t>(data[offset + 3u]) << 24u);
}

std::int32_t readI32At(const std::vector<std::uint8_t>& data, std::size_t offset, const char* context) {
    return static_cast<std::int32_t>(readU32At(data, offset, context));
}

std::uint16_t readU16At(const std::vector<std::uint8_t>& data, std::size_t offset, const char* context) {
    requireRange(data, offset, 2u, context);
    return static_cast<std::uint16_t>(data[offset]) |
           (static_cast<std::uint16_t>(data[offset + 1u]) << 8u);
}

bool bytesEqual(const std::vector<std::uint8_t>& data, std::size_t offset, const char* text, std::size_t size) {
    if (offset > data.size() || data.size() - offset < size) return false;
    for (std::size_t i = 0; i < size; ++i) {
        if (data[offset + i] != static_cast<std::uint8_t>(text[i])) return false;
    }
    return true;
}

void appendUtf8Codepoint(std::string& out, std::uint32_t cp) {
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | ((cp >> 6u) & 0x1Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | ((cp >> 12u) & 0x0Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
        out.push_back(static_cast<char>(0xF0u | ((cp >> 18u) & 0x07u)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

std::string decodeDa2TlkString(std::uint32_t bitOffset,
                               const std::vector<std::int32_t>& tree,
                               const std::vector<std::uint32_t>& bitstream) {
    if (bitOffset == 0u) return {};
    if (tree.empty() || (tree.size() % 2u) != 0u || bitstream.empty()) {
        throw std::runtime_error("Malformed TLK V0.5 Huffman tables.");
    }

    const std::uint32_t nodeCount = static_cast<std::uint32_t>(tree.size() / 2u);
    const std::uint32_t rootNode = nodeCount - 1u;
    const std::uint64_t maxBits = static_cast<std::uint64_t>(bitstream.size()) * 32u;
    std::uint64_t bit = bitOffset;
    std::string out;

    for (std::size_t chars = 0; chars < 1048576u; ++chars) {
        std::uint32_t node = rootNode;
        for (std::size_t depth = 0; depth < 1024u; ++depth) {
            if (bit >= maxBits) {
                throw std::runtime_error("Malformed TLK V0.5 string: bit offset exceeded the encoded data.");
            }
            const std::uint32_t word = bitstream[static_cast<std::size_t>(bit / 32u)];
            const std::uint32_t branch = (word >> static_cast<std::uint32_t>(bit % 32u)) & 1u;
            ++bit;
            const std::int32_t child = tree[static_cast<std::size_t>(node) * 2u + branch];
            if (child < 0) {
                const std::uint32_t cp = static_cast<std::uint32_t>(-child - 1);
                if (cp == 0u) return out;
                appendUtf8Codepoint(out, cp);
                break;
            }
            if (static_cast<std::uint32_t>(child) >= nodeCount) {
                throw std::runtime_error("Malformed TLK V0.5 string: Huffman node index is invalid.");
            }
            node = static_cast<std::uint32_t>(child);
        }
    }

    throw std::runtime_error("Malformed TLK V0.5 string: terminator was not found.");
}

std::unordered_map<std::uint32_t, std::string> loadGff4TlkV05(const std::filesystem::path& file) {
    std::ifstream input(file, std::ios::binary);
    if (!input) throw std::runtime_error("Unable to open TLK file: " + file.string());
    std::vector<std::uint8_t> data((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    if (data.size() < 28u ||
        !(bytesEqual(data, 0u, "GFF V4.0", 8u) || bytesEqual(data, 0u, "GFF V4.1", 8u)) ||
        !bytesEqual(data, 8u, "PC  ", 4u) ||
        !bytesEqual(data, 12u, "TLK ", 4u)) {
        return {};
    }
    if (!bytesEqual(data, 16u, "V0.5", 4u)) {
        throw std::runtime_error("Unsupported GFF TLK version. the shared GFF core currently resolves Dragon Age II TLK V0.5 files.");
    }
    if (!bytesEqual(data, 0u, "GFF V4.0", 8u)) {
        throw std::runtime_error("Unsupported GFF TLK container version. Expected GFF V4.0.");
    }

    const std::uint32_t structCount = readU32At(data, 20u, "GFF4 TLK struct count");
    const std::uint32_t dataOffset = readU32At(data, 24u, "GFF4 TLK data offset");
    if (structCount == 0u || structCount > 100000u) {
        throw std::runtime_error("Malformed GFF TLK file: unreasonable struct-template count.");
    }
    requireRange(data, 28u, static_cast<std::uint64_t>(structCount) * 16u, "GFF4 TLK struct-template table");
    requireRange(data, dataOffset, 1u, "GFF4 TLK data block");

    std::vector<Gff4StructTemplate> structs;
    structs.reserve(structCount);
    for (std::uint32_t i = 0; i < structCount; ++i) {
        const std::size_t off = 28u + static_cast<std::size_t>(i) * 16u;
        Gff4StructTemplate tmpl;
        tmpl.typeidValue = readU32At(data, off, "GFF4 TLK struct type");
        const std::uint32_t fieldCount = readU32At(data, off + 4u, "GFF4 TLK field count");
        const std::uint32_t fieldOffset = readU32At(data, off + 8u, "GFF4 TLK field offset");
        tmpl.size = readU32At(data, off + 12u, "GFF4 TLK struct size");
        if (fieldCount > 100000u) {
            throw std::runtime_error("Malformed GFF TLK file: unreasonable field-template count.");
        }
        requireRange(data, fieldOffset, static_cast<std::uint64_t>(fieldCount) * 12u, "GFF4 TLK field-template table");
        tmpl.fields.reserve(fieldCount);
        for (std::uint32_t j = 0; j < fieldCount; ++j) {
            const std::size_t fieldBase = static_cast<std::size_t>(fieldOffset) + static_cast<std::size_t>(j) * 12u;
            Gff4FieldTemplate field;
            field.label = readU32At(data, fieldBase, "GFF4 TLK field label");
            field.type = readU16At(data, fieldBase + 4u, "GFF4 TLK field type");
            field.flags = readU16At(data, fieldBase + 6u, "GFF4 TLK field flags");
            field.offset = readU32At(data, fieldBase + 8u, "GFF4 TLK field data offset");
            tmpl.fields.push_back(field);
        }
        structs.push_back(std::move(tmpl));
    }

    if (structs.empty() || structs[0].fields.size() < 3u) {
        throw std::runtime_error("Malformed TLK V0.5 root structure.");
    }

    const Gff4FieldTemplate* stringListField = nullptr;
    const Gff4FieldTemplate* treeField = nullptr;
    const Gff4FieldTemplate* dataField = nullptr;
    for (const Gff4FieldTemplate& field : structs[0].fields) {
        if (field.label == 19006u) stringListField = &field;
        else if (field.label == 19007u) treeField = &field;
        else if (field.label == 19008u) dataField = &field;
    }
    if (!stringListField || !treeField || !dataField) {
        stringListField = &structs[0].fields[0];
        treeField = &structs[0].fields[1];
        dataField = &structs[0].fields[2];
    }

    if ((stringListField->flags & 0xC000u) != 0xC000u || stringListField->type >= structs.size()) {
        throw std::runtime_error("Malformed TLK V0.5 string list field.");
    }
    if ((treeField->flags & 0x8000u) == 0u || treeField->type != 5u ||
        (dataField->flags & 0x8000u) == 0u || dataField->type != 4u) {
        throw std::runtime_error("Malformed TLK V0.5 Huffman fields.");
    }

    auto readRelativeListOffset = [&](const Gff4FieldTemplate& field) -> std::uint32_t {
        const std::uint32_t absolute = dataOffset + field.offset;
        requireRange(data, absolute, 4u, "GFF4 TLK root list reference");
        return readU32At(data, absolute, "GFF4 TLK root list reference");
    };

    const std::uint32_t stringListOffset = dataOffset + readRelativeListOffset(*stringListField);
    const std::uint32_t treeListOffset = dataOffset + readRelativeListOffset(*treeField);
    const std::uint32_t dataListOffset = dataOffset + readRelativeListOffset(*dataField);

    const Gff4StructTemplate& stringItemTemplate = structs[stringListField->type];
    if (stringItemTemplate.size < 8u || stringItemTemplate.fields.size() < 2u) {
        throw std::runtime_error("Malformed TLK V0.5 string-entry template.");
    }
    const Gff4FieldTemplate* stringIdField = nullptr;
    const Gff4FieldTemplate* bitOffsetField = nullptr;
    for (const Gff4FieldTemplate& field : stringItemTemplate.fields) {
        if (field.label == 19004u) stringIdField = &field;
        else if (field.label == 19005u) bitOffsetField = &field;
    }
    if (!stringIdField || !bitOffsetField) {
        stringIdField = &stringItemTemplate.fields[0];
        bitOffsetField = &stringItemTemplate.fields[1];
    }
    if (stringIdField->type != 4u || bitOffsetField->type != 4u) {
        throw std::runtime_error("Malformed TLK V0.5 string-entry fields.");
    }

    requireRange(data, stringListOffset, 4u, "TLK V0.5 string list header");
    const std::uint32_t stringEntryCount = readU32At(data, stringListOffset, "TLK V0.5 string entry count");
    requireRange(data, static_cast<std::uint64_t>(stringListOffset) + 4u,
                 static_cast<std::uint64_t>(stringEntryCount) * stringItemTemplate.size,
                 "TLK V0.5 string entries");

    requireRange(data, treeListOffset, 4u, "TLK V0.5 Huffman tree header");
    const std::uint32_t treeCount = readU32At(data, treeListOffset, "TLK V0.5 Huffman tree value count");
    if (treeCount == 0u || (treeCount % 2u) != 0u) {
        throw std::runtime_error("Malformed TLK V0.5 Huffman tree value count.");
    }
    requireRange(data, static_cast<std::uint64_t>(treeListOffset) + 4u,
                 static_cast<std::uint64_t>(treeCount) * 4u,
                 "TLK V0.5 Huffman tree values");
    std::vector<std::int32_t> tree;
    tree.reserve(treeCount);
    for (std::uint32_t i = 0; i < treeCount; ++i) {
        tree.push_back(readI32At(data, static_cast<std::size_t>(treeListOffset) + 4u + static_cast<std::size_t>(i) * 4u, "TLK V0.5 Huffman tree value"));
    }

    requireRange(data, dataListOffset, 4u, "TLK V0.5 Huffman data header");
    const std::uint32_t dataCount = readU32At(data, dataListOffset, "TLK V0.5 Huffman data word count");
    requireRange(data, static_cast<std::uint64_t>(dataListOffset) + 4u,
                 static_cast<std::uint64_t>(dataCount) * 4u,
                 "TLK V0.5 Huffman data words");
    std::vector<std::uint32_t> bitstream;
    bitstream.reserve(dataCount);
    for (std::uint32_t i = 0; i < dataCount; ++i) {
        bitstream.push_back(readU32At(data, static_cast<std::size_t>(dataListOffset) + 4u + static_cast<std::size_t>(i) * 4u, "TLK V0.5 Huffman data word"));
    }

    std::unordered_map<std::uint32_t, std::string> strings;
    strings.reserve(stringEntryCount);
    for (std::uint32_t i = 0; i < stringEntryCount; ++i) {
        const std::size_t entryOffset = static_cast<std::size_t>(stringListOffset) + 4u + static_cast<std::size_t>(i) * stringItemTemplate.size;
        const std::uint32_t strref = readU32At(data, entryOffset + stringIdField->offset, "TLK V0.5 string id");
        const std::uint32_t bitOffset = readU32At(data, entryOffset + bitOffsetField->offset, "TLK V0.5 string bit offset");
        if (bitOffset == 0u) continue;
        strings.emplace(strref, decodeDa2TlkString(bitOffset, tree, bitstream));
    }
    return strings;
}

} // namespace

void TlkLookup::clear() {
    loaded_ = false;
    filename_.clear();
    languageId_ = 0;
    textEncoding_ = TextEncoding::Windows1252;
    contents_.reset();
    classicV30_ = false; nativeEncodingUsable_ = false;
}

void TlkLookup::load(const std::filesystem::path& file) { loadImpl(file, std::nullopt); }
void TlkLookup::load(const std::filesystem::path& file, TextEncoding interpretation) {
    loadImpl(file, interpretation);
}
void TlkLookup::loadImpl(const std::filesystem::path& file, std::optional<TextEncoding> interpretation) {
    // Decoded contents are immutable. Existing readers retain their revision.
    struct CachedTable {
        std::uintmax_t size;
        std::filesystem::file_time_type modified;
        TlkLookup lookup;
    };
    static std::mutex mutex;
    static std::map<std::pair<std::filesystem::path,std::optional<TextEncoding>>,CachedTable> tables;
    clear();
    const auto key=std::make_pair(std::filesystem::canonical(file),interpretation);
    const auto size=std::filesystem::file_size(key.first);
    const auto modified=std::filesystem::last_write_time(key.first);
    {
        std::lock_guard<std::mutex> lock(mutex);
        const auto found=tables.find(key);
        if(found!=tables.end() && found->second.size==size && found->second.modified==modified) {
            *this=found->second.lookup;filename_=file;return;
        }
    }
    readFile(key.first,interpretation);filename_=file;
    if(std::filesystem::file_size(key.first)!=size || std::filesystem::last_write_time(key.first)!=modified) {
        clear();throw std::runtime_error("Talk table changed while loading: "+neoshared::pathToUtf8(file));
    }
    std::lock_guard<std::mutex> lock(mutex);
    tables.insert_or_assign(key,CachedTable{size,modified,*this});
}

void TlkLookup::readFile(const std::filesystem::path& file, std::optional<TextEncoding> interpretation) {
    auto contents=std::make_shared<Contents>();
    std::ifstream probeInput(file, std::ios::binary);
    if (!probeInput) throw std::runtime_error("Unable to open TLK file: " + file.string());

    std::array<char, 20> probe{};
    probeInput.read(probe.data(), static_cast<std::streamsize>(probe.size()));
    const std::size_t probeSize = static_cast<std::size_t>(probeInput.gcount());
    const bool isGff4TlkV05 =
        probeSize == probe.size() &&
        (std::string(probe.data(), probe.data() + 8) == "GFF V4.0" ||
         std::string(probe.data(), probe.data() + 8) == "GFF V4.1") &&
        std::string(probe.data() + 8, probe.data() + 12) == "PC  " &&
        std::string(probe.data() + 12, probe.data() + 16) == "TLK " &&
        std::string(probe.data() + 16, probe.data() + 20) == "V0.5";

    contents_=contents;
    if (isGff4TlkV05) {
        contents->sparseStrings = loadGff4TlkV05(file);
        textEncoding_ = TextEncoding::Utf8;
        filename_ = file;
        loaded_ = true;
        return;
    }

    TalkTable table(neoshared::pathToUtf8(file));
    if (interpretation) table.reinterpretTextEncoding(*interpretation);
    classicV30_ = table.storageFormat() == TlkStorageFormat::ClassicV30;
    textEncoding_ = table.preferredTextEncoding();
    nativeEncodingUsable_ = table.hasNativeTextEncoding();
    languageId_ = table.supportsLanguageId() ? table.language() : 0u;
    if (table.hasSparseStrRefs()) {
        contents->sparseStrings.reserve(table.entries().size());
        for (const TalkString& entry : table.entries()) {
            contents->sparseStrings[entry.strRef] = entry.text;
        }
    } else {
        contents->strings.resize(table.entries().size());
        contents->flags.resize(table.entries().size());
        contents->textByteCounts.resize(table.entries().size());contents->soundLengths.resize(table.entries().size());
        for (const TalkString& entry : table.entries()) {
            if (entry.strRef >= contents->strings.size()) {
                throw std::runtime_error("TLK entry index exceeds the declared string table size.");
            }
            contents->strings[static_cast<std::size_t>(entry.strRef)] = entry.text;
            contents->flags[static_cast<std::size_t>(entry.strRef)] = entry.flags;
            contents->textByteCounts[static_cast<std::size_t>(entry.strRef)] = entry.stringSize;
            contents->soundLengths[static_cast<std::size_t>(entry.strRef)] = entry.soundLength;
        }
    }

    filename_ = file;
    loaded_ = true;
}

std::optional<std::string> TlkLookup::resolveRaw(std::uint32_t strref) const {
    if (!loaded_ || strref == 0xFFFFFFFFu) return std::nullopt;
    if (!contents_->strings.empty()) {
        if (strref >= contents_->strings.size()) return std::nullopt;
        return contents_->strings[static_cast<std::size_t>(strref)];
    }
    const auto found = contents_->sparseStrings.find(strref);
    if (found == contents_->sparseStrings.end()) return std::nullopt;
    return found->second;
}

std::string TlkResolution::problem() const {
    switch (status) {
    case TlkResolutionStatus::Resolved: return {};
    case TlkResolutionStatus::NotLoaded: return "Choose a loaded talk table";
    case TlkResolutionStatus::Missing: return "No entry in the supplied talk-table context";
    case TlkResolutionStatus::TextNotPresent: return "TLK entry has TEXT_PRESENT disabled; stored text is not spoken text";
    case TlkResolutionStatus::Skipped: return "TLK entry is skipped (0x8000); a usable fallback table is required";
    case TlkResolutionStatus::EmbeddedNul: return "TLK text contains an embedded NUL; native display truncates it. Confirm/correct the complete recorded words";
    case TlkResolutionStatus::EncodingUnavailable: return "Choose a supported native encoding; unverified language defaults and UTF-8 inspection for non-Japanese V3 tables are not effective native text";
    case TlkResolutionStatus::ContextUnavailable: return "The supplied language/variant/fallback context is incomplete or not a classic KotOR table";
    }
    return "Unresolved talk-table text";
}

TlkResolution TlkLookup::resolveEntry(std::uint32_t strref) const {
    TlkResolution result;
    result.source = filename_;
    if (!loaded_) { result.status = TlkResolutionStatus::NotLoaded; return result; }
    const auto raw = resolveRaw(strref);
    if (!raw) return result;
    if (classicV30_) {
        if (!nativeEncodingUsable_) { result.status = TlkResolutionStatus::EncodingUnavailable; return result; }
        result.flags = contents_->flags.at(static_cast<std::size_t>(strref));
        result.rawTextByteCount=contents_->textByteCounts.at(static_cast<std::size_t>(strref));
        // ASCII spaces retain one byte in classic source encodings and UTF-8.
        // Subtract their decoded edge counts from the original encoded size.
        const auto& value=contents_->strings.at(static_cast<std::size_t>(strref));
        const auto first=value.find_first_not_of(' '),last=value.find_last_not_of(' ');
        result.rawTrimmedTextByteCount=first==std::string::npos?0u:
            *result.rawTextByteCount-first-(value.size()-last-1u);
        result.soundLength=contents_->soundLengths.at(static_cast<std::size_t>(strref));
        if (result.flags & SKIP_ENTRY) { result.status = TlkResolutionStatus::Skipped; return result; }
        if (!(result.flags & TEXT_PRESENT)) { result.status = TlkResolutionStatus::TextNotPresent; return result; }
        if (raw->find('\0') != std::string::npos) { result.status = TlkResolutionStatus::EmbeddedNul; return result; }
    }
    result.status = TlkResolutionStatus::Resolved;
    result.text = raw;
    return result;
}

std::optional<std::string> TlkLookup::resolve(std::uint32_t strref) const {
    return resolveEntry(strref).text;
}

TlkResolution resolveKotorText(const KotorTlkContext& context, std::uint32_t strref,
                              std::uint32_t languageId, TlkGender gender) {
    if (strref == 0xffffffffu) return {};
    // This mask is from FetchInternal, not a generic/sparse TLK rule.
    const auto index = strref & 0x00ffffffu;
    TlkResolution last;
    auto visit = [&](const std::vector<const TlkLookup*>& tables) {
        for (const auto* table : tables) {
            if (!table || !table->loaded() || !table->isClassicV30() || table->languageId() != languageId) {
                last = {}; last.status = TlkResolutionStatus::ContextUnavailable; return true;
            }
            auto result = table->resolveEntry(index);
            if (result.status == TlkResolutionStatus::Skipped) { last = std::move(result); continue; }
            if (result.status == TlkResolutionStatus::Missing) continue;
            // A present row with TEXT_PRESENT off is selected without text;
            // it does not authorize trying another row/table for hidden text.
            last = std::move(result); return true;
        }
        return false;
    };
    if (gender == TlkGender::Female && visit(context.femaleTables)) return last;
    if (visit(context.maleTables)) return last;
    if (context.maleTables.empty() && (context.femaleTables.empty() || gender == TlkGender::Male))
        last.status = TlkResolutionStatus::ContextUnavailable;
    return last;
}

std::optional<std::string> TlkLookup::resolveKotor(std::uint32_t strref) const {
    return resolveKotorText({{this}, {}}, strref, languageId_).text;
}

} // namespace neotlk
