#include "zip.hpp"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <span>
#include <string_view>

namespace sy::detail {
namespace fs = std::filesystem;

namespace {
using U32 = std::uint32_t;
using U16 = std::uint16_t;

constexpr auto crc_table = [] {
    std::array<U32, 256> table{};
    for (U32 i = 0; i < table.size(); ++i) {
        U32 c = i;
        for (int b = 0; b < 8; ++b) c = (c >> 1) ^ ((c & 1) ? 0xedb88320u : 0u);
        table[i] = c;
    }
    return table;
}();

void word(std::ostream& out, U16 n) {
    out.put(static_cast<char>(n & 255));
    out.put(static_cast<char>(n >> 8));
}

void dword(std::ostream& out, U32 n) {
    word(out, static_cast<U16>(n));
    word(out, static_cast<U16>(n >> 16));
}

struct Entry {
    std::string_view name;
    U32 size{}, offset{}, crc{};
};

// Stored ZIP32. No optional fields, host paths, runtime clock or varying file attributes.
void header(std::ostream& out, const Entry& entry, bool central) {
    dword(out, central ? 0x02014b50u : 0x04034b50u);
    if (central) word(out, 20); // created by DOS-compatible ZIP 2.0
    word(out, 20);
    word(out, 0); // flags
    word(out, 0); // stored
    word(out, 0);
    word(out, 33); // DOS date 1980-01-01
    dword(out, entry.crc);
    dword(out, entry.size);
    dword(out, entry.size);
    word(out, static_cast<U16>(entry.name.size()));
    word(out, 0); // extra field
    if (central) {
        word(out, 0); // comment
        word(out, 0); // disk
        word(out, 0); // internal attributes
        dword(out, 0); // external attributes
        dword(out, entry.offset);
    }
    out << entry.name;
}

bool append(std::ofstream& out, std::ifstream& in, Entry& entry) {
    header(out, entry, false);
    std::array<char, 32 * 1024> buffer;
    U32 crc = 0xffffffffu;
    for (auto left = entry.size; left;) {
        const auto n = std::min(left, static_cast<U32>(buffer.size()));
        if (!in.read(buffer.data(), n) || !out.write(buffer.data(), n)) return false;
        for (U32 i = 0; i < n; ++i)
            crc = crc_table[(crc ^ static_cast<unsigned char>(buffer[i])) & 255u] ^ (crc >> 8);
        left -= n;
    }
    entry.crc = crc ^ 0xffffffffu;
    const auto end = out.tellp();
    out.seekp(static_cast<std::streamoff>(entry.offset) + 14);
    dword(out, entry.crc);
    out.seekp(end);
    return out.good();
}
} // namespace

bool write_release_zip(const fs::path& directory, const fs::path& archive, std::string& error,
                       bool has_menu, bool has_sprites, bool has_look) {
    std::array<Entry, release_files.size()> storage{};
    std::size_t count = 0;
    for (std::string_view name : release_files) {
        if (name == "game.symenu" && !has_menu) continue;
        if (name == "game.sysprites" && !has_sprites) continue;
        if (name == "game.sylook" && !has_look) continue;
        storage[count++].name = name;
    }
    auto entries = std::span{storage}.first(count);
    std::uint64_t position = 0;
    std::uint64_t central_size = 0;
    for (auto& entry : entries) {
        std::error_code ec;
        const auto size = fs::file_size(directory / entry.name, ec);
        if (ec) {
            error = "Missing staged file " + std::string(entry.name) + ".";
            return false;
        }
        central_size += 46 + entry.name.size();
        if (size >= 0xffffffffu || position + 30 + entry.name.size() + size + central_size + 22 >= 0xffffffffu) {
            error = "The release exceeds the 4 GiB ZIP32 limit.";
            return false;
        }
        entry.offset = static_cast<U32>(position);
        entry.size = static_cast<U32>(size);
        position += 30 + entry.name.size() + size;
    }
    std::ofstream out(archive, std::ios::binary);
    for (auto& entry : entries) {
        std::ifstream in(directory / entry.name, std::ios::binary);
        if (!in || !out || !append(out, in, entry)) {
            error = "Could not archive " + std::string(entry.name) + ".";
            return false;
        }
    }
    for (const auto& entry : entries) header(out, entry, true);
    dword(out, 0x06054b50u); // end of central directory
    word(out, 0);
    word(out, 0);
    word(out, static_cast<U16>(entries.size()));
    word(out, static_cast<U16>(entries.size()));
    dword(out, static_cast<U32>(central_size));
    dword(out, static_cast<U32>(position));
    word(out, 0);
    out.close();
    std::error_code ec;
    if (!out || fs::file_size(archive, ec) != position + central_size + 22 || ec) {
        error = "Could not finish the staged archive. Check available disk space.";
        return false;
    }
    return true;
}

} // namespace sy::detail
