#!/usr/bin/env python3
"""Пакет библиотеки Celestial, вшиваемый в 3Body MIDI 3D (plugin/assets3d/celestial).

Берётся только то, что нужно текущему облику (SceneView.cpp: без записи в visuals.json тела получают
звёзды и планеты библиотеки по порядку; Scene3D.cpp: световой IBL):
  - все звёзды и планеты манифеста — поверхность (та же карта, что выбирает Celestial.cpp pick: последняя
    из списка — 1024) и свечение;
  - окружения из KEEP_ENVS (первое — окружение по умолчанию: индекс 0 в Library::envs);
  - lighting_space_studio_ibl.ktx.
Поверхности (RGB) — в JPEG, свечения (с прозрачностью) остаются PNG. Манифест переписывается под файлы
пакета; pack.txt — список относительных путей (плагин раскладывает пакет по ним, см. Celestial.cpp).

    tools/make_celestial_pack.py [папка библиотеки]   (по умолчанию — materials/celestial_asset_library)
"""
import json
import os
import shutil
import sys

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.abspath(sys.argv[1] if len(sys.argv) > 1
                      else os.path.join(HERE, "../../materials/celestial_asset_library"))
DST = os.path.join(HERE, "../assets3d/celestial")
KEEP_ENVS = ["environment_01", "environment_03"]   # 01 — по умолчанию, 03 — Moth III
JPEG_QUALITY = 90
IBL = "exports/environments/lighting_space_studio_ibl.ktx"
MANIFEST = "documentation/asset_manifest.json"

files = []   # относительные пути в пакете


def pick(v):
    """как Celestial.cpp pick: из списка — последний существующий"""
    if isinstance(v, list):
        for x in reversed(v):
            if os.path.isfile(os.path.join(SRC, x)):
                return x
        return None
    return v if isinstance(v, str) and os.path.isfile(os.path.join(SRC, v)) else None


def add(rel, to_jpeg=False):
    if rel is None:
        return None
    src = os.path.join(SRC, rel)
    if to_jpeg and not rel.lower().endswith((".jpg", ".jpeg")):
        rel = os.path.splitext(rel)[0] + ".jpg"
    dst = os.path.join(DST, rel)
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    if to_jpeg and not src.lower().endswith((".jpg", ".jpeg")):
        Image.open(src).convert("RGB").save(dst, "JPEG", quality=JPEG_QUALITY, optimize=True)
    else:
        shutil.copyfile(src, dst)
    files.append(rel)
    return rel


def main():
    m = json.load(open(os.path.join(SRC, MANIFEST)))
    if os.path.isdir(DST):
        shutil.rmtree(DST)
    os.makedirs(DST)

    for s in m.get("stars", []):
        t = s["textures"]
        t["emissive"] = add(pick(t.get("emissive")), to_jpeg=True)
        t["corona"] = add(pick(t.get("corona")))
    for p in m.get("planets", []):
        t = p["textures"]
        t["basecolor"] = add(pick(t.get("basecolor")), to_jpeg=True)
        t["atmosphere"] = add(pick(t.get("atmosphere")))
    m["spacecraft"] = []   # корабли текущему облику не нужны
    envs = {e["id"]: e for e in m.get("environments", [])}
    m["environments"] = []
    for eid in KEEP_ENVS:
        e = envs[eid]
        e["nebula_equirect"] = add(e["nebula_equirect"], to_jpeg=True)
        m["environments"].append(e)
    add(IBL)

    with open(os.path.join(DST, os.path.basename(MANIFEST)), "w") as f:
        json.dump(m, f, indent=1)
    files.append(MANIFEST)   # pack.txt: имя в пакете плоское, путь — как в библиотеке

    names = [os.path.basename(r) for r in files]
    dup = {n for n in names if names.count(n) > 1}
    assert not dup, f"одинаковые имена файлов (BinaryData плоский): {dup}"

    # BinaryData плоский: файлы пакета — без папок, pack.txt говорит, куда каждый положить
    for rel in files:
        if rel == MANIFEST:
            continue
        flat = os.path.join(DST, os.path.basename(rel))
        os.replace(os.path.join(DST, rel), flat)
    for root, dirs, _ in os.walk(DST, topdown=False):
        for d in dirs:
            os.rmdir(os.path.join(root, d))
    with open(os.path.join(DST, "pack.txt"), "w") as f:
        f.write("\n".join(files) + "\n")

    total = sum(os.path.getsize(os.path.join(DST, n)) for n in os.listdir(DST))
    print(f"{len(files)} files, {total / 1e6:.1f} MB -> {os.path.relpath(DST)}")


if __name__ == "__main__":
    main()
