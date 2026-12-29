// JMESPath in C++17: a port of jmespath.py (lexer, Pratt parser, tree interpreter).
// Reads {"expression": ..., "given": ...} on stdin. Prints the JSON result and exits 0,
// or prints an error kind (syntax, invalid-arity, ...) and exits 2.
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <vector>

struct Error { std::string kind; };
[[noreturn]] void fail(const char* kind) { throw Error{kind}; }

// ------------------------------------------------------------------ values
struct Node;
struct Value;
using Array = std::vector<Value>;
using Members = std::vector<std::pair<std::string, Value>>;  // keeps insertion order

enum class T { Null, Bool, Int, Real, Str, Arr, Obj, Expref };

struct Value {
    T t = T::Null;
    bool b = false;
    int64_t i = 0;
    double d = 0;
    std::string s;
    std::shared_ptr<const Array> a;
    std::shared_ptr<const Members> o;
    const Node* e = nullptr;

    static Value boolean(bool x) { Value v; v.t = T::Bool; v.b = x; return v; }
    static Value integer(int64_t x) { Value v; v.t = T::Int; v.i = x; return v; }
    static Value real(double x) { Value v; v.t = T::Real; v.d = x; return v; }
    static Value str(std::string x) { Value v; v.t = T::Str; v.s = std::move(x); return v; }
    static Value arr(Array x) { Value v; v.t = T::Arr; v.a = std::make_shared<const Array>(std::move(x)); return v; }
    static Value obj(Members x) { Value v; v.t = T::Obj; v.o = std::make_shared<const Members>(std::move(x)); return v; }
    static Value expref(const Node* n) { Value v; v.t = T::Expref; v.e = n; return v; }

    bool isNumber() const { return t == T::Int || t == T::Real; }
    double num() const { return t == T::Int ? static_cast<double>(i) : d; }
};

const Value* find(const Members& m, const std::string& key) {
    for (auto& kv : m) if (kv.first == key) return &kv.second;
    return nullptr;
}

// Like a Python dict: a repeated key keeps its first position and takes the last value.
void assign(Members& m, const std::string& key, Value v) {
    for (auto& kv : m) if (kv.first == key) { kv.second = std::move(v); return; }
    m.emplace_back(key, std::move(v));
}

int compareNumbers(const Value& x, const Value& y) {
    if (x.t == T::Int && y.t == T::Int) return x.i < y.i ? -1 : x.i > y.i;
    long double p = x.t == T::Int ? static_cast<long double>(x.i) : x.d;
    long double q = y.t == T::Int ? static_cast<long double>(y.i) : y.d;
    return p < q ? -1 : p > q;
}

// Python's ==, where True == 1 and False == 0 at any depth.
bool pyEquals(const Value& x, const Value& y) {
    auto numeric = [](const Value& v) { return v.isNumber() || v.t == T::Bool; };
    if (numeric(x) && numeric(y)) {
        auto lift = [](const Value& v) { return v.t == T::Bool ? Value::integer(v.b) : v; };
        return compareNumbers(lift(x), lift(y)) == 0;
    }
    if (x.t != y.t) return false;
    switch (x.t) {
        case T::Null: return true;
        case T::Str: return x.s == y.s;
        case T::Arr:
            return std::equal(x.a->begin(), x.a->end(), y.a->begin(), y.a->end(), pyEquals);
        case T::Obj:
            if (x.o->size() != y.o->size()) return false;
            for (auto& kv : *x.o) {
                const Value* other = find(*y.o, kv.first);
                if (!other || !pyEquals(kv.second, *other)) return false;
            }
            return true;
        default: return x.e == y.e;
    }
}

// The == operator: Python equality, except that a top-level 0 or 1 never equals a boolean.
bool jmesEquals(const Value& x, const Value& y) {
    if ((x.isNumber() && y.t == T::Bool) || (x.t == T::Bool && y.isNumber())) return false;
    return pyEquals(x, y);
}

bool isFalse(const Value& v) {
    switch (v.t) {
        case T::Null: return true;
        case T::Bool: return !v.b;
        case T::Str: return v.s.empty();
        case T::Arr: return v.a->empty();
        case T::Obj: return v.o->empty();
        default: return false;
    }
}

// ------------------------------------------------------------------ UTF-8
void appendUtf8(std::string& out, uint32_t c) {
    if (c < 0x80) out += static_cast<char>(c);
    else if (c < 0x800) { out += static_cast<char>(0xC0 | c >> 6); out += static_cast<char>(0x80 | (c & 63)); }
    else if (c < 0x10000) {
        out += static_cast<char>(0xE0 | c >> 12);
        out += static_cast<char>(0x80 | (c >> 6 & 63));
        out += static_cast<char>(0x80 | (c & 63));
    } else {
        out += static_cast<char>(0xF0 | c >> 18);
        out += static_cast<char>(0x80 | (c >> 12 & 63));
        out += static_cast<char>(0x80 | (c >> 6 & 63));
        out += static_cast<char>(0x80 | (c & 63));
    }
}

std::vector<uint32_t> codePoints(const std::string& s) {
    std::vector<uint32_t> out;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = s[i];
        int n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        uint32_t cp = n == 1 ? c : c & (0xFF >> (n + 1));
        for (int k = 1; k < n && i + k < s.size(); k++) cp = cp << 6 | (s[i + k] & 63);
        out.push_back(cp);
        i += n;
    }
    return out;
}

