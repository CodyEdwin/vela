#pragma once

#include "ir/bytecode.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vela {

struct SourceSnapshot {
    std::string name;
    std::string text;
};

// A compiled program plus the source snapshots needed to render runtime
// diagnostics. FileIds in the bytecode index into `sources`.
struct CompiledArtifact {
    BytecodeProgram program;
    std::vector<SourceSnapshot> sources;
};

bool encode_artifact(const CompiledArtifact& artifact, std::string& out, std::string& error);
std::optional<CompiledArtifact> decode_artifact(std::string_view bytes, std::string& error);

} // namespace vela
