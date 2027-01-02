#include <windows.h>
#include <stdio.h>
#include <string>
#include <vector>
#include <thread>
typedef void* P; static HMODULE h; template <class F> F G(const char* n) { auto p = GetProcAddress(h, n); if (!p) { printf("no %s\n", n); exit(2); } return (F)(void*)p; }
#define FN(r, n, ...) auto n = G<r (*)(__VA_ARGS__)>(#n)
static std::string str(const wchar_t* w, int n) { std::string s; for (int i = 0; i < n; i++) s += w[i] < 128 ? (char)w[i] : '?'; return s; }
int main(int argc, char** argv) {
  setvbuf(stdout, 0, _IONBF, 0);
  h = LoadLibraryA("GameAssembly.dll"); printf("load %p err %lu\n", h, GetLastError()); if (!h) return 1;
  FN(void, il2cpp_set_data_dir, const char*); FN(int, il2cpp_init, const char*); FN(P, il2cpp_domain_get); FN(P, il2cpp_domain_assembly_open, P, const char*); FN(P, il2cpp_assembly_get_image, P); FN(P, il2cpp_class_from_name, P, const char*, const char*);
  FN(P, il2cpp_class_get_method_from_name, P, const char*, int); FN(P, il2cpp_runtime_invoke, P, P, P*, P*); FN(P, il2cpp_string_new, const char*); FN(wchar_t*, il2cpp_string_chars, P); FN(int, il2cpp_string_length, P); FN(P, il2cpp_object_get_class, P); FN(const char*, il2cpp_class_get_name, P); FN(P, il2cpp_object_unbox, P);
  FN(void, il2cpp_gc_collect, int); FN(P, il2cpp_thread_attach, P); FN(void, il2cpp_thread_detach, P); FN(P, il2cpp_array_new, P, uintptr_t); FN(long long, il2cpp_gc_get_used_size); FN(void, il2cpp_format_exception, P, char*, int); FN(P, il2cpp_get_corlib); FN(void, il2cpp_format_stack_trace, P, char*, int); FN(unsigned, il2cpp_gchandle_new, P, bool); FN(P, il2cpp_gchandle_get_target, unsigned);
  char d[600]; GetCurrentDirectoryA(500, d); strcat(d, "\\il2cpp_data"); for (char* p = d; *p; p++) if (*p == '\\') *p = '/';
  il2cpp_set_data_dir(d); printf("init -> %d\n", il2cpp_init("test")); P cor = il2cpp_get_corlib(); 
  auto cls = [&](const char* ns, const char* n) { P c = il2cpp_class_from_name(cor, ns, n); if (!c) printf("no class %s\n", n); return c; };
  auto call = [&](const char* ns, const char* cn, const char* m, int n, P self, P* a) -> P { P mt = il2cpp_class_get_method_from_name(cls(ns, cn), m, n); if (!mt) { printf("no method %s\n", m); return 0; } P ex = 0; P r = il2cpp_runtime_invoke(mt, self, a, &ex); if (ex) { char b[2000] = "", st[4000] = ""; il2cpp_format_exception(ex, b, 2000); il2cpp_format_stack_trace(ex, st, 4000); printf("  [%s.%s threw %s]\n%s\n", cn, m, b, st); } return r; };
  auto ps = [&](const char* l, P s) { printf("%s = %s\n", l, s ? str(il2cpp_string_chars(s), il2cpp_string_length(s)).c_str() : "null"); };
  P a1[] = {il2cpp_string_new("1234")}; P r = call("System", "Int32", "Parse", 1, 0, a1); if (r) printf("Int32.Parse = %d\n", *(int*)il2cpp_object_unbox(r));
  P a2[] = {il2cpp_string_new("abc")}; call("System", "Int32", "Parse", 1, 0, a2);
  double dv = 3.25; ps("Double.ToString", call("System", "Double", "ToString", 0, &dv, 0));
  P now = call("System", "DateTime", "get_Now", 0, 0, 0); if (now) ps("DateTime.Now", call("System", "DateTime", "ToString", 0, il2cpp_object_unbox(now), 0));
  P un = call("System", "DateTime", "get_UtcNow", 0, 0, 0); if (un) ps("DateTime.UtcNow", call("System", "DateTime", "ToString", 0, il2cpp_object_unbox(un), 0));
  P cu = call("System.Globalization", "CultureInfo", "get_CurrentCulture", 0, 0, 0); if (cu) ps("Culture", call("System.Globalization", "CultureInfo", "get_Name", 0, cu, 0));
  P f[] = {il2cpp_string_new("C:/Windows/win.ini")}; r = call("System.IO", "File", "Exists", 1, 0, f); if (r) printf("File.Exists = %d\n", *(bool*)il2cpp_object_unbox(r)); r = call("System.IO", "File", "ReadAllBytes", 1, 0, f); printf("ReadAllBytes %p\n", r);
  P np[] = {il2cpp_string_new("C:/no/such/file")}; call("System.IO", "File", "ReadAllBytes", 1, 0, np);
  std::string td = std::string(d) + "/../tdir/a/b"; P dp[] = {il2cpp_string_new(td.c_str())}; call("System.IO", "Directory", "CreateDirectory", 1, 0, dp); r = call("System.IO", "Directory", "Exists", 1, 0, dp); if (r) printf("CreateDirectory ok = %d\n", *(bool*)il2cpp_object_unbox(r));
  P wt[] = {il2cpp_string_new((td + "/x.txt").c_str()), il2cpp_string_new("hello world")}; call("System.IO", "File", "WriteAllText", 2, 0, wt); r = call("System.IO", "File", "ReadAllText", 1, 0, wt); if (r) ps("roundtrip", r);
  // GC stress across threads: keep a live linked graph, verify contents after collections
  // Unity 2020 uses incremental collection. Managed reference stores must mark the array dirty.
  FN(void, il2cpp_gc_wbarrier_set_field, P, P*, P);
  auto incremental = (bool (*)())GetProcAddress(h, "il2cpp_gc_is_incremental");
  const bool barrier = incremental && incremental();
  P oc = cls("System", "Object"); std::vector<std::thread> ts; volatile long bad = 0, made = 0; DWORD t0 = GetTickCount();
  for (int t = 0; t < 8; t++) ts.emplace_back([&, t] { P th = il2cpp_thread_attach(il2cpp_domain_get()); { P keep = il2cpp_array_new(oc, 64); unsigned gh = il2cpp_gchandle_new(keep, false);
      for (int i = 0; i < 300000; i++) {
        P array = il2cpp_gchandle_get_target(gh);
        P* arr = (P*)((char*)array + 32);
        char b[32]; sprintf(b, "%d:%d", t, i);
        P value = il2cpp_string_new(b);
        if (barrier) il2cpp_gc_wbarrier_set_field(array, &arr[i % 64], value);
        else arr[i % 64] = value;
        if (i >= 64) { int j = i - 40; P s = arr[j % 64]; sprintf(b, "%d:%d", t, j); if (str(il2cpp_string_chars(s), il2cpp_string_length(s)) != b) InterlockedIncrement(&bad); }
        InterlockedIncrement(&made);
      }
      // exceptions on worker threads
      for (int i = 0; i < 2000; i++) { P ex = 0; P a[] = {il2cpp_string_new("zz")}; il2cpp_runtime_invoke(il2cpp_class_get_method_from_name(il2cpp_class_from_name(cor, "System", "Int32"), "Parse", 1), 0, a, &ex); if (!ex) InterlockedIncrement(&bad); } } il2cpp_thread_detach(th); });
  for (int i = 0; i < 40; i++) { il2cpp_gc_collect(2); Sleep(20); } for (auto& t : ts) t.join();
  printf("GC stress: %ld objects, 8 threads, 40 forced collections, 16000 exceptions, corrupt=%ld, %lu ms, heap used %lld KB\n", made, bad, GetTickCount() - t0, il2cpp_gc_get_used_size() / 1024);
  return bad != 0;
}
