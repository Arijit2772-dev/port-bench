"""How many broken ports would the official compliance suite miss without the extra hidden cases?"""
import concurrent.futures as cf
import json

from reference import ROOT
from run_gates import MUTANTS, ORACLE, WORKERS, grade

KEEP = {"official suite only": ["compliance"], "official + random": ["compliance", "random"]}
CUT = "python3 -c \"import json;p='/tests/hidden.jsonl';r=[l for l in open(p) if json.loads(l)['source'] in {}];open(p,'w').writelines(r)\""


def main():
    result = {}
    with cf.ThreadPoolExecutor(WORKERS) as pool:
        for label, sources in KEEP.items():
            setup = "cp /m/main.cpp src/main.cpp && " + CUT.format(sources)
            jobs = {n: pool.submit(grade, n, setup, ORACLE.replace(*m)) for n, m in MUTANTS.items()}
            result[label] = {"mutants": len(jobs), "missed": [n for n, f in jobs.items() if f.result()["reward"] == 1]}
            print(f"{label}: misses {len(result[label]['missed'])} of {len(jobs)}: {result[label]['missed']}")
    (ROOT / "results/ablation.json").write_text(json.dumps(result, indent=1) + "\n")


if __name__ == "__main__":
    main()
