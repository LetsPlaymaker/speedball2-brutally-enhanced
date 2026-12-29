// Runs an external program (a compiler) without showing a console window and
// collects its combined stdout/stderr.
#pragma once

#include <string>
#include <vector>

namespace sb2 {

struct ProcessResult {
    bool started = false;
    int exit_code = -1;
    std::string output;
};

ProcessResult run_process(const std::vector<std::string>& args, const std::string& workdir);

} // namespace sb2
