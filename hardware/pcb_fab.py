"""The files for the board maker, from pcb/sharp-interface.kicad_pcb: writes pcb/fab/ (Gerbers and drill files as a zip, parts
list, placement file). Run after pcb.py, with KiCad's own Python too (see there).
"""
import csv
import json
import os
import re
import shutil
import subprocess
import tempfile
import zipfile
from collections import defaultdict
from pathlib import Path

import pcbnew

CLI = os.environ.get("KICAD_CLI", "/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli")
BOARD = Path(__file__).parent / "pcb" / "sharp-interface.kicad_pcb"
OUT = BOARD.parent / "fab"
LAYERS = "F.Cu,B.Cu,F.Mask,B.Mask,F.Paste,F.SilkS,B.SilkS,Edge.Cuts"


def export(what, *args):
    subprocess.run([CLI, "pcb", "export", what, *map(str, args), str(BOARD)], check=True, stdout=subprocess.DEVNULL)


def table(name, head, rows):
    with open(OUT / name, "w", newline="", encoding="utf-8") as f:
        csv.writer(f).writerows([head, *rows])


def check():
    """Never make files from a board that breaks a rule or isn't finished."""
    with tempfile.TemporaryDirectory() as tmp:
        subprocess.run([CLI, "pcb", "drc", "--severity-error", "--format", "json", "-o", f"{tmp}/drc.json", str(BOARD)], check=True, stdout=subprocess.DEVNULL)
        found = json.loads(Path(tmp, "drc.json").read_text(encoding="utf-8"))
    bad = [v["description"] for v in found["violations"] + found["unconnected_items"]]
    assert not bad, bad


def main():
    check()
    shutil.rmtree(OUT, ignore_errors=True)
    OUT.mkdir()
    with tempfile.TemporaryDirectory() as tmp:
        export("gerbers", "-o", f"{tmp}/gerber/", "-l", LAYERS, "--subtract-soldermask", "--use-drill-file-origin")
        export("drill", "-o", f"{tmp}/gerber/", "--drill-origin", "plot", "--excellon-separate-th")
        with zipfile.ZipFile(OUT / "sharp-interface-gerber.zip", "w", zipfile.ZIP_DEFLATED) as z:
            for f in sorted(Path(tmp, "gerber").iterdir()):
                z.write(f, f.name)
        export("pos", "-o", f"{tmp}/pos.csv", "--format", "csv", "--units", "mm", "--use-drill-file-origin", "--exclude-dnp")
        with open(f"{tmp}/pos.csv", newline="", encoding="utf-8") as f:
            places = list(csv.DictReader(f))
    table("sharp-interface-placement.csv", ["Designator", "Value", "Package", "Mid X", "Mid Y", "Rotation", "Layer"],
          [[p["Ref"], p["Val"], p["Package"], p["PosX"], p["PosY"], p["Rot"], p["Side"]] for p in places])

    groups = defaultdict(list)
    for f in pcbnew.LoadBoard(str(BOARD)).GetFootprints():
        if not f.IsDNP() and not f.IsExcludedFromBOM():
            field = f.GetFieldText
            groups[f.GetValue(), field("Description"), field("Manufacturer"), field("MPN"), str(f.GetFPID().GetLibItemName())].append(f.GetReference())
    order = lambda ref: (re.sub(r"\d", "", ref), int(re.sub(r"\D", "", ref)))
    rows = sorted((sorted(refs, key=order), key) for key, refs in groups.items())
    assert sorted(r for refs, _ in rows for r in refs) == sorted(p["Ref"] for p in places), "parts list and placement file differ"
    table("sharp-interface-bom.csv", ["Item", "Designator", "Quantity", "Value", "Description", "Manufacturer", "Manufacturer Part Number", "Package", "Type"],
          [[i, ",".join(refs), len(refs), *key, "SMD"] for i, (refs, key) in enumerate(rows, 1)])
    print(f"{len(places)} parts of {len(rows)} types: {OUT}")


if __name__ == "__main__":
    main()