// ------------------------------------------------------------------ JSON
struct BadJson {};

class JsonReader {
public:
    explicit JsonReader(const std::string& text) : s(text) {}
    Value parse() {
        Value v = value();
        space();
        if (p != s.size()) throw BadJson{};
        return v;
    }

private:
    const std::string& s;
    size_t p = 0;

    void space() { while (p < s.size() && (s[p] == ' ' || s[p] == '\t' || s[p] == '\n' || s[p] == '\r')) p++; }
    bool word(const char* w) {
        size_t n = std::char_traits<char>::length(w);
        if (s.compare(p, n, w) != 0) return false;
        p += n;
        return true;
    }
    char peek() const { return p < s.size() ? s[p] : '\0'; }
    static bool digit(char c) { return c >= '0' && c <= '9'; }

    Value value() {
        space();
        if (p >= s.size()) throw BadJson{};
        char c = s[p];
        if (c == '"') { p++; return Value::str(string()); }
        if (c == '[') return array();
        if (c == '{') return object();
        if (word("null")) return {};
        if (word("true")) return Value::boolean(true);
        if (word("false")) return Value::boolean(false);
        if (word("NaN")) return Value::real(NAN);
        if (word("Infinity")) return Value::real(INFINITY);
        if (word("-Infinity")) return Value::real(-INFINITY);
        return number();
    }
    Value array() {
        p++;
        Array out;
        space();
        if (peek() == ']') { p++; return Value::arr(std::move(out)); }
        for (;;) {
            out.push_back(value());
            space();
            char c = peek();
            p++;
            if (c == ']') return Value::arr(std::move(out));
            if (c != ',') throw BadJson{};
        }
    }
    Value object() {
        p++;
        Members out;
        space();
        if (peek() == '}') { p++; return Value::obj(std::move(out)); }
        for (;;) {
            space();
            if (peek() != '"') throw BadJson{};
            p++;
            std::string key = string();
            space();
            if (peek() != ':') throw BadJson{};
            p++;
            assign(out, key, value());
            space();
            char c = peek();
            p++;
            if (c == '}') return Value::obj(std::move(out));
            if (c != ',') throw BadJson{};
        }
    }
    uint32_t hex4() {
        if (p + 4 > s.size()) throw BadJson{};
        uint32_t v = 0;
        for (int k = 0; k < 4; k++) {
            char c = s[p++];
            v <<= 4;
            if (digit(c)) v |= c - '0';
            else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
            else throw BadJson{};
        }
        return v;
    }
    std::string string() {
        std::string out;
        for (;;) {
            if (p >= s.size()) throw BadJson{};
            unsigned char c = s[p++];
            if (c == '"') return out;
            if (c < 0x20) throw BadJson{};
            if (c != '\\') { out += static_cast<char>(c); continue; }
            if (p >= s.size()) throw BadJson{};
            switch (s[p++]) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    uint32_t u = hex4();
                    if (u >= 0xD800 && u < 0xDC00 && s.compare(p, 2, "\\u") == 0) {
                        size_t back = p;
                        p += 2;
                        uint32_t low = hex4();
                        if (low >= 0xDC00 && low < 0xE000) u = 0x10000 + ((u - 0xD800) << 10) + (low - 0xDC00);
                        else p = back;
                    }
                    appendUtf8(out, u);
                    break;
                }
                default: throw BadJson{};
            }
        }
    }
    Value number() {
        size_t start = p;
        if (peek() == '-') p++;
        if (!digit(peek())) throw BadJson{};
        if (peek() == '0') p++;
        else while (digit(peek())) p++;
        bool real = false;
        if (peek() == '.' && p + 1 < s.size() && digit(s[p + 1])) {
            real = true;
            p++;
            while (digit(peek())) p++;
        }
        if (peek() == 'e' || peek() == 'E') {
            size_t q = p + 1;
            if (q < s.size() && (s[q] == '+' || s[q] == '-')) q++;
            if (q < s.size() && digit(s[q])) {
                real = true;
                p = q;
                while (digit(peek())) p++;
            }
        }
        std::string text = s.substr(start, p - start);
        if (!real) {
            int64_t n = 0;
            auto r = std::from_chars(text.data(), text.data() + text.size(), n);
            if (r.ec == std::errc()) return Value::integer(n);
        }
        return Value::real(std::strtod(text.c_str(), nullptr));
    }
};

// Python's repr(float): shortest digits that round-trip, exponent form outside 1e-4..1e16.
std::string realText(double d) {
    if (std::isnan(d)) return "NaN";
    if (std::isinf(d)) return d < 0 ? "-Infinity" : "Infinity";
    char buf[64];
    auto r = std::to_chars(buf, buf + sizeof buf, d, std::chars_format::scientific);
    std::string sci(buf, r.ptr);
    size_t e = sci.find('e');
    int exp = std::atoi(sci.c_str() + e + 1);
    if (exp < -4 || exp >= 16) return sci;
    std::string sign = sci[0] == '-' ? "-" : "";
    std::string digits;
    for (char c : sci.substr(0, e)) if (c >= '0' && c <= '9') digits += c;
    if (exp < 0) return sign + "0." + std::string(-exp - 1, '0') + digits;
    size_t point = exp + 1;
    if (digits.size() <= point) return sign + digits + std::string(point - digits.size(), '0') + ".0";
    return sign + digits.substr(0, point) + "." + digits.substr(point);
}

