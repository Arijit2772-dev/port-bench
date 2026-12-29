"""Build the submitted C++ and compare it with recorded answers from the Python reference."""
import json
import math
import multiprocessing
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
NOBODY = 65534
TIMEOUT = 2
SMALL = 10  # a kind with fewer cases than this is counted with the values of its group


def same(want, got):
    """JSON equality: 1 equals 1.0, but true never equals 1. Key order is ignored."""
    if isinstance(want, bool) or isinstance(got, bool):
        return want is got
    if isinstance(want, (int, float)) and isinstance(got, (int, float)):
        return want == got or math.isclose(want, got, rel_tol=1e-12)
    if type(want) is not type(got):
        return False
    if isinstance(want, list):
        return len(want) == len(got) and all(map(same, want, got))
    if isinstance(want, dict):
        return want.keys() == got.keys() and all(same(v, got[k]) for k, v in want.items())
    return want == got


def correct(expect, status, stdout):
    if "error" in expect:
        return status == 2 and stdout.strip() == expect["error"].encode()
    if status != 0:
        return False
    try:
        return same(expect["ok"], json.loads(stdout))
    except (ValueError, RecursionError):
        return False


def drop_privileges():
    os.setgroups([])
    os.setgid(NOBODY)
    os.setuid(NOBODY)


def build(source, work):
    """Compile as nobody, who cannot read /tests, so a source file cannot #include the answers."""
    copy = work / "src"
    copy.mkdir()
    for path in sorted(source.rglob("*")):
        if path.is_symlink() or not path.is_file():
            continue
        if any(parent.is_symlink() for parent in path.parents):
            continue
        target = copy / path.relative_to(source)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(path, target)
    files = [str(p) for p in sorted(copy.rglob("*.cpp"))]
    if not files:
        return None, "no .cpp files in /app/src"
    os.chmod(work, 0o755)
    out = work / "out"
    out.mkdir()
    os.chown(out, NOBODY, NOBODY)
    command = ["g++", "-std=c++17", "-O2", "-static", f"-I{copy}", *files, "-o", str(out / "jp")]
    try:
        run = subprocess.run(command, capture_output=True, text=True, timeout=150, preexec_fn=drop_privileges,
                             cwd=out, env={"PATH": "/usr/local/bin:/usr/bin:/bin", "TMPDIR": str(out)})
    except subprocess.TimeoutExpired:
        return None, "compiler timed out"
    return (out / "jp", "") if run.returncode == 0 else (None, run.stderr[-3000:])


def enter_jail(jail):
    """Each worker sees a tree that holds only the program."""
    os.chroot(jail)
    os.chdir("/")
    drop_privileges()


def run_case(case):
    request = json.dumps({"expression": case["expression"], "given": case["given"]}).encode()
    try:
        run = subprocess.run(["/jp"], input=request, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                             timeout=TIMEOUT, env={})
    except (subprocess.TimeoutExpired, OSError):
        return False
    return correct(case["expect"], run.returncode, run.stdout)


def score(cases, passed):
    """Multiply the pass rates of each kind, so always printing null or an error earns nothing."""
    groups = {}
    for case, ok in zip(cases, passed):
        groups.setdefault(case["group"], {}).setdefault(case["kind"], []).append(ok)
    result = {}
    for name, kinds in groups.items():
        merged = {}
        for kind, oks in kinds.items():
            merged.setdefault(kind if len(oks) >= SMALL else "value", []).extend(oks)
        result[name] = math.prod(sum(oks) / len(oks) for oks in merged.values())
    return sum(result.values()) / len(result), result


def main(source, logs):
    cases = [json.loads(line) for line in (HERE / "hidden.jsonl").read_text().splitlines()]
    report = {"reward": 0.0}
    with tempfile.TemporaryDirectory() as tmp:
        binary, problem = build(source, pathlib.Path(tmp))
        if binary is None:
            report["build_error"] = problem
        else:
            jail = pathlib.Path(tmp) / "jail"
            jail.mkdir()
            shutil.copyfile(binary, jail / "jp")
            os.chmod(jail / "jp", 0o555)
            with multiprocessing.get_context("fork").Pool(os.cpu_count(), enter_jail, (jail,)) as pool:
                passed = pool.map(run_case, cases, chunksize=16)
            reward, groups = score(cases, passed)
            report = {"reward": reward, "groups": groups, "passed": sum(passed), "total": len(cases),
                      "failed": [{k: c[k] for k in ("group", "expression", "expect")}
                                 for c, ok in zip(cases, passed) if not ok][:40]}
    (logs / "report.json").write_text(json.dumps(report, indent=1))
    (logs / "reward.txt").write_text(f"{report['reward']:.6f}\n")
    print(json.dumps({k: v for k, v in report.items() if k != "failed"}))


if __name__ == "__main__":
    main(pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2]))
