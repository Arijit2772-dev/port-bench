"""Write the public examples and the hidden cases. Expected answers come from the Python reference.

Three sources: the official compliance suite, hand-written cases for behaviour a port tends to
miss, and random expressions. Each case has a group and a kind (value, null, error).
"""
import json
import random

from reference import ROOT, outcome

SEED = 20261230
RANDOM_PER_GROUP = {"access": 260, "projection": 320, "logic": 260, "function": 420, "syntax": 260}

DATA = [
    {"a": {"b": [1, 2, {"c": "x"}], "c": None}, "n": -3, "f": 2.5, "s": "héllo", "t": True, "e": [], "o": {}},
    {"items": [{"k": "b", "v": 3, "tags": ["x", "y"]}, {"k": "a", "v": 1, "tags": []},
               {"k": "c", "v": 3, "tags": ["x"]}, {"k": "a", "v": 0, "tags": ["z", ["w"]]}],
     "map": {"one": {"v": 1}, "two": {"v": 2}, "none": None}, "lim": 2},
    {"m": [[1, 2, 3], [4, [5, 6]], [], 7, None], "z": [0, 1, False, True, "", None], "s": ["b", "a", "é", "😀", "Z"]},
    {"nums": [3, 1.5, -2, 10, 0.25], "ints": [5, 3, 9, 3], "str": "a,b", "num": "12", "bad": "1x", "real": "-2.50"},
    [{"a": 1, "b": {"c": [1, 2]}}, {"a": 2, "b": {"c": []}}, {"a": None, "b": None}, 5, "s", [1, [2]]],
]

