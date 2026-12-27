"""On-demand local MCP server for the OpenNeverhood test target."""
import argparse
from contextlib import asynccontextmanager
import json
from pathlib import Path
import threading

from mcp.server.fastmcp import FastMCP, Image

from playtest import Player, batch, replay_events


def make_server(args):
    current: Player | None = None
    marks: dict[str, Path] = {}
    lock = threading.Lock()

    @asynccontextmanager
    async def lifespan(_):
        try:
            yield {}
        finally:
            with lock:
                if current:
                    current.close()

    server = FastMCP("OpenNeverhood tests", lifespan=lifespan, log_level="WARNING",
                     instructions="Use game_begin, then game_act with grab. Coordinates are "
                     "always 640 by 480. Use game_stop when finished. Runs are local and private.")

    def live():
        if current is None:
            raise ValueError("Start the game with game_begin")
        return current

    def result(operations):
        data, captures = live().run(operations)
        return [json.dumps(data), *(Image(data=png, format="png") for png in captures)]

    @server.tool(structured_output=False)
    def game_begin(hd: bool = False, bookmark: str = "", replay_to: int = 0):
        """Start a fresh test profile, optionally seeded from a bookmark.
        Load the desired slot via Options. replay_to uses the launcher's
        preselected input trace and stops before events at that frame.
        Stop the existing session before starting another.
        """
        nonlocal current
        with lock:
            if current is not None:
                raise ValueError("Use game_stop first")
            if hd and not args.hd:
                raise ValueError("No HD pack selected at launch")
            if bookmark and bookmark not in marks:
                raise ValueError("Use a bookmark returned by this server")
            if replay_to and not args.replay:
                raise ValueError("No input trace selected at launch")
            commands = replay_events(args.replay, replay_to) if replay_to else []
            current = Player(args.player, args.game, args.work, args.hd if hd else None,
                             marks[bookmark] if bookmark else args.seed, args.timeout)
            try:
                return result(commands)
            except BaseException:
                current.close()
                current = None
                raise

    @server.tool(structured_output=False)
    def game_act(actions: list[str]):
        """Send one validated batch. Time units are presented frames.

        click X Y [wait=60 [hold=4 [pre=5]]] sends move, pre, press, hold,
        release, wait. move/press/release X Y [wait] also work separately.
        key NAME [wait=40] accepts a letter, digit, esc, space, enter or
        backspace. step N advances without input. grab captures game pixels,
        original captures the 640 by 480 source, levels returns mixer
        measurements since the last levels call. No desktop or raw audio.
        Up to 256 actions, 20000 frames and six images per request.
        Example ["key space 90", "click 310 200 100", "levels", "grab"].
        """
        commands = batch(actions)
        with lock:
            return result(commands)

    @server.tool()
    def game_state() -> dict:
        """Read frame, decoder, mixer, save size, process status and HD use.
        video.kind is the actual presentation. video.resource is the matched
        backdrop or movie ID when known. video.movie_frame can lag the decoder.
        guest_handles counts kernel objects in the compatibility runtime.
        sound reports pack matches at input and changed mixer samples for
        DirectSound buffers and movie streams. No recordings are returned.
        """
        with lock:
            return live().status()

    @server.tool()
    def game_bookmark() -> dict:
        """Preserve existing in-game save slots for use with game_begin.
        First save in the game's Options menu. This is not an emulator snapshot.
        """
        with lock:
            session = live()
            label = f"{session.root.name}-{session.frame}"
            marks[label] = session.checkpoint()
            return {"bookmark": label, "save_bytes": marks[label].stat().st_size}

    @server.tool()
    def game_stop() -> dict:
        """Stop only this test player. Input trace, log and saves remain local."""
        nonlocal current
        with lock:
            session = live()
            code = session.close()
            current = None
            return dict(**session.status(), stopped=True, returncode=code)

    return server


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--player", type=Path, required=True, help="onh_session executable")
    parser.add_argument("--game", type=Path, required=True, help="original game directory")
    parser.add_argument("--work", type=Path, required=True, help="external private test area")
    parser.add_argument("--hd", type=Path, help="optional HD pack")
    parser.add_argument("--seed", type=Path, help="optional read-only input saves.ini")
    parser.add_argument("--replay", type=Path, help="optional preselected input.txt")
    parser.add_argument("--timeout", type=float, default=90, help="seconds per batch")
    make_server(parser.parse_args()).run(transport="stdio")


if __name__ == "__main__":
    main()