// json.dumps(..., separators=(',', ':')): compact, with every non-ASCII character escaped.
void writeString(std::string& out, const std::string& s) {
    static const char* hex = "0123456789abcdef";
    auto unit = [&](uint32_t u) {
        out += "\\u";
        for (int shift = 12; shift >= 0; shift -= 4) out += hex[u >> shift & 15];
    };
    out += '"';
    for (uint32_t c : codePoints(s)) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c >= 0x10000) { unit(0xD800 + ((c - 0x10000) >> 10)); unit(0xDC00 + ((c - 0x10000) & 0x3FF)); }
                else if (c < 0x20 || c > 0x7E) unit(c);
                else out += static_cast<char>(c);
        }
    }
    out += '"';
}

void write(std::string& out, const Value& v) {
    switch (v.t) {
        case T::Null: out += "null"; break;
        case T::Bool: out += v.b ? "true" : "false"; break;
        case T::Int: out += std::to_string(v.i); break;
        case T::Real: out += realText(v.d); break;
        case T::Str: writeString(out, v.s); break;
        case T::Arr: {
            out += '[';
            bool first = true;
            for (auto& x : *v.a) { if (!first) out += ','; first = false; write(out, x); }
            out += ']';
            break;
        }
        case T::Obj: {
            out += '{';
            bool first = true;
            for (auto& kv : *v.o) {
                if (!first) out += ',';
                first = false;
                writeString(out, kv.first);
                out += ':';
                write(out, kv.second);
            }
            out += '}';
            break;
        }
        case T::Expref: fail("runtime");
    }
}

// ------------------------------------------------------------------ lexer
enum class K {
    Eof, Ident, Quoted, Literal, RBracket, RParen, Comma, RBrace, Number, Current, Expref, Colon,
    Pipe, Or, And, Eq, Gt, Lt, Gte, Lte, Ne, Flatten, Star, Filter, Dot, Not, LBrace, LBracket, LParen
};

int bindingPower(K k) {
    switch (k) {
        case K::Pipe: return 1;
        case K::Or: return 2;
        case K::And: return 3;
        case K::Eq: case K::Gt: case K::Lt: case K::Gte: case K::Lte: case K::Ne: return 5;
        case K::Flatten: return 9;
        case K::Star: return 20;
        case K::Filter: return 21;
        case K::Dot: return 40;
        case K::Not: return 45;
        case K::LBrace: return 50;
        case K::LBracket: return 55;
        case K::LParen: return 60;
        default: return 0;
    }
}
const int kProjectionStop = 10;

struct Token {
    K k;
    std::string text;
    Value literal;
    int64_t number = 0;
};

void replaceAll(std::string& s, const std::string& from, const std::string& to) {
    for (size_t at = 0; (at = s.find(from, at)) != std::string::npos; at += to.size()) s.replace(at, from.size(), to);
}

std::vector<Token> tokenize(const std::string& x) {
    if (x.empty()) fail("syntax");
    std::vector<Token> out;
    size_t p = 0;
    auto at = [&](size_t i) { return i < x.size() ? x[i] : '\0'; };
    auto add = [&](K k, size_t width) { out.push_back({k, "", {}, 0}); p += width; };
    auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; };
    auto digit = [](char c) { return c >= '0' && c <= '9'; };
    auto until = [&](char end) {  // keeps escapes; the caller decides what they mean
        std::string buf;
        for (p++;; p++) {
            if (p < x.size() && x[p] == end) break;
            if (p < x.size() && x[p] == '\\') { buf += '\\'; p++; }
            if (p >= x.size()) fail("syntax");
            buf += x[p];
        }
        p++;
        return buf;
    };

    while (p < x.size()) {
        char c = x[p];
        if (letter(c)) {
            size_t start = p;
            while (p < x.size() && (letter(x[p]) || digit(x[p]))) p++;
            out.push_back({K::Ident, x.substr(start, p - start), {}, 0});
            continue;
        }
        if (digit(c) || c == '-') {
            size_t start = p++;
            while (p < x.size() && digit(x[p])) p++;
            if (c == '-' && p - start == 1) fail("syntax");
            // Saturate: an index beyond 64 bits is out of range for any array.
            int64_t n = 0;
            auto r = std::from_chars(x.data() + start, x.data() + p, n);
            if (r.ec == std::errc::result_out_of_range) n = c == '-' ? INT64_MIN : INT64_MAX;
            out.push_back({K::Number, "", {}, n});
            continue;
        }
        switch (c) {
            case ' ': case '\t': case '\n': case '\r': p++; break;
            case '.': add(K::Dot, 1); break;
            case '*': add(K::Star, 1); break;
            case ']': add(K::RBracket, 1); break;
            case ',': add(K::Comma, 1); break;
            case ':': add(K::Colon, 1); break;
            case '@': add(K::Current, 1); break;
            case '(': add(K::LParen, 1); break;
            case ')': add(K::RParen, 1); break;
            case '{': add(K::LBrace, 1); break;
            case '}': add(K::RBrace, 1); break;
            case '[':
                if (at(p + 1) == ']') add(K::Flatten, 2);
                else if (at(p + 1) == '?') add(K::Filter, 2);
                else add(K::LBracket, 1);
                break;
            case '|': at(p + 1) == '|' ? add(K::Or, 2) : add(K::Pipe, 1); break;
            case '&': at(p + 1) == '&' ? add(K::And, 2) : add(K::Expref, 1); break;
            case '<': at(p + 1) == '=' ? add(K::Lte, 2) : add(K::Lt, 1); break;
            case '>': at(p + 1) == '=' ? add(K::Gte, 2) : add(K::Gt, 1); break;
            case '!': at(p + 1) == '=' ? add(K::Ne, 2) : add(K::Not, 1); break;
            case '=':
                if (at(p + 1) != '=') fail("syntax");
                add(K::Eq, 2);
                break;
            case '\'': {
                std::string raw = until('\'');
                replaceAll(raw, "\\'", "'");
                out.push_back({K::Literal, "", Value::str(raw), 0});
                break;
            }
            case '"': {
                std::string quoted = "\"" + until('"') + "\"";
                try { out.push_back({K::Quoted, JsonReader(quoted).parse().s, {}, 0}); }
                catch (BadJson&) { fail("syntax"); }
                break;
            }
            case '`': {
                std::string text = until('`');
                replaceAll(text, "\\`", "`");
                Value v;
                try { v = JsonReader(text).parse(); }
                catch (BadJson&) {  // old syntax: `foo` means `"foo"`
                    size_t start = text.find_first_not_of(" \t\n\r\v\f");
                    std::string quoted = "\"" + (start == std::string::npos ? "" : text.substr(start)) + "\"";
                    try { v = JsonReader(quoted).parse(); }
                    catch (BadJson&) { fail("syntax"); }
                }
                out.push_back({K::Literal, "", v, 0});
                break;
            }
            default: fail("syntax");
        }
    }
    out.push_back({K::Eof, "", {}, 0});
    return out;
}