# (group, expression, given)
TRICKY = [
    ("logic", "a == b", {"a": 1, "b": True}), ("logic", "a == b", {"a": 0, "b": False}),
    ("logic", "a == b", {"a": [1], "b": [True]}), ("logic", "a != b", {"a": {"k": 0}, "b": {"k": False}}),
    ("logic", "a == b", {"a": 1, "b": 1.0}), ("logic", "a == b", {"a": {"x": 1, "y": 2}, "b": {"y": 2, "x": 1}}),
    ("logic", "!a", {"a": 0}), ("logic", "!a", {"a": 0.0}), ("logic", "!a", {"a": ""}), ("logic", "!a", {"a": {}}),
    ("logic", "a || b", {"a": 0, "b": 5}), ("logic", "a && b", {"a": 0, "b": 5}), ("logic", "a && b", {"a": [], "b": 5}),
    ("logic", "a < b", {"a": "Z", "b": "a"}), ("logic", "a < b", {"a": "é", "b": "😀"}), ("logic", "a < b", {"a": None, "b": 1}),
    ("logic", "a < b", {"a": True, "b": 2}), ("logic", "a <= `1.0`", {"a": 1}),
    ("logic", "a > b", {"a": 9007199254740993, "b": 9007199254740992.0}),
    ("function", "contains(a, b)", {"a": [1, 2], "b": True}), ("function", "contains(a, b)", {"a": [[0]], "b": [False]}),
    ("function", "contains(a, `null`)", {"a": [None]}), ("function", "contains(a, '')", {"a": "x"}),
    ("function", "length(@)", "héllo😀"), ("function", "reverse(@)", "aé😀z"), ("function", "length(@)", ""),
    ("function", "to_string(@)", {"é": "😀\n\u0001\u007f\"\\/"}), ("function", "to_string(@)", [1.0, 1e16, 1e-5, 0.0001, 123456789012345680.0]),
    ("function", "to_string(@)", [-0.0, 1.5e300, 5e-324, 0.1, 100.0]), ("function", "to_string(@)", {"b": 1, "a": [None, True]}),
    ("function", "to_number(@)", " 12 "), ("function", "to_number(@)", "1_000"), ("function", "to_number(@)", "1__0"),
    ("function", "to_number(@)", ".5"), ("function", "to_number(@)", "5."), ("function", "to_number(@)", "+7"),
    ("function", "to_number(@)", "007"), ("function", "to_number(@)", "1e3"), ("function", "to_number(@)", "0x10"),
    ("function", "to_number(@)", "1 2"), ("function", "to_number(@)", ""), ("function", "to_number(@)", "-"),
    ("function", "to_number(@)", True), ("function", "to_number(@)", "_1"), ("function", "to_number(@)", "1_"),
    ("function", "avg(@)", []), ("function", "sum(@)", []), ("function", "sum(@)", [0.1] * 10), ("function", "avg(@)", [1, 2]),
    ("function", "max(@)", []), ("function", "sum(@)", [1, True]), ("function", "max(@)", [1, "a"]),
    ("function", "ceil(@)", -1.5), ("function", "floor(@)", -1.5), ("function", "abs(@)", True), ("function", "ceil(@)", 3),
    ("function", "sort_by(@, &a)", [{"a": 2, "i": 0}, {"a": 1, "i": 1}, {"a": 2, "i": 2}, {"a": 1.0, "i": 3}]),
    ("function", "sort_by(@, &a)", [{"a": 2}, {"a": "x"}]), ("function", "sort_by(@, &a)", [{"a": None}]),
    ("function", "sort_by(@, &a)", []), ("function", "min_by(@, &a)", [{"a": 1, "i": 0}, {"a": 1, "i": 1}]),
    ("function", "max_by(@, &a)", [{"a": 1, "i": 0}, {"a": 1, "i": 1}]), ("function", "min_by(@, &a)", [{"a": True}]),
    ("function", "sort_by(@, a)", [{"a": 1}]), ("function", "map(&a, @)", [{"a": 1}, {}, 3]),
    ("function", "type(&a)", {}), ("function", "length(&a)", {}), ("function", "nope(nope2(a))", {}),
    ("function", "nope(abs('x'))", {}), ("function", "abs()", {}), ("function", "abs(`1`, `2`)", {}), ("function", "not_null()", {}),
    ("function", "not_null(a, b, `3`)", {"b": False}), ("function", "merge(a, b)", {"a": {"x": 1, "y": 2}, "b": {"x": 3}}),
    ("function", "keys(merge(a, b))", {"a": {"x": 1, "y": 2}, "b": {"z": 0, "x": 3}}),
    ("function", "join(', ', @)", ["a"]), ("function", "join(', ', @)", ["a", 1]), ("function", "join('-', @)", []),
    ("function", "values(@)", {"z": 1, "a": 2}), ("function", "to_array(@)", None), ("function", "to_array(@)", [1]),
    ("projection", "a[0][1:]", {"a": [[1, 2, 3]]}), ("projection", "a[0][:2].b", {"a": [[{"b": 1}, {"b": 2}]]}),
    ("projection", "a[0][:2][0]", {"a": [[[1], [2]]]}), ("projection", "a[:2][0]", {"a": [[1, 3], [2]]}),
    ("projection", "[*][0]", [[1, 2], [3], [], 4]), ("projection", "[][0]", [[[1], 2], [[3]]]), ("projection", "[*] | [0]", [[1], [2]]),
    ("projection", "a[*].b", {"a": {"b": 1}}), ("projection", "a.*.b", {"a": [1]}), ("projection", "*.*", {"a": {"x": None, "y": 1}, "b": 2}),
    ("projection", "[?a][].b", [{"a": 1, "b": 2}, {"a": "", "b": 3}]), ("projection", "[?@ == `1`]", [1, True, 1.0]),
    ("projection", "a[].b[]", {"a": [[{"b": [1, [2]]}], {"b": 3}]}), ("projection", "[*].[a, b]", [{"a": 1}, None, {"b": 2}]),
    ("projection", "[::-1]", [1, 2, 3]), ("projection", "[5:0:-2]", [0, 1, 2, 3, 4]), ("projection", "[-2:]", [1, 2, 3]),
    ("projection", "[::0]", [1]), ("projection", "[::0]", "s"), ("projection", "[-100:100:3]", list(range(8))),
    ("projection", "[1 2:3]", [0, 1, 2, 3]), ("projection", "[:99999999999999999999]", [1, 2]),
    ("access", "[99999999999999999999]", [1]), ("access", "[-1]", [1, 2]), ("access", "[-3]", [1, 2]), ("access", "a[0]", {"a": "xy"}),
    ("access", '"a b"."c\\"d"', {"a b": {'c"d': 1}}), ("access", '"\\u00e9"', {"é": 1}), ("access", "`foo`", {}), ("access", "`  foo`", {}),
    ("access", "` 1 `", {}), ("access", "`01`", {}), ("access", "`[1, {\"a\": 2}]`[1].a", {}), ("access", "`a\\`b`", {}),
    ("access", "'it\\'s'", {}), ("access", "'\\n'", {}), ("access", "``", {}), ("access", "''", {}), ("access", "`{\"a\":1,\"a\":2}`", {}),
    ("access", "{a: `1`, b: `2`, a: `3`} | keys(@)", {}), ("access", "{a: x}", None), ("access", "[a, a]", {"a": 1}),
    ("syntax", "", {}), ("syntax", " ", {}), ("syntax", "abs(`1`,)", {}), ("syntax", "not_null(a b)", {"b": 2}),
    ("syntax", "{a: b c: d}", {"b": 1, "d": 2}), ("syntax", "{a: b,}", {}), ("syntax", "{}", {}), ("syntax", "[a,]", {}),
    ("syntax", '"a"(b)', {}), ("syntax", "(a)(b)", {}), ("syntax", "a.'b'", {}), ("syntax", "a.b(`1`)", {}), ("syntax", "a = b", {}),
    ("syntax", "a[1:2:3:4]", {}), ("syntax", "a[-]", {}), ("syntax", "a!b", {}), ("syntax", "'abc", {}), ("syntax", '"\\x"', {}),
    ("syntax", '"a\nb"', {}), ("syntax", "`\"a`", {}), ("syntax", "é", {}), ("syntax", "a..b", {}), ("syntax", "*a", {}),
    ("syntax", "a[*", {}), ("syntax", "a.[b]", {"a": {"b": 1}}), ("syntax", "a[b]", {}), ("syntax", "@.a", {"a": 1}), ("syntax", "a.@", {}),
    ("syntax", "a || ", {}), ("syntax", "!!a", {"a": 1}), ("syntax", "(a", {}), ("syntax", "a)", {}), ("syntax", "&a", {}),
]

