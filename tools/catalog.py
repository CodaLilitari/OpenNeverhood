"""Index private HD movies and write player playlists. No re-encoding."""
import argparse
import csv
import json
import re
import xml.etree.ElementTree as xml
from fractions import Fraction
from pathlib import Path


def inventory(folder):
    seen = set()
    with (folder / "graphics/movies.tsv").open(encoding="ascii") as f:
        for entry in csv.DictReader(f, delimiter="\t"):
            key = entry["id"]
            if not re.fullmatch("[0-9A-F]{8}", key) or key in seen:
                raise ValueError("Invalid or duplicate ID")
            seen.add(key)
            name = folder / "movies" / key
            meta = json.loads(name.with_suffix(".json").read_text(encoding="utf-8"))
            avi = name.with_suffix(".avi")
            if meta["key"] != key or meta["bank"] != entry["bank"] + ".BLB":
                raise ValueError("Source mismatch " + key)
            if avi.stat().st_size != meta["bytes"]:
                raise ValueError("Unexpected size for " + key)
            fps = Fraction(meta["fps"])
            if fps <= 0 or meta["frames"] <= 0:
                raise ValueError("Invalid time base for " + key)
            yield dict(bank=entry["bank"], data_offset=int(entry["offset"]), id=key,
                       seconds=Fraction(meta["frames"])/fps, width=meta["width"],
                       height=meta["height"], fps=str(fps), frames=meta["frames"],
                       audio=meta["audio_streams"], bytes=meta["bytes"],
                       sha256=meta["output"], file=avi)


def playlist(path, title, items):
    root = xml.Element("playlist", version="1", xmlns="http://xspf.org/ns/0/")
    xml.SubElement(root, "title").text = title
    tracks = xml.SubElement(root, "trackList")
    for row in items:
        track = xml.SubElement(tracks, "track")
        xml.SubElement(track, "location").text = row["file"].as_uri()
        xml.SubElement(track, "title").text = (
            f'{row["bank"]} · {row["id"]} · {row["width"]}×{row["height"]}')
        xml.SubElement(track, "duration").text = str(round(row["seconds"] * 1000))
    xml.indent(root)
    with path.open("xb") as stream:
        xml.ElementTree(root).write(stream, encoding="utf-8", xml_declaration=True)
    print(f"{path.name}  {len(items)} clips")


def build(folder, out):
    if any((p/".git").exists() for p in (out, *out.parents)):
        raise ValueError("Keep the catalogue outside Git")
    rows = sorted(inventory(folder), key=lambda r: (r["bank"], r["data_offset"]))
    if len(rows) != 551:
        raise ValueError("Expected the complete US pack")
    out.mkdir(exist_ok=False, parents=True)
    with (out/"movies.tsv").open("x", newline="", encoding="utf-8") as stream:
        writer = csv.DictWriter(stream, list(rows[0]), delimiter="\t")
        writer.writeheader()
        for row in rows:
            writer.writerow(dict(row, seconds=f'{float(row["seconds"]):.5f}'))
    playlist(out/"all.xspf", "OpenNeverhood · Bank order", rows)
    longer = [r for r in rows if r["seconds"] >= 20]
    playlist(out/"longer.xspf", "OpenNeverhood · Clips of at least 20 seconds", longer)
    for bank in sorted({r["bank"] for r in rows}):
        playlist(out/(bank+".xspf"), "OpenNeverhood · "+bank+".BLB",
                 [r for r in rows if r["bank"] == bank])


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("hd", type=Path)
    p.add_argument("output", type=Path)
    args = p.parse_args()
    build(args.hd.resolve(), args.output.resolve())
