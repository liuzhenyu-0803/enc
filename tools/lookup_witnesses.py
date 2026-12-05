"""从源表谓词独立构造查找请求并计算预期结果，可交给编译出的 SDK 批量比对。"""

import json
import subprocess
from collections import defaultdict


def predicates(entry):
    """读取六字符属性名及枚举表、存在、缺失等条件，保留文字字段原义。"""
    values = [a.text or "" for a in entry.findall("attrib-code")]
    return [(s[:6], s[6:].strip()) for s in values if len(s) >= 6]


def match(attributes, predicate):
    """对同一条完整属性值核对枚举列表前缀、标量或数值等价形式。"""
    key, expected = predicate
    raw = attributes.get(key, "")
    if expected == "?":
        return not raw
    if not raw:
        return False
    if not expected or raw == expected or raw.startswith(expected + ","):
        return True
    try:
        return float(raw) == float(expected)
    except ValueError:
        return False


def witnesses(entries, final):
    """先比较更具体的行，再用源次序解同分。为缺省行尝试避开缺失属性排他条件。"""
    groups = defaultdict(list)
    for (table, obj, _), ordinal in final.items():
        groups[table, obj].append((ordinal, predicates(entries[ordinal-1])))
    results = {}
    for (table, obj), rows in groups.items():
        ranked = sorted(rows, key=lambda row: -len(row[1]))
        for ordinal, conditions in rows:
            attributes = {k: (v or "~") for k, v in conditions if v != "?"}
            defaults = {k: "~" for _, p in rows for k, v in p if v == "?"}
            def choose(attrs):
                """选取完全满足条件的第一行。没有具体匹配时最后才取缺省行。"""
                return next((n for n, p in ranked if all(match(attrs, item) for item in p)), -1)
            chosen = choose(attributes)
            if not conditions and chosen != ordinal and choose(defaults) == ordinal:
                chosen, attributes = ordinal, defaults
            results[ordinal] = (chosen, {"table": table, "object": obj, "attributes": attributes})
    return results


def check_runtime(executable, directory, rows, probes):
    """用 SDK 二进制执行同一批输入，按源序比较返回的 RCID 并指出具体反例。"""
    requests = [probes[row["row"]][1] for row in rows if row["row"] in probes]
    result = subprocess.run([str(executable.resolve()), str(directory.resolve())], input=json.dumps(requests),
                            text=True, capture_output=True, check=False)
    if result.returncode:
        raise ValueError(f"SDK 探针退出 {result.returncode}。{result.stderr}")
    replies = json.loads(result.stdout)
    if len(replies) != len(requests):
        raise ValueError("SDK 探针返回数量错误")
    mismatches = []
    for actual, row in zip(replies, (r for r in rows if r["row"] in probes)):
        selected = probes[row["row"]][0]
        expected = int(rows[selected-1]["rcid"]) if selected > 0 else -1
        if actual != expected:
            mismatches.append((row["row"], expected, actual))
    if mismatches:
        raise ValueError(f"SDK 匹配与独立枚举不同，共 {len(mismatches)} 处。前十处 (row, expected, actual) {mismatches[:10]}")
    print(f"sdk-match-probes={len(replies)}; correct={len(replies)}")