GROUP_OF_FILE = {
    "access": ["basic", "escape", "identifiers", "current", "literal", "unicode"],
    "projection": ["indices", "multiselect", "slice", "wildcard", "pipe"],
    "logic": ["boolean", "filters"], "function": ["functions"], "syntax": ["syntax"],
}


class Maker:
    """Random expressions, biased toward names and shapes that exist in the data."""

    def __init__(self, rng):
        self.r = rng

    def name(self):
        return self.r.choice("a b c n f s t e o items map lim m z nums ints str num bad real k v tags one two zz".split())

    def field(self):
        return self.name() if self.r.random() < .9 else f'"{self.name()}"'

    def literal(self):
        return self.r.choice(["`1`", "`0`", "`2.5`", "`true`", "`false`", "`null`", "`[1, 2]`", "`{}`", "'x'", "'a'", "''", "`\"b\"`"])

    def access(self, d=0):
        base = self.field()
        for _ in range(self.r.randint(0, 3)):
            base += self.r.choice([f".{self.field()}", f"[{self.r.randint(-3, 3)}]"])
        return base if self.r.random() < .85 else self.r.choice([f"@.{base}", f"[{base}, {self.field()}]", f"{{p: {base}, q: {self.literal()}}}", f"{base} | @"])

    def projection(self, d=0):
        base = self.r.choice(["", self.field(), self.field()])
        for _ in range(self.r.randint(1, 3)):
            s = lambda: self.r.choice(["", str(self.r.randint(-4, 4))])
            step = self.r.choice(["", ":" + self.r.choice(["1", "2", "-1", "-2", "3", ""])])
            parts = ["[*]", "[]", f"[{s()}:{s()}{step}]", f"[?{self.logic(2)}]", f"[{self.r.randint(-2, 2)}]"]
            base += self.r.choice(parts + ([".*", f".{self.field()}", f".[{self.field()}, {self.field()}]"] if base else ["*"]))
        return base + (" | " + self.r.choice(["[0]", "[]", "length(@)", "[-1]"]) if self.r.random() < .15 else "")

    def logic(self, d=0):
        leaf = lambda: self.r.choice([self.field(), self.field(), self.literal(), "@", self.access()])
        if d >= 2 or self.r.random() < .4:
            return f"{leaf()} {self.r.choice(['==', '!=', '<', '<=', '>', '>='])} {leaf()}" if self.r.random() < .7 else "!" + self.field()
        return self.r.choice(["{} && {}", "{} || {}", "!({}) || {}", "({}) && {}", "{} || {} && @"]).format(self.logic(d + 1), self.logic(d + 1))

    def function(self, d=0):
        one = "abs avg ceil floor length max min sort sum keys values type to_array to_string to_number reverse not_null".split()
        arg = self.r.choice([self.field(), self.field(), "@", self.access(), self.projection(), self.literal()]) if d or self.r.random() < .7 else self.function(d + 1)
        roll = self.r.random()
        if roll < .6:
            return f"{self.r.choice(one)}({arg})"
        if roll < .8:
            return f"{self.r.choice(['sort_by', 'min_by', 'max_by'])}({self.r.choice(['items', '@', arg])}, &{self.r.choice(['k', 'v', 'a', 'length(tags)', 'to_string(@)', 'tags'])})"
        return self.r.choice([f"contains({arg}, {self.literal()})", f"join('-', {arg})", f"map(&{self.field()}, {arg})",
                              f"starts_with({arg}, 'a')", f"ends_with({arg}, 'b')", f"merge({arg}, `{{\"a\": 9}}`)", f"{self.name()}({arg})", f"length({arg}, @)"])

    def syntax(self, d=0):
        text = getattr(self, self.r.choice(["access", "projection", "logic", "function"]))()
        for _ in range(self.r.randint(1, 2)):  # break a good expression
            i = self.r.randrange(len(text) + 1)
            j = min(len(text), i + self.r.choice([0, 1, 1, 2]))
            text = text[:i] + self.r.choice(["", "", ".", "[", "]", "(", ")", ",", ":", "*", "&", "|", "!", "=", "'", "`", "-", "?", " ", "{", "}"]) + text[j:]
        return text


