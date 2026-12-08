"""从源表谓词独立构造查找请求并计算预期结果，可交给编译出的 SDK 批量比对。"""

import json
import subprocess
from collections import defaultdict


def predicates(entry):
    """读取六字符属性名及枚举表、存在、缺失等条件，保留文字字段原义。"""
    values = [a.text or "" for a in entry.findall("attrib-code")]
    return [(s[:6], s[6:]) for s in values if len(s) >= 6]


def match(attributes, predicate):
    """以 SENC 类型比较。列表按字符串；固定表中唯一有常量的浮点字段为 BURDEP。"""
    key, expected = predicate
    if key not in attributes or expected.startswith("?"):
        return False
    if not expected or expected.startswith(" "):
        return True
    raw = attributes[key]
    if key == "BURDEP":
        try:
            return float(raw) == float(expected)
        except ValueError:
            return False
    return raw == expected


def witnesses(entries, final):
    """独立按条件数、XML id 与 wxSortedArray 的同分插入次序求出期待 RCID。"""
    groups = defaultdict(list)
    for ordinal in final.values():
        entry = entries[ordinal-1]
        groups[entry.findtext("table-name"), entry.get("name")].append((ordinal, predicates(entry)))
    results = {}
    for (table, obj), rows in groups.items():
        ranked = sorted(rows, key=lambda row: (-len(row[1]), int(entries[row[0]-1].get("id")), -row[0]))
        for ordinal, conditions in rows:
            attributes = {k: (v if v.strip() else "~") for k, v in conditions if not v.startswith("?")}
            # 无谓词的行在排序后位于末尾，可以自然成为回退；整组均有谓词时回到首行。
            chosen = next((n for n, p in ranked if all(match(attributes, item) for item in p)), ranked[0][0])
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
