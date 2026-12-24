// Nioh2SkillExt offline player builder. No executable or plugin is loaded.
#include "io.h"
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <string_view>

namespace n2 {
namespace {
struct Field { size_t dest, source; };
#include "inputs.h"

constexpr wchar_t title[] = L"Nioh2SkillExt  v1.1.0";
constexpr wchar_t hook[] = L"Nioh2Hook23.asi";
constexpr wchar_t blank[] = L"Nioh2Hook23.asi.in";
constexpr wchar_t modDir[] = L"mods/Nioh2SkillExt/archive/";

const File& spec(std::wstring_view name) {
    for (const auto& f : manifest)
        if (f.name == name) return f;
    throw std::runtime_error("Missing release manifest entry");
}

std::string_view recipe() {
    auto r = FindResourceW(nullptr, MAKEINTRESOURCEW(101), RT_RCDATA);
    HGLOBAL resource = r ? LoadResource(nullptr, r) : nullptr;
    const auto size = r ? SizeofResource(nullptr, r) : 0;
    const auto* data = resource ? static_cast<const uint8_t*>(LockResource(resource)) : nullptr;
    if (!data || !size || sha256(View(data, size)) != recipeHash)
        throw Failure{local(L"Damaged recipe. Extract the original ZIP again.", L"生成规则损坏，请重新解压原包。")};
    return {reinterpret_cast<const char*>(data), size};
}

void completeHook(Bytes& input, View archive) {
    size_t end = 0;
    for (const auto& [dest, source] : fields) {
        constexpr size_t width = 55;
        if (dest < end || dest + width > input.size() || source + width > archive.size() ||
            !std::all_of(input.data() + dest, input.data() + dest + width,
                         [](auto b){ return b == 0; }))
            throw std::runtime_error("Invalid match field");
        std::memcpy(input.data() + dest, archive.data() + source, width);
        end = dest + width;
    }
    verify(spec(hook), input);
}

Output assemble(const fs::path& package, const fs::path& game) {
    auto get = [&](const wchar_t* name) { return readFile(game/name, spec(name)); };
    get(L"nioh2.exe");
    auto archive = rebuild(get(L"archive/archive_00.lnk"), get(L"archive/load_inf_00.bin"), recipe());
    Bytes order = get(L"archive/lfm_order_00.bin");
    auto input = readFile(package / L"Files" / blank, spec(blank));
    completeHook(input, archive.main);
    Output out;
    auto add = [&](const File& f, Bytes data) {
        verify(f, data);
        out.emplace_back(f, std::move(data));
    };
    add(spec(hook), std::move(input));
    add(spec(std::wstring(modDir) + L"archive_00.lnk"), std::move(archive.main));
    add(spec(std::wstring(modDir) + L"lfm_order_00.bin"), std::move(order));
    add(spec(std::wstring(modDir) + L"load_inf_00.bin"), std::move(archive.sizes));
    for (const auto& f : manifest) {
        std::wstring_view name(f.name);
        if (!name.starts_with(L"Nioh2") || name == hook || name == blank) continue;
        add(f, readFile(package / L"Files" / f.name, f));
    }
    if (out.size() != 13) throw std::runtime_error("Unexpected file count");
    return out;
}

fs::path chooseGame() {
    std::wstring chosen(32768, 0);
    OPENFILENAMEW dlg{};
    dlg.lStructSize = sizeof(dlg);
    dlg.lpstrTitle = local(L"Select nioh2.exe in your Steam folder  |  Read only",
                           L"选择 Steam 游戏目录里的 nioh2.exe  |  只读核对");
    dlg.lpstrFilter = L"Nioh 2 (nioh2.exe)\0nioh2.exe\0";
    dlg.lpstrFile = chosen.data();
    dlg.nMaxFile = static_cast<DWORD>(chosen.size());
    dlg.Flags = OFN_DONTADDTORECENT | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR |
                OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NODEREFERENCELINKS;
    if (!GetOpenFileNameW(&dlg)) {
        if (CommDlgExtendedError()) throw std::runtime_error("File picker failed");
        return {};
    }
    fs::path file(chosen.c_str());
    if (_wcsicmp(file.filename().c_str(), L"nioh2.exe") != 0)
        throw Failure{local(L"Select nioh2.exe.", L"请选择 nioh2.exe。")};
    return file.parent_path();
}

void notify(bool gui, const std::wstring& msg, bool error = false) {
    if (gui) {
        MessageBoxW(nullptr, msg.c_str(), title, MB_OK | (error ? MB_ICONERROR : MB_ICONINFORMATION));
        return;
    }
    const auto line = msg + L"\r\n";
    const HANDLE h = GetStdHandle(error ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE);
    DWORD mode = 0, n = 0;
    if (GetConsoleMode(h, &mode)) {
        WriteConsoleW(h, line.data(), static_cast<DWORD>(line.size()), &n, nullptr);
    } else {
        const auto size = static_cast<int>(line.size());
        std::string utf8(static_cast<size_t>(size) * 4, 0);
        const int len = WideCharToMultiByte(CP_UTF8, 0, line.data(), size, utf8.data(),
                                            static_cast<int>(utf8.size()), nullptr, nullptr);
        if (len > 0) WriteFile(h, utf8.data(), static_cast<DWORD>(len), &n, nullptr);
    }
}

int run(int argc, wchar_t** argv) {
    const bool gui = argc == 1;
    try {
        const std::wstring_view mode = gui ? L"--build" : argv[1];
        if (!gui && (argc != 3 || (mode != L"--verify" && mode != L"--build" && mode != L"--check-install"))) {
            notify(false, L"Usage: Nioh2SkillExt-Builder.exe --verify|--build|--check-install GAME_FOLDER", true);
            return 2;
        }
        const fs::path game = gui ? chooseGame() : fs::absolute(argv[2]);
        if (game.empty()) return 3;
        const fs::path package = programDirectory();
        auto output = assemble(package, game);
        if (mode == L"--check-install") {
            for (const auto& [f, _] : output) readFile(game/f.name, f);
            notify(false, L"PASS 13 installed files match v1.1.0. Shared loader excluded.");
        } else if (mode == L"--verify") {
            notify(false, L"PASS 13 files reconstructed in memory. Shared loader excluded. No output written.");
        } else {
            publish(package, game, output);
            notify(gui, local(
                L"Created and verified 13 files in ReadyToInstall next to this tool.\n\n"
                L"Close the game. Back up saves, existing plugins, configs and mods\\Nioh2SkillExt. "
                L"Read README.txt before upgrading or installing the ASI loader. Keep any existing version.dll. "
                L"Copy the CONTENTS of ReadyToInstall beside nioh2.exe.\n\n"
                L"The game folder was left untouched.",
                L"已生成并核验 13 个文件，放在构建器旁的 ReadyToInstall 里。\n\n"
                L"先退出游戏，备份存档、已有插件、配置及 mods\\Nioh2SkillExt。"
                L"升级和安装加载器前请先看 README.txt，保留已有的 version.dll。"
                L"再把 ReadyToInstall 里面的内容复制到 nioh2.exe 所在目录。\n\n"
                L"构建器未修改游戏目录。"));
        }
        return 0;
    } catch (const Failure& e) {
        notify(gui, e.message, true);
    } catch (const std::exception& e) {
        const std::string reason(e.what());
        notify(gui, std::wstring(local(L"Build failed. Check the game and package files.",
                                      L"生成失败，请核对游戏和发布包文件。")) +
                    L"\n" + std::wstring(reason.begin(), reason.end()), true);
    }
    return 1;
}
} // namespace
} // namespace n2

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    int argc = 0;
    auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv || argc < 1) return 2;
    const auto status = n2::run(argc, argv);
    LocalFree(argv);
    return status;
}
