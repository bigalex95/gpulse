#ifdef _WIN32

#include "platform/launcher.hpp"

#include <windows.h>
#include <objbase.h>
#include <shobjidl.h>

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <ostream>
#include <string>
#include <system_error>

#include "app_info.hpp"
#include "core/utf8.hpp"

namespace gp {

namespace {

namespace fs = std::filesystem;

std::wstring app_name_w() {
    const std::string n(kAppName);
    return fs::path(std::u8string(n.begin(), n.end())).wstring();
}

std::string to_utf8(const fs::path& p) { return wide_to_utf8(p.native()); }

fs::path env_path(const wchar_t* name) {
    wchar_t* v = nullptr;
    size_t len = 0;
    fs::path out;
    if (_wdupenv_s(&v, &len, name) == 0 && v) {
        out = v;
        std::free(v);
    }
    return out;
}

// Full path of the running exe; the buffer grows for long paths.
fs::path module_path() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n == 0) return {};
        if (n < buf.size()) {
            buf.resize(n);
            return fs::path(buf);
        }
        if (buf.size() >= 32768) return {};
        buf.resize(buf.size() * 2);
    }
}

// wt.exe is an app execution alias (a reparse point): exists() may fail to follow it.
bool file_exists(const fs::path& p) {
    return !p.empty() && GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}

// Profile name as a wt.exe argument (quoted if it contains a space).
std::wstring wt_profile_arg(const std::wstring& name) {
    return name.find(L' ') == std::wstring::npos ? name : L"\"" + name + L"\"";
}

class ComInit {
public:
    ComInit() : hr_(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) {}
    ~ComInit() {
        if (SUCCEEDED(hr_)) CoUninitialize();
    }
    ComInit(const ComInit&) = delete;
    ComInit& operator=(const ComInit&) = delete;
    // RPC_E_CHANGED_MODE: COM already initialised as MTA on this thread; still usable.
    bool ok() const { return SUCCEEDED(hr_) || hr_ == RPC_E_CHANGED_MODE; }

private:
    HRESULT hr_;
};

bool create_link(const fs::path& lnk, const fs::path& target, const std::wstring& args,
                 const fs::path& icon, const fs::path& workdir, const std::wstring& desc) {
    ComInit com;
    if (!com.ok()) return false;
    IShellLinkW* link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&link))))
        return false;
    bool ok = SUCCEEDED(link->SetPath(target.c_str())) &&
              SUCCEEDED(link->SetArguments(args.c_str())) &&
              SUCCEEDED(link->SetIconLocation(icon.c_str(), 0)) &&
              SUCCEEDED(link->SetWorkingDirectory(workdir.c_str())) &&
              SUCCEEDED(link->SetDescription(desc.c_str()));
    if (ok) {
        IPersistFile* file = nullptr;
        ok = SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file)));
        if (ok) {
            ok = SUCCEEDED(file->Save(lnk.c_str(), TRUE));
            file->Release();
        }
    }
    link->Release();
    return ok;
}

// Console output in UTF-8 while it is in scope (paths may be non-ASCII; the console
// code page is often OEM, e.g. 866). A no-op when stdout is not a console.
class Utf8Console {
public:
    Utf8Console() : old_(GetConsoleOutputCP()) {
        if (old_ != 0) SetConsoleOutputCP(CP_UTF8);
    }
    ~Utf8Console() {
        std::cout.flush();
        std::cerr.flush();
        if (old_ != 0) SetConsoleOutputCP(old_);
    }
    Utf8Console(const Utf8Console&) = delete;
    Utf8Console& operator=(const Utf8Console&) = delete;

private:
    UINT old_;
};

}  // namespace