// ------------------------------------------------------------------ parser
enum class N {
    Identity, Current, Field, Literal, Chain, IndexExpr, Index, Slice, Projection, ValueProjection,
    FilterProjection, Flatten, Compare, Or, And, Not, MultiList, MultiDict, Call, Expref
};

using NodePtr = std::unique_ptr<Node>;
struct Node {
    N n;
    std::vector<NodePtr> kids;
    std::string name;                // field, function
    std::vector<std::string> keys;   // multi-select hash
    Value literal;
    int64_t part[3] = {0, 0, 0};     // index, or slice start/stop/step
    bool has[3] = {false, false, false};
    K op = K::Eof;
};

template <class... Kids>
NodePtr make(N n, Kids... kids) {
    auto node = std::make_unique<Node>();
    node->n = n;
    (node->kids.push_back(std::move(kids)), ...);
    return node;
}

class Parser {
public:
    explicit Parser(std::vector<Token> tokens) : t(std::move(tokens)) {}
    NodePtr parse() {
        NodePtr e = expression(0);
        if (now() != K::Eof) fail("syntax");
        return e;
    }

private:
    std::vector<Token> t;
    size_t p = 0;

    K now() const { return t[p].k; }
    K next() const { return p + 1 < t.size() ? t[p + 1].k : K::Eof; }
    void match(K k) { if (now() != k) fail("syntax"); p++; }

    NodePtr expression(int power) {
        Token& token = t[p];
        if (token.k == K::Eof) fail("syntax");
        p++;
        NodePtr left = prefix(token);
        while (power < bindingPower(now())) {
            K k = now();
            p++;
            left = infix(k, std::move(left));
        }
        return left;
    }

    NodePtr prefix(Token& token) {
        switch (token.k) {
            case K::Literal: { auto n = make(N::Literal); n->literal = token.literal; return n; }
            case K::Ident: { auto n = make(N::Field); n->name = token.text; return n; }
            case K::Quoted: {
                if (now() == K::LParen) fail("syntax");
                auto n = make(N::Field);
                n->name = token.text;
                return n;
            }
            case K::Star: {
                NodePtr right = now() == K::RBracket ? make(N::Identity) : projectionRhs(bindingPower(K::Star));
                return make(N::ValueProjection, make(N::Identity), std::move(right));
            }
            case K::Filter: return filter(make(N::Identity));
            case K::LBrace: return multiDict();
            case K::LParen: { NodePtr e = expression(0); match(K::RParen); return e; }
            case K::Flatten: return flatten(make(N::Identity));
            case K::Not: return make(N::Not, expression(bindingPower(K::Not)));
            case K::Current: return make(N::Current);
            case K::Expref: return make(N::Expref, expression(0));
            case K::LBracket:
                if (now() == K::Number || now() == K::Colon) return projectIfSlice(make(N::Identity), indexOrSlice());
                if (now() == K::Star && next() == K::RBracket) {
                    p += 2;
                    return make(N::Projection, make(N::Identity), projectionRhs(bindingPower(K::Star)));
                }
                return multiList();
            default: fail("syntax");
        }
    }

    NodePtr infix(K k, NodePtr left) {
        switch (k) {
            case K::Dot: {
                if (now() == K::Star) {
                    p++;
                    NodePtr right = projectionRhs(bindingPower(K::Dot));
                    return make(N::ValueProjection, std::move(left), std::move(right));
                }
                NodePtr right = dotRhs(bindingPower(K::Dot));
                return make(N::Chain, std::move(left), std::move(right));
            }
            case K::Pipe: return binary(N::Chain, std::move(left), K::Pipe);
            case K::Or: return binary(N::Or, std::move(left), K::Or);
            case K::And: return binary(N::And, std::move(left), K::And);
            case K::Eq: case K::Ne: case K::Lt: case K::Lte: case K::Gt: case K::Gte: {
                auto n = binary(N::Compare, std::move(left), k);
                n->op = k;
                return n;
            }
            case K::LParen: return call(std::move(left));
            case K::Filter: return filter(std::move(left));
            case K::Flatten: return flatten(std::move(left));
            case K::LBracket: {
                if (now() == K::Number || now() == K::Colon) {
                    NodePtr right = indexOrSlice();
                    // As in the reference: a slice straight after an index is not a projection.
                    if (left->n == N::IndexExpr) { left->kids.push_back(std::move(right)); return left; }
                    return projectIfSlice(std::move(left), std::move(right));
                }
                match(K::Star);
                match(K::RBracket);
                NodePtr right = projectionRhs(bindingPower(K::Star));
                return make(N::Projection, std::move(left), std::move(right));
            }
            default: fail("syntax");
        }
    }

