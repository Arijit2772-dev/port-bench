"""Run one request through the Python reference and name the outcome."""
import json
import pathlib
import sys
import warnings

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "task/environment/reference"))
import jmespath  # noqa: E402
from jmespath import exceptions as ex  # noqa: E402

warnings.simplefilter("ignore")


def outcome(expression, given):
    """{"ok": value}, {"error": kind}, or None when the reference itself crashes."""
    try:
        value = jmespath.search(expression, given)
        json.dumps(value, allow_nan=False)
    except ex.ArityError:  # subclass of ParseError, so it goes first
        return {"error": "invalid-arity"}
    except (ex.ParseError, ex.EmptyExpressionError):
        return {"error": "syntax"}
    except ex.JMESPathTypeError:
        return {"error": "invalid-type"}
    except ex.UnknownFunctionError:
        return {"error": "unknown-function"}
    except ValueError as e:
        return {"error": "invalid-value"} if "slice step" in str(e) else None
    except (TypeError, IndexError, AttributeError, RecursionError, OverflowError):
        return None
    return {"ok": value}
