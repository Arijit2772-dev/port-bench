"""Run ./jp on the public examples and print the ones that differ."""
import json
import subprocess

rows = [json.loads(line) for line in open("examples.jsonl")]
bad = 0
for row in rows:
    request = json.dumps({"expression": row["expression"], "given": row["given"]})
    run = subprocess.run(["./jp"], input=request, capture_output=True, text=True)
    try:
        got = {"ok": json.loads(run.stdout)} if run.returncode == 0 else {"error": run.stdout.strip()}
    except ValueError:
        got = {"bad output": run.stdout[:200]}
    if got != row["expect"]:
        bad += 1
        print(f"{row['expression']!r}\n  want {row['expect']}\n  got  {got}")
print(f"{len(rows) - bad}/{len(rows)} examples match")
