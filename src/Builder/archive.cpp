#include "archive.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>
#include <stdexcept>

namespace n2 {
namespace {
constexpr size_t count = 520;
constexpr size_t maxArchive = 64 * 1024 * 1024;
constexpr std::array<size_t, 4> stride{0, 176, 128, 64};
constexpr std::array<unsigned, 11> weapons{290,291,292,293,294,296,297,298,299,300,301};

void require(bool ok) {
    if (!ok) throw std::runtime_error("Invalid archive structure or recipe.");
}

size_t align(size_t length, size_t multiple) {
    return (length + multiple - 1) / multiple * multiple;
}

View slice(View in, size_t pos, size_t size) {
    require(pos <= in.size() && size <= in.size() - pos);
    return in.subspan(pos, size);
}

template<class T> size_t read(View in, size_t pos) {
    T x{};
    std::memcpy(&x, slice(in, pos, sizeof(T)).data(), sizeof(T));
    return static_cast<size_t>(x);
}

size_t u16(View b, size_t p) { return read<uint16_t>(b, p); }
size_t u32(View b, size_t p) { return read<uint32_t>(b, p); }
size_t u64(View b, size_t p) { return read<uint64_t>(b, p); }

void put(Bytes& b, size_t pos, size_t n, size_t width) {
    require(pos <= b.size() && width <= b.size() - pos && width <= sizeof(n));
    for (size_t k = 0; k < width; ++k, n >>= 8)
        b[pos + k] = static_cast<uint8_t>(n);
    require(n == 0);
}

void appendWord(Bytes& out, size_t n) {
    require(n <= 65535);
    out.push_back(static_cast<uint8_t>(n));
    out.push_back(static_cast<uint8_t>(n >> 8));
}

void append(Bytes& out, View part) {
    require(part.size() <= maxArchive - out.size());
    out.insert(out.end(), part.begin(), part.end());
}

class Line {
    std::string_view text;
public:
    explicit Line(std::string_view s) : text(s) {}
    void take(std::string_view prefix) {
        require(text.starts_with(prefix));
        text.remove_prefix(prefix.size());
    }
    bool more() const { return !text.empty(); }
    bool copyRange() const { return text.starts_with(" -"); }
    size_t number(bool negative = false) {
        take(negative ? " -" : " ");
        unsigned n = 0;
        auto [end, err] = std::from_chars(text.data(), text.data() + text.size(), n);
        require(err == std::errc{} && n <= 65535);
        text.remove_prefix(static_cast<size_t>(end - text.data()));
        return n;
    }
    void done() const { require(!more()); }
};

std::string_view nextLine(std::string_view& text) {
    const auto end = text.find('\n');
    require(end > 0 && end < 32768);
    auto row = text.substr(0, end);
    text.remove_prefix(end + 1);
    return row;
}

// The immutable input remains addressable even after an existing row changes.
struct Tables {
    std::array<View, 7> before;
    std::array<Bytes, 7> out;
    std::vector<Bytes> rows;
    std::vector<View> nativeRefs;
    std::vector<size_t> refCounts;
    size_t event = 0;

    explicit Tables(View data) {
        require(u32(data, 0) == 7);
        size_t end = 60;
        for (size_t i = 0; i < 7; ++i) {
            const size_t len = u32(data, 8 + 8 * i);
            require(u32(data, 4 + 8 * i) == end);
            before[i] = slice(data, end, len);
            end += len;
            if (i) append(out[i], before[i]);
        }
        require(end == data.size());
        View dir = before[0];
        const size_t actions = u16(dir, 4);
        event = u16(dir, 8);
        require(u32(dir, 0) + 16 == dir.size() && actions * 176 == out[1].size() &&
                event * 128 == out[2].size() && u16(dir, 12) * 64 == out[3].size());
        size_t pos = align(48 + actions * 2, 16);
        for (size_t i = 0; i < actions; ++i) {
            const size_t len = u16(dir, 48 + 2 * i);
            View row = slice(dir, pos, len);
            size_t start = 2 + 2 * u16(row, 0);
            size_t n = u16(row, start);
            nativeRefs.push_back(slice(row, start + 2, n * 2));
            rows.emplace_back(row.begin(), row.end());
            refCounts.push_back(n);
            pos += len;
        }
        require(pos == dir.size());
    }

    void record(Line& line, size_t& last) {
        const size_t table = line.number(), dest = line.number(), parent = line.number();
        require(table > 0 && table < stride.size() && dest < 65535);
        const size_t id = 65536 * table + dest;
        require(id > last);
        last = id;
        const size_t len = stride[table];
        auto& data = out[table];
        View original = before[table];
        require(dest * len <= data.size());
        const View row = slice(parent * len < original.size() ? original : View(data), parent * len, len);
        std::array<uint8_t, 176> tmp{};
        std::copy(row.begin(), row.end(), tmp.begin());
        size_t next = 0;
        while (line.more()) {
            const size_t offset = line.number(), value = line.number();
            require(offset >= next && offset < len && value <= 255);
            tmp[offset] = static_cast<uint8_t>(value);
            next = offset + 1;
        }
        if (dest * len == data.size()) data.resize(data.size() + len);
        std::memcpy(data.data() + dest * len, tmp.data(), len);
    }