def kind(result):
    return "error" if "error" in result else "null" if result["ok"] is None else "value"


def main():
    rng = random.Random(SEED)
    cases, seen, dropped = [], set(), 0

    def add(group, source, expression, given):
        nonlocal dropped
        key = json.dumps([expression, given])
        if key in seen:
            return False
        seen.add(key)
        result = outcome(expression, given)
        if result is None:  # the reference crashed or gave something that is not JSON: no fair answer
            dropped += 1
            return False
        cases.append({"group": group, "source": source, "kind": kind(result),
                      "expression": expression, "given": given, "expect": result})
        return True

    for group, files in GROUP_OF_FILE.items():
        for name in files:
            for block in json.loads((ROOT / f"tools/compliance/{name}.json").read_text()):
                for case in block["cases"]:
                    add(group, "compliance", case["expression"], block["given"])
    for group, expression, given in TRICKY:
        add(group, "tricky", expression, given)
    maker = Maker(rng)
    for group, count in RANDOM_PER_GROUP.items():
        kinds = {"value": 0, "null": 0, "error": 0}
        # Nulls and errors are the easy random outcomes, so they are capped.
        cap = {"value": count, "null": count // 5, "error": count // 4 if group != "syntax" else count}
        while sum(kinds.values()) < count:
            before = len(cases)
            expression, given = getattr(maker, group)(), rng.choice(DATA)
            result = outcome(expression, given)
            if result and kinds[kind(result)] < cap[kind(result)] and add(group, "random", expression, given):
                kinds[cases[before]["kind"]] += 1

    public = []
    for group in GROUP_OF_FILE:  # shown to the agent, and removed from the hidden set
        pool = [c for c in cases if c["group"] == group and c["source"] == "compliance"]
        public += rng.sample(pool, 12)
    hidden = [c for c in cases if c not in public]

    def dump(path, rows, keep):
        path.write_text("".join(json.dumps({k: c[k] for k in keep}) + "\n" for c in rows))

    dump(ROOT / "task/environment/examples.jsonl", public, ["expression", "given", "expect"])
    dump(ROOT / "task/tests/hidden.jsonl", hidden, ["group", "source", "kind", "expression", "given", "expect"])
    table = {}
    for c in hidden:
        table.setdefault(c["group"], {}).setdefault(c["kind"], 0)
        table[c["group"]][c["kind"]] += 1
    print(f"{len(public)} public, {len(hidden)} hidden, {dropped} dropped\n" + json.dumps(table, indent=1))


if __name__ == "__main__":
    main()
