#!/usr/bin/env python3
"""Test the preview window of POV-Ray for Unix on an X server.

Usage, from the top directory of a built source tree, with DISPLAY naming an X server
that is meant for the test (a virtual one such as Xvfb will do, and no window manager
is needed):

    xvfb-run -a -s '-screen 0 1280x960x24' python3 tools/unix/preview-test.py x11
    xvfb-run -a -s '-screen 0 1280x960x24' python3 tools/unix/preview-test.py sdl

The first argument is the preview to test (`x11` or `sdl`, as for `--preview`); an
optional second one is the program to run (default `unix/povray`).

The test renders one scene with the display on and with the pause at the end of the
render (`+D +P`), and checks that

  - a window of the preview asked for opens, and says so in its title;
  - the render finishes with the window open, and the title then says "[paused]";
  - the window shows a picture, not one flat colour;
  - a key press in the window ends the pause, and the program then exits with 0.

It needs `xdotool` and `xwd` (Debian and Ubuntu: packages `xdotool` and `x11-apps`).
Nothing is written to the source tree. The exit code is 0 if the test passes, 1 if it
fails and 2 if it could not be run.
"""

import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time

WINDOW_SECONDS = 60     # for the window to open
RENDER_SECONDS = 300    # for the render to finish
EXIT_SECONDS = 30       # for the program to end after the key


def tool(*args):
    """Run an X client and return its output; an empty string if it fails."""
    try:
        r = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=20)
    except subprocess.TimeoutExpired:
        return b''
    return r.stdout if r.returncode == 0 else b''


def colours(window):
    """Number of different pixel values in the window, read from an `xwd` dump."""
    dump = tool('xwd', '-silent', '-id', window)
    if len(dump) < 100:
        return 0
    head = struct.unpack('>25I', dump[:100])
    width, height, bytes_per_pixel, bytes_per_line = head[4], head[5], head[11] // 8, head[12]
    start = head[0] + head[19] * 12
    seen = set()
    for y in range(height):
        row = dump[start + y * bytes_per_line:start + y * bytes_per_line + width * bytes_per_pixel]
        seen.update(row[i:i + bytes_per_pixel] for i in range(0, len(row), bytes_per_pixel))
    return len(seen)


def main():
    if len(sys.argv) < 2 or sys.argv[1] not in ('x11', 'sdl'):
        print(__doc__)
        return 2
    kind = sys.argv[1]
    top = os.getcwd()
    program = os.path.abspath(sys.argv[2] if len(sys.argv) > 2 else os.path.join('unix', 'povray'))
    scene = os.path.join(top, 'scenes', 'advanced', 'biscuit.pov')
    if not os.environ.get('DISPLAY'):
        print('preview-test: DISPLAY is not set; run this on an X server, e.g. with xvfb-run')
        return 2
    for need in ('xdotool', 'xwd'):
        if shutil.which(need) is None:
            print('preview-test: %s is not installed' % need)
            return 2
    for need in (program, scene):
        if not os.path.exists(need):
            print('preview-test: %s not found; run this from the top directory of a built source tree' % need)
            return 2

    work = tempfile.mkdtemp(prefix='povray-preview-test-')
    env = dict(os.environ)
    # The window is to open on the X server named by DISPLAY and nowhere else: SDL would
    # otherwise prefer a Wayland desktop where it finds one.
    env.pop('WAYLAND_DISPLAY', None)
    env['SDL_VIDEODRIVER'] = 'x11'
    log_name = os.path.join(work, 'povray.log')
    command = [program, '+I' + scene, '+L' + os.path.join(top, 'include'), '-F', '+D', '+P',
               '+W320', '+H240', '--preview', kind]
    print('preview-test: ' + ' '.join(command), flush=True)
    with open(log_name, 'wb') as log:
        process = subprocess.Popen(command, cwd=work, env=env, stdin=subprocess.DEVNULL, stdout=log, stderr=log)

    def title_of(window):
        return tool('xdotool', 'getwindowname', window).decode('utf-8', 'replace').strip()

    def finish(problem):
        if process.poll() is None:
            process.kill()
            process.wait()
        text = open(log_name, errors='replace').read()
        if problem:
            print('---- output of the program ----')
            print(text[-3000:])
            print('preview-test: FAILED (%s preview): %s' % (kind, problem))
            return 1
        shutil.rmtree(work, ignore_errors=True)
        return 0

    # 1. the window opens
    window = ''
    limit = time.time() + WINDOW_SECONDS
    while not window and time.time() < limit and process.poll() is None:
        found = tool('xdotool', 'search', '--onlyvisible', '--name', 'POV-Ray').split()
        window = found[0].decode() if found else ''
        if not window:
            time.sleep(0.1)
    if not window:
        if process.poll() is not None:
            return finish('the program ended with exit code %d without opening a window' % process.returncode)
        return finish('no window within %d seconds' % WINDOW_SECONDS)
    title = title_of(window)
    wanted = kind.upper() + ' display'
    if wanted not in title:
        return finish('the window is titled "%s", which does not name the %s' % (title, wanted))
    print('preview-test: window %s, titled "%s"' % (window, title), flush=True)

    # 2. the render finishes with the window open
    limit = time.time() + RENDER_SECONDS
    while '[paused]' not in title and time.time() < limit and process.poll() is None:
        time.sleep(0.2)
        title = title_of(window)
    if process.poll() is not None:
        return finish('the program ended with exit code %d before the pause at the end' % process.returncode)
    if '[paused]' not in title:
        return finish('the render did not reach the pause at the end within %d seconds' % RENDER_SECONDS)

    # 3. the window shows a picture
    count = colours(window)
    if count < 50:
        return finish('the window shows %d different colours; a rendered picture has many more' % count)
    print('preview-test: render finished, titled "%s", %d different colours in the window' % (title, count), flush=True)

    # 4. a key ends the pause
    tool('xdotool', 'windowfocus', '--sync', window)
    tool('xdotool', 'key', 'Return')
    try:
        code = process.wait(EXIT_SECONDS)
    except subprocess.TimeoutExpired:
        return finish('the program did not end within %d seconds of the key press' % EXIT_SECONDS)
    if code != 0:
        return finish('the program ended with exit code %d' % code)
    if 'no preview window' in open(log_name, errors='replace').read():
        return finish('the program says that it has no preview window')
    print('preview-test: PASSED (%s preview)' % kind)
    return finish(None)


if __name__ == '__main__':
    sys.exit(main())
