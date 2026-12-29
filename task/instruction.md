# Port jmespath.py to C++17

`/app/reference/jmespath` holds a Python implementation of JMESPath, a query language for JSON. Write a C++17 program in `/app/src` that gives the same answers.

## The program

It reads one JSON object from standard input and handles that one request:

```json
{"expression": "people[?age > `30`].name", "given": {"people": [{"name": "Asha", "age": 41}]}}
```

- **Result:** print the value of `jmespath.search(expression, given)` as JSON on standard output and exit with status 0.
- **Error:** print one of the words below on standard output and exit with status 2.

| Word | When the reference raises |
|---|---|
| `invalid-arity` | `ArityError` or `VariadictArityError` |
| `syntax` | any other `ParseError`, or `EmptyExpressionError` |
| `invalid-type` | `JMESPathTypeError` |
| `unknown-function` | `UnknownFunctionError` |
| `invalid-value` | `ValueError` for a slice step of zero |

The reference decides what is correct, including where it differs from the JMESPath specification.

## Rules

- Use only the C++17 standard library. The grader runs `g++ -std=c++17 -O2 -static -Isrc` on every `.cpp` file under `/app/src`, as an unprivileged user, and ignores anything built elsewhere. Symbolic links are not followed.
- The program runs in an empty directory tree. It has no Python, no shell and no other files.
- Each request has 2 seconds.

## What is not tested

Requests where the reference raises any other exception, or returns something that is not valid JSON (`NaN`, an expression reference), and integers that do not fit in 64 bits, except as an array index or slice bound.

## Grading

Hidden requests cover five groups: field access and literals, projections, comparisons and logic, functions, and syntax. Within a group, the share of correct answers is worked out separately for values, nulls and errors, and the shares are multiplied. The score is the average of the five groups. Object key order in the printed result does not matter. Numbers are compared as numbers, so `1` and `1.0` are the same.

`/app/examples.jsonl` has 60 sample requests with answers. `make check` builds your program and runs them. Python is available while you work, so you can also run the reference.
