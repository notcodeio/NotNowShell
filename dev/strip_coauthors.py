#!/usr/bin/env python3
"""Remove Co-authored-by / Generated-with trailers from all commits (git-filter-repo)."""
from __future__ import annotations

import re
import sys

from git_filter_repo import FilteringOptions, RepoFilter


def message_callback(message: bytes | None) -> bytes | None:
    if not message:
        return message
    text = message.decode("utf-8", errors="replace")
    text = re.sub(r"(?m)^Co-[Aa]uthored-[Bb]y:.*\n?", "", text)
    text = re.sub(r"(?m)^[Gg]enerated-[Ww]ith:.*\n?", "", text)
    text = re.sub(r"\n{3,}", "\n\n", text).strip() + "\n"
    return text.encode("utf-8")


if __name__ == "__main__":
    args = FilteringOptions.parse_args(["--force", *sys.argv[1:]])
    RepoFilter(args, message_callback=message_callback).run()