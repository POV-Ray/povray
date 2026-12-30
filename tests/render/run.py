#!/usr/bin/env python3
"""Render tests for POV-Ray; see README.md in this directory."""

import argparse
import os
import pathlib
import re
import signal
import subprocess
import sys
import tempfile
import time

HERE = pathlib.Path(__file__).resolve().parent


class RenderError(Exception):
    pass


def read_tests(scene):
    """Read the '//keyword: value' lines of a scene file."""
    options, tests = [], []
    for line in scene.read_text(encoding='utf-8').splitlines():
        match = re.match(r'//(\w+):\s*(.*)', line)
        if not match:
            continue
        key, value = match.groups()
        if key == 'options':
            options = value.split()
        elif key == 'test':
            tests.append({'name': f'{scene.stem}/{value}', 'scene': scene, 'options': options,
                          'renders': [], 'allow': (0, 0), 'known': None})
        elif key in ('render', 'resume'):
            tests[-1]['renders'].append((key, value.split()))
        elif key == 'allow':
            pixels, level = value.split()
            tests[-1]['allow'] = (int(pixels), int(level))
        elif key == 'known':
            tests[-1]['known'] = value
        else:
            sys.exit(f'{scene}: unknown keyword "{key}"')
    return tests


def render(povray, test, kind, options, image):
    command = [str(povray), f'+I{test["scene"]}', f'+O{image}', f'+L{HERE}', '+FP8',
               '-D', '-P', '-V', *test['options'], *options]
    quiet = {'stdin': subprocess.DEVNULL, 'stdout': subprocess.DEVNULL, 'cwd': image.parent}
    if kind == 'resume':
        # Interrupt the render once some blocks are finished, then let it continue below.
        state = image.with_suffix('.pov-state')
        with subprocess.Popen(command, stderr=subprocess.DEVNULL, **quiet) as process:
            while process.poll() is None and not (state.exists() and state.stat().st_size > 20000):
                time.sleep(0.01)
            if process.poll() is None:
                process.send_signal(signal.SIGINT)
        if process.returncode == 0:
            raise RenderError('the render finished before it could be interrupted')
        command.append('+C')
    result = subprocess.run(command, stderr=subprocess.PIPE, **quiet)
    if result.returncode != 0:
        messages = result.stderr.decode(errors='replace')
        raise RenderError(f'povray exited with code {result.returncode}\n'
                          + messages[messages.find('[Parsing...]'):][-2000:])


def read_ppm(path):
    header = re.match(rb'P6\s+(?:#.*\n\s*)*(\d+)\s+(\d+)\s+255\s', path.read_bytes())
    if not header:
        raise RenderError(f'{path} is not an 8-bit PPM file')
    return int(header[1]), int(header[2]), path.read_bytes()[header.end():]


def compare(first, other, level, difference):
    """Count the pixels that differ by more than level, and mark them in a difference image."""
    width, height, a = read_ppm(first)
    if (width, height) != read_ppm(other)[:2]:
        raise RenderError('the images differ in size')
    b = read_ppm(other)[2]
    if a == b:
        return 0
    wrong = [i // 3 for i in range(0, len(a), 3)
             if a[i:i+3] != b[i:i+3] and max(abs(a[i+k] - b[i+k]) for k in range(3)) > level]
    if wrong:
        marked = bytearray(value // 3 for value in a)
        for pixel in wrong:
            marked[pixel*3:pixel*3+3] = b'\xff\x00\x00'
        difference.write_bytes(b'P6\n%d %d\n255\n' % (width, height) + marked)
    return len(wrong)


def run(povray, test, directory):
    """Return a description of how the images differ, or None."""
    images = []
    for number, (kind, options) in enumerate(test['renders'], 1):
        image = directory / f'{test["name"].replace("/", "-")}-{number}.ppm'
        try:
            render(povray, test, kind, options, image)
        except RenderError as error:
            raise RenderError(f'render {number}: {error}') from None
        images.append(image)
    pixels, level = test['allow']
    problems = []
    for number, image in enumerate(images[1:], 2):
        difference = image.with_name(image.stem + '-difference.ppm')
        wrong = compare(images[0], image, level, difference)
        if wrong > pixels:
            problems.append(f'render {number} differs from render 1 in {wrong} pixels, see {difference}')
    return '\n    '.join(problems) or None


def main():
    parser = argparse.ArgumentParser(description='Render tests for POV-Ray.')
    parser.add_argument('povray', type=pathlib.Path, help='the POV-Ray program to test')
    parser.add_argument('tests', nargs='*', help='run only tests whose name contains one of these')
    parser.add_argument('--output', type=pathlib.Path, help='directory for the images')
    args = parser.parse_args()

    directory = args.output or pathlib.Path(tempfile.mkdtemp(prefix='povray-tests-'))
    directory.mkdir(parents=True, exist_ok=True)
    for leftover in directory.glob('*.pov-state'):
        leftover.unlink()
    failed = 0
    for scene in sorted(HERE.glob('*.pov')):
        for test in read_tests(scene):
            if args.tests and not any(name in test['name'] for name in args.tests):
                continue
            start = time.time()
            broken = False
            try:
                problem = run(args.povray.resolve(), test, directory.resolve())
            except RenderError as error:
                problem, broken = str(error), True
            if problem and test['known'] and not broken:
                status = f'known failure, {test["known"]}'
            elif problem:
                status = 'FAILED'
                failed += 1
            elif test['known']:
                status = f'FAILED: passes, but is marked as known (take the "known" line out: {test["known"]})'
                failed += 1
            else:
                status = 'passed'
            print(f'{test["name"]}: {status} ({time.time() - start:.1f} s)', flush=True)
            if problem:
                print(f'    {problem}', flush=True)
            elif not args.output:
                for image in directory.glob(test['name'].replace('/', '-') + '-*'):
                    image.unlink()
    print(f'{failed} failed; images are in {directory}')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
