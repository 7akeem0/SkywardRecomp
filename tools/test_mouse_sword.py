"""Mouse state machine; no game files are used. tools/test_mouse_sword.c: the camera signal, drag-to-slash, thrust, aim,
the shield and the config sanitising. tools/test_mouse_drag.c: the drag gestures in depth (special moves, buffering, the
item wheel, sword pointing)."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parent.parent
with tempfile.TemporaryDirectory() as directory:
    directory = Path(directory)
    for name in ('test_mouse_sword', 'test_mouse_drag'):
        exe = directory / (name + ('.exe' if os.name == 'nt' else ''))
        subprocess.run(shlex.split(os.environ.get('CC', 'clang')) +
                       ['-std=gnu11', '-Wall', '-Iruntime', f'tools/{name}.c', '-o', str(exe)],
                       cwd=ROOT, check=True)
        subprocess.run([str(exe)], check=True)
