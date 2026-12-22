#pragma once

#include <string>
#include <vector>

namespace vela {

// Runs the line-oriented interactive/scripted REPL on stdin/stdout/stderr.
// Returns the CLI exit code (0 on normal :quit/EOF, 2 if the temporary session
// workspace cannot be created).
int run_repl(const std::vector<std::string>& classpath_entries);

} // namespace vela
