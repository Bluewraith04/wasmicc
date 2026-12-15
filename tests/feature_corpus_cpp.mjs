// C++ feature corpus for tests/feature_tests.mjs. Each program prints its results and returns 0.
// Reference: zig c++ -std=c++17 -fno-exceptions -fno-rtti with libc++.
// Programs print through tout.h (putchar only), so a printf problem in C++ shows up in the
// stdio tests below and does not hide every other result. Output never depends on unspecified
// behavior (unordered containers are printed sorted; copy/move counts rely only on guaranteed elision).
const c = String.raw;

const LANG = "C++ language";
const LIB = "C++ standard library";
const NONGOAL = "C++ non-goals";

// Prints with putchar only. int, long and unsigned values must fit in int; long long and double
// have their own overloads (doubles print with 4 decimals), so a test that prints them also
// depends on 64-bit or floating-point support.
const TOUT = c`// Test output helper: prints values with putchar only.
#ifndef TOUT_H
#define TOUT_H
extern "C" int putchar(int);
struct TOut {
    TOut &operator<<(const char *s) { while (*s) { putchar(*s); s++; } return *this; }
    TOut &operator<<(char ch) { putchar(ch); return *this; }
    TOut &operator<<(bool b) { putchar(b ? '1' : '0'); return *this; }
    TOut &operator<<(int v) {
        char buf[12];
        int n = 0;
        if (v < 0) { putchar('-'); v = -v; }
        while (v >= 10) { buf[n] = (char)('0' + v % 10); n++; v = v / 10; }
        putchar('0' + v);
        while (n > 0) { n--; putchar(buf[n]); }
        return *this;
    }
    TOut &operator<<(long v) { return *this << (int)v; }
    TOut &operator<<(unsigned v) { return *this << (int)v; }
    TOut &operator<<(unsigned long v) { return *this << (int)v; }
    TOut &operator<<(unsigned long long v) {
        char buf[24];
        int n = 0;
        do { buf[n] = (char)('0' + (int)(v % 10u)); n++; v = v / 10u; } while (v != 0u);
        while (n > 0) { n--; putchar(buf[n]); }
        return *this;
    }
    TOut &operator<<(long long v) {
        if (v < 0) { putchar('-'); return *this << (0ull - (unsigned long long)v); }
        return *this << (unsigned long long)v;
    }
    TOut &operator<<(double d) {
        long long ip, frac;
        int k;
        char buf[4];
        if (d < 0) { putchar('-'); d = -d; }
        ip = (long long)d;
        frac = (long long)((d - (double)ip) * 10000.0 + 0.5);
        if (frac >= 10000) { ip++; frac -= 10000; }
        *this << ip;
        putchar('.');
        for (k = 3; k >= 0; k--) { buf[k] = (char)('0' + (int)(frac % 10)); frac = frac / 10; }
        for (k = 0; k < 4; k++) putchar(buf[k]);
        return *this;
    }
};
static TOut out;
#endif
`;

const cpp = (o) => ({ lang: "cpp", ...o, files: { "tout.h": TOUT, ...(o.files || {}) } });

