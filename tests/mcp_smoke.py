"""Drive three isolated test players through a real MCP stdio connection."""
import argparse
import asyncio
import base64
import json
import os
from pathlib import Path
import sys

from PIL import Image

from mcp import ClientSession, StdioServerParameters
from mcp.client.stdio import stdio_client


def check(ok, message):
    if not ok:
        raise RuntimeError(message)


async def exercise(args):
    server = Path(__file__).resolve().parents[1] / "tools" / "onh_mcp.py"
    trace = args.lab / "tests" / "door.txt"
    params = StdioServerParameters(
        command=sys.executable, env={k: os.environ[k] for k in ("PATH", "TEMP", "TMP", "TMPDIR")
                                     if k in os.environ},
        args=["-B", str(server), "--player", str(args.player), "--work", str(args.work),
              "--game", str(args.game), "--hd", str(args.hd), "--replay", str(trace)])
    async with stdio_client(params) as channel, ClientSession(*channel) as client:
        await client.initialize()
        tools = {t.name for t in (await client.list_tools()).tools}
        check(tools == {"game_" + x for x in ("begin", "act", "state", "bookmark", "stop")},
              "Unexpected tools")

        async def call(name, reject=False, **kwargs):
            response = await client.call_tool("game_" + name, arguments=kwargs)
            check(bool(response.isError) == reject, str(response.content[0])[:240])
            if reject:
                return
            data = json.loads(response.content[0].text)
            for meta, image in zip(data.get("captures", []), response.content[1:], strict=True):
                file = args.work / data["session"] / meta["file"]
                check(image.type == "image" and base64.b64decode(image.data) == file.read_bytes(),
                      "Wrong capture returned by MCP")
            return data

        await call("state", reject=True)
        await call("begin", reject=True, bookmark="../unknown")
        first = await call("begin", replay_to=1490)
        await call("begin", reject=True)
        await call("act", reject=True, actions=["step 15", "click 640 0"])
        check((await call("state"))["frame"] == 1490, "Partial invalid batch applied")
        save = await call("act", actions=["key esc 77", "click 90 268 60 4 6",
                                          "key m 6", "key c 6", "key p 12",
                                          "click 563 130 80", "levels"])
        check(save["levels"][0]["nonzero"] > 0, "Silent mixer")
        marks = await call("bookmark")
        source = args.work / first["session"] / "user" / "saves.ini"
        profile = source.read_bytes()
        check(b"mcp" in profile.lower(), "Slot missing")
        check((await call("stop"))["returncode"] == 0, "Original player failed")

        original = None
        for hd in (False, True):
            game = await call("begin", hd=hd, bookmark=marks["bookmark"], replay_to=365)
            check(game["session"] != first["session"], "Reused session")
            data = await call("act", actions=["grab", "step 15", "key esc 83", "click 80 207 80 4 6",
                                               "click 292 149 43 4 6", "click 78 132 185 4 6",
                                               "levels", "original", "grab"])
            before, raw, view = data["captures"]
            check(before["frame"] == 365 and before["video"] == game["video"],
                  "First capture reports a later presentation")
            check((view["width"], view["height"]) == ((1280, 960) if hd else (640, 480)),
                  "Canvas size changed")
            video = data["video"]
            check((await call("state"))["video"] == video == view["video"],
                  "Inconsistent presentation report")
            handles = data["guest_handles"]
            check(handles["opened"] > 0 and handles["closed"] > 0 and
                  handles["opened"] - handles["closed"] == handles["live"] <= handles["peak"]
                  and not handles["failed"], f"Unexpected handle counts {handles}")
            sound = data["sound"]
            check(sound == (await call("state"))["sound"], "Mixer advanced while paused")
            check(not sound["buffer"]["bad"] and not sound["stream"]["bad"], "Damaged sound pack")
            if sound["tracks"]:
                check(hd and sound["buffer"]["changed"], f"No HD effect reached the mixer {sound}")
            check(video["errors"] == 0, "Presenter reported an error")
            if hd:
                check(video["kind"] == "scene" and video["resource"] == "I-12C23307" and
                      video["presented"] == 804 and video["movies"] and video["placements"],
                      f"Missing HD movie or room replacement {video}")
                check(raw["rgb_sha256"] == original, "HD changed source pixels")
                root = args.work / game["session"]
                with Image.open(root / raw["file"]) as low, Image.open(root / view["file"]) as high:
                    doubled = low.resize(high.size, Image.Resampling.NEAREST)
                    check(high.tobytes() != doubled.tobytes(), "HD output only doubled the pixels")
            else:
                check(video["kind"] == "source" and video["presented"] == 0,
                      "Unexpected HD renderer in original mode")
                original = raw["rgb_sha256"]
                # Original RGB at the five-ring room after the menu reload.
                check(original == "54c5d7f623af59f2275c72c75848163a137e5bf1da216adcc31b4fea9baabbc9",
                      "Did not reach the expected second-room pose")
            check(data["frame"] == 804 and data["levels"][0]["nonzero"] > 0, "Load failed")
            check(source.read_bytes() == profile, "Original profile changed")
            check((await call("stop"))["returncode"] == 0, "Player failed")
        print("PASS MCP tools, validation, game save, two restarts, audio and matching source RGB")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "lab", "game", "hd", "work"):
        parser.add_argument(name, type=Path)
    asyncio.run(asyncio.wait_for(exercise(parser.parse_args()), 300))