namespace detail {

LauncherPaths default_launcher_paths() {
    LauncherPaths p;
    const std::wstring app = app_name_w();
    const fs::path local = env_path(L"LOCALAPPDATA");
    const fs::path roaming = env_path(L"APPDATA");
    if (!local.empty()) {
        p.fragment_file = local / L"Microsoft" / L"Windows Terminal" / L"Fragments" / app /
                          (app + L".json");
        p.wt_exe = local / L"Microsoft" / L"WindowsApps" / L"wt.exe";
    }
    if (!roaming.empty())
        p.shortcut = roaming / L"Microsoft" / L"Windows" / L"Start Menu" / L"Programs" /
                     (app + L".lnk");
    return p;
}

int install_shortcut_at(const LauncherPaths& paths, const fs::path& exe, int font_size,
                        std::ostream& out) {
    if (!valid_font_size(font_size)) {
        out << kAppName << ": --font-size " << font_size << " out of range (6-32)\n";
        return 2;
    }
    if (paths.fragment_file.empty() || paths.shortcut.empty() || exe.empty()) {
        out << kAppName << ": cannot find %LOCALAPPDATA%/%APPDATA% or the program path\n";
        return 1;
    }

    std::error_code ec;
    fs::create_directories(paths.fragment_file.parent_path(), ec);
    {
        std::ofstream f(paths.fragment_file, std::ios::binary | std::ios::trunc);
        f << make_wt_fragment(exe, font_size) << '\n';  // UTF-8, no BOM
        f.close();  // flush first: a failed final write shows up only here
        if (!f) {
            out << kAppName << ": cannot write " << to_utf8(paths.fragment_file) << '\n';
            return 1;
        }
    }

    const bool have_wt = file_exists(paths.wt_exe);
    const std::wstring app = app_name_w();
    const fs::path target = have_wt ? paths.wt_exe : exe;
    const std::wstring args =
        have_wt ? L"--maximized -w new nt -p " + wt_profile_arg(app) : std::wstring();
    const std::wstring desc = app + L" - terminal system monitor with GPU";
    fs::create_directories(paths.shortcut.parent_path(), ec);
    if (!create_link(paths.shortcut, target, args, exe, exe.parent_path(), desc)) {
        out << kAppName << ": cannot create " << to_utf8(paths.shortcut) << '\n';
        // Do not leave half an install: the profile without its shortcut.
        if (fs::remove(paths.fragment_file, ec)) {
            fs::remove(paths.fragment_file.parent_path(), ec);  // only if empty
            out << kAppName << ": removed " << to_utf8(paths.fragment_file) << " again\n";
        } else {
            out << kAppName << ": cannot remove " << to_utf8(paths.fragment_file)
                << "; delete it by hand\n";
        }
        return 1;
    }

    out << "Windows Terminal profile: " << to_utf8(paths.fragment_file) << '\n'
        << "Start menu shortcut:      " << to_utf8(paths.shortcut) << '\n';
    if (have_wt) {
        out << "Close all Windows Terminal windows once so it picks up the new profile.\n";
    } else {
        out << "Windows Terminal not found: the shortcut starts " << kAppName
            << " in the classic console; set the font size in the console window's\n"
               "Properties (right-click the title bar).\n";
    }
    out << "Pin: Start \xE2\x86\x92 " << kAppName
        << " \xE2\x86\x92 right-click \xE2\x86\x92 Pin to taskbar.\n";
    return 0;
}

int uninstall_shortcut_at(const LauncherPaths& paths, std::ostream& out) {
    if (paths.fragment_file.empty() || paths.shortcut.empty()) {
        out << kAppName << ": cannot find %LOCALAPPDATA%/%APPDATA%\n";
        return 1;
    }
    int rc = 0;
    bool removed = false;
    auto remove = [&](const fs::path& p) {
        std::error_code ec;
        if (fs::remove(p, ec)) {
            out << "Removed " << to_utf8(p) << '\n';
            removed = true;
        } else if (ec) {
            out << kAppName << ": cannot remove " << to_utf8(p) << ": " << ec.message() << '\n';
            rc = 1;
        }
    };
    remove(paths.fragment_file);
    {
        std::error_code ec;
        fs::remove(paths.fragment_file.parent_path(), ec);  // only if empty; errors ignored
    }
    remove(paths.shortcut);
    if (!removed && rc == 0) out << "Nothing to remove: no " << kAppName << " shortcut or profile.\n";
    return rc;
}

}  // namespace detail

int install_shortcut(int font_size) {
    Utf8Console console;
    if (!valid_font_size(font_size))  // before any path lookup or file access
        return detail::install_shortcut_at({}, {}, font_size, std::cerr);
    const fs::path exe = module_path();
    const int rc = detail::install_shortcut_at(detail::default_launcher_paths(), exe, font_size,
                                               std::cout);
    return rc;
}

int uninstall_shortcut() {
    Utf8Console console;
    return detail::uninstall_shortcut_at(detail::default_launcher_paths(), std::cout);
}

bool shortcut_installed() {
    const fs::path lnk = detail::default_launcher_paths().shortcut;
    std::error_code ec;
    return !lnk.empty() && fs::exists(lnk, ec);
}

}  // namespace gp

#endif  // _WIN32
