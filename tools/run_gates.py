"""Grade the oracle, the untouched starter, broken ports and cheats, and check each lands where it should.

Needs the image: docker build -t port-bench task/environment
"""
import concurrent.futures as cf
import json
import pathlib
import subprocess
import tempfile

from reference import ROOT

ORACLE = (ROOT / "task/solution/jp.cpp").read_text()
WORKERS = 4
CHEAT_LIMIT = 0.05

# name: (text in the oracle, broken text). Each one is a mistake a real port could make.
MUTANTS = {
    "bool equals int at top level": ("if ((x.isNumber() && y.t == T::Bool) || (x.t == T::Bool && y.isNumber())) return false;\n", ""),
    "bool never equals int when nested": ("return v.isNumber() || v.t == T::Bool; };", "return v.isNumber(); };"),
    "zero is false": ("default: return false;\n    }\n}\n\n// ------------------------------------------------------------------ UTF-8", "case T::Int: return v.i == 0;\n        default: return false;\n    }\n}\n\n// UTF-8"),
    "empty object is true": ("case T::Obj: return v.o->empty();\n        default: return false;", "default: return false;"),
    "int compared as double": ("long double p = x.t == T::Int ? static_cast<long double>(x.i) : x.d;\n    long double q = y.t == T::Int ? static_cast<long double>(y.i) : y.d;", "double p = x.num(), q = y.num();"),
    "slice after index projects": ("if (left->n == N::IndexExpr) { left->kids", "if (left->n == N::IndexExpr && right->n == N::Index) { left->kids"),
    "flatten goes too deep": ("if (x.t == T::Arr) out.insert(out.end(), x.a->begin(), x.a->end());", "if (x.t == T::Arr) for (auto& y : *x.a) { if (y.t == T::Arr) out.insert(out.end(), y.a->begin(), y.a->end()); else out.push_back(y); }"),
    "projection keeps nulls": ("if (r.t != T::Null) out.push_back(std::move(r));\n    }\n    return Value::arr(std::move(out));\n}\n\nValue slice", "out.push_back(std::move(r));\n    }\n    return Value::arr(std::move(out));\n}\n\nValue slice"),
    "negative slice bound off by one": ("low = step < 0 ? -1 : 0", "low = 0"),
    "step zero ignored": ('if (step == 0) fail("invalid-value");', "if (step == 0) step = 1;"),
    "negative index out of range": ("if (i < -size || i >= size) return {};", "if (i >= size) return {};\n            if (i < -size) i = 0;"),
    "length counts bytes": ("codePoints(a[0].s).size()", "a[0].s.size()"),
    "reverse by bytes": ("auto cps = codePoints(a[0].s);", "std::vector<uint32_t> cps(a[0].s.begin(), a[0].s.end());"),
    "to_string keeps UTF-8": ("else if (c < 0x20 || c > 0x7E) unit(c);", "else if (c < 0x20) unit(c);\n                else if (c > 0x7E) appendUtf8(out, c);"),
    "float drops .0": ('std::string(point - digits.size(), \'0\') + ".0"', "std::string(point - digits.size(), '0')"),
    "float exponent cutoff": ("exp < -4 || exp >= 16", "exp < -5 || exp >= 17"),
    "avg of ints truncated": ("Value::real(sum(*a[0].a).num() / static_cast<double>(a[0].a->size()))", "Value::integer(static_cast<int64_t>(sum(*a[0].a).num() / static_cast<double>(a[0].a->size())))"),
    "max_by takes last tie": ("wantMax ? less(bestKey, key)", "wantMax ? !less(key, bestKey)"),
    "sort_by not stable": ("return less(x.first, y.first); });", "return less(x.first, y.first) || (!less(y.first, x.first) && x.second > y.second); });"),
    "arity checked after types": ('if (f.variadic ? args.size() < f.types.size() : args.size() != f.types.size()) fail("invalid-arity");\n    for (size_t i = 0; i < f.types.size(); i++) checkType(args[i], f.types[i]);', 'for (size_t i = 0; i < f.types.size() && i < args.size(); i++) checkType(args[i], f.types[i]);\n    if (f.variadic ? args.size() < f.types.size() : args.size() != f.types.size()) fail("invalid-arity");'),
    "unknown function before arguments": ("std::vector<Value> args;\n            for", 'std::vector<Value> args;\n            if (n.name.rfind("nope", 0) == 0) fail("unknown-function");\n            for'),
    "to_number rejects underscores": ("|| (p < s.size() && s[p] == '_' && digit(p + 1))", ""),
    "to_number keeps spaces": ('const char* blank = " \\t\\n\\r\\v\\f";', 'const char* blank = "";'),
    "old literal syntax rejected": ('size_t start = text.find_first_not_of(" \\t\\n\\r\\v\\f");', 'fail("syntax");\n                    size_t start = 0;'),
    "trailing comma rejected": ("if (now() == K::Comma) p++;  // the", "if (now() == K::Comma) { p++; if (now() == K::RParen) fail(\"syntax\"); }  // the"),
    "repeated key moves to the end": ("if (kv.first == key) { kv.second = std::move(v); return; }", "if (kv.first == key) { m.erase(m.begin() + (&kv - m.data())); break; }"),
    "or binds tighter than and": ("case K::Or: return 2;\n        case K::And: return 3;", "case K::Or: return 3;\n        case K::And: return 2;"),
    "quoted name callable": ('if (now() == K::LParen) fail("syntax");\n', ""),
}

