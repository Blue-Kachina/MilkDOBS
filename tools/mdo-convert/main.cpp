// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Turns a folder of .milk presets into .milkdobs presets, with Macros that fit each one, for the pack in the installer
// (docs/09 "Packaging"). MilkDOBS itself does the same in memory when it loads a .milk, so nobody needs this tool.
//
//   mdo-convert --out <dir> [--exclude <file>] <folder>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include "milkdobs/core/MilkConvert.h"

namespace core = milkdobs::core;

namespace {

int run(const std::vector<std::filesystem::path>& args) {
  core::ConvertOptions options;
  options.extension = ".milkdobs";
  options.overwrite = true;
  std::filesystem::path root;
  for (std::size_t i = 0; i < args.size(); ++i) {
    const bool more = i + 1 < args.size();
    if (args[i] == "--out" && more) {
      options.outputRoot = args[++i];
    } else if (args[i] == "--exclude" && more) {
      std::ifstream file(args[++i], std::ios::binary);
      if (!file) {
        std::cerr << "the list of excluded presets cannot be read\n";
        return 2;
      }
      options.exclude = core::parseExclusions(std::string(std::istreambuf_iterator<char>(file), {}));
    } else if (root.empty()) {
      root = args[i];
    } else {
      root.clear();
      break;
    }
  }
  if (root.empty() || options.outputRoot.empty() || !std::filesystem::is_directory(root)) {
    std::cerr << "usage: mdo-convert --out <dir> [--exclude <file>] <folder>\n";
    return 2;
  }
  std::map<core::ConvertOutcome, std::size_t> counts;
  for (const auto& entry : core::convertFolder(root, options)) {
    ++counts[entry.outcome];
    if (entry.outcome == core::ConvertOutcome::Failed) {
      std::cerr << entry.relativePath << ": " << entry.detail << "\n";
    }
  }
  const std::size_t made = counts[core::ConvertOutcome::Written] + counts[core::ConvertOutcome::Unchanged];
  std::cout << made << " presets, " << counts[core::ConvertOutcome::Excluded] << " left out, "
            << counts[core::ConvertOutcome::Failed] << " failed\n";
  return made > 0 && counts[core::ConvertOutcome::Failed] == 0 ? 0 : 1;
}

} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) { // the names of presets are not all in the ANSI code page
#else
int main(int argc, char** argv) {
#endif
  try {
    return run({argv + 1, argv + argc});
  } catch (const std::exception& error) {
    std::cerr << error.what() << "\n";
    return 1;
  }
}
