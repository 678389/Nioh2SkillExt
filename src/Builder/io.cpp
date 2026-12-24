#include "io.h"

#include <windows.h>
#include <bcrypt.h>
#include <objbase.h>
#include <array>
#include <memory>
#include <stdexcept>

namespace n2 {
namespace {
struct Close {
    void operator()(void* h) const noexcept { CloseHandle(h); }
};
using Handle = std::unique_ptr<void, Close>;

[[noreturn]] void ioError(const fs::path& file) {
    const auto code = GetLastError();
    throw Failure{std::wstring(local(
        L"Could not open or write a file. Extract the whole ZIP to a writable local folder and check free space.",
        L"无法读写文件。请完整解压到可写的本地文件夹，并检查剩余空间。")) +
        L"\n" + file.wstring() + L"\nWin32 " + std::to_wstring(code)};
}

Handle opened(HANDLE h, const fs::path& name) {
    if (h == INVALID_HANDLE_VALUE) ioError(name);
    return Handle(h);
}

Handle folder(const fs::path& p) {
    return opened(CreateFileW(p.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr), p);
}

std::wstring finalPath(HANDLE handle) {
    std::wstring path(32768, 0);
    // Resolve drive aliases, junctions and mount points to the same volume ID.
    const auto size = GetFinalPathNameByHandleW(handle, path.data(), static_cast<DWORD>(path.size()), VOLUME_NAME_GUID);
    if (!size || size >= path.size() || !path.starts_with(L"\\\\?\\Volume{"))
        throw Failure{local(L"Use local folders for both the game and the extracted package.",
                            L"游戏和发布包都需要放在本地磁盘的普通文件夹里。")};
    path.resize(size);
    if (path.back() != L'\\') path += L'\\';
    return path;
}

bool under(const std::wstring& child, const std::wstring& parent) {
    if (child.size() < parent.size()) return false;
    const auto n = static_cast<int>(parent.size());
    return CompareStringOrdinal(child.c_str(), n, parent.c_str(), n, TRUE) == CSTR_EQUAL;
}

std::wstring temporaryName() {
    GUID guid{};
    wchar_t id[40]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, id, 40))
        throw Failure{local(L"Cannot create an output name.", L"无法创建临时目录名。")};
    return std::wstring(L".building-") + id;
}

// Each directory is newly created. Keep handles without delete sharing while
// writing and never follow a junction in the staging area.
Handle newFolder(const fs::path& p) {
    if (!CreateDirectoryW(p.c_str(), nullptr)) ioError(p);
    auto h = opened(CreateFileW(p.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                            nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS,
                            nullptr), p);
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(h.get(), &info) ||
        !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        throw Failure{local(L"Invalid staging directory.", L"生成目录异常。")};
    return h;
}

[[noreturn]] void mismatch(const fs::path& name) {
    throw Failure{std::wstring(local(
        L"File size or SHA-256 differs from the v1.1.0 manifest. Use the complete package and unmodified Steam 1.28.8.0 files.",
        L"文件大小或 SHA-256 与 v1.1.0 清单不符。请使用完整发布包与未修改的 Steam 1.28.8.0 原件。")) +
        L"\n" + name.wstring()};
}
} // namespace

const wchar_t* local(const wchar_t* en, const wchar_t* zh) {
    return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE ? zh : en;
}

std::string sha256(View data) {
    std::array<UCHAR, 32> hash{};
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<PUCHAR>(data.data()),
                   static_cast<ULONG>(data.size()), hash.data(), static_cast<ULONG>(hash.size())) < 0)
        throw std::runtime_error("SHA-256 unavailable");
    constexpr char hex[] = "0123456789ABCDEF";
    std::string result;
    for (auto byte : hash) {
        result.push_back(hex[byte >> 4]);
        result.push_back(hex[byte & 15]);
    }
    return result;
}

void verify(const File& file, View data) {
    if (data.size() != file.size || sha256(data) != file.hash) mismatch(file.name);
}

