export const CPP_CORPUS = [
    {
        name: "cpp_01_namespace",
        entry: "run",
        expected: 37,
        code: `
namespace { int hidden = 5; }
namespace math {
    namespace inner {
        int add(int a, int b) { return a + b + hidden; }
    }
}
extern "C" int run() { return math::inner::add(12, 20); }
`,
    },
    {
        name: "cpp_02_refs",
        entry: "run",
        expected: 30,
        code: `
void swap_ref(int &a, int &b) { int t = a; a = b; b = t; }
int take_rval(int &&x) { return x + 10; }
extern "C" int run() {
    int x = 15, y = 20;
    swap_ref(x, y);
    const int &cr = y;
    return cr + take_rval(5);
}
`,
    },
    {
        name: "cpp_03_class_ctor",
        entry: "run",
        expected: 42,
        code: `
class Counter {
    int val_;
public:
    Counter() : val_(10) {}
    Counter(int v) : val_(v) {}
    int get() const { return val_; }
    static int bonus() { return 2; }
};
extern "C" int run() {
    Counter a;
    Counter b(30);
    return a.get() + b.get() + Counter::bonus();
}
`,
    },
    {
        name: "cpp_04_raii_order",
        entry: "run",
        expected: 123,
        code: `
static int g_log = 0;
struct Guard {
    int id;
    Guard(int i) : id(i) {}
    ~Guard() { g_log = g_log * 10 + id; }
};
static void inner() {
    Guard g3(3);
    {
        Guard g2(2);
        Guard g1(1);
    }
}
extern "C" int run() {
    g_log = 0;
    inner();
    return g_log;
}
`,
    },
    {
        name: "cpp_05_overload_op",
        entry: "run",
        expected: 25,
        code: `
struct Vec2 {
    int x, y;
    Vec2(int a = 0, int b = 0) : x(a), y(b) {}
    Vec2 operator+(const Vec2 &o) const { return Vec2(x + o.x, y + o.y); }
    bool operator==(const Vec2 &o) const { return x == o.x && y == o.y; }
    int operator[](int i) const { return i == 0 ? x : y; }
};
int add_v(int a, int b) { return a + b; }
int add_v(const Vec2 &v) { return v[0] + v[1]; }
extern "C" int run() {
    Vec2 a(3, 4), b(7, 11);
    Vec2 c = a + b;
    return (c == Vec2(10, 15)) ? add_v(c) : 0;
}
`,
    },
    {
        name: "cpp_06_copy_move",
        entry: "run",
        expected: 55,
        code: `
struct Buf {
    int v;
    Buf(int x = 0) : v(x) {}
    Buf(const Buf &o) : v(o.v + 1) {}
    Buf(Buf &&o) : v(o.v + 10) { o.v = 0; }
};
extern "C" int run() {
    Buf a(12);
    Buf b(a);
    Buf c(static_cast<Buf &&>(a));
    return b.v + c.v + (a.v == 0 ? 20 : 0);
}
`,
    },
    {
        name: "cpp_07_inheritance_virtual",
        entry: "run",
        expected: 34,
        code: `
struct Shape {
    virtual ~Shape() {}
    virtual int area() const = 0;
};
struct Rect : public Shape {
    int w, h;
    Rect(int a, int b) : w(a), h(b) {}
    int area() const override final { return w * h; }
};
int get_area(const Shape *s) { return s->area(); }
extern "C" int run() {
    Rect r(6, 5);
    return get_area(&r) + 4;
}
`,
    },
    {
        name: "cpp_08_extern_c",
        entry: "run",
        expected: 19,
        code: `
int helper(int x) { return x + 1; }
int helper(int x, int y) { return x + y; }
extern "C" int run() { return helper(4) + helper(6, 8); }
`,
    },
    {
        name: "cpp_09_modern_cpp",
        entry: "run",
        expected: 46,
        code: `
enum class Color { Red = 2, Blue = 5 };
constexpr int sq(int x) { return x * x; }
extern "C" int run() {
    int arr[4] = {1, 2, 3, 4};
    auto sum = 0;
    for (int v : arr) sum += v;
    int mul = 2;
    auto fn = [mul](int k) { return k * mul; };
    int *p = nullptr;
    return (p == nullptr ? sq(4) : 0) + fn(sum) + static_cast<int>(Color::Blue) + 5;
}
`,
    },
    {
        name: "cpp_10_templates",
        entry: "run",
        expected: 39,
        code: `
template <typename T>
T tmax(T a, T b) { return a > b ? a : b; }
template <typename T, int N = 10>
struct Box {
    T val;
    T get() const { return val + N; }
};
template <>
struct Box<int, 10> {
    int val;
    int get() const { return val + 20; }
};
extern "C" int run() {
    Box<int> b{11};
    return tmax(5, 8) + b.get();
}
`,
    },
    {
        name: "cpp_11_vector",
        entry: "run",
        expected: 55,
        code: `
#include <vector>
extern "C" int run() {
    std::vector<int> v;
    for (int i = 1; i <= 10; ++i) v.push_back(i);
    int s = 0;
    for (int x : v) s += x;
    return s;
}
`,
    },
    {
        name: "cpp_12_string",
        entry: "run",
        expected: 11,
        code: `
#include <string>
extern "C" int run() {
    std::string a = "hello";
    std::string b = a + " world";
    return static_cast<int>(b.size());
}
`,
    },
    {
        name: "cpp_13_array_span",
        entry: "run",
        expected: 15,
        code: `
#include <array>
#include <span>
int sum_span(std::span<const int> sp) {
    int s = 0;
    for (int v : sp) s += v;
    return s;
}
extern "C" int run() {
    std::array<int, 5> a = {1, 2, 3, 4, 5};
    return sum_span(std::span<const int>(a.data(), a.size()));
}
`,
    },
    {
        name: "cpp_14_unique_ptr",
        entry: "run",
        expected: 30,
        code: `
#include <memory>
struct Node { int v; std::unique_ptr<Node> next; Node(int x) : v(x), next(nullptr) {} };
extern "C" int run() {
    auto head = std::make_unique<Node>(10);
    head->next = std::make_unique<Node>(20);
    return head->v + head->next->v;
}
`,
    },
    {
        name: "cpp_15_shared_ptr",
        entry: "run",
        expected: 43,
        code: `
#include <memory>
extern "C" int run() {
    auto p = std::make_shared<int>(42);
    std::weak_ptr<int> w = p;
    auto locked = w.lock();
    return locked ? (*locked + 1) : 0;
}
`,
    },
    {
        name: "cpp_16_algorithm",
        entry: "run",
        expected: 25,
        code: `
#include <algorithm>
#include <vector>
extern "C" int run() {
    std::vector<int> v;
    v.push_back(9); v.push_back(3); v.push_back(7); v.push_back(1);
    std::sort(v.begin(), v.end());
    std::reverse(v.begin(), v.end());
    return v[0] * 2 + v[3] + std::min(6, 10);
}
`,
    },
    {
        name: "cpp_17_type_traits",
        entry: "run",
        expected: 3,
        code: `
#include <type_traits>
#include <utility>
extern "C" int run() {
    int r = 0;
    if (std::is_integral<int>::value) r++;
    if (!std::is_same<int, double>::value) r++;
    if (std::is_same<std::remove_reference<int &>::type, int>::value) r++;
    return r;
}
`,
    },
    {
        name: "cpp_18_bst",
        entry: "run",
        expected: 28,
        code: `
#include <memory>
struct BNode {
    int key;
    std::unique_ptr<BNode> left, right;
    BNode(int k) : key(k), left(nullptr), right(nullptr) {}
};
void bst_insert(std::unique_ptr<BNode> &root, int k) {
    if (!root) { root = std::make_unique<BNode>(k); return; }
    if (k < root->key) bst_insert(root->left, k);
    else bst_insert(root->right, k);
}
int bst_sum(const BNode *n) {
    if (!n) return 0;
    return n->key + bst_sum(n->left.get()) + bst_sum(n->right.get());
}
extern "C" int run() {
    std::unique_ptr<BNode> root(nullptr);
    bst_insert(root, 10); bst_insert(root, 5); bst_insert(root, 13);
    return bst_sum(root.get());
}
`,
    },
    {
        name: "cpp_19_stack_queue",
        entry: "run",
        expected: 24,
        code: `
#include <vector>
template <typename T>
class Stack {
    std::vector<T> data_;
public:
    void push(const T &x) { data_.push_back(x); }
    T pop() { T v = data_.back(); data_.pop_back(); return v; }
};
extern "C" int run() {
    Stack<int> s;
    s.push(4); s.push(9); s.push(15);
    return s.pop() + s.pop();
}
`,
    },
    {
        name: "cpp_20_graph_bfs",
        entry: "run",
        expected: 2,
        code: `
#include <vector>
extern "C" int run() {
    std::vector<std::vector<int>> adj(4);
    adj[0].push_back(1); adj[1].push_back(2); adj[2].push_back(3);
    std::vector<int> dist(4, -1);
    std::vector<int> q;
    dist[0] = 0; q.push_back(0);
    for (size_t head = 0; head < q.size(); ++head) {
        int u = q[head];
        for (int v : adj[u]) {
            if (dist[v] == -1) { dist[v] = dist[u] + 1; q.push_back(v); }
        }
    }
    return dist[2];
}
`,
    },
];

export const CPP_NONGOAL_CORPUS = [
    { name: "cpp_ng_exceptions", expectedDiag: "exception", code: "int f() { try { throw 1; } catch (int e) { return e; } return 0; }\n" },
    { name: "cpp_ng_rtti", expectedDiag: "RTTI", code: "struct B { virtual ~B() {} }; struct D : B {}; int f(B *b) { return dynamic_cast<D*>(b) != 0; }\n" },
    { name: "cpp_ng_multi_inherit", expectedDiag: "multiple inheritance", code: "struct A { int a; }; struct B { int b; }; struct C : A, B {};\n" },
];
