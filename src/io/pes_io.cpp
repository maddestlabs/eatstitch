#include "eatstitch/io/pes_io.hpp"
#include "eatstitch/io/brother_palette.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

namespace eatstitch {

namespace {

uint32_t read_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

void write_u16_le(std::vector<uint8_t>& buf, uint16_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}

void write_u24_le(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
}

void write_u32_le(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}

void encode_pec_delta(std::vector<uint8_t>& out, int delta, uint8_t long_flag) {
    if (long_flag == 0 && delta >= -63 && delta <= 63) {
        out.push_back(static_cast<uint8_t>(delta & 0x7F));
    } else {
        int clamped = std::clamp(delta, -2047, 2047);
        int v = clamped & 0x0FFF;
        uint8_t flag = (long_flag != 0) ? long_flag : 0x80;
        out.push_back(static_cast<uint8_t>(flag | ((v >> 8) & 0x0F)));
        out.push_back(static_cast<uint8_t>(v & 0xFF));
    }
}

void emit_pec_move(std::vector<uint8_t>& out, int dx, int dy, StitchOp op) {
    // Split moves exceeding PEC 12-bit signed range (±2047 units = ±204.7 mm)
    // or safe machine jump step (~127 units = 12.7 mm) for jumps/trims.
    const int max_step = (op == StitchOp::Stitch) ? 120 : 1200;
    int rem_x = dx;
    int rem_y = dy;

    while (std::abs(rem_x) > max_step || std::abs(rem_y) > max_step) {
        int sx = std::clamp(rem_x, -max_step, max_step);
        int sy = std::clamp(rem_y, -max_step, max_step);
        encode_pec_delta(out, sx, 0x90); // JUMP
        encode_pec_delta(out, sy, 0x90);
        rem_x -= sx;
        rem_y -= sy;
    }

    uint8_t flag = 0;
    if (op == StitchOp::Jump) flag = 0x90;
    else if (op == StitchOp::Trim) flag = 0xA0;

    encode_pec_delta(out, rem_x, flag);
    encode_pec_delta(out, rem_y, flag);
}

void rasterize_thumbnail(const StitchPlan& plan, const StitchBounds& bounds, int block_filter,
                         std::vector<uint8_t>& out_buf) {
    // PEC thumbnail is 48x38 pixels (6 bytes per row * 38 rows = 228 bytes)
    constexpr int kW = 48;
    constexpr int kH = 38;
    constexpr int kBytes = (kW / 8) * kH;
    size_t base = out_buf.size();
    out_buf.resize(base + kBytes, 0);

    if (!bounds.valid) return;
    float bw = std::max(bounds.width(), 1.0f);
    float bh = std::max(bounds.height(), 1.0f);
    float scale = std::min((kW - 4.0f) / bw, (kH - 4.0f) / bh);

    auto plot = [&](float x_mm, float y_mm) {
        int px = static_cast<int>(std::round((x_mm - bounds.center_x()) * scale + kW * 0.5f));
        int py = static_cast<int>(std::round((y_mm - bounds.center_y()) * scale + kH * 0.5f));
        if (px >= 0 && px < kW && py >= 0 && py < kH) {
            out_buf[base + static_cast<size_t>(py * 6 + (px / 8))] |= static_cast<uint8_t>(1u << (px % 8));
        }
    };

    for (size_t bi = 0; bi < plan.blocks.size(); ++bi) {
        if (block_filter >= 0 && static_cast<int>(bi) != block_filter) continue;
        for (const auto& st : plan.blocks[bi].stitches) {
            if (st.op == StitchOp::Stitch) {
                plot(st.x_mm, st.y_mm);
            }
        }
    }
}

} // namespace

PesResult read_pes_memory(const uint8_t* data, size_t size, StitchPlan& out_plan) {
    if (!data || size < 16) {
        return {false, "Input buffer is too small to be a valid PES/PEC file."};
    }

    size_t pec_offset = 0;
    if (std::memcmp(data, "#PES", 4) == 0) {
        pec_offset = read_u32_le(data + 8);
    } else if (std::memcmp(data, "#PEC0001", 8) == 0) {
        pec_offset = 8;
    } else if (std::memcmp(data, "LA:", 3) == 0) {
        pec_offset = 0;
    } else {
        return {false, "Unrecognized file header (expected #PES or #PEC)."};
    }

    if (pec_offset + 533 > size) {
        return {false, "PES/PEC file is truncated before stitch data."};
    }

    const uint8_t* pec = data + pec_offset;

    // Extract design name from "LA:<16 chars>"
    std::string label;
    if (std::memcmp(pec, "LA:", 3) == 0) {
        label.assign(reinterpret_cast<const char*>(pec + 3), 16);
        while (!label.empty() && (label.back() == ' ' || label.back() == '\r' || label.back() == '\0')) {
            label.pop_back();
        }
    }
    if (label.empty()) label = "Imported PES";

    // Color list at pec + 48
    int num_colors = static_cast<int>(pec[48]) + 1;
    std::vector<uint8_t> color_indices;
    color_indices.reserve(static_cast<size_t>(num_colors));
    for (int i = 0; i < num_colors && (49 + i) < 512; ++i) {
        color_indices.push_back(pec[49 + i]);
    }
    if (color_indices.empty()) {
        color_indices.push_back(20); // Black fallback
    }

    out_plan = StitchPlan{};
    out_plan.name = label;

    auto make_block = [&](size_t color_slot) -> ColorBlock {
        uint8_t idx = color_indices[color_slot % color_indices.size()];
        ColorBlock blk;
        blk.brother_index = idx;
        blk.color = brother_palette_color(idx);
        blk.thread_name = brother_palette_name(idx);
        return blk;
    };

    size_t color_slot = 0;
    ColorBlock current = make_block(color_slot);

    size_t pos = pec_offset + 532;
    int cur_x = 0;
    int cur_y = 0;

    while (pos < size) {
        uint8_t b0 = data[pos++];
        if (b0 == 0xFF) {
            break; // End of stitch data
        }
        if (b0 == 0xFE && pos < size && data[pos] == 0xB0) {
            ++pos; // consume 0xB0
            if (pos < size) ++pos; // consume toggle byte (0x01 or 0x02)
            if (!current.stitches.empty()) {
                out_plan.blocks.push_back(std::move(current));
            }
            ++color_slot;
            current = make_block(color_slot);
            continue;
        }

        bool is_jump = false;
        bool is_trim = false;

        int dx = 0;
        if (b0 & 0x80) {
            if (pos >= size) break;
            if (b0 & 0x20) is_trim = true;
            if (b0 & 0x10) is_jump = true;
            uint8_t b1 = data[pos++];
            int v = ((b0 & 0x0F) << 8) | b1;
            if (v >= 2048) v -= 4096;
            dx = v;
        } else {
            dx = (b0 >= 64) ? (static_cast<int>(b0) - 128) : static_cast<int>(b0);
        }

        if (pos >= size) break;
        uint8_t by0 = data[pos++];
        int dy = 0;
        if (by0 & 0x80) {
            if (pos >= size) break;
            if (by0 & 0x20) is_trim = true;
            if (by0 & 0x10) is_jump = true;
            uint8_t by1 = data[pos++];
            int v = ((by0 & 0x0F) << 8) | by1;
            if (v >= 2048) v -= 4096;
            dy = v;
        } else {
            dy = (by0 >= 64) ? (static_cast<int>(by0) - 128) : static_cast<int>(by0);
        }

        cur_x += dx;
        cur_y += dy;

        StitchOp op = StitchOp::Stitch;
        if (is_trim) op = StitchOp::Trim;
        else if (is_jump) op = StitchOp::Jump;

        current.stitches.push_back({
            static_cast<float>(cur_x) * 0.1f,
            static_cast<float>(cur_y) * 0.1f,
            op
        });
    }

    if (!current.stitches.empty()) {
        out_plan.blocks.push_back(std::move(current));
    }

    out_plan.center_at_origin();
    return {true, ""};
}

PesResult read_pes_file(const std::string& path, StitchPlan& out_plan) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return {false, "Failed to open file: " + path};
    std::streamsize sz = in.tellg();
    if (sz <= 0) return {false, "File is empty: " + path};
    in.seekg(0, std::ios::beg);
    std::vector<uint8_t> bytes(static_cast<size_t>(sz));
    if (!in.read(reinterpret_cast<char*>(bytes.data()), sz)) {
        return {false, "Failed to read file: " + path};
    }
    return read_pes_memory(bytes.data(), bytes.size(), out_plan);
}

