"""Read a media duration using FFmpeg's input information."""

import re
import subprocess
from pathlib import Path


def ffmpeg_duration(executable: Path, media: Path) -> float:
    try:
        result = subprocess.run(
            [str(executable), '-hide_banner', '-nostdin', '-i', str(media)],
            stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, timeout=60,
        )
    except (OSError, subprocess.TimeoutExpired):
        return 0.0

    # FFmpeg prints input metadata to stderr and then exits because no output was specified.
    match = re.search(rb'(?m)^\s*Duration: (\d+):(\d{2}):(\d{2}(?:\.\d+)?),', result.stderr)
    if not match:
        return 0.0
    hours, minutes, seconds = map(float, match.groups())
    return hours * 3600 + minutes * 60 + seconds
