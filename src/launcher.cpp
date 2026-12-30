// Windows release entry point. Keep the Python launcher attached for the
// lifetime of the game and pass file names directly, without a command shell.
// Without Python 3.12 on the PC, a portable copy is downloaded once into work\tools.
#include <windows.h>
#include <bcrypt.h>
#include <cstdio>
#include <string>

static const wchar_t kPythonUrl[] =
    L"https://github.com/astral-sh/python-build-standalone/releases/download/20261215/"
    L"cpython-3.12.16%2B20261215-x86_64-pc-windows-msvc-install_only_stripped.tar.gz";
static const char kPythonSha256[] = "51ce1061f62891598a63d3adefd55d4e6381ac82f2d2dbc7fe352511789831da";

static std::wstring env(const wchar_t* name) {
  wchar_t value[32768];
  DWORD n = GetEnvironmentVariableW(name, value, 32768);
  return n && n < 32768 ? std::wstring(value, n) : L"";
}

static bool exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

// Exit code of a program, or -1 if it could not be started.
static int run(std::wstring command, const wchar_t* folder, bool quiet) {
  STARTUPINFOW info{sizeof(info)};
  PROCESS_INFORMATION proc{};
  // Nothing here reads input. Python hangs at startup if the input it inherits is a pipe that something is already waiting on.
  SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
  HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr);
  info.dwFlags = STARTF_USESTDHANDLES;
  static wchar_t title[] = L"ChuChu Rocket! Universe Re-United";
  info.lpTitle = title;  // for the console window that Windows opens if the program that started this has none
  info.hStdInput = nul;
  info.hStdOutput = quiet ? nul : GetStdHandle(STD_OUTPUT_HANDLE);
  info.hStdError = quiet ? nul : GetStdHandle(STD_ERROR_HANDLE);
  BOOL ok = CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, 0, nullptr, folder, &info, &proc);
  if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
  if (!ok) return -1;
  CloseHandle(proc.hThread);
  WaitForSingleObject(proc.hProcess, INFINITE);
  DWORD status = 1;
  GetExitCodeProcess(proc.hProcess, &status);
  CloseHandle(proc.hProcess);
  return static_cast<int>(status);
}

static std::string sha256(const std::wstring& path) {
  HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
  if (file == INVALID_HANDLE_VALUE) return "";
  BCRYPT_ALG_HANDLE alg = nullptr;
  BCRYPT_HASH_HANDLE hash = nullptr;
  std::string text;
  if (!BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) && !BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0)) {
    static unsigned char data[1 << 16];
    unsigned char digest[32];
    DWORD n = 0;
    BOOL ok;
    while ((ok = ReadFile(file, data, sizeof(data), &n, nullptr)) && n) BCryptHashData(hash, data, n, 0);
    if (ok && !BCryptFinishHash(hash, digest, sizeof(digest), 0))
      for (unsigned char byte : digest) {
        char hex[3];
        snprintf(hex, sizeof(hex), "%02x", byte);
        text += hex;
      }
  }
  if (hash) BCryptDestroyHash(hash);
  if (alg) BCryptCloseAlgorithmProvider(alg, 0);
  CloseHandle(file);
  return text;
}

// The start of a command line that runs Python 3.12, or an empty string after printing the reason.
static std::wstring python(const std::wstring& folder) {
  // CCR_PORTABLE_TOOLS=1 ignores what is installed on the PC, to test a PC without it.
  if (env(L"CCR_PORTABLE_TOOLS") != L"1" && run(L"py.exe -3.12 -c \"import venv, ensurepip\"", nullptr, true) == 0) return L"py.exe -3.12";

  std::wstring data = env(L"RECOMPLAUNCHER_DATA");
  std::wstring tools = data.empty() ? folder : data;
  const wchar_t* parts[] = {L"", L"\\port", L"\\work", L"\\tools"};
  for (const wchar_t* part : parts) {
    if (data.empty() && part == parts[1]) continue;
    tools += part;
    CreateDirectoryW(tools.c_str(), nullptr);
  }
  std::wstring exe = tools + L"\\python\\python.exe";
  if (!exists(exe)) {
    puts("progress 0.01 Downloading Python 3.12 (22 MB)");
    fflush(stdout);
    wchar_t dir[MAX_PATH];
    GetSystemDirectoryW(dir, MAX_PATH);
    std::wstring system = dir;
    // Relative names: tar.exe cannot be relied on with every character in a user's folder name.
    if (run(L"\"" + system + L"\\curl.exe\" -sSLf --retry 3 -o python.tgz \"" + kPythonUrl + L"\"", tools.c_str(), false)) {
      fputs("Could not download Python 3.12. Check your internet connection and run setup again,\n"
            "or install Python 3.12 from python.org.\n", stderr);
      return L"";
    }
    if (sha256(tools + L"\\python.tgz") != kPythonSha256) {
      DeleteFileW((tools + L"\\python.tgz").c_str());
      fputs("The Python 3.12 download was damaged. Run setup again.\n", stderr);
      return L"";
    }
    // Unpack beside the final folder, so an interrupted run is never taken for a finished one.
    CreateDirectoryW((tools + L"\\unpack").c_str(), nullptr);
    if (run(L"\"" + system + L"\\tar.exe\" -xzf python.tgz -C unpack", tools.c_str(), false) ||
        !MoveFileW((tools + L"\\unpack\\python").c_str(), (tools + L"\\python").c_str())) {
      fputs("Could not unpack Python 3.12. Check that the drive has about 4 GB free and run setup again.\n", stderr);
      return L"";
    }
    RemoveDirectoryW((tools + L"\\unpack").c_str());
    DeleteFileW((tools + L"\\python.tgz").c_str());
  }
  return L"\"" + exe + L"\"";
}

int wmain() {
  wchar_t path[32768];
  DWORD n = GetModuleFileNameW(nullptr, path, 32768);
  if (!n || n >= 32768) return 1;
  std::wstring folder(path, n);
  folder.resize(folder.find_last_of(L'\\'));
  if (!SetCurrentDirectoryW(folder.c_str())) return 1;

  // Skip only argv[0]. Retain Windows quoting for every subsequent argument.
  const wchar_t* args = GetCommandLineW();
  bool quoted = false;
  while (*args && (quoted || (*args != L' ' && *args != L'\t'))) {
    if (*args == L'"') quoted = !quoted;
    ++args;
  }
  std::wstring command = python(folder);
  if (command.empty()) return 1;
  command += L" -B -u -X utf8 tools\\launcher.py";
  command += args;
  int status = run(command, nullptr, false);
  if (status == -1) fputs("Could not start Python 3.12.\n", stderr);
  return status;
}