    NodePtr binary(N n, NodePtr left, K k) {
        NodePtr right = expression(bindingPower(k));
        return make(n, std::move(left), std::move(right));
    }

    NodePtr flatten(NodePtr left) {
        NodePtr right = projectionRhs(bindingPower(K::Flatten));
        return make(N::Projection, make(N::Flatten, std::move(left)), std::move(right));
    }

    NodePtr filter(NodePtr left) {
        NodePtr condition = expression(0);
        match(K::RBracket);
        NodePtr right = now() == K::Flatten ? make(N::Identity) : projectionRhs(bindingPower(K::Filter));
        return make(N::FilterProjection, std::move(left), std::move(right), std::move(condition));
    }

    NodePtr call(NodePtr left) {
        if (left->n != N::Field) fail("syntax");
        auto n = make(N::Call);
        n->name = left->name;
        while (now() != K::RParen) {
            n->kids.push_back(expression(0));
            if (now() == K::Comma) p++;  // the reference also allows a missing or trailing comma
        }
        match(K::RParen);
        return n;
    }

    NodePtr indexOrSlice() {
        if (now() != K::Colon && next() != K::Colon) {
            auto n = make(N::Index);
            n->part[0] = t[p].number;
            p++;
            match(K::RBracket);
            return n;
        }
        auto n = make(N::Slice);
        for (int i = 0; now() != K::RBracket;) {
            if (now() == K::Colon) {
                if (++i == 3) fail("syntax");
            } else if (now() == K::Number) {
                n->part[i] = t[p].number;
                n->has[i] = true;
            } else fail("syntax");
            p++;
        }
        match(K::RBracket);
        return n;
    }

    NodePtr projectIfSlice(NodePtr left, NodePtr right) {
        bool slice = right->n == N::Slice;
        NodePtr n = make(N::IndexExpr, std::move(left), std::move(right));
        if (!slice) return n;
        NodePtr rest = projectionRhs(bindingPower(K::Star));
        return make(N::Projection, std::move(n), std::move(rest));
    }

    NodePtr multiList() {
        auto n = make(N::MultiList);
        for (;;) {
            n->kids.push_back(expression(0));
            if (now() == K::RBracket) break;
            match(K::Comma);
        }
        p++;
        return n;
    }

    NodePtr multiDict() {
        auto n = make(N::MultiDict);
        for (;;) {
            if (now() != K::Ident && now() != K::Quoted) fail("syntax");
            n->keys.push_back(t[p].text);
            p++;
            match(K::Colon);
            n->kids.push_back(expression(0));
            if (now() == K::Comma) p++;
            else if (now() == K::RBrace) { p++; return n; }
        }
    }

    NodePtr projectionRhs(int power) {
        if (bindingPower(now()) < kProjectionStop) return make(N::Identity);
        if (now() == K::LBracket || now() == K::Filter) return expression(power);
        if (now() == K::Dot) { p++; return dotRhs(power); }
        fail("syntax");
    }

    NodePtr dotRhs(int power) {
        switch (now()) {
            case K::Quoted: case K::Ident: case K::Star: return expression(power);
            case K::LBracket: p++; return multiList();
            case K::LBrace: p++; return multiDict();
            default: fail("syntax");
        }
    }
};

// ------------------------------------------------------------------ interpreter
Value visit(const Node& n, const Value& v);
Value callFunction(const std::string& name, const std::vector<Value>& args);

Value project(const Node& rhs, const Array& base) {
    Array out;
    for (auto& x : base) {
        Value r = visit(rhs, x);
        if (r.t != T::Null) out.push_back(std::move(r));
    }
    return Value::arr(std::move(out));
}

Value slice(const Node& n, const Array& a) {
    int64_t size = static_cast<int64_t>(a.size());
    int64_t step = n.has[2] ? n.part[2] : 1;
    if (step == 0) fail("invalid-value");
    auto clamp = [&](int64_t i) {
        int64_t low = step < 0 ? -1 : 0, high = step < 0 ? size - 1 : size;
        if (i < 0) i = i < -size ? low : i + size;
        return std::min(std::max(i, low), high);
    };
    int64_t start = n.has[0] ? clamp(n.part[0]) : step < 0 ? size - 1 : 0;
    int64_t stop = n.has[1] ? clamp(n.part[1]) : step < 0 ? -1 : size;
    Array out;
    if (step > 0) {
        for (int64_t i = start; i < stop; i += step) { out.push_back(a[i]); if (step >= size) break; }
    } else {
        for (int64_t i = start; i > stop; i += step) { out.push_back(a[i]); if (step <= -size) break; }
    }
    return Value::arr(std::move(out));
}

