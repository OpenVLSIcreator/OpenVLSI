// Qt's prebuilt library catches C++ exceptions the old way, through JavaScript; this module throws the browser's own kind (-fwasm-exceptions), several
// times faster in the simulator. What Qt's code asks for in the old way is here instead: its guarded calls made plainly (invoke_*: result, then parameters;
// i 32 bits, j 64, d double, v nothing), so a throw of ours passes Qt's frames untouched; and its catching, which is then never reached, and says so if it is.
#include <cstdio>
#include <cstdlib>

extern "C" {
namespace {
[[noreturn]] void never(const char* what) {
    std::fprintf(stderr, "%s: Qt caught a C++ exception, which this build does not support (web/core/qt_calls.cpp)\n", what);
    std::abort();
}
}  // namespace
void* __cxa_find_matching_catch_2() { never("__cxa_find_matching_catch_2"); }
void* __cxa_find_matching_catch_3(void*) { never("__cxa_find_matching_catch_3"); }
void __resumeException(void*) { never("__resumeException"); }
int llvm_eh_typeid_for(void*) { never("llvm_eh_typeid_for"); }

double invoke_dii(double (*call)(int, int), int a, int b) { return call(a, b); }
double invoke_diii(double (*call)(int, int, int), int a, int b, int c) { return call(a, b, c); }
double invoke_diiii(double (*call)(int, int, int, int), int a, int b, int c, int d) { return call(a, b, c, d); }
double invoke_diiiii(double (*call)(int, int, int, int, int), int a, int b, int c, int d, int e) { return call(a, b, c, d, e); }
float invoke_fi(float (*call)(int), int a) { return call(a); }
int invoke_i(int (*call)()) { return call(); }
int invoke_ii(int (*call)(int), int a) { return call(a); }
int invoke_iid(int (*call)(int, double), int a, double b) { return call(a, b); }
int invoke_iidi(int (*call)(int, double, int), int a, double b, int c) { return call(a, b, c); }
int invoke_iii(int (*call)(int, int), int a, int b) { return call(a, b); }
int invoke_iiii(int (*call)(int, int, int), int a, int b, int c) { return call(a, b, c); }
int invoke_iiiif(int (*call)(int, int, int, float), int a, int b, int c, float d) { return call(a, b, c, d); }
int invoke_iiiii(int (*call)(int, int, int, int), int a, int b, int c, int d) { return call(a, b, c, d); }
int invoke_iiiiii(int (*call)(int, int, int, int, int), int a, int b, int c, int d, int e) { return call(a, b, c, d, e); }
int invoke_iiiiiii(int (*call)(int, int, int, int, int, int), int a, int b, int c, int d, int e, int f) { return call(a, b, c, d, e, f); }
int invoke_iiiiiiif(int (*call)(int, int, int, int, int, int, float), int a, int b, int c, int d, int e, int f, float g) { return call(a, b, c, d, e, f, g); }
int invoke_iiiiiiii(int (*call)(int, int, int, int, int, int, int), int a, int b, int c, int d, int e, int f, int g) { return call(a, b, c, d, e, f, g); }
int invoke_iiiiiiiii(int (*call)(int, int, int, int, int, int, int, int), int a, int b, int c, int d, int e, int f, int g, int h) { return call(a, b, c, d, e, f, g, h); }
int invoke_iiiiiiiiii(int (*call)(int, int, int, int, int, int, int, int, int), int a, int b, int c, int d, int e, int f, int g, int h, int i) { return call(a, b, c, d, e, f, g, h, i); }
int invoke_iiiiiiiiiii(int (*call)(int, int, int, int, int, int, int, int, int, int), int a, int b, int c, int d, int e, int f, int g, int h, int i, int j) { return call(a, b, c, d, e, f, g, h, i, j); }
int invoke_iiiiiij(int (*call)(int, int, int, int, int, long long), int a, int b, int c, int d, int e, long long f) { return call(a, b, c, d, e, f); }
int invoke_iiij(int (*call)(int, int, long long), int a, int b, long long c) { return call(a, b, c); }
int invoke_iij(int (*call)(int, long long), int a, long long b) { return call(a, b); }
int invoke_iiji(int (*call)(int, long long, int), int a, long long b, int c) { return call(a, b, c); }
int invoke_iijii(int (*call)(int, long long, int, int), int a, long long b, int c, int d) { return call(a, b, c, d); }
int invoke_iijiii(int (*call)(int, long long, int, int, int), int a, long long b, int c, int d, int e) { return call(a, b, c, d, e); }
int invoke_iijji(int (*call)(int, long long, long long, int), int a, long long b, long long c, int d) { return call(a, b, c, d); }
int invoke_ij(int (*call)(long long), long long a) { return call(a); }
int invoke_iji(int (*call)(long long, int), long long a, int b) { return call(a, b); }
long long invoke_j(long long (*call)()) { return call(); }
long long invoke_ji(long long (*call)(int), int a) { return call(a); }
long long invoke_jii(long long (*call)(int, int), int a, int b) { return call(a, b); }
long long invoke_jiii(long long (*call)(int, int, int), int a, int b, int c) { return call(a, b, c); }
long long invoke_jiiii(long long (*call)(int, int, int, int), int a, int b, int c, int d) { return call(a, b, c, d); }
long long invoke_jiiiii(long long (*call)(int, int, int, int, int), int a, int b, int c, int d, int e) { return call(a, b, c, d, e); }
long long invoke_jiiiiiiii(long long (*call)(int, int, int, int, int, int, int, int), int a, int b, int c, int d, int e, int f, int g, int h) { return call(a, b, c, d, e, f, g, h); }
long long invoke_jiij(long long (*call)(int, int, long long), int a, int b, long long c) { return call(a, b, c); }
long long invoke_jiiji(long long (*call)(int, int, long long, int), int a, int b, long long c, int d) { return call(a, b, c, d); }
long long invoke_jij(long long (*call)(int, long long), int a, long long b) { return call(a, b); }
long long invoke_jj(long long (*call)(long long), long long a) { return call(a); }
void invoke_v(void (*call)()) { call(); }
void invoke_vdiiiiiii(void (*call)(double, int, int, int, int, int, int, int), double a, int b, int c, int d, int e, int f, int g, int h) { call(a, b, c, d, e, f, g, h); }
void invoke_vi(void (*call)(int), int a) { call(a); }
void invoke_vidd(void (*call)(int, double, double), int a, double b, double c) { call(a, b, c); }
void invoke_vidi(void (*call)(int, double, int), int a, double b, int c) { call(a, b, c); }
void invoke_vidii(void (*call)(int, double, int, int), int a, double b, int c, int d) { call(a, b, c, d); }
void invoke_vifi(void (*call)(int, float, int), int a, float b, int c) { call(a, b, c); }
void invoke_vii(void (*call)(int, int), int a, int b) { call(a, b); }
void invoke_viid(void (*call)(int, int, double), int a, int b, double c) { call(a, b, c); }
void invoke_viidiiii(void (*call)(int, int, double, int, int, int, int), int a, int b, double c, int d, int e, int f, int g) { call(a, b, c, d, e, f, g); }
void invoke_viif(void (*call)(int, int, float), int a, int b, float c) { call(a, b, c); }
void invoke_viii(void (*call)(int, int, int), int a, int b, int c) { call(a, b, c); }
void invoke_viiif(void (*call)(int, int, int, float), int a, int b, int c, float d) { call(a, b, c, d); }
void invoke_viiii(void (*call)(int, int, int, int), int a, int b, int c, int d) { call(a, b, c, d); }
void invoke_viiiii(void (*call)(int, int, int, int, int), int a, int b, int c, int d, int e) { call(a, b, c, d, e); }
void invoke_viiiiii(void (*call)(int, int, int, int, int, int), int a, int b, int c, int d, int e, int f) { call(a, b, c, d, e, f); }
void invoke_viiiiiii(void (*call)(int, int, int, int, int, int, int), int a, int b, int c, int d, int e, int f, int g) { call(a, b, c, d, e, f, g); }
void invoke_viiiiiiii(void (*call)(int, int, int, int, int, int, int, int), int a, int b, int c, int d, int e, int f, int g, int h) { call(a, b, c, d, e, f, g, h); }
void invoke_viiiiiiiii(void (*call)(int, int, int, int, int, int, int, int, int), int a, int b, int c, int d, int e, int f, int g, int h, int i) { call(a, b, c, d, e, f, g, h, i); }
void invoke_viiiiiiiiii(void (*call)(int, int, int, int, int, int, int, int, int, int), int a, int b, int c, int d, int e, int f, int g, int h, int i, int j) { call(a, b, c, d, e, f, g, h, i, j); }
void invoke_viiiiiiiiiii(void (*call)(int, int, int, int, int, int, int, int, int, int, int), int a, int b, int c, int d, int e, int f, int g, int h, int i, int j, int k) { call(a, b, c, d, e, f, g, h, i, j, k); }
void invoke_viiiiiiiiiiii(void (*call)(int, int, int, int, int, int, int, int, int, int, int, int), int a, int b, int c, int d, int e, int f, int g, int h, int i, int j, int k, int l) { call(a, b, c, d, e, f, g, h, i, j, k, l); }
void invoke_viiiiiiiiiiiii(void (*call)(int, int, int, int, int, int, int, int, int, int, int, int, int), int a, int b, int c, int d, int e, int f, int g, int h, int i, int j, int k, int l, int m) { call(a, b, c, d, e, f, g, h, i, j, k, l, m); }
void invoke_viiiiiiiiiiiiii(void (*call)(int, int, int, int, int, int, int, int, int, int, int, int, int, int), int a, int b, int c, int d, int e, int f, int g, int h, int i, int j, int k, int l, int m, int n) { call(a, b, c, d, e, f, g, h, i, j, k, l, m, n); }
void invoke_viiiiiiiiiiiiiii(void (*call)(int, int, int, int, int, int, int, int, int, int, int, int, int, int, int), int a, int b, int c, int d, int e, int f, int g, int h, int i, int j, int k, int l, int m, int n, int o) { call(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o); }
void invoke_viiiiiiiiiiiiiiii(void (*call)(int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int), int a, int b, int c, int d, int e, int f, int g, int h, int i, int j, int k, int l, int m, int n, int o, int p) { call(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p); }
void invoke_viiiiiiiiiiiiiiiii(void (*call)(int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int), int a, int b, int c, int d, int e, int f, int g, int h, int i, int j, int k, int l, int m, int n, int o, int p, int q) { call(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p, q); }
void invoke_viiiiiiiiiiiiiiiiii(void (*call)(int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int), int a, int b, int c, int d, int e, int f, int g, int h, int i, int j, int k, int l, int m, int n, int o, int p, int q, int r) { call(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p, q, r); }
void invoke_viiiiiiiiiiiiiiiiiiiiii(void (*call)(int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int), int a, int b, int c, int d, int e, int f, int g, int h, int i, int j, int k, int l, int m, int n, int o, int p, int q, int r, int s, int t, int u, int v) { call(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p, q, r, s, t, u, v); }
void invoke_viiiiiiiiiiiiiiiiiiiiiii(void (*call)(int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int), int a, int b, int c, int d, int e, int f, int g, int h, int i, int j, int k, int l, int m, int n, int o, int p, int q, int r, int s, int t, int u, int v, int w) { call(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p, q, r, s, t, u, v, w); }
void invoke_viiiiiiiiiiiiiiiiiiiiiiii(void (*call)(int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int, int), int a, int b, int c, int d, int e, int f, int g, int h, int i, int j, int k, int l, int m, int n, int o, int p, int q, int r, int s, int t, int u, int v, int w, int x) { call(a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p, q, r, s, t, u, v, w, x); }
void invoke_viiiijii(void (*call)(int, int, int, int, long long, int, int), int a, int b, int c, int d, long long e, int f, int g) { call(a, b, c, d, e, f, g); }
void invoke_viij(void (*call)(int, int, long long), int a, int b, long long c) { call(a, b, c); }
void invoke_viiji(void (*call)(int, int, long long, int), int a, int b, long long c, int d) { call(a, b, c, d); }
void invoke_viijii(void (*call)(int, int, long long, int, int), int a, int b, long long c, int d, int e) { call(a, b, c, d, e); }
void invoke_viijiii(void (*call)(int, int, long long, int, int, int), int a, int b, long long c, int d, int e, int f) { call(a, b, c, d, e, f); }
void invoke_viijiiii(void (*call)(int, int, long long, int, int, int, int), int a, int b, long long c, int d, int e, int f, int g) { call(a, b, c, d, e, f, g); }
void invoke_viijj(void (*call)(int, int, long long, long long), int a, int b, long long c, long long d) { call(a, b, c, d); }
void invoke_vij(void (*call)(int, long long), int a, long long b) { call(a, b); }
void invoke_viji(void (*call)(int, long long, int), int a, long long b, int c) { call(a, b, c); }
void invoke_vijii(void (*call)(int, long long, int, int), int a, long long b, int c, int d) { call(a, b, c, d); }
void invoke_vijiii(void (*call)(int, long long, int, int, int), int a, long long b, int c, int d, int e) { call(a, b, c, d, e); }
void invoke_vijj(void (*call)(int, long long, long long), int a, long long b, long long c) { call(a, b, c); }
void invoke_vj(void (*call)(long long), long long a) { call(a); }
void invoke_vjiii(void (*call)(long long, int, int, int), long long a, int b, int c, int d) { call(a, b, c, d); }
}
