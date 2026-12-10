#!/usr/bin/env python3
"""Правка живого файла настроек (live/live.json) одной командой — плагин подхватывает её на ходу.

  live_set.py <live.json> путь=значение [путь=значение ...]

Путь — ключи через '/', номер тела — число:  tweaks/bloom=0.4   "scenes/Moth III/cam/radius=30"
"scenes/Moth III/bodies/0/size=3".  Значение — JSON (число, "строка", true, null — удалить ключ).
snap=+1 — попросить кадр (live/frame.jpg). Запись атомарная (временный файл + переименование).
"""
import json
import os
import sys


def main():
    path, edits = sys.argv[1], sys.argv[2:]
    with open(path, encoding="utf-8") as f:
        data = json.load(f)
    for e in edits:
        key, _, raw = e.partition("=")
        parts = key.split("/")
        node = data
        for i, p in enumerate(parts[:-1]):
            nxt = parts[i + 1]
            if isinstance(node, list):
                p = int(p)
                while len(node) <= p:
                    node.append({})
            elif p not in node or node[p] is None:
                node[p] = [] if nxt.isdigit() else {}
            node = node[p]
        last = int(parts[-1]) if isinstance(node, list) else parts[-1]
        if raw.startswith("+") and not isinstance(node, list):
            node[last] = (node.get(last) or 0) + json.loads(raw[1:])
            continue
        try:
            value = json.loads(raw)
        except json.JSONDecodeError:
            value = raw  # строка без кавычек
        if value is None:
            if isinstance(node, list):
                node[last] = {}
            else:
                node.pop(last, None)
        elif isinstance(node, list):
            while len(node) <= last:
                node.append({})
            node[last] = value
        else:
            node[last] = value
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8") as f:
        json.dump(data, f, indent=2, ensure_ascii=False)
        f.write("\n")
    os.replace(tmp, path)


if __name__ == "__main__":
    main()
