#pragma once
#include "archive.h"

#include <filesystem>
#include <string>
#include <utility>

namespace n2 {
namespace fs = std::filesystem;

struct Failure { std::wstring message; };
struct File {
    const wchar_t* name;
    unsigned size;
    const char* hash;
};
using Output = std::vector<std::pair<File, Bytes>>;

const wchar_t* local(const wchar_t* en, const wchar_t* zh);
std::string sha256(View data);
void verify(const File& file, View data);
Bytes readFile(const fs::path& path, const File& expected);
fs::path programDirectory();

// Only the package directory receives writes. The input game is read-only.
void publish(const fs::path& package, const fs::path& game, const Output& files);
} // namespace n2
