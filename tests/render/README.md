# Render tests

These tests render small scenes in two or more ways that must give the same picture, and fail
if the pictures differ. No reference images are stored, so differences between platforms,
compilers and versions do not matter: both pictures always come from the program under test.

    python3 tests/render/run.py unix/povray                  # all tests
    python3 tests/render/run.py unix/povray quadrics resume  # tests with these in their names

`make check` runs them all, or skips them if there is no `python3`. They need Python 3.7 or later and
nothing else. When pictures differ, the runner names an image with the wrong pixels in red.

## Adding a test

Every `.pov` file in this directory is a test scene. Lines at the start of it say how to render it:

| Line | Meaning |
|---|---|
| `//options: ...` | Command-line options for every render of the scene. |
| `//test: name` | Starts a test. The lines below belong to it. |
| `//render: ...` | Renders with these additional options. All renders must match the first one. |
| `//resume: ...` | The same, but interrupts the render and continues it with `+C`. |
| `//allow: pixels level` | Allows this many pixels to differ, and ignores differences of up to `level` (of 255) in a colour channel. Without it, the pictures must be identical. |
| `//known: reason` | The pictures are known to differ, for example because of an open issue. This is reported but is not a failure. A render that does not finish still is, and so is a test that passes in spite of this line, so that the line is taken out once the cause is fixed. |

To compare two descriptions of an object, choose between them with a variable set by
`Declare=...`. `grid.inc` lays out many small objects in one picture.

Avoid scenes in which surfaces coincide, and options that use random numbers, such as jitter.
Anti-aliasing method 3 is not tested because its result varies from run to run.