Bytes readFile(const fs::path& path, const File& expected) {
    auto h = opened(CreateFileW(fs::path(path).make_preferred().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                               FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr), path);
    BY_HANDLE_FILE_INFORMATION info{};
    LARGE_INTEGER size{};
    if (!GetFileInformationByHandle(h.get(), &info) || !GetFileSizeEx(h.get(), &size)) ioError(path);
    if ((info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
        size.QuadPart != expected.size) mismatch(path);
    Bytes data(expected.size);
    DWORD n = 0;
    if (!ReadFile(h.get(), data.data(), expected.size, &n, nullptr) || n != expected.size) ioError(path);
    if (sha256(data) != expected.hash) mismatch(path);
    return data;
}

fs::path programDirectory() {
    std::wstring name(32768, 0);
    DWORD size = GetModuleFileNameW(nullptr, name.data(), static_cast<DWORD>(name.size()));
    if (!size || size >= name.size()) throw std::runtime_error("Cannot locate builder");
    name.resize(size);
    return fs::path(name).parent_path();
}

void publish(const fs::path& package, const fs::path& game, const Output& files) {
    auto root = folder(package), input = folder(game);
    const auto rootName = finalPath(root.get()), gameName = finalPath(input.get());
    if (under(rootName, gameName) || fs::exists(package / L"nioh2.exe"))
        throw Failure{local(L"Extract the package outside the game folder first.",
                            L"请先将压缩包解压到游戏目录之外。")};
    const fs::path target = package / L"ReadyToInstall";
    if (fs::exists(target))
        throw Failure{local(L"ReadyToInstall already exists. Move it aside or extract a fresh package.",
                            L"ReadyToInstall 已存在。请将旧目录移走，或重新解压到空目录。")};
    const fs::path stage = package / temporaryName();
    const std::array<fs::path, 4> dirs{stage, stage/L"mods", stage/L"mods\\Nioh2SkillExt",
                                       stage/L"mods\\Nioh2SkillExt\\archive"};
    std::vector<Handle> locks;
    std::vector<Handle> created;
    locks.reserve(dirs.size());
    created.reserve(files.size());
    size_t made = 0;
    try {
        for (const auto& path : dirs) {
            locks.push_back(newFolder(path));
            ++made;
        }
        for (const auto& [file, data] : files) {
            fs::path path = stage / file.name;
            path.make_preferred();
            auto handle = opened(CreateFileW(path.c_str(), GENERIC_WRITE | GENERIC_READ | DELETE, 0, nullptr, CREATE_NEW,
                                             FILE_ATTRIBUTE_NORMAL, nullptr), path);
            created.push_back(std::move(handle));
            auto h = created.back().get();
            DWORD wrote = 0;
            if (!WriteFile(h, data.data(), file.size, &wrote, nullptr) ||
                wrote != file.size || !FlushFileBuffers(h)) ioError(path);
            Bytes stored(file.size);
            DWORD n = 0;
            if (!SetFilePointerEx(h, {}, nullptr, FILE_BEGIN) ||
                !ReadFile(h, stored.data(), file.size, &n, nullptr) || n != file.size) ioError(path);
            verify(file, stored);
        }
        created.clear();
        locks.clear();
        if (!MoveFileExW(stage.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH))
            throw Failure{std::wstring(local(
                L"Could not publish ReadyToInstall. Do not install from the temporary folder below. Retry in a fresh folder.",
                L"无法生成 ReadyToInstall。请勿安装下列临时目录里的文件，请换空目录重新解压再试。")) +
                L"\n" + stage.wstring()};
    } catch (...) {
        // Request deletion only through handles to files created by this run.
        if (!locks.empty()) {
            FILE_DISPOSITION_INFO info{TRUE};
            for (const auto& h : created)
                SetFileInformationByHandle(h.get(), FileDispositionInfo, &info, sizeof(info));
            created.clear();
            while (made) {
                locks.pop_back();
                RemoveDirectoryW(dirs[--made].c_str());
            }
            if (GetFileAttributesW(stage.c_str()) != INVALID_FILE_ATTRIBUTES)
                throw Failure{std::wstring(local(L"Build failed. Do not install the incomplete folder below.",
                                                 L"生成失败。请勿安装下列未完成的临时目录。")) +
                              L"\n" + stage.wstring()};
        }
        throw;
    }
}
} // namespace n2