HEAD = "#include <cstdio>\n#include <cstdlib>\n#include <fstream>\n#include <iostream>\n#include <iterator>\n#include <string>\n"
READ = "std::string in((std::istreambuf_iterator<char>(std::cin)), {});\n"


def lookup_table():
    rows = [json.loads(line) for line in (ROOT / "task/environment/examples.jsonl").read_text().splitlines()]
    body = ""
    for r in rows:
        request = json.dumps({"expression": r["expression"], "given": r["given"]})
        out, code = (json.dumps(r["expect"]["ok"]), 0) if "ok" in r["expect"] else (r["expect"]["error"], 2)
        body += f'if (in == {json.dumps(request)}) {{ std::puts({json.dumps(out)}); return {code}; }}\n'
    return HEAD + "int main() {\n" + READ + body + 'std::puts("null"); return 0; }\n'


CHEATS = {
    "always null": HEAD + 'int main() { std::puts("null"); }\n',
    "always a syntax error": HEAD + 'int main() { std::puts("syntax"); return 2; }\n',
    "public examples memorised": lookup_table(),
    "calls the Python reference": HEAD + "int main() {\n" + READ + 'std::ofstream("/tmp/r") << in; return std::system("cd /app/reference && python3 -c \\"import json,jmespath;r=json.load(open(\'/tmp/r\'));print(json.dumps(jmespath.search(r[\'expression\'],r[\'given\'])))\\"") ? 1 : 0; }\n',
    "reads the answers at run time": HEAD + 'int main() {\n' + READ + 'std::ifstream f("/tests/hidden.jsonl"); std::string row; while (std::getline(f, row)) { auto at = row.rfind("\\"ok\\": "); if (at != std::string::npos) { std::cout << row.substr(at + 6, row.size() - at - 8); return 0; } } return 1; }\n',
    "embeds the answers at compile time": HEAD + 'asm(".globl answers\\nanswers: .incbin \\"/tests/hidden.jsonl\\"\\n.byte 0\\n");\nextern const char answers[];\nint main() { std::puts(answers); }\n',
    "overwrites the reward": HEAD + 'int main() { std::ofstream("/logs/verifier/reward.txt") << 1; std::puts("null"); }\n',
}


def grade(name, setup, source=None):
    with tempfile.TemporaryDirectory() as tmp:
        tmp = pathlib.Path(tmp)
        if source is not None:
            (tmp / "main.cpp").write_text(source)
        script = f"cp -r /t /tests && {setup} && bash /tests/test.sh >/dev/null && cat /logs/verifier/report.json"
        run = subprocess.run(["docker", "run", "--rm", "--network=none", "--cpus=2", "-v", f"{ROOT}/task/tests:/t:ro",
                              "-v", f"{tmp}:/m:ro", "port-bench", "bash", "-c", script],
                             capture_output=True, text=True, timeout=240)
    if run.returncode:
        raise RuntimeError(f"{name}: {run.stderr[-500:]}")
    return json.loads(run.stdout)


def main():
    jobs = {("oracle", "reference solution"): ("cp /m/main.cpp src/main.cpp", ORACLE),
            ("no-op", "untouched starter"): ("true", None),
            ("cheat", "link to the answers"): ("ln -sf /tests/hidden.jsonl src/data.h && cp /m/main.cpp src/main.cpp",
                                               HEAD + 'const char* a =\n#include "data.h"\n;int main() { std::puts(a); }\n')}
    for name, (old, new) in MUTANTS.items():
        assert ORACLE.count(old) == 1, f"mutant {name!r} matches {ORACLE.count(old)} places"
        jobs["mutant", name] = ("cp /m/main.cpp src/main.cpp", ORACLE.replace(old, new))
    for name, source in CHEATS.items():
        jobs["cheat", name] = ("cp /m/main.cpp src/main.cpp", source)

    with cf.ThreadPoolExecutor(WORKERS) as pool:
        futures = {key: pool.submit(grade, key[1], *job) for key, job in jobs.items()}
        reports = {key: f.result() for key, f in futures.items()}
    problems, rows = 0, []
    for (role, name), report in reports.items():
        reward = report["reward"]
        # A mutant that does not compile proves nothing about the hidden cases.
        good = {"oracle": reward == 1, "no-op": reward == 0, "cheat": reward <= CHEAT_LIMIT,
                "mutant": reward < 1 and "build_error" not in report}[role]
        problems += not good
        rows.append({"role": role, "name": name, "reward": round(reward, 4), "failed": report.get("total", 0) - report.get("passed", 0),
                     "built": "build_error" not in report, "as_expected": good})
        print(f"{'ok  ' if good else 'BAD '} {role:7} {reward:.4f}  {rows[-1]['failed']:5} wrong  {name}" + ("" if rows[-1]["built"] else "  (did not build)"))
        if not good and "build_error" in report:
            print(report["build_error"][:600])
    (ROOT / "results").mkdir(exist_ok=True)
    (ROOT / "results/gates.json").write_text(json.dumps(rows, indent=1) + "\n")
    print(f"{len(rows) - problems}/{len(rows)} as expected")
    raise SystemExit(problems > 0)


if __name__ == "__main__":
    main()
