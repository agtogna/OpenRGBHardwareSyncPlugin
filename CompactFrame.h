/*---------------------------------------------------------*\
| CompactFrame.h                                            |
|                                                           |
|   Reader for the exporter's /metrics_compact (values only,|
|   one per line) and /metrics_layout (series keys, same    |
|   order) bodies. Header only, no Qt, no Windows.          |
|                                                           |
|   Frame:  L<layout id>\n  lines...  C<crc32>\n            |
|   The layout id is the CRC-32 of the key lines; the final |
|   CRC covers every byte before the C line.                |
\*---------------------------------------------------------*/

#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

struct CompactFrame
{
    std::string                 id;         /* 8 hex digits */
    std::vector<std::string>    lines;
};

inline uint32_t Crc32(const char* data, size_t size, uint32_t crc = 0)
{
    static uint32_t table[256];
    static bool     ready = false;
    if(!ready)
    {
        for(uint32_t i = 0; i < 256; i++)
        {
            uint32_t c = i;
            for(int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        ready = true;
    }

    crc = ~crc;
    for(size_t i = 0; i < size; i++) crc = table[(crc ^ (uint8_t)data[i]) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

inline std::string Hex8(uint32_t v)
{
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%08x", (unsigned)v);
    return buf;
}

/*---------------------------------------------------------*\
| Layout id of a key list (CRC-32 of "key\n" for each key)  |
\*---------------------------------------------------------*/
inline std::string LayoutId(const std::vector<std::string>& keys)
{
    uint32_t crc = 0;
    for(const std::string& k : keys)
    {
        crc = Crc32(k.data(), k.size(), crc);
        crc = Crc32("\n", 1, crc);
    }
    return Hex8(crc);
}

/*---------------------------------------------------------*\
| Parse and verify one frame. Returns false, with a reason, |
| for a truncated, corrupt or malformed body.               |
\*---------------------------------------------------------*/
inline bool ParseFrame(const std::string& body, CompactFrame& out, std::string& why)
{
    out.id.clear();
    out.lines.clear();

    /* the last line is "C" + 8 hex + "\n" = 10 bytes */
    if(body.size() < 20 || body.back() != '\n' || body[body.size() - 10] != 'C' || body[0] != 'L')
    {
        why = "not a compact frame";
        return false;
    }

    const size_t crc_at = body.size() - 10;
    if(body.compare(crc_at + 1, 8, Hex8(Crc32(body.data(), crc_at))) != 0)
    {
        why = "checksum mismatch";
        return false;
    }

    size_t nl = body.find('\n');
    if(nl != 9 || nl >= crc_at)
    {
        why = "bad layout id line";
        return false;
    }
    out.id = body.substr(1, 8);

    size_t pos = nl + 1;
    while(pos < crc_at)
    {
        size_t end = body.find('\n', pos);
        out.lines.push_back(body.substr(pos, end - pos));
        pos = end + 1;
    }
    return true;
}

/*---------------------------------------------------------*\
| Join a layout and a values frame into lean Prometheus text|
| ("key value" lines). Fails if they do not belong together.|
| The caller checks LayoutId(layout.lines) == layout.id once|
| when it stores a layout, not on every join.               |
\*---------------------------------------------------------*/
inline bool JoinFrames(const CompactFrame& layout, const CompactFrame& values, std::string& text, std::string& why)
{
    if(layout.id != values.id)
    {
        why = "layout changed";
        return false;
    }
    if(layout.lines.size() != values.lines.size())
    {
        why = "layout does not match the values";
        return false;
    }

    text.clear();
    text.reserve(layout.lines.size() * 80);
    for(size_t i = 0; i < layout.lines.size(); i++)
    {
        text += layout.lines[i];
        text += ' ';
        text += values.lines[i];
        text += '\n';
    }
    return true;
}
