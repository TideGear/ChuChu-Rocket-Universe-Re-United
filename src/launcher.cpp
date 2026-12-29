// Windows release entry point. Keep the Python launcher attached for the
// lifetime of the game and pass file names directly, without a command shell.
#include <windows.h>
#include <cstdio>
#include <string>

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
  std::wstring command = L"py.exe -3.12 -B -u -X utf8 tools\\launcher.py";
  command += args;
  STARTUPINFOW info{sizeof(info)};
  PROCESS_INFORMATION proc{};
  if (!CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &info, &proc)) {
    fputs("Install Python 3.12 with the Windows py launcher.\n", stderr);
    return 1;
  }
  CloseHandle(proc.hThread);
  WaitForSingleObject(proc.hProcess, INFINITE);
  DWORD status = 1;
  GetExitCodeProcess(proc.hProcess, &status);
  CloseHandle(proc.hProcess);
  return static_cast<int>(status);
}