export const CPP_FEATURES = [
    // ---------------------------------------------------------------- C library from C++
    cpp({
        id: "cpp_stdio_printf", area: LANG, title: "printf from C++ via <stdio.h>", status: "limitation",
        note: "not parsed yet (expected ';')",
        code: c`#include <stdio.h>
int main() { printf("%d %s\n", 42, "ok"); return 0; }
`,
    }),
    cpp({
        id: "cpp_call_c_variadic", area: LANG, title: "Calling a C variadic function from C++", status: "limitation",
        note: "compiles but prints wrong results",
        code: c`extern "C" int printf(const char *, ...);
int main() { printf("%d %s\n", 42, "ok"); return 0; }
`,
    }),
    cpp({
        id: "cpp_c_headers", area: LANG, title: "C library headers from C++ (<string.h>, <stdlib.h>, <math.h>)", status: "limitation",
        note: "compiles to invalid WebAssembly (type mismatch in generated code)",
        code: c`#include "tout.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>
int main() {
    char buf[16];
    strcpy(buf, "abc");
    out << (int)strlen(buf) << " " << atoi("12") << " " << sqrt(16.0) << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_user_variadic", area: LANG, title: "C-style variadic functions defined in C++", status: "limitation",
        note: "not parsed yet (expected ';')",
        code: c`#include "tout.h"
#include <stdarg.h>
static int sum(int n, ...) { va_list ap; va_start(ap, n); int s = 0; for (int i = 0; i < n; i++) s += va_arg(ap, int); va_end(ap); return s; }
int main() { out << sum(3, 1, 2, 3) << "\n"; return 0; }
`,
    }),

    // ---------------------------------------------------------------- Arithmetic types
    cpp({
        id: "cpp_int_arith", area: LANG, title: "int arithmetic, shifts, compound assignment, ++/--", status: "limitation",
        note: "not parsed yet (expected ';')",
        code: c`#include "tout.h"
int main() {
    int a = 17, b = -5;
    a += 3; a *= 2; a -= 1; a /= 3; a %= 7;
    int c = b++;
    --b;
    out << a << " " << 17 / -5 << " " << 17 % -5 << " " << (1 << 10) << " " << (-64 >> 2) << " " << (6 & 3) << " " << (6 | 3) << " " << (6 ^ 3) << " " << ~5 << " " << c << " " << b << "\n";
    out << (a < b) << " " << (a >= b) << " " << (a == 3 && b != 0) << " " << (a == 0 || b == -5) << " " << !a << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_const_method_chain", area: LANG, title: "Chained calls through const member functions returning const T&", status: "supported",
        code: c`extern "C" int putchar(int);
struct P { const P &put(int c) const { putchar(c); return *this; } };
int main() { const P p{}; p.put('a').put('b').put('\n'); return 0; }
`,
    }),
    cpp({
        id: "cpp_do_while", area: LANG, title: "do-while loops with continue and break", status: "supported",
        code: c`#include "tout.h"
int main() {
    int i = 0, s = 0;
    do { i++; if (i == 2) continue; if (i == 6) break; s += i; } while (i < 10);
    int once = 0;
    do once++; while (0);
    out << s << " " << i << " " << once << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_unsigned", area: LANG, title: "unsigned int division, comparison and shifts", status: "limitation",
        note: "compiles but prints wrong results",
        code: c`#include "tout.h"
int main() {
    unsigned a = 4000000000u;
    unsigned b = a / 3u;
    out << (int)(b % 1000u) << " " << (a > 5u) << " " << (int)(a >> 28) << " " << (int)(0u - 1u > 0u) << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_long_long", area: LANG, title: "long long arithmetic", status: "limitation",
        note: "compiles to invalid WebAssembly (type mismatch in generated code)",
        code: c`#include "tout.h"
int main() {
    long long x = 3000000000LL;
    x = x * 3 + 7;
    long long y = x / 1000000;
    out << (int)(x % 1000) << " " << (int)y << " " << (x > 2147483647LL) << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_double_arith", area: LANG, title: "double arithmetic and int/double conversions", status: "limitation",
        note: "compiles to invalid WebAssembly (type mismatch in generated code)",
        code: c`#include "tout.h"
int main() {
    double d = 7;
    d = d / 2 + 0.25;
    int i = (int)(d * 100);
    double back = i;
    out << i << " " << (int)(back / 4) << " " << (d > 3.5) << " " << (int)-2.7 << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_float_arith", area: LANG, title: "float arithmetic", status: "limitation",
        note: "compiles to invalid WebAssembly (type mismatch in generated code)",
        code: c`#include "tout.h"
int main() {
    float f = 1.5f;
    f = f * 3.0f - 0.25f;
    out << (int)(f * 100.0f) << " " << (f < 5.0f) << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_char_short", area: LANG, title: "char and short conversions", status: "limitation",
        note: "compiles but prints wrong results",
        code: c`#include "tout.h"
int main() {
    char c = (char)200;
    unsigned char uc = (unsigned char)300;
    short s = (short)70000;
    int sum = c + uc;
    out << (int)c << " " << (int)uc << " " << (int)s << " " << sum << "\n";
    return 0;
}
`,
    }),

    // ---------------------------------------------------------------- Language
    cpp({
        id: "cpp_namespaces", area: LANG, title: "Namespaces: nested, anonymous, using, aliases", status: "limitation",
        note: "not parsed yet (expected '{')",
        code: c`#include "tout.h"
namespace { int hidden = 1; }
namespace outer { int v = 10; namespace inner { int v = 20; int get() { return v + outer::v; } } }
namespace alias = outer::inner;
namespace ext { int f() { return 1; } }
namespace ext { int g() { return f() + 1; } }
int main() {
    using outer::v;
    using namespace ext;
    out << hidden << " " << v << " " << alias::get() << " " << g() << " " << ::outer::inner::v << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_nested_namespace_def", area: LANG, title: "Nested namespace definitions (namespace a::b, C++17)", status: "limitation",
        note: "not parsed yet (expected '{')",
        code: c`#include "tout.h"
namespace a::b { int deep = 5; }
int main() { out << a::b::deep << "\n"; return 0; }
`,
    }),
    cpp({
        id: "cpp_inline_namespace", area: LANG, title: "Inline namespaces", status: "limitation",
        note: "not parsed yet (expected ';')",
        code: c`#include "tout.h"
namespace lib { inline namespace v2 { int ver() { return 2; } } namespace v1 { int ver() { return 1; } } }
int main() { out << lib::ver() << " " << lib::v1::ver() << " " << lib::v2::ver() << "\n"; return 0; }
`,
    }),
    cpp({
        id: "cpp_references", area: LANG, title: "Lvalue/rvalue references, lifetime extension", status: "limitation",
        note: "not parsed yet (expected ';')",
        code: c`#include "tout.h"
struct T { int v; T(int x) : v(x) {} ~T() { out << "~T" << v << " "; } };
static int &pick(int &a, int &b, bool first) { return first ? a : b; }
static int take(int &&r) { r += 1; return r; }
static int take(const int &r) { return r * 100; }
struct Holder { int &ref; };
int main() {
    int a = 1, b = 2;
    pick(a, b, false) = 50;
    int c = 7;
    const T &tmp = T(9);
    int arr[3] = { 1, 2, 3 };
    int (&ra)[3] = arr;
    Holder h{ a };
    h.ref = 11;
    out << a << " " << b << " " << take(5) << " " << take(c) << " " << tmp.v << " " << (unsigned long)sizeof ra << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_classes", area: LANG, title: "Access control, static/const/mutable members, friends, nested types", status: "limitation",
        note: "not parsed yet (expected ';' after member)",
        code: c`#include "tout.h"
class Account {
    int balance_ = 0;
    mutable int reads_ = 0;
    static int count_;
    friend int peek(const Account &a);
    friend class Auditor;
public:
    static const int LIMIT = 1000;
    struct Entry { int amount; };
    Account() { ++count_; }
    void deposit(Entry e) { balance_ += e.amount; }
    int balance() const { ++reads_; return balance_; }
    int reads() const { return reads_; }
    static int count() { return count_; }
};
int Account::count_ = 0;
int peek(const Account &a) { return a.balance_; }
class Auditor { public: int check(const Account &a) { return a.balance_ * 2; } };
int main() {
    Account a, b;
    a.deposit(Account::Entry{ 40 });
    a.deposit({ 2 });
    a.balance(); a.balance();
    int bal = a.balance();
    out << bal << " " << a.reads() << " " << Account::count() << " " << peek(a) << " " << Auditor().check(a) << " " << Account::LIMIT << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_constructors", area: LANG, title: "Default, copy, move, converting, explicit, delegating constructors", status: "limitation",
        note: "not parsed yet (expected ';' after member)",
        code: c`#include "tout.h"
struct V {
    int x = 1, y = 2;
    V() = default;
    V(int a) : V(a, a) {}
    V(int a, int b) : x(a), y(b) {}
    explicit V(double d) : x((int)d), y(-1) {}
    V(const V &o) : x(o.x + 100), y(o.y) {}
    V(V &&o) : x(o.x + 1000), y(o.y) { o.x = 0; }
};
static int sum(V v) { return v.x + v.y; }
struct Order { int a, b; Order(int s) : b(s), a(b + 1) {} };
int main() {
    V d;
    V c = 7;
    V e(2.9);
    V f(d);
    V g(static_cast<V &&>(c));
    out << d.x << " " << d.y << " | " << e.x << " " << e.y << " | " << f.x << " " << g.x << " | " << c.x << " | " << sum(5) << " " << sum(V(3, 4)) << "\n";
    Order o(5);
    out << o.b << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_destructor_order", area: LANG, title: "Destructors at every scope exit (return, break, continue, goto)", status: "limitation",
        note: "not parsed yet (expected ';')",
        code: c`#include "tout.h"
struct G { int id; G(int i) : id(i) { out << "+" << id << " "; } ~G() { out << "-" << id << " "; } };
static int early(int x) { G a(1); if (x) { G b(2); return 5; } G c(3); return 6; }
static void loops() {
    for (int i = 0; i < 3; i++) { G l(10 + i); if (i == 0) continue; if (i == 2) break; G m(20); }
}
static void jump() { int n = 0; again: { G j(30 + n); if (++n < 2) goto again; } }
struct Member { G m1{ 40 }; G m2{ 41 }; };
struct Base { G b{ 50 }; ~Base() { out << "~Base "; } };
struct Derived : Base { G d{ 51 }; ~Derived() { out << "~Derived "; } };
int main() {
    early(1); out << "\n";
    early(0); out << "\n";
    loops(); out << "\n";
    jump(); out << "\n";
    { Member m; } out << "\n";
    { Derived d; } out << "\n";
    { G arr[3] = { 60, 61, 62 }; } out << "\n";
    int r = (G(70), 71);
    out << r << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_overload_resolution", area: LANG, title: "Overload resolution and implicit conversions", status: "limitation",
        note: "not parsed yet (expected ')')",
        code: c`#include "tout.h"
static const char *f(int) { return "int"; }
static const char *f(long) { return "long"; }
static const char *f(double) { return "double"; }
static const char *f(const char *) { return "cstr"; }
static const char *f(void *) { return "voidp"; }
static const char *g(long) { return "g-long"; }
static const char *g(double) { return "g-double"; }
static const char *h(int, double = 1.0) { return "h2"; }
struct Num { int v; operator int() const { return v; } };
struct S { const char *c() { return "nonconst"; } const char *c() const { return "const"; } };
int main() {
    char ch = 'a';
    short sh = 1;
    float fl = 1.0f;
    const S cs{};
    S s;
    int x = 0;
    out << f(ch) << " " << f(sh) << " " << f(fl) << " " << f(3L) << " " << f("s") << " " << f(&x) << "\n";
    out << g(1.5f) << " " << g(2L) << " " << h(1) << " " << f(Num{ 4 }) << "\n";
    out << s.c() << " " << cs.c() << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_ref_qualifiers", area: LANG, title: "Ref-qualified member functions (& and &&)", status: "limitation",
        note: "not parsed yet (expected ';')",
        code: c`#include "tout.h"
struct S { const char *m() & { return "lvalue"; } const char *m() && { return "rvalue"; } };
int main() { S s; out << s.m() << " " << S().m() << "\n"; return 0; }
`,
    }),
    cpp({
        id: "cpp_operator_overloading", area: LANG, title: "Operator overloading (arithmetic, compare, [], (), ++, conversion)", status: "limitation",
        note: "not parsed yet (expected expression)",
        code: c`#include "tout.h"
struct V2 {
    int x, y;
    V2 operator+(const V2 &o) const { return { x + o.x, y + o.y }; }
    V2 operator-() const { return { -x, -y }; }
    V2 &operator+=(const V2 &o) { x += o.x; y += o.y; return *this; }
    bool operator==(const V2 &o) const { return x == o.x && y == o.y; }
    bool operator!=(const V2 &o) const { return !(*this == o); }
    bool operator<(const V2 &o) const { return x < o.x || (x == o.x && y < o.y); }
    int &operator[](int i) { return i ? y : x; }
    V2 &operator++() { ++x; return *this; }
    V2 operator++(int) { V2 t = *this; ++y; return t; }
    explicit operator bool() const { return x || y; }
};
static V2 operator*(int k, const V2 &v) { return { k * v.x, k * v.y }; }
struct Adder { int base; int operator()(int a, int b = 0) const { return base + a + b; } };
int main() {
    V2 a{ 1, 2 }, b{ 3, 4 };
    V2 c = a + b;
    c += a;
    V2 d = -c;
    V2 old = c++;
    ++c;
    c[1] = 40;
    Adder add{ 100 };
    out << c.x << " " << c.y << " " << d.x << " " << old.y << " " << (a == b) << " " << (a != b) << "\n";
    out << (a < b) << " " << (2 * b).y << " " << add(1) << " " << add(1, 2) << " " << (bool)V2{ 0, 0 } << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_adl", area: LANG, title: "Argument-dependent lookup", status: "limitation",
        note: "not parsed yet (expected expression)",
        code: c`#include "tout.h"
namespace geo {
    struct P { int x; };
    int norm(P p) { return p.x * p.x; }
    P operator+(P a, P b) { return { a.x + b.x }; }
    void swap(P &a, P &b) { int t = a.x; a.x = b.x; b.x = t; out << "geo::swap "; }
}
int main() {
    geo::P a{ 3 }, b{ 4 };
    swap(a, b);
    out << norm(a) << " " << (a + b).x << " " << a.x << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_special_members", area: LANG, title: "Implicit, defaulted and deleted special members", status: "limitation",
        note: "not parsed yet (expected ';')",
        code: c`#include "tout.h"
struct Tracker {
    static int copies, moves;
    int v;
    Tracker(int x = 0) : v(x) {}
    Tracker(const Tracker &o) : v(o.v) { ++copies; }
    Tracker(Tracker &&o) : v(o.v) { ++moves; }
    Tracker &operator=(const Tracker &o) { v = o.v; ++copies; return *this; }
    Tracker &operator=(Tracker &&o) { v = o.v; ++moves; return *this; }
};
int Tracker::copies = 0, Tracker::moves = 0;
struct Wrap { Tracker a; Tracker b; };
struct NoCopy { NoCopy() = default; NoCopy(const NoCopy &) = delete; NoCopy(NoCopy &&) = default; int v = 3; };
struct WithDtor { Tracker t; ~WithDtor() {} };
static Tracker make() { return Tracker(5); }
int main() {
    Wrap w1{ Tracker(1), Tracker(2) };
    Wrap w2 = w1;
    Wrap w3 = static_cast<Wrap &&>(w1);
    w2 = w3;
    w3 = static_cast<Wrap &&>(w2);
    out << Tracker::copies << " " << Tracker::moves << " | ";
    Tracker::copies = Tracker::moves = 0;
    Tracker t = make();
    WithDtor d1;
    WithDtor d2 = static_cast<WithDtor &&>(d1);
    NoCopy n1;
    NoCopy n2 = static_cast<NoCopy &&>(n1);
    out << Tracker::copies << " " << Tracker::moves << " " << t.v << " " << n2.v << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_inheritance_virtual", area: LANG, title: "Single inheritance, virtual, pure virtual, override, final", status: "limitation",
        note: "not parsed yet (expected ';' after member)",
        code: c`#include "tout.h"
struct Shape {
    const char *name;
    Shape(const char *n) : name(n) { out << "ctor:" << who() << " "; }
    virtual ~Shape() { out << "~Shape "; }
    virtual int area() const = 0;
    virtual const char *who() const { return "shape"; }
    int twice() const { return 2 * area(); }
protected:
    int scale = 1;
};
struct Rect : Shape {
    int w, h;
    Rect(int a, int b) : Shape("rect"), w(a), h(b) { scale = 3; }
    ~Rect() override { out << "~Rect "; }
    int area() const override { return w * h * scale; }
    const char *who() const override { return "rect"; }
};
struct Square final : Rect {
    Square(int s) : Rect(s, s) {}
    const char *who() const final { return Rect::who(); }
};
static int area_of(const Shape &s) { return s.area(); }
int main() {
    Shape *s = new Square(2);
    Rect r(1, 5);
    out << "\n" << s->area() << " " << s->twice() << " " << s->who() << " " << r.Shape::who() << " " << area_of(r) << "\n";
    delete s;
    out << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_covariant_return", area: LANG, title: "Covariant virtual return types", status: "limitation",
        note: "compiled program crashes at run time",
        code: c`#include "tout.h"
struct B { virtual B *clone() const { return new B(*this); } virtual int id() const { return 1; } virtual ~B() {} };
struct D : B { D *clone() const override { return new D(*this); } int id() const override { return 2; } };
int main() { D d; B *b = &d; B *c = b->clone(); D *dd = d.clone(); out << c->id() << " " << dd->id() << "\n"; delete c; delete dd; return 0; }
`,
    }),
    cpp({
        id: "cpp_function_templates", area: LANG, title: "Function templates: deduction, explicit args, overloads, non-type params", status: "limitation",
        note: "not parsed yet (expected ')')",
        code: c`#include "tout.h"
template <typename T> T maxv(T a, T b) { return a > b ? a : b; }
template <int N> int times(int x) { return N * x; }
template <typename T, int N> int len(T (&)[N]) { return N; }
template <typename T> const char *kind(T) { return "template"; }
const char *kind(int) { return "int-overload"; }
template <unsigned N> struct Fact { static const unsigned value = N * Fact<N - 1>::value; };
template <> struct Fact<0> { static const unsigned value = 1; };
template <typename T = int> T zero() { return T(); }
int main() {
    double arr[7];
    out << maxv(3, 9) << " " << maxv<double>(2, 2.5) << " " << times<4>(5) << " " << len(arr) << "\n";
    out << kind(1) << " " << kind(1.0) << " " << Fact<10>::value << " " << zero() << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_trailing_decltype_template", area: LANG, title: "Template with trailing decltype return type", status: "limitation",
        note: "not parsed yet (expected ';')",
        code: c`#include "tout.h"
template <typename T, typename U> auto addv(T a, U b) -> decltype(a + b) { return a + b; }
int main() { out << addv(1, 0.5) << " " << addv(2, 3) << "\n"; return 0; }
`,
    }),
    cpp({
        id: "cpp_class_templates", area: LANG, title: "Class templates, member templates, explicit and partial specialization", status: "limitation",
        note: "not parsed yet (expected expression)",
        code: c`#include "tout.h"
template <typename T, int N = 4> struct Buf {
    T data[N];
    int size() const { return N; }
    template <typename U> U sum_as() const { U s = 0; for (int i = 0; i < N; i++) s += (U)data[i]; return s; }
    static int instances;
};
template <typename T, int N> int Buf<T, N>::instances = 0;
template <typename T> struct Kind { static const char *name() { return "T"; } };
template <typename T> struct Kind<T *> { static const char *name() { return "T*"; } };
template <> struct Kind<bool> { static const char *name() { return "bool"; } };
template <typename T> struct Outer { struct Inner { T v; }; typename Outer<T>::Inner make(T x) { return Inner{ x }; } };
int main() {
    Buf<double> b{ { 1.5, 2.5, 3.0, 4.0 } };
    Buf<int, 2>::instances = 3;
    out << b.size() << " " << b.sum_as<int>() << " " << b.sum_as<double>() << " " << Buf<int, 2>::instances << "\n";
    out << Kind<int>::name() << " " << Kind<char *>::name() << " " << Kind<bool>::name() << " " << Outer<int>().make(8).v << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_variadic_templates", area: LANG, title: "Variadic templates and fold expressions", status: "limitation",
        note: "not parsed yet (expected declaration)",
        code: c`#include "tout.h"
template <typename... Ts> int count(Ts...) { return (int)sizeof...(Ts); }
template <typename... Ts> int sum(Ts... xs) { return (xs + ... + 0); }
static int total() { return 0; }
template <typename T, typename... R> int total(T first, R... rest) { return first + total(rest...); }
int main() { out << count(1, 'a', 2.0) << " " << sum(1, 2, 3, 4) << " " << total(5, 6, 7) << "\n"; return 0; }
`,
    }),
    cpp({
        id: "cpp_template_template_params", area: LANG, title: "Template template parameters", status: "limitation",
        note: "not parsed yet (expected ';')",
        code: c`#include "tout.h"
template <typename T> struct Box { T v; };
template <template <typename> class C, typename T> struct Use { C<T> c; };
int main() { Use<Box, int> u{ { 9 } }; out << u.c.v << "\n"; return 0; }
`,
    }),
    cpp({
        id: "cpp_auto_decltype", area: LANG, title: "auto, decltype, trailing return types", status: "limitation",
        note: "not parsed yet (expected ';')",
        code: c`#include "tout.h"
static auto half(int x) { return x / 2.0; }
static auto mk() -> int { return 4; }
int main() {
    auto i = 3;
    auto d = half(5);
    const auto &r = i;
    decltype(i) j = 8;
    decltype((i)) ri = i;
    ri = 30;
    int arr[] = { 1, 2, 3 };
    for (auto &x : arr) x *= 2;
    auto *p = &arr[1];
    out << i << " " << d << " " << r << " " << j << " " << mk() << " " << *p << " " << (unsigned long)sizeof(decltype(d)) << " " << arr[2] << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_lambdas", area: LANG, title: "Lambdas: captures by value/reference, mutable, returned, passed to templates", status: "limitation",
        note: "not parsed yet (expected ')')",
        code: c`#include "tout.h"
template <typename F> int apply3(F f) { return f(1) + f(2) + f(3); }
static auto make_adder(int n) { return [n](int x) { return x + n; }; }
int main() {
    int base = 10, hits = 0;
    auto byval = [base](int x) { return x * base; };
    auto byref = [&hits](int x) { hits += x; return hits; };
    auto all_val = [=]() { return base + hits; };
    auto all_ref = [&]() { base++; };
    base = 20;
    byref(5);
    all_ref();
    int via_template = apply3([&](int v) { return v * base; });
    out << byval(2) << " " << hits << " " << all_val() << " " << base << " " << via_template << " " << make_adder(7)(1) << "\n";
    out << [](int a, int b) { return a - b; }(9, 4) << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_lambda_init_capture_mutable", area: LANG, title: "Lambda init-captures and mutable lambdas", status: "limitation",
        note: "not parsed yet (expected ']')",
        code: c`#include "tout.h"
int main() { auto counter = [n = 0]() mutable { return ++n; }; counter(); out << counter() << "\n"; return 0; }
`,
    }),
    cpp({
        id: "cpp_generic_lambdas", area: LANG, title: "Generic lambdas (auto parameters)", status: "limitation",
        note: "compiles to invalid WebAssembly (type mismatch in generated code)",
        code: c`#include "tout.h"
int main() { auto twice = [](auto x) { return x + x; }; out << twice(4) << " " << twice(1.25) << "\n"; return 0; }
`,
    }),
    cpp({
        id: "cpp_constexpr_static_assert", area: LANG, title: "constexpr functions and variables, static_assert", status: "limitation",
        note: "not parsed yet (expected declaration)",
        code: c`#include "tout.h"
constexpr int fib(int n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
constexpr int SIZE = fib(10);
static_assert(SIZE == 55, "fib");
struct P { int x, y; constexpr P(int a, int b) : x(a), y(b) {} constexpr int sum() const { return x + y; } };
constexpr P origin(1, 2);
int main() {
    int arr[SIZE];
    static_assert(sizeof(arr) == 55 * sizeof(int), "size");
    constexpr int s = origin.sum();
    out << SIZE << " " << (unsigned long)(sizeof arr / sizeof arr[0]) << " " << s << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_if_constexpr", area: LANG, title: "if constexpr (C++17)", status: "limitation",
        note: "not parsed yet (expected '(')",
        code: c`#include "tout.h"
template <typename T> int describe(T v) { if constexpr (sizeof(T) == 8) return 64; else return (int)v; }
int main() { out << describe(7) << " " << describe(7.0) << "\n"; return 0; }
`,
    }),
    cpp({
        id: "cpp_enum_class", area: LANG, title: "enum class, underlying types, switch on scoped enums", status: "limitation",
        note: "not parsed yet (expected ';')",
        code: c`#include "tout.h"
enum class Color : unsigned char { Red = 1, Green, Blue = 200 };
enum class Big : long long { Huge = 1LL << 40 };
enum Plain { A, B };
static const char *name(Color c) { switch (c) { case Color::Red: return "red"; case Color::Green: return "green"; default: return "other"; } }
int main() {
    Color c = Color::Green;
    out << name(c) << " " << name(Color::Blue) << " " << (int)Color::Blue << " " << (unsigned long)sizeof(Color) << " " << (unsigned long)sizeof(Big) << " " << (long long)Big::Huge << " " << (int)B << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_initialization", area: LANG, title: "Uniform and aggregate initialization, initializer_list, default member init", status: "limitation",
        note: "not parsed yet (expected ';' after member)",
        code: c`#include "tout.h"
#include <initializer_list>
struct Agg { int a; double b; int c[3]; };
struct WithInit { int x = 4; int y{ 5 }; int z; };
struct Sum { int total = 0; Sum(std::initializer_list<int> xs) { for (int v : xs) total += v; } };
int main() {
    Agg g{ 1, 2.5, { 7, 8 } };
    WithInit w{};
    int zero{};
    int arr[]{ 3, 4, 5 };
    Sum s{ 1, 2, 3, 4 };
    std::initializer_list<int> il = { 9, 8 };
    double *pd = new double{ 1.5 };
    out << g.a << " " << g.b << " " << g.c[1] << " " << g.c[2] << " | " << w.x << " " << w.y << " " << w.z << " | " << zero << " "
        << (unsigned long)(sizeof arr / sizeof arr[0]) << " " << s.total << " " << (unsigned long)il.size() << " " << *pd << "\n";
    delete pd;
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_structured_bindings", area: LANG, title: "Structured bindings (C++17)", status: "limitation",
        note: "not parsed yet (expected ']')",
        code: c`#include "tout.h"
struct P { int x; double y; };
int main() {
    P p{ 3, 1.5 };
    auto [a, b] = p;
    int arr[2] = { 7, 8 };
    auto &[r0, r1] = arr;
    r1 = 80;
    out << a << " " << b << " " << r0 << " " << arr[1] << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_new_delete", area: LANG, title: "new/delete, new[]/delete[], placement new", status: "limitation",
        note: "not parsed yet (expected '{')",
        code: c`#include "tout.h"
#include <new>
struct C { int v; C() : v(7) { out << "C "; } C(int x) : v(x) { out << "C" << x << " "; } ~C() { out << "~C" << v << " "; } };
int main() {
    C *one = new C(1);
    C *many = new C[3];
    many[1].v = 9;
    delete one;
    delete[] many;
    alignas(C) unsigned char storage[sizeof(C)];
    C *placed = new (storage) C(4);
    placed->~C();
    int *ints = new int[5]();
    out << "\n" << ints[0] + ints[4] << "\n";
    delete[] ints;
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_casts", area: LANG, title: "static_cast, const_cast, reinterpret_cast, functional casts", status: "limitation",
        note: "not parsed yet (expected ';' after member)",
        code: c`#include "tout.h"
struct B { int b = 1; };
struct D : B { int d = 2; };
int main() {
    D d;
    B *bp = static_cast<B *>(&d);
    D *dp = static_cast<D *>(bp);
    const int ci = 5;
    int *mp = const_cast<int *>(&ci);
    float f = 1.0f;
    unsigned bits = *reinterpret_cast<unsigned *>(&f);
    unsigned long addr = reinterpret_cast<unsigned long>(dp);
    out << dp->d << " " << *mp << " " << bits << " " << (addr == (unsigned long)&d) << " " << int(3.9) << " " << static_cast<int>(-2.5) << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_extern_c", area: LANG, title: "extern \"C\" declarations and blocks", status: "supported",
        code: c`#include "tout.h"
extern "C" {
    int c_add(int a, int b);
    static int c_helper(int x) { return x * 3; }
}
extern "C" int c_add(int a, int b) { return a + b + c_helper(1); }
int main() { out << c_add(2, 4) << "\n"; return 0; }
`,
    }),
    cpp({
        id: "cpp_member_pointers", area: LANG, title: "Pointers to members (.* and ->*)", status: "limitation",
        note: "not parsed yet (expected ';' after member)",
        code: c`#include "tout.h"
struct S { int a = 1, b = 2; int twice(int x) const { return 2 * x + a; } };
int main() {
    S s;
    S *p = &s;
    int S::*pm = &S::b;
    int (S::*pf)(int) const = &S::twice;
    s.*pm = 20;
    out << s.b << " " << (s.*pf)(5) << " " << (p->*pf)(1) + p->*pm << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_static_init", area: LANG, title: "Global constructors and static local objects", status: "limitation",
        note: "not parsed yet (expected ')')",
        code: c`#include "tout.h"
struct Reg { int v; Reg(int x) : v(x * 2) {} };
static Reg g_reg(21);
static int calls = 0;
static int &counter() { static int c = (++calls, 100); return c; }
int main() { counter()++; counter()++; out << g_reg.v << " " << counter() << " " << calls << "\n"; return 0; }
`,
    }),
    cpp({
        id: "cpp_literals", area: LANG, title: "C++ literals: raw strings, char types, digit separators", status: "limitation",
        note: "not parsed yet (unterminated string literal)",
        code: c`#include "tout.h"
int main() {
    const char *raw = R"(a\n"b")";
    const char *delim = R"xy(paren)"here)xy";
    out << raw << " " << delim << " " << (unsigned long)sizeof(char16_t) << " " << (unsigned long)sizeof(wchar_t) << " " << 1'000 << " " << 0b101 << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "cpp_local_classes_this_capture", area: LANG, title: "Local classes and capturing this", status: "limitation",
        note: "not parsed yet (expected ';' after member)",
        code: c`#include "tout.h"
struct Outer {
    int v = 5;
    int run() { auto f = [this]() { return v * 2; }; struct Local { int get() { return 3; } }; return f() + Local().get(); }
};
int main() { out << Outer().run() << "\n"; return 0; }
`,
    }),

    // ---------------------------------------------------------------- Standard library
    cpp({
        id: "lib_vector", area: LIB, title: "std::vector", status: "limitation",
        note: "not parsed yet (expected ')')",
        code: c`#include "tout.h"
#include <vector>
int main() {
    std::vector<int> v = { 5, 1, 4 };
    v.push_back(9);
    v.emplace_back(2);
    v.insert(v.begin() + 1, 7);
    v.erase(v.begin() + 2);
    v.reserve(100);
    std::vector<int> w(3, 6);
    w.resize(5);
    std::vector<std::vector<int>> grid(2, std::vector<int>(3, 1));
    grid[1][2] = 8;
    int s = 0;
    for (auto it = v.begin(); it != v.end(); ++it) s += *it;
    out << (unsigned long)v.size() << " " << v.front() << " " << v.back() << " " << v[1] << " " << s << " " << (v.capacity() >= 100) << "\n";
    out << (unsigned long)w.size() << " " << w[2] << " " << w[4] << " " << grid[1][2] << " " << v.empty() << "\n";
    v.pop_back();
    v.clear();
    std::vector<int> copy = w;
    copy[0] = 0;
    out << (unsigned long)v.size() << " " << w[0] << " " << copy[0] << " " << (w == std::vector<int>{ 6, 6, 6, 0, 0 }) << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_vector_basic", area: LIB, title: "std::vector basics (push_back, size, [], range-for)", status: "limitation",
        note: "compiles but prints wrong results",
        code: c`#include "tout.h"
#include <vector>
int main() { std::vector<int> v; for (int i = 1; i <= 4; i++) v.push_back(i * i); int s = 0; for (int x : v) s += x; out << (unsigned long)v.size() << " " << v[3] << " " << s << "\n"; return 0; }
`,
    }),
    cpp({
        id: "lib_string", area: LIB, title: "std::string", status: "limitation",
        note: "not parsed yet (expected ')')",
        code: c`#include "tout.h"
#include <string>
int main() {
    std::string s = "hello";
    s += " world";
    s.append("!");
    std::string t = s.substr(6, 5);
    std::string u = s;
    u.replace(0, 5, "HELLO");
    u.insert(0, ">");
    u.erase(1, 1);
    out << s.c_str() << "|" << t.c_str() << "|" << u.c_str() << "|" << (unsigned long)s.size() << "\n";
    out << (unsigned long)s.find("o") << " " << (unsigned long)s.rfind("o") << " " << (s.find("zz") == std::string::npos) << "\n";
    out << (t == "world") << " " << (std::string("abc") < std::string("abd")) << " " << s.compare(0, 5, "hello") << " " << s.empty() << "\n";
    out << std::to_string(42).c_str() << " " << std::stoi("-17") << " " << std::stod("2.5") << " " << std::stol("123456") << "\n";
    out << std::to_string(3.5).c_str() << " " << s[0] << " " << s.back() << " " << (unsigned long)std::string(3, 'z').size() << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_string_basic", area: LIB, title: "std::string basics (+, size, [], ==, c_str)", status: "limitation",
        note: "compiles but prints wrong results",
        code: c`#include "tout.h"
#include <string>
int main() { std::string a = "hi"; std::string b = a + " there"; out << b.c_str() << " " << (unsigned long)b.size() << " " << b[1] << " " << (a == "hi") << "\n"; return 0; }
`,
    }),
    cpp({
        id: "lib_array", area: LIB, title: "std::array", status: "limitation",
        note: "compiled program crashes at run time",
        code: c`#include "tout.h"
#include <array>
int main() {
    std::array<int, 5> a = { 1, 2, 3, 4, 5 };
    a.fill(2);
    a[0] = 10;
    std::array<int, 5> b = a;
    int s = 0;
    for (int v : a) s += v;
    out << (unsigned long)a.size() << " " << s << " " << a.front() << " " << (a == b) << " " << a.at(4) << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_span", area: LIB, title: "std::span (C++20, offered in C++17 mode)", status: "limitation",
        note: "compiles but prints wrong results",
        std: "c++20",
        note: "the Clang reference builds this test with -std=c++20",
        code: c`#include "tout.h"
#include <span>
static int sum(std::span<const int> s) { int t = 0; for (int v : s) t += v; return t; }
int main() {
    int raw[3] = { 7, 8, 9 };
    std::span<int> sp(raw);
    out << sum(sp) << " " << sum(sp.subspan(1)) << " " << (unsigned long)sp.size() << " " << sp[2] << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_algorithm", area: LIB, title: "<algorithm>", status: "limitation",
        note: "compiled program crashes at run time",
        code: c`#include "tout.h"
#include <vector>
#include <algorithm>
#include <iterator>
static void show(const std::vector<int> &v) { for (int x : v) out << x << " "; out << "| "; }
int main() {
    std::vector<int> v = { 5, 3, 8, 1, 9, 3, 7 };
    std::sort(v.begin(), v.end());
    show(v);
    std::sort(v.begin(), v.end(), [](int a, int b) { return a > b; });
    show(v);
    std::stable_sort(v.begin(), v.end());
    out << std::binary_search(v.begin(), v.end(), 8) << " " << (int)(std::lower_bound(v.begin(), v.end(), 3) - v.begin()) << " " << (int)(std::upper_bound(v.begin(), v.end(), 3) - v.begin()) << " ";
    out << (int)std::count(v.begin(), v.end(), 3) << " " << (int)std::count_if(v.begin(), v.end(), [](int x) { return x > 4; }) << " " << *std::max_element(v.begin(), v.end()) << " " << *std::min_element(v.begin(), v.end()) << "\n";
    auto it = std::find(v.begin(), v.end(), 8);
    auto it2 = std::find_if(v.begin(), v.end(), [](int x) { return x % 2 == 0; });
    out << (int)(it - v.begin()) << " " << *it2 << " " << std::min(4, 2) << " " << std::max(4, 2) << "\n";
    std::reverse(v.begin(), v.end());
    show(v);
    v.erase(std::unique(v.begin(), v.end()), v.end());
    show(v);
    v.erase(std::remove_if(v.begin(), v.end(), [](int x) { return x < 4; }), v.end());
    show(v);
    std::vector<int> outv(v.size());
    std::transform(v.begin(), v.end(), outv.begin(), [](int x) { return x * 10; });
    show(outv);
    std::rotate(outv.begin(), outv.begin() + 1, outv.end());
    show(outv);
    std::vector<int> p = { 1, 2, 3 };
    std::next_permutation(p.begin(), p.end());
    show(p);
    std::fill(p.begin(), p.end(), 4);
    std::swap(p[0], outv[0]);
    out << std::all_of(p.begin(), p.end(), [](int x) { return x > 0; }) << " " << std::any_of(p.begin(), p.end(), [](int x) { return x > 50; }) << " " << std::none_of(p.begin(), p.end(), [](int x) { return x < 0; }) << " " << p[0] << "\n";
    std::vector<int> cp;
    std::copy(p.begin(), p.end(), std::back_inserter(cp));
    out << (unsigned long)cp.size() << " " << std::equal(p.begin(), p.end(), cp.begin()) << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_sort_comparator", area: LIB, title: "std::sort with a lambda comparator", status: "limitation",
        note: "compiled program crashes at run time",
        code: c`#include "tout.h"
#include <vector>
#include <algorithm>
int main() { std::vector<int> v = { 4, 1, 3, 2 }; std::sort(v.begin(), v.end(), [](int a, int b) { return a > b; }); for (int x : v) out << x << " "; out << "\n"; return 0; }
`,
    }),
    cpp({
        id: "lib_utility", area: LIB, title: "<utility>: pair, make_pair, swap, move, forward, exchange", status: "limitation",
        note: "not parsed yet (expected declaration)",
        code: c`#include "tout.h"
#include <utility>
#include <string>
int main() {
    std::pair<int, std::string> p(1, "one");
    auto q = std::make_pair(2.5, 'c');
    std::pair<int, std::string> r = p;
    r.first = 9;
    int a = 1, b = 2;
    std::swap(a, b);
    std::string s = "moved";
    std::string t = std::move(s);
    int old = std::exchange(a, 50);
    out << p.first << " " << p.second.c_str() << " " << q.first << " " << q.second << " " << r.first << " " << a << " " << b << " " << t.c_str() << " " << old << " " << (p < r) << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_memory", area: LIB, title: "<memory>: unique_ptr, shared_ptr, weak_ptr", status: "limitation",
        note: "not parsed yet (expected ';' after member)",
        code: c`#include "tout.h"
#include <memory>
struct N { int v; N(int x) : v(x) {} ~N() { out << "~N" << v << " "; } };
int main() {
    auto u = std::make_unique<N>(1);
    std::unique_ptr<N> u2 = std::move(u);
    out << (u == nullptr) << " " << u2->v << " ";
    u2.reset(new N(2));
    N *raw = u2.release();
    delete raw;
    std::unique_ptr<int[]> arr(new int[3]{ 4, 5, 6 });
    auto s = std::make_shared<N>(3);
    std::shared_ptr<N> s2 = s;
    std::weak_ptr<N> w = s;
    out << arr[2] << " " << s.use_count() << " " << w.expired() << " ";
    s.reset();
    s2.reset();
    out << w.expired() << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_unique_ptr_deleter", area: LIB, title: "unique_ptr with a custom deleter", status: "limitation",
        note: "compiles but prints wrong results",
        code: c`#include "tout.h"
#include <memory>
struct Closer { void operator()(int *p) const { out << "closing " << *p << "\n"; delete p; } };
int main() { { std::unique_ptr<int, Closer> p(new int(7)); } return 0; }
`,
    }),
    cpp({
        id: "lib_iterator", area: LIB, title: "<iterator>: back_inserter, distance, advance, next, prev, reverse iterators", status: "limitation",
        note: "compiled program crashes at run time",
        code: c`#include "tout.h"
#include <vector>
#include <iterator>
int main() {
    std::vector<int> v = { 1, 2, 3, 4, 5 };
    auto it = v.begin();
    std::advance(it, 2);
    std::vector<int> o;
    auto bi = std::back_inserter(o);
    *bi = 7;
    out << *it << " " << (int)std::distance(v.begin(), v.end()) << " " << *std::next(it) << " " << *std::prev(it) << " " << o[0] << " ";
    for (auto r = v.rbegin(); r != v.rend(); ++r) out << *r;
    out << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_type_traits", area: LIB, title: "<type_traits>", status: "limitation",
        note: "not parsed yet (expected expression)",
        code: c`#include "tout.h"
#include <type_traits>
struct A {};
struct B : A {};
int main() {
    out << std::is_integral<int>::value << " " << std::is_floating_point<float>::value << " " << std::is_same<int, long>::value << " "
        << std::is_pointer<int *>::value << " " << std::is_const<const int>::value << " " << std::is_base_of<A, B>::value << "\n";
    out << std::is_same<std::remove_const<const int>::type, int>::value << " " << std::is_same<std::remove_reference_t<int &&>, int>::value << " "
        << std::is_same<std::conditional<true, int, double>::type, int>::value << " " << std::is_same_v<std::decay_t<int[3]>, int *> << "\n";
    out << std::is_class<A>::value << " " << std::is_signed<unsigned>::value << " " << std::is_trivially_copyable<A>::value << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_limits", area: LIB, title: "std::numeric_limits", status: "limitation",
        note: "not parsed yet (expected ')')",
        code: c`#include "tout.h"
#include <limits>
int main() {
    out << std::numeric_limits<int>::max() << " " << std::numeric_limits<int>::min() << " " << std::numeric_limits<unsigned>::max() << " " << std::numeric_limits<long long>::max() << "\n";
    out << (std::numeric_limits<double>::max() > 1e308) << " " << (std::numeric_limits<double>::lowest() < -1e308) << " " << (std::numeric_limits<double>::epsilon() == 0x1p-52) << " " << (std::numeric_limits<double>::infinity() > 1e308) << "\n";
    out << std::numeric_limits<double>::digits << " " << std::numeric_limits<char>::is_signed << " " << std::numeric_limits<unsigned char>::digits << " " << std::numeric_limits<float>::has_quiet_NaN << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_c_wrappers", area: LIB, title: "<cmath>, <cstdlib>, <cstring>, <cstdint>, <climits>, <cstddef>", status: "limitation",
        note: "compiles to invalid WebAssembly (type mismatch in generated code)",
        code: c`#include "tout.h"
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <climits>
#include <cstddef>
int main() {
    std::int32_t a = -5;
    std::size_t n = std::strlen("four");
    out << std::sqrt(16.0) << " " << std::pow(2.0, 10) << " " << std::fabs(-2.5) << " " << std::abs(a) << " " << std::abs(-7L) << " " << (unsigned long)n << " " << INT_MAX << "\n";
    out << std::floor(-1.5) << " " << std::abs(-1.25) << " " << std::atoi("12") << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_cstdio", area: LIB, title: "<cstdio> (std::printf)", status: "limitation",
        note: "header not provided",
        code: c`#include <cstdio>
int main() { std::printf("%d\n", 5); return 0; }
`,
    }),
    cpp({
        id: "lib_map", area: LIB, title: "std::map", status: "limitation",
        note: "not parsed yet (expected expression)",
        code: c`#include "tout.h"
#include <map>
#include <string>
int main() {
    std::map<std::string, int> m;
    m["pear"] = 3;
    m["apple"] = 1;
    m["fig"] = 2;
    m["apple"] += 10;
    auto ins = m.insert({ "kiwi", 4 });
    auto dup = m.insert({ "kiwi", 99 });
    m.emplace("date", 5);
    m.erase("fig");
    for (const auto &kv : m) out << kv.first.c_str() << "=" << kv.second << " ";
    out << "| " << (unsigned long)m.size() << " " << (unsigned long)m.count("fig") << " " << ins.second << " " << dup.second << " " << m.at("kiwi") << "\n";
    auto it = m.find("pear");
    auto lb = m.lower_bound("e");
    out << it->first.c_str() << " " << (m.find("zzz") == m.end()) << " " << lb->first.c_str() << "\n";
    std::map<int, int> rev = { { 3, 30 }, { 1, 10 }, { 2, 20 } };
    for (auto r = rev.rbegin(); r != rev.rend(); ++r) out << r->second << " ";
    out << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_map_basic", area: LIB, title: "std::map basics (operator[], find, count, erase, iteration)", status: "limitation",
        note: "compiles but prints wrong results",
        code: c`#include "tout.h"
#include <map>
int main() {
    std::map<int, int> m;
    m[5] = 50;
    m[1] = 10;
    m[3] = 30;
    m.erase(5);
    for (auto &kv : m) out << kv.first << ":" << kv.second << " ";
    out << (unsigned long)m.size() << " " << (unsigned long)m.count(3) << " " << m.find(1)->second << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_set", area: LIB, title: "std::set", status: "limitation",
        note: "compiled program crashes at run time",
        code: c`#include "tout.h"
#include <set>
int main() {
    std::set<int> s = { 5, 1, 3, 1 };
    s.insert(4);
    s.erase(3);
    for (int x : s) out << x << " ";
    out << "| " << (unsigned long)s.size() << " " << (unsigned long)s.count(4) << " " << *s.begin() << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_multiset_multimap", area: LIB, title: "std::multiset and std::multimap", status: "limitation",
        note: "not parsed yet (expected expression)",
        code: c`#include "tout.h"
#include <set>
#include <map>
int main() {
    std::multiset<int> ms = { 2, 2, 1 };
    std::multimap<int, char> mm;
    mm.insert({ 1, 'a' });
    mm.insert({ 1, 'b' });
    out << (unsigned long)ms.count(2) << " " << (unsigned long)mm.count(1) << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_unordered", area: LIB, title: "std::unordered_map and std::unordered_set", status: "limitation",
        note: "compiled program crashes at run time",
        code: c`#include "tout.h"
#include <unordered_map>
#include <unordered_set>
#include <string>
#include <vector>
#include <algorithm>
int main() {
    std::unordered_map<std::string, int> m;
    const char *words[] = { "b", "a", "c", "a", "b", "a" };
    for (const char *w : words) m[w]++;
    std::vector<std::string> keys;
    for (auto &kv : m) keys.push_back(kv.first);
    std::sort(keys.begin(), keys.end());
    for (auto &k : keys) out << k.c_str() << "=" << m[k] << " ";
    std::unordered_set<int> s = { 4, 4, 9 };
    s.insert(16);
    s.erase(9);
    out << "| " << (unsigned long)m.size() << " " << (unsigned long)s.size() << " " << (unsigned long)s.count(16) << " " << (m.find("z") == m.end()) << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_deque", area: LIB, title: "std::deque", status: "limitation",
        note: "compiled program crashes at run time",
        code: c`#include "tout.h"
#include <deque>
int main() {
    std::deque<int> d = { 2, 3 };
    d.push_front(1);
    d.push_back(4);
    d.pop_front();
    out << d.front() << " " << d.back() << " " << (unsigned long)d.size() << " " << d[1] << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_list", area: LIB, title: "std::list and std::forward_list", status: "limitation",
        note: "compiles to invalid WebAssembly (type mismatch in generated code)",
        code: c`#include "tout.h"
#include <list>
#include <forward_list>
int main() {
    std::list<int> l = { 3, 1, 2 };
    l.push_front(9);
    l.sort();
    l.reverse();
    l.remove(2);
    for (int x : l) out << x << " ";
    std::forward_list<int> f = { 1, 2 };
    f.push_front(0);
    for (int x : f) out << "[" << x << "]";
    out << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_adaptors", area: LIB, title: "std::queue, std::stack, std::priority_queue (with comparator)", status: "limitation",
        note: "compiled program crashes at run time",
        code: c`#include "tout.h"
#include <queue>
#include <stack>
#include <vector>
#include <functional>
int main() {
    std::queue<int> q;
    std::stack<int> s;
    std::priority_queue<int> mx;
    std::priority_queue<int, std::vector<int>, std::greater<int>> mn;
    int vals[] = { 5, 1, 8, 3 };
    for (int v : vals) { q.push(v); s.push(v); mx.push(v); mn.push(v); }
    q.pop();
    s.pop();
    mx.pop();
    out << q.front() << " " << s.top() << " " << mx.top() << " " << mn.top() << " " << (unsigned long)q.size() << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_optional", area: LIB, title: "std::optional", status: "limitation",
        note: "compiled program crashes at run time",
        code: c`#include "tout.h"
#include <optional>
static std::optional<int> parse(int x) { if (x < 0) return std::nullopt; return x * 2; }
int main() {
    auto a = parse(4), b = parse(-1);
    std::optional<int> c;
    c.emplace(9);
    out << a.has_value() << " " << *a << " " << (bool)b << " " << b.value_or(-7) << " " << c.value() << " " << (a == 8) << "\n";
    c.reset();
    out << c.has_value() << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_variant", area: LIB, title: "std::variant and std::visit", status: "limitation",
        note: "not parsed yet (expected ')')",
        code: c`#include "tout.h"
#include <variant>
#include <string>
struct Visitor {
    void operator()(int i) const { out << "int:" << i << " "; }
    void operator()(double d) const { out << "double:" << d << " "; }
    void operator()(const std::string &s) const { out << "str:" << s.c_str() << " "; }
};
int main() {
    std::variant<int, double, std::string> v = 3;
    std::visit(Visitor{}, v);
    v = 2.5;
    std::visit(Visitor{}, v);
    v = std::string("hi");
    std::visit(Visitor{}, v);
    out << (unsigned long)v.index() << " " << std::holds_alternative<std::string>(v) << " " << std::get<std::string>(v).c_str() << " " << (std::get_if<int>(&v) == nullptr) << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_any", area: LIB, title: "std::any", status: "limitation",
        note: "not parsed yet (expected expression)",
        code: c`#include "tout.h"
#include <any>
int main() {
    std::any a = 5;
    int v = std::any_cast<int>(a);
    a = 2.5;
    double *d = std::any_cast<double>(&a);
    int *wrong = std::any_cast<int>(&a);
    out << v << " " << *d << " " << (wrong == nullptr) << " ";
    a.reset();
    out << a.has_value() << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_tuple", area: LIB, title: "std::tuple, std::get, std::tie, tuple_size", status: "limitation",
        note: "not parsed yet (expected expression)",
        code: c`#include "tout.h"
#include <tuple>
#include <string>
int main() {
    std::tuple<int, double, std::string> t(1, 2.5, "three");
    auto u = std::make_tuple(4, 'x');
    int a; char ch;
    std::tie(a, ch) = u;
    std::get<0>(t) = 10;
    out << std::get<0>(t) << " " << std::get<1>(t) << " " << std::get<2>(t).c_str() << " " << a << " " << ch << " " << (unsigned long)std::tuple_size<decltype(t)>::value << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_functional", area: LIB, title: "std::function and function objects", status: "limitation",
        note: "not parsed yet (expected expression)",
        code: c`#include "tout.h"
#include <functional>
static int sub(int a, int b) { return a - b; }
int main() {
    std::function<int(int, int)> f = sub;
    int calls = 0;
    std::function<int(int)> g = [&calls](int x) { ++calls; return x * x; };
    std::function<void()> empty;
    int g5 = g(5);
    out << f(9, 4) << " " << g5 << " " << calls << " " << (bool)empty << " " << std::plus<int>()(2, 3) << " " << std::greater<int>()(1, 2) << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_bind", area: LIB, title: "std::bind and placeholders", status: "limitation",
        note: "compiles but prints wrong results",
        code: c`#include "tout.h"
#include <functional>
static int sub(int a, int b) { return a - b; }
int main() { auto minus10 = std::bind(sub, std::placeholders::_1, 10); out << minus10(25) << "\n"; return 0; }
`,
    }),
    cpp({
        id: "lib_numeric", area: LIB, title: "<numeric>: iota, accumulate, inner_product, partial_sum, gcd, lcm", status: "limitation",
        note: "not parsed yet (expected ')')",
        code: c`#include "tout.h"
#include <numeric>
#include <vector>
int main() {
    std::vector<int> v(5);
    std::iota(v.begin(), v.end(), 1);
    std::vector<int> ps(5);
    std::partial_sum(v.begin(), v.end(), ps.begin());
    out << std::accumulate(v.begin(), v.end(), 0) << " " << std::accumulate(v.begin(), v.end(), 1, [](int a, int b) { return a * b; }) << " "
        << std::inner_product(v.begin(), v.end(), v.begin(), 0) << " " << ps[4] << " " << std::gcd(84, 36) << " " << std::lcm(4, 6) << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_bitset", area: LIB, title: "std::bitset", status: "limitation",
        note: "not parsed yet (expected ';')",
        code: c`#include "tout.h"
#include <bitset>
#include <string>
int main() {
    std::bitset<8> b(0x0F);
    b.set(7);
    b.reset(0);
    b.flip(1);
    std::bitset<8> c = b << 1;
    out << b.to_string().c_str() << " " << (unsigned long)b.count() << " " << b.to_ulong() << " " << b.test(7) << " " << (b & c).to_string().c_str() << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_chrono", area: LIB, title: "std::chrono durations, duration_cast, steady_clock", status: "limitation",
        note: "not parsed yet (expected expression)",
        code: c`#include "tout.h"
#include <chrono>
int main() {
    using namespace std::chrono;
    seconds s(90);
    milliseconds ms = s;
    minutes m = duration_cast<minutes>(s);
    auto total = s + milliseconds(500);
    out << (long long)ms.count() << " " << (long long)m.count() << " " << (long long)total.count() << "\n";
    auto t0 = steady_clock::now();
    auto t1 = steady_clock::now();
    out << (t1 >= t0) << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_random", area: LIB, title: "std::mt19937 and std::minstd_rand engines (fixed sequences)", status: "limitation",
        note: "compiles to invalid WebAssembly (type mismatch in generated code)",
        code: c`#include "tout.h"
#include <random>
int main() {
    std::mt19937 a;
    for (int i = 1; i < 10000; i++) a();
    std::mt19937 b(42);
    std::minstd_rand m(1);
    unsigned first = b();
    unsigned second = b();
    out << (unsigned)a() << " " << first << " " << second << " " << (unsigned)m() << "\n";
    std::uniform_int_distribution<int> dist(1, 6);
    int x = dist(b);
    out << (x >= 1 && x <= 6) << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_charconv", area: LIB, title: "std::to_chars and std::from_chars (integers)", status: "limitation",
        note: "header not provided",
        code: c`#include "tout.h"
#include <charconv>
#include <system_error>
int main() {
    char buf[32];
    auto r = std::to_chars(buf, buf + sizeof buf, -255, 16);
    *r.ptr = 0;
    int v = 0;
    const char *src = "1234xyz";
    auto p = std::from_chars(src, src + 7, v);
    out << buf << " " << (r.ec == std::errc()) << " " << v << " " << (*p.ptr == 'x') << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_valarray", area: LIB, title: "std::valarray", status: "limitation",
        note: "compiled program crashes at run time",
        code: c`#include "tout.h"
#include <valarray>
int main() {
    std::valarray<int> a = { 1, 2, 3 };
    std::valarray<int> b = a * 2 + 1;
    out << b.sum() << " " << b.max() << " " << (unsigned long)b.size() << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_complex", area: LIB, title: "std::complex", status: "limitation",
        note: "compiles to invalid WebAssembly (type mismatch in generated code)",
        code: c`#include "tout.h"
#include <complex>
int main() {
    std::complex<double> z(3.0, 4.0), w(1.0, -1.0);
    std::complex<double> p = z * w;
    out << std::abs(z) << " " << std::norm(z) << " " << p.real() << " " << p.imag() << " " << std::conj(z).imag() << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_iostream", area: LIB, title: "std::cout with manipulators", status: "limitation",
        note: "compiles to invalid WebAssembly (type mismatch in generated code)",
        code: c`#include <iostream>
#include <iomanip>
#include <string>
int main() {
    std::string s = "text";
    std::cout << 42 << ' ' << -7L << ' ' << 2.5 << ' ' << s << ' ' << 'c' << std::endl;
    std::cout << true << ' ' << std::boolalpha << true << ' ' << std::noboolalpha << false << '\n';
    std::cout << std::hex << 255 << ' ' << std::dec << 255 << ' ' << std::oct << 8 << std::dec << '\n';
    std::cout << std::setw(6) << 12 << '|' << std::left << std::setw(6) << 34 << '|' << std::right << std::setfill('0') << std::setw(5) << 7 << '\n';
    std::cout << std::setfill(' ') << std::fixed << std::setprecision(3) << 3.14159 << ' ' << std::scientific << 1234.5 << '\n';
    std::cout << 1.0 / 3.0 << std::defaultfloat << ' ' << 1.0 / 3.0 << ' ' << 100.0 << ' ' << 1e20 << '\n';
    return 0;
}
`,
    }),
    cpp({
        id: "lib_iostream_basic", area: LIB, title: "std::cout basics (ints, strings, endl)", status: "limitation",
        note: "compiles but prints wrong results",
        code: c`#include <iostream>
#include <string>
int main() { std::string s = "hello"; std::cout << s << " " << 42 << std::endl; return 0; }
`,
    }),
    cpp({
        id: "lib_sstream", area: LIB, title: "std::ostringstream, std::istringstream, std::getline", status: "limitation",
        note: "compiles to invalid WebAssembly (type mismatch in generated code)",
        code: c`#include "tout.h"
#include <sstream>
#include <string>
int main() {
    std::ostringstream os;
    os << "x=" << 5 << ", y=" << 2.5;
    std::istringstream is("10 20 word 3.5");
    int a, b; std::string w; double d;
    is >> a >> b >> w >> d;
    std::istringstream lines("first line\nsecond line");
    std::string l1, l2;
    std::getline(lines, l1);
    std::getline(lines, l2);
    out << "[" << os.str().c_str() << "] " << a << " " << b << " " << w.c_str() << " " << d << " [" << l1.c_str() << "] [" << l2.c_str() << "]\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_string_view", area: LIB, title: "std::string_view", status: "limitation",
        note: "compiles but prints wrong results",
        code: c`#include "tout.h"
#include <string_view>
#include <string>
int main() {
    std::string_view sv = "hello world";
    std::string_view word = sv.substr(6);
    sv.remove_prefix(1);
    std::string owned(word);
    out << (unsigned long)sv.size() << " " << (unsigned long)sv.find('o') << " " << (word == "world") << " " << (word.compare("worle") < 0) << " " << owned.c_str() << " " << sv.front() << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_ratio", area: LIB, title: "std::ratio", status: "limitation",
        note: "not parsed yet (expected expression)",
        code: c`#include "tout.h"
#include <ratio>
int main() {
    using R = std::ratio_add<std::ratio<1, 3>, std::ratio<1, 6>>;
    out << (long long)R::num << "/" << (long long)R::den << " " << (long long)std::milli::num << "/" << (long long)std::milli::den << "\n";
    return 0;
}
`,
    }),
    cpp({
        id: "lib_student_program", area: LIB, title: "Typical second-course program (structs, vector, sort, map, string)", status: "limitation",
        note: "not parsed yet (expected expression)",
        code: c`#include "tout.h"
#include <vector>
#include <string>
#include <map>
#include <algorithm>
struct Student { std::string name; int score; };
int main() {
    std::vector<Student> v = { { "ana", 82 }, { "bo", 95 }, { "cy", 82 }, { "di", 60 } };
    std::sort(v.begin(), v.end(), [](const Student &a, const Student &b) { return a.score != b.score ? a.score > b.score : a.name < b.name; });
    std::map<int, int> histogram;
    for (const auto &s : v) histogram[s.score / 10 * 10]++;
    for (const auto &s : v) out << s.name.c_str() << ":" << s.score << " ";
    for (const auto &h : histogram) out << "[" << h.first << "]=" << h.second << " ";
    out << "\n";
    return 0;
}
`,
    }),

    // ---------------------------------------------------------------- Non-goals
    cpp({
        id: "cpp_exceptions", area: NONGOAL, title: "Exceptions (try/throw/catch)", status: "reject", expectError: "exception",
        code: c`int main() { try { throw 1; } catch (int e) { return e; } return 0; }
`,
    }),
    cpp({
        id: "cpp_rtti", area: NONGOAL, title: "RTTI (dynamic_cast, typeid)", status: "reject", expectError: "RTTI",
        code: c`struct B { virtual ~B() {} }; struct D : B {};
int main() { B b; return dynamic_cast<D *>(&b) != nullptr; }
`,
    }),
    cpp({
        id: "cpp_multiple_inheritance", area: NONGOAL, title: "Multiple inheritance", status: "reject", expectError: "multiple inheritance",
        code: c`struct A { int a; }; struct B { int b; }; struct C : A, B {};
int main() { C c; c.a = 1; return c.a; }
`,
    }),
];
