#!/usr/bin/env python3
"""Create a separate no-video disc view using absolute symbolic links."""
import argparse
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("disc", type=Path, help="original directory containing PS3_GAME")
    parser.add_argument("output", type=Path, help="new directory outside the original disc")
    args = parser.parse_args()
    source = args.disc.resolve(strict=True)
    dest = args.output.resolve()
    usr = Path("PS3_GAME/USRDIR")
    movies = usr / "MOVIES"
    if dest.exists() or args.output.is_symlink() or dest.is_relative_to(source):
        parser.error("output must be a new directory outside the source disc")
    if not (source / movies).is_dir() or not all(
        (source / usr / f).is_file() for f in ("EBOOT.elf", "data_ps3.psarc")
    ):
        parser.error("expected PS3_GAME/USRDIR with MOVIES, EBOOT.elf and a joined data_ps3.psarc")
    dest.mkdir(parents=True)
    branches = (Path("PS3_GAME"), usr, movies)
    skipped = 0
    for parent in (Path("."), *branches):
        for child in (source / parent).iterdir():
            rel = parent / child.name
            if rel in branches:
                (dest / rel).mkdir()
            elif parent != movies or child.name == "SUBS":
                (dest / rel).symlink_to(child, target_is_directory=child.is_dir())
            else:
                skipped += 1
    print(f"Created {dest}; omitted {skipped} movie entries.")


if __name__ == "__main__":
    main()
