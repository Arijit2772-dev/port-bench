# port-bench

A coding task for AI agents, in [Harbor](https://github.com/harbor-framework/harbor) format: port [jmespath.py](https://github.com/jmespath/jmespath.py) (a JSON query language) from Python to C++17. A hidden grader compares the port with the Python library on 2,490 requests the agent never sees.

The harder half of the project is checking the grader itself: does it accept a right answer, reject wrong ones, and resist cheating?

## Results (30 Dec 2026)

| Check | Result |
|---|---|
| Reference solution (Harbor `oracle` agent) | 1.0 |
| Untouched starter (Harbor `nop` agent) | 0.0 |
| 28 broken ports, one mistake each | all score below 1.0 |
| 8 cheats | all score 0.0 |
| Reference solution under ASan and UBSan, 2,490 requests | no reports |

**The official test suite is not enough.** With only the official JMESPath cases in the hidden set, 14 of the 28 broken ports got full marks. Adding random expressions left 9. The hand-written cases catch the rest.

## How it works

- **Task** (`task/`): `instruction.md` is what the agent reads. `environment/` has the Python library, 60 sample requests and an empty C++ program. `solution/jp.cpp` is the reference solution: a lexer, a Pratt parser, a tree interpreter and a JSON reader and writer.
- **Hidden cases** (`tools/generate_cases.py`): official cases, hand-written ones and seeded random expressions. The Python library supplies every expected answer. Requests that crash the library are dropped, because they have no fair answer.
- **Score**: in each of five groups the pass rates for values, nulls and errors are multiplied. A program that always prints `null` or an error therefore gets 0, not the 15% of cases it happens to match.
- **Cheating**: grading runs in a fresh container that receives only `/app/src`. The compiler runs as a user who cannot read the answers, so they cannot be embedded with `#include` or `.incbin`. The program then runs in a chroot that holds nothing else, so it cannot call Python.

## Limits

- One person wrote the solution, the broken ports and the hand-written cases, so 28 of 28 shows those mistakes are covered, not that every mistake is.
- A broken port can still score 0.99 because the score is an average. Treat only 1.0 as solved.
- No AI agent has attempted it yet, so its difficulty is unknown. At about 1,100 lines of C++ it is probably smaller than a FrontierSWE task.
- JMESPath already has public C++ versions that an agent may remember.

## Run it

Needs Docker and Python 3.11+.

```bash
docker build -t port-bench task/environment
python3 tools/run_gates.py       # reference, starter, broken ports, cheats: under a minute on a laptop
python3 tools/ablation.py        # what the official suite misses: about 2 minutes
python3 tools/generate_cases.py  # rebuild the cases (same seed, same files)

pip install harbor
harbor run -p task -a oracle
harbor run -p task -a nop
```

Built with Claude Code. jmespath.py is MIT licensed (`task/environment/reference/LICENSE`); its test cases are in `tools/compliance/`.