Value compare(K op, const Value& x, const Value& y) {
    if (op == K::Eq) return Value::boolean(jmesEquals(x, y));
    if (op == K::Ne) return Value::boolean(!jmesEquals(x, y));
    auto comparable = [](const Value& v) { return v.isNumber() || v.t == T::Str; };
    if (!comparable(x) || !comparable(y)) return {};
    if ((x.t == T::Str) != (y.t == T::Str)) fail("runtime");
    int c = x.t == T::Str ? x.s.compare(y.s) : compareNumbers(x, y);
    switch (op) {
        case K::Lt: return Value::boolean(c < 0);
        case K::Lte: return Value::boolean(c <= 0);
        case K::Gt: return Value::boolean(c > 0);
        default: return Value::boolean(c >= 0);
    }
}

Value visit(const Node& n, const Value& v) {
    switch (n.n) {
        case N::Identity: case N::Current: return v;
        case N::Literal: return n.literal;
        case N::Field: {
            if (v.t != T::Obj) return {};
            const Value* found = find(*v.o, n.name);
            return found ? *found : Value{};
        }
        case N::Chain: case N::IndexExpr: {
            Value r = v;
            for (auto& kid : n.kids) r = visit(*kid, r);
            return r;
        }
        case N::Index: {
            if (v.t != T::Arr) return {};
            int64_t size = static_cast<int64_t>(v.a->size()), i = n.part[0];
            if (i < -size || i >= size) return {};
            return (*v.a)[i < 0 ? i + size : i];
        }
        case N::Slice: return v.t == T::Arr ? slice(n, *v.a) : Value{};
        case N::Projection: {
            Value base = visit(*n.kids[0], v);
            return base.t == T::Arr ? project(*n.kids[1], *base.a) : Value{};
        }
        case N::ValueProjection: {
            Value base = visit(*n.kids[0], v);
            if (base.t != T::Obj) return {};
            Array values;
            for (auto& kv : *base.o) values.push_back(kv.second);
            return project(*n.kids[1], values);
        }
        case N::FilterProjection: {
            Value base = visit(*n.kids[0], v);
            if (base.t != T::Arr) return {};
            Array out;
            for (auto& x : *base.a) {
                if (isFalse(visit(*n.kids[2], x))) continue;
                Value r = visit(*n.kids[1], x);
                if (r.t != T::Null) out.push_back(std::move(r));
            }
            return Value::arr(std::move(out));
        }
        case N::Flatten: {
            Value base = visit(*n.kids[0], v);
            if (base.t != T::Arr) return {};
            Array out;
            for (auto& x : *base.a) {
                if (x.t == T::Arr) out.insert(out.end(), x.a->begin(), x.a->end());
                else out.push_back(x);
            }
            return Value::arr(std::move(out));
        }
        case N::Compare: {
            Value x = visit(*n.kids[0], v);
            Value y = visit(*n.kids[1], v);
            return compare(n.op, x, y);
        }
        case N::Or: { Value x = visit(*n.kids[0], v); return isFalse(x) ? visit(*n.kids[1], v) : x; }
        case N::And: { Value x = visit(*n.kids[0], v); return isFalse(x) ? x : visit(*n.kids[1], v); }
        case N::Not: return Value::boolean(isFalse(visit(*n.kids[0], v)));
        case N::MultiList: {
            if (v.t == T::Null) return {};
            Array out;
            for (auto& kid : n.kids) out.push_back(visit(*kid, v));
            return Value::arr(std::move(out));
        }
        case N::MultiDict: {
            if (v.t == T::Null) return {};
            Members out;
            for (size_t i = 0; i < n.kids.size(); i++) assign(out, n.keys[i], visit(*n.kids[i], v));
            return Value::obj(std::move(out));
        }
        case N::Call: {
            std::vector<Value> args;
            for (auto& kid : n.kids) args.push_back(visit(*kid, v));
            return callFunction(n.name, args);
        }
        case N::Expref: return Value::expref(n.kids[0].get());
    }
    return {};
}

// ------------------------------------------------------------------ functions
enum : unsigned {
    kNum = 1, kStr = 2, kArr = 4, kObj = 8, kExp = 16, kArrNum = 32, kArrStr = 64, kAny = 0
};

using Args = const std::vector<Value>&;
struct Function {
    std::vector<unsigned> types;
    bool variadic;
    std::function<Value(Args)> run;
};

bool allOf(const Array& a, bool strings) {
    return std::all_of(a.begin(), a.end(), [&](const Value& v) { return strings ? v.t == T::Str : v.isNumber(); });
}

void checkType(const Value& v, unsigned types) {
    if (types == kAny) return;
    bool ok = (types & kNum && v.isNumber()) || (types & kStr && v.t == T::Str) || (types & kArr && v.t == T::Arr) ||
              (types & kObj && v.t == T::Obj) || (types & kExp && v.t == T::Expref);
    if (!ok && v.t == T::Arr) ok = (types & kArrNum && allOf(*v.a, false)) || (types & kArrStr && allOf(*v.a, true));
    if (!ok) fail("invalid-type");
}

bool less(const Value& x, const Value& y) {
    if (x.t == T::Str && y.t == T::Str) return x.s < y.s;  // UTF-8 byte order is code point order
    if (x.isNumber() && y.isNumber()) return compareNumbers(x, y) < 0;
    fail("runtime");
}

Value sortKey(const Value& fn, const Value& x) {
    Value key = visit(*fn.e, x);
    if (!key.isNumber() && key.t != T::Str) fail("invalid-type");
    return key;
}