    void action(Line& line, size_t& next) {
        const size_t index = line.number(), extra = line.number();
        require(index >= next && index <= rows.size() && index < 65535);
        next = index + 1;
        Bytes row;
        View refs;
        if (index < nativeRefs.size()) {
            require(!extra);
            auto& old = rows[index];
            append(row, slice(old, 0, 2 + 2 * u16(old, 0)));
            refs = nativeRefs[index];
        } else {
            require(index == rows.size() && event + extra <= out[2].size() / 128);
            appendWord(row, extra);
            for (size_t i = 0; i < extra; ++i) appendWord(row, event++);
            rows.emplace_back();
            refCounts.push_back(0);
        }
        const size_t countOffset = row.size();
        appendWord(row, 0);
        while (line.more()) {
            if (line.copyRange()) {
                const size_t k = line.number(true), n = line.number();
                require(k && n && row.size() + 2 * n <= 65535);
                append(row, slice(refs, (k - 1) * 2, 2 * n));
            } else {
                const size_t slot = line.number();
                require(slot < out[3].size() / 64);
                appendWord(row, slot);
            }
        }
        refCounts[index] = (row.size() - countOffset - 2) / 2;
        put(row, countOffset, refCounts[index], 2);
        row.resize(align(row.size(), 16));
        rows[index] = std::move(row);
    }

    Bytes encode(size_t tail) {
        require(tail % 16 == 0 && !rows.empty() && rows.size() * 176 == out[1].size()
                && event * 128 == out[2].size());
        auto& dir = out[0];
        append(dir, slice(before[0], 0, 48));
        put(dir, 4, rows.size(), 2);
        put(dir, 8, event, 2);
        put(dir, 12, out[3].size() / 64, 2);
        rows.back().resize(rows.back().size() + tail);
        size_t total = 0;
        for (size_t i = 0; i < rows.size(); ++i) {
            total += refCounts[i];
            appendWord(dir, rows[i].size());
        }
        put(dir, 14, total, 2);
        dir.resize(align(dir.size(), 16));
        for (const auto& row : rows) append(dir, row);
        put(dir, 0, dir.size() - 16, 4);
        Bytes block(60);
        put(block, 0, 7, 4);
        for (size_t i = 0; i < out.size(); ++i) {
            put(block, 4 + 8 * i, block.size(), 4);
            put(block, 8 + 8 * i, out[i].size(), 4);
            append(block, out[i]);
        }
        return block;
    }
};

Bytes edit(View data, size_t index, std::string_view& text) {
    Line start(nextLine(text));
    start.take("B");
    require(start.number() == index);
    const size_t tail = start.number();
    start.done();
    Tables tables(data);
    size_t last = 0, next = 0;
    for (;;) {
        const auto cmd = nextLine(text);
        if (cmd == "E") return tables.encode(tail);
        Line line(cmd);
        if (cmd.starts_with("D") && !next) {
            line.take("D");
            tables.record(line, last);
        } else {
            line.take("R");
            tables.action(line, next);
        }
        line.done();
    }
}
} // namespace

Archive rebuild(View original, View sizes, std::string_view recipe) {
    require(original.size() <= maxArchive && u32(original, 0) == 0x3030334B &&
            u64(original, 8) == count && u64(original, 16) == original.size() &&
            u64(original, 24) == 2048 && sizes.size() == 4 + 12 * count &&
            u32(sizes, 0) == count && nextLine(recipe) == "N2SE 1");
    Archive result;
    result.main.reserve(54 * 1024 * 1024);
    append(result.main, slice(original, 0, (count + 1) * 32));
    append(result.sizes, sizes);
    size_t prev = result.main.size();
    for (size_t i = 0; i < count; ++i) {
        const size_t dir = (i + 1) * 32;
        const size_t offset = u64(original, dir), size = u64(original, dir + 8);
        require(offset == align(prev, 2048) && u64(original, dir + 16) == size &&
                !u64(original, dir + 24) && u32(sizes, 4 + 12 * i) == i &&
                u32(sizes, 8 + 12 * i) == size);
        View block = slice(original, offset, size);
        prev = offset + size;
        Bytes local;
        if (std::binary_search(weapons.begin(), weapons.end(), i)) {
            local = edit(block, i, recipe);
            block = local;
        }
        const size_t start = align(result.main.size(), 2048);
        result.main.resize(start);
        put(result.main, dir, start, 8);
        put(result.main, dir + 8, block.size(), 8);
        put(result.main, dir + 16, block.size(), 8);
        put(result.sizes, 8 + 12 * i, block.size(), 4);
        append(result.main, block);
    }
    require(recipe.empty() && align(prev, 2048) == original.size());
    result.main.resize(align(result.main.size(), 2048));
    put(result.main, 16, result.main.size(), 8);
    return result;
}
} // namespace n2
