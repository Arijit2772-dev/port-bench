#!/bin/bash
# The reward starts at 0, so a crash in the grader never scores.
mkdir -p /logs/verifier
echo 0 > /logs/verifier/reward.txt
chmod 700 /tests
python3 -I /tests/verify.py /app/src /logs/verifier