Value sum(const Array& a) {
    size_t i = 0;
    int64_t whole = 0;
    while (i < a.size() && a[i].t == T::Int) whole += a[i++].i;
    if (i == a.size()) return Value::integer(whole);
    // Python 3.12+ adds floats with Neumaier compensation.
    double total = static_cast<double>(whole), lost = 0;
    for (; i < a.size(); i++) {
        double x = a[i].num(), t = total + x;
        lost += std::fabs(total) >= std::fabs(x) ? (total - t) + x : (x - t) + total;
        total = t;
    }
    return Value::real(total + lost);
}

Value extreme(const Array& a, bool wantMax) {
    if (a.empty()) return {};
    const Value* best = &a[0];
    for (auto& x : a) if (wantMax ? less(*best, x) : less(x, *best)) best = &x;
    return *best;
}

Value extremeBy(const Array& a, const Value& fn, bool wantMax) {
    if (a.empty()) return {};
    const Value* best = &a[0];
    Value bestKey = sortKey(fn, a[0]);
    for (size_t i = 1; i < a.size(); i++) {
        Value key = sortKey(fn, a[i]);
        if (wantMax ? less(bestKey, key) : less(key, bestKey)) { best = &a[i]; bestKey = key; }
    }
    return *best;
}

Value sortBy(const Array& a, const Value& fn) {
    if (a.empty()) return Value::arr({});
    std::vector<std::pair<Value, const Value*>> keyed;
    for (auto& x : a) {
        Value key = sortKey(fn, x);
        if (!keyed.empty() && (key.t == T::Str) != (keyed[0].first.t == T::Str)) fail("invalid-type");
        keyed.emplace_back(std::move(key), &x);
    }
    std::stable_sort(keyed.begin(), keyed.end(), [](auto& x, auto& y) { return less(x.first, y.first); });
    Array out;
    for (auto& k : keyed) out.push_back(*k.second);
    return Value::arr(std::move(out));
}

// Digits with single underscores between them, as int() and float() accept.
bool readDigits(const std::string& s, size_t& p, std::string& out) {
    auto digit = [&](size_t i) { return i < s.size() && s[i] >= '0' && s[i] <= '9'; };
    if (!digit(p)) return false;
    while (digit(p) || (p < s.size() && s[p] == '_' && digit(p + 1))) {
        if (s[p] != '_') out += s[p];
        p++;
    }
    return true;
}

Value toNumber(const std::string& raw) {
    const char* blank = " \t\n\r\v\f";
    size_t from = raw.find_first_not_of(blank);
    if (from == std::string::npos) return {};
    std::string s = raw.substr(from, raw.find_last_not_of(blank) - from + 1), clean;
    size_t p = 0;
    if (s[p] == '+' || s[p] == '-') { if (s[p] == '-') clean += '-'; p++; }
    bool whole = readDigits(s, p, clean);
    if (whole && p == s.size()) {
        int64_t n = 0;
        auto r = std::from_chars(clean.data(), clean.data() + clean.size(), n);
        if (r.ec == std::errc()) return Value::integer(n);
        return Value::real(std::strtod(clean.c_str(), nullptr));
    }
    if (!whole) {
        std::string w;
        for (char c : s.substr(p)) w += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        double sign = clean == "-" ? -1 : 1;
        if (w == "inf" || w == "infinity") return Value::real(sign * INFINITY);
        if (w == "nan") return Value::real(NAN);
    }
    bool fraction = false;
    if (p < s.size() && s[p] == '.') { clean += '.'; p++; fraction = readDigits(s, p, clean); }
    if (!whole && !fraction) return {};
    if (p < s.size() && (s[p] == 'e' || s[p] == 'E')) {
        clean += 'e';
        p++;
        if (p < s.size() && (s[p] == '+' || s[p] == '-')) clean += s[p++];
        if (!readDigits(s, p, clean)) return {};
    }
    if (p != s.size()) return {};
    return Value::real(std::strtod(clean.c_str(), nullptr));
}

