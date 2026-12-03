#pragma once

#include "eatstitch/stitch/stitch_plan.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace eatstitch {

struct PesResult {
    bool ok = false;
    std::string error;
};

// Reads a Brother .pes or .pec file from memory into a StitchPlan (centered at origin in mm).
PesResult read_pes_memory(const uint8_t* data, size_t size, StitchPlan& out_plan);

// Reads a Brother .pes or .pec file from disk.
PesResult read_pes_file(const std::string& path, StitchPlan& out_plan);

// Serializes a StitchPlan to Brother .pes (v1 + PEC) bytes in memory.
// Automatically centers the design, maps RGB colors to Brother PEC indices, splits long jumps,
// and generates 48x38 1-bit PEC machine LCD thumbnails.
PesResult write_pes_memory(const StitchPlan& plan, std::vector<uint8_t>& out_bytes);

// Writes a StitchPlan to a .pes file on disk.
PesResult write_pes_file(const StitchPlan& plan, const std::string& path);

} // namespace eatstitch