PesResult write_pes_memory(const StitchPlan& plan, std::vector<uint8_t>& out_bytes) {
    if (plan.blocks.empty()) {
        return {false, "Cannot export an empty StitchPlan."};
    }

    StitchPlan centered = plan;
    centered.center_at_origin();
    StitchBounds bounds = centered.compute_bounds();
    if (!bounds.valid) {
        return {false, "StitchPlan has no stitches to export."};
    }

    // 1. Encode PEC stitch stream
    std::vector<uint8_t> stitch_bytes;
    stitch_bytes.reserve(centered.total_stitch_count() * 2 + 64);

    int cur_x = 0;
    int cur_y = 0;
    int min_x = 0;
    int max_x = 0;
    int min_y = 0;
    int max_y = 0;
    bool has_encoded = false;
    uint8_t color_toggle = 0x02;

    std::vector<uint8_t> palette_indices;
    palette_indices.reserve(centered.blocks.size());

    for (size_t bi = 0; bi < centered.blocks.size(); ++bi) {
        const auto& blk = centered.blocks[bi];
        if (blk.stitches.empty()) continue;

        uint8_t b_idx = (blk.brother_index >= 1 && blk.brother_index <= 64)
                            ? blk.brother_index
                            : nearest_brother_palette_index(blk.color);
        palette_indices.push_back(b_idx);

        if (palette_indices.size() > 1) {
            stitch_bytes.push_back(0xFE);
            stitch_bytes.push_back(0xB0);
            stitch_bytes.push_back(color_toggle);
            color_toggle = (color_toggle == 0x02) ? 0x01 : 0x02;
        }

        for (const auto& st : blk.stitches) {
            if (st.op == StitchOp::Stop || st.op == StitchOp::ColorChange || st.op == StitchOp::End) {
                continue;
            }
            int tx = static_cast<int>(std::round(st.x_mm * 10.0f));
            int ty = static_cast<int>(std::round(st.y_mm * 10.0f));
            if (!has_encoded) {
                min_x = max_x = tx;
                min_y = max_y = ty;
                has_encoded = true;
            } else {
                min_x = std::min(min_x, tx);
                max_x = std::max(max_x, tx);
                min_y = std::min(min_y, ty);
                max_y = std::max(max_y, ty);
            }
            int dx = tx - cur_x;
            int dy = ty - cur_y;
            emit_pec_move(stitch_bytes, dx, dy, st.op);
            cur_x = tx;
            cur_y = ty;
        }
    }

    stitch_bytes.push_back(0xFF); // End of PEC stitches

    if (palette_indices.empty()) {
        return {false, "No non-empty color blocks to export."};
    }

    // 2. Build PES v1 header (#PES0001 + pec_offset = 18)
    out_bytes.clear();
    out_bytes.reserve(18 + 532 + stitch_bytes.size() + (1 + palette_indices.size()) * 228);

    const char sig[8] = {'#', 'P', 'E', 'S', '0', '0', '0', '1'};
    out_bytes.insert(out_bytes.end(), sig, sig + 8);
    write_u32_le(out_bytes, 18u); // pec_offset
    uint16_t hoop_code = centered.fits_in_hoop(100.0f, 100.0f) ? 0u : 1u;
    write_u16_le(out_bytes, hoop_code);
    write_u16_le(out_bytes, 1u); // sub_version
    write_u16_le(out_bytes, 0u); // object_count (PEC-only minimal v1)

    // 3. Build 512-byte PEC header
    const size_t pec_start = out_bytes.size();
    out_bytes.push_back('L');
    out_bytes.push_back('A');
    out_bytes.push_back(':');
    for (int i = 0; i < 16; ++i) {
        char c = (i < static_cast<int>(centered.name.size())) ? centered.name[static_cast<size_t>(i)] : ' ';
        out_bytes.push_back(static_cast<uint8_t>(c));
    }
    out_bytes.push_back(0x0D);
    for (int i = 0; i < 12; ++i) out_bytes.push_back(0x20);
    out_bytes.push_back(0xFF);
    out_bytes.push_back(0x00);
    out_bytes.push_back(0x06); // graphic width in bytes (48 px)
    out_bytes.push_back(0x26); // graphic height (38 px)
    for (int i = 0; i < 12; ++i) out_bytes.push_back(0x20);

    uint8_t color_count_m1 = static_cast<uint8_t>(std::min<size_t>(palette_indices.size(), 128) - 1);
    out_bytes.push_back(color_count_m1);
    for (size_t i = 0; i <= color_count_m1; ++i) {
        out_bytes.push_back(palette_indices[i]);
    }
    while (out_bytes.size() < pec_start + 512) {
        out_bytes.push_back(0x20);
    }

    // 4. 20-byte PEC stitch/graphic block header (pec_start + 512 .. pec_start + 531)
    out_bytes.push_back(0x00);
    out_bytes.push_back(0x00);
    uint32_t graphic_offset = static_cast<uint32_t>(20 + stitch_bytes.size());
    write_u24_le(out_bytes, graphic_offset);
    out_bytes.push_back(0x31);
    out_bytes.push_back(0xFF);
    out_bytes.push_back(0xF0);

    uint16_t width_01mm = static_cast<uint16_t>(std::clamp<int>(max_x - min_x, 1, 32767));
    uint16_t height_01mm = static_cast<uint16_t>(std::clamp<int>(max_y - min_y, 1, 32767));
    write_u16_le(out_bytes, width_01mm);
    write_u16_le(out_bytes, height_01mm);
    write_u16_le(out_bytes, 480u); // 0x01E0
    write_u16_le(out_bytes, 432u); // 0x01B0
    // Origin offset from top-left of design box to stitch stream (0,0), encoded as 12-bit PEC jump values.
    encode_pec_delta(out_bytes, -min_x, 0x90);
    encode_pec_delta(out_bytes, -min_y, 0x90);

    // 5. Append stitch stream
    out_bytes.insert(out_bytes.end(), stitch_bytes.begin(), stitch_bytes.end());

    // 6. Append 48x38 1-bit thumbnails (1 composite + 1 per color block)
    rasterize_thumbnail(centered, bounds, -1, out_bytes);
    for (size_t i = 0; i <= color_count_m1; ++i) {
        rasterize_thumbnail(centered, bounds, static_cast<int>(i), out_bytes);
    }

    return {true, ""};
}

PesResult write_pes_file(const StitchPlan& plan, const std::string& path) {
    std::vector<uint8_t> bytes;
    PesResult r = write_pes_memory(plan, bytes);
    if (!r.ok) return r;

    std::ofstream out(path, std::ios::binary);
    if (!out) return {false, "Failed to open output file: " + path};
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!out) return {false, "Failed while writing file: " + path};
    return {true, ""};
}

} // namespace eatstitch