const std::map<std::string, Function>& functions() {
    static const std::map<std::string, Function> table = {
        {"abs", {{kNum}, false, [](Args a) {
            return a[0].t == T::Int ? Value::integer(std::llabs(a[0].i)) : Value::real(std::fabs(a[0].d)); }}},
        {"avg", {{kArrNum}, false, [](Args a) {
            return a[0].a->empty() ? Value{} : Value::real(sum(*a[0].a).num() / static_cast<double>(a[0].a->size())); }}},
        {"not_null", {{kAny}, true, [](Args a) {
            for (auto& v : a) if (v.t != T::Null) return v;
            return Value{}; }}},
        {"to_array", {{kAny}, false, [](Args a) { return a[0].t == T::Arr ? a[0] : Value::arr({a[0]}); }}},
        {"to_string", {{kAny}, false, [](Args a) {
            if (a[0].t == T::Str) return a[0];
            std::string out;
            write(out, a[0]);
            return Value::str(out); }}},
        {"to_number", {{kAny}, false, [](Args a) {
            return a[0].isNumber() ? a[0] : a[0].t == T::Str ? toNumber(a[0].s) : Value{}; }}},
        {"contains", {{kArr | kStr, kAny}, false, [](Args a) {
            if (a[0].t == T::Arr)
                return Value::boolean(std::any_of(a[0].a->begin(), a[0].a->end(),
                                                  [&](const Value& v) { return pyEquals(v, a[1]); }));
            if (a[1].t != T::Str) fail("runtime");
            return Value::boolean(a[0].s.find(a[1].s) != std::string::npos); }}},
        {"length", {{kStr | kArr | kObj}, false, [](Args a) {
            size_t n = a[0].t == T::Str ? codePoints(a[0].s).size() : a[0].t == T::Arr ? a[0].a->size() : a[0].o->size();
            return Value::integer(static_cast<int64_t>(n)); }}},
        {"ends_with", {{kStr, kStr}, false, [](Args a) {
            const std::string &s = a[0].s, &x = a[1].s;
            return Value::boolean(s.size() >= x.size() && s.compare(s.size() - x.size(), x.size(), x) == 0); }}},
        {"starts_with", {{kStr, kStr}, false, [](Args a) {
            return Value::boolean(a[0].s.compare(0, a[1].s.size(), a[1].s) == 0); }}},
        {"reverse", {{kArr | kStr}, false, [](Args a) {
            if (a[0].t == T::Arr) return Value::arr(Array(a[0].a->rbegin(), a[0].a->rend()));
            auto cps = codePoints(a[0].s);
            std::string out;
            for (size_t i = cps.size(); i-- > 0;) appendUtf8(out, cps[i]);
            return Value::str(out); }}},
        {"ceil", {{kNum}, false, [](Args a) {
            return a[0].t == T::Int ? a[0] : Value::integer(static_cast<int64_t>(std::ceil(a[0].d))); }}},
        {"floor", {{kNum}, false, [](Args a) {
            return a[0].t == T::Int ? a[0] : Value::integer(static_cast<int64_t>(std::floor(a[0].d))); }}},
        {"join", {{kStr, kArrStr}, false, [](Args a) {
            std::string out;
            for (size_t i = 0; i < a[1].a->size(); i++) out += (i ? a[0].s : "") + (*a[1].a)[i].s;
            return Value::str(out); }}},
        {"map", {{kExp, kArr}, false, [](Args a) {
            Array out;
            for (auto& x : *a[1].a) out.push_back(visit(*a[0].e, x));
            return Value::arr(std::move(out)); }}},
        {"max", {{kArrNum | kArrStr}, false, [](Args a) { return extreme(*a[0].a, true); }}},
        {"min", {{kArrNum | kArrStr}, false, [](Args a) { return extreme(*a[0].a, false); }}},
        {"merge", {{kObj}, true, [](Args a) {
            Members out;
            for (size_t i = 0; i < a.size(); i++) {
                if (a[i].t != T::Obj) fail("runtime");  // the reference type-checks only the first argument
                for (auto& kv : *a[i].o) assign(out, kv.first, kv.second);
            }
            return Value::obj(std::move(out)); }}},
        {"sort", {{kArrNum | kArrStr}, false, [](Args a) {
            Array out = *a[0].a;
            std::stable_sort(out.begin(), out.end(), less);
            return Value::arr(std::move(out)); }}},
        {"sum", {{kArrNum}, false, [](Args a) { return sum(*a[0].a); }}},
        {"keys", {{kObj}, false, [](Args a) {
            Array out;
            for (auto& kv : *a[0].o) out.push_back(Value::str(kv.first));
            return Value::arr(std::move(out)); }}},
        {"values", {{kObj}, false, [](Args a) {
            Array out;
            for (auto& kv : *a[0].o) out.push_back(kv.second);
            return Value::arr(std::move(out)); }}},
        {"type", {{kAny}, false, [](Args a) {
            switch (a[0].t) {
                case T::Null: return Value::str("null");
                case T::Bool: return Value::str("boolean");
                case T::Int: case T::Real: return Value::str("number");
                case T::Str: return Value::str("string");
                case T::Arr: return Value::str("array");
                case T::Obj: return Value::str("object");
                default: return Value{};
            } }}},
        {"sort_by", {{kArr, kExp}, false, [](Args a) { return sortBy(*a[0].a, a[1]); }}},
        {"min_by", {{kArr, kExp}, false, [](Args a) { return extremeBy(*a[0].a, a[1], false); }}},
        {"max_by", {{kArr, kExp}, false, [](Args a) { return extremeBy(*a[0].a, a[1], true); }}},
    };
    return table;
}

Value callFunction(const std::string& name, const std::vector<Value>& args) {
    auto it = functions().find(name);
    if (it == functions().end()) fail("unknown-function");
    const Function& f = it->second;
    if (f.variadic ? args.size() < f.types.size() : args.size() != f.types.size()) fail("invalid-arity");
    for (size_t i = 0; i < f.types.size(); i++) checkType(args[i], f.types[i]);
    return f.run(args);
}

int main() {
    std::string in((std::istreambuf_iterator<char>(std::cin)), {});
    try {
        Value request = JsonReader(in).parse();
        const Value* expression = request.t == T::Obj ? find(*request.o, "expression") : nullptr;
        const Value* given = request.t == T::Obj ? find(*request.o, "given") : nullptr;
        if (!expression || expression->t != T::Str || !given) throw BadJson{};
        NodePtr ast = Parser(tokenize(expression->s)).parse();
        std::string out;
        write(out, visit(*ast, *given));
        std::cout << out << "\n";
        return 0;
    } catch (Error& e) {
        std::cout << e.kind << "\n";
        return 2;
    } catch (BadJson&) {
        std::cerr << "bad request\n";
        return 1;
    }
}
