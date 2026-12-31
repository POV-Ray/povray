# POV-Ray Unit Tests

The unit tests check single pieces of POV-Ray's code (classes and functions) in isolation, without rendering a scene. They use [Boost.Test](https://www.boost.org/doc/libs/release/libs/test/) in its header-only form, so they need nothing beyond the Boost headers the build already requires.

Tests that render scenes and compare the pictures are in `tests/render`; see the [README](render/README.md) there.

All test sources are in `tests/source`; they build into one program, `povtests` (on Windows `povtests64.exe` or `povtests32.exe`), which runs every test and exits with a non-zero code if any fails. The program is never installed.

| File | Covers |
|---|---|
| `tests_main.cpp` | the test module itself, and sanity checks of the basic integer types |
| `parsing.cpp`, `parsing.h` | not tests: what the tests use to parse a scene, and to see what it prints or which error it ends with |
| `povms_hooks.h` | not tests: what the stand-ins in `povms_hooks.cpp` offer the tests, message queues for a single thread and a clock that the tests set |
| `parser_hooks.cpp` | not tests: what the parser needs on Windows in addition to `windows_hooks.cpp`; empty on other platforms |
| `tests_safemath.cpp` | `base/safemath.h` |
| `tests_path.cpp` | `pov_base::Path`: how path strings are split and rendered |
| `tests_photons.cpp` | `pov::PhotonMap`, `pov::PhotonGatherer`: the search near a point finds every photon there is, or the nearest ones if there are more than wanted |
| `tests_options.cpp` | the render option parser: command-line strings and INI files |
| `tests_filelookup.cpp` | how the front end finds files that scenes read, and INI files |
| `tests_framemailbox.cpp` | `pov_base::FrameMailbox::EncodeRGBA8` (`base/framemailbox.h`): a finished real-time frame gets the same 8-bit pixels as the display path gives |
| `tests_images.cpp` | the readers for IFF, TIFF, BMP, Radiance HDR, Targa, GIF, PNG, JPEG, OpenEXR, PGM and PPM pictures (`base/image`): files made in the test itself, whole, damaged and cut short |
| `tests_fonts.cpp` | the TrueType fonts of text objects (`core/shape/truetype.cpp`): which glyph a character gets, letters without an outline, accents and turned parts, spacing and kerning, drawn with small fonts that the test makes |
| `tests_numbers.cpp` | `int` and `div` beyond 2^31 (`base/mathutil.h`, `vm/fnpovfpu.cpp`), and the cache of the crackle pattern: what is in it never changes a value; the table of albedos for subsurface light transport, also outside of its range |
| `tests_parser.cpp` | the parser: small scenes that are parsed as in POV-Ray, but not rendered, and what they print: `#read`, large integers, splines, mesh counts, arrays, dictionaries, macros and their parameters; files, cameras, polynomials and other parts of a scene that it once got wrong |
| `tests_changing.cpp` | the parser again: arrays, dictionaries, macros, functions and splines that a scene undefines, replaces or gives another type while it uses them |
| `tests_bounding.cpp` | the boxes that bound objects (`core/bounding`): how they are kept in single precision, and that the BSP tree hands over every object whose box a ray passes through |
| `tests_bounds.cpp` | the bounding boxes of planes and polynomials that are clipped, transformed or part of an intersection: nothing that can be seen lies outside of them |
| `tests_lemon.cpp` | where rays meet a `lemon` (`core/shape/lemon.cpp`), from near and far, from inside and from its surface |
| `tests_includefiles.cpp` | macros of the standard include files (`distribution/include`), taken from the copies that are built into the program |
| `tests_camera.cpp` | the rays of a `mesh_camera` (`core/render/tracepixel.cpp`): which face each of them starts from |
| `tests_streams.cpp` | the names `stdout`, `stderr` and `stdin` for output files (`base/fileinputoutput.h`); the width at which text is wrapped (`base/textstreambuffer.h`) |
| `tests_shellout.cpp` | the shell-out commands (`frontend/shelloutprocessing.h`): splitting, `%` substitutions, order of events and return actions |
| `tests_metadata.cpp` | what an output file says besides the picture (`base/image/metadata.h`): software, version, date, platform and compiler; and that `Output_Metadata=off` leaves all of it out |
| `tests_precisedelay.cpp` | `pov_base::PreciseDelay` (`base/timer.h`): the exact wait that another thread can end; the platform's own version where there is one (Windows), else the default, which offers nothing |
| `tests_shapes.cpp` | the intersections that shapes report for a ray (`core/shape`): a wall too close to the start of the ray does not hide the walls behind it |
| `tests_povms.cpp` | how long a POVMS request waits for its reply |
| `tests_renderfrontend.cpp` | `pov_frontend::RenderFrontendBase`: the state of a view when a pause or a resume meets a front end that is behind with its messages; small pictures that are rendered in the test |
| `tests_taskqueue.cpp` | `pov::TaskQueue`: the control thread of a scene or view is let go when the queue is closed, wherever it stands, a stopped queue can be used again, a paused one starts nothing, and a task that sorts photons can be stopped; the stack of a task's thread |
| `povms_hooks.cpp` | not tests: stand-ins for the POVMS system hooks that the VFE layer normally provides |
| `windows_hooks.cpp` | not tests: stand-ins for the memory functions and the video capture that POV-Ray for Windows supplies to the libraries; empty on other platforms |

## Building and running

### Windows

The project is `windows/vs2015/tests.vcxproj`, listed in `povray.sln` as `tests` under "Generic POV-Ray". It is not part of any solution configuration, so building the solution does not build it: build it on its own (in Visual Studio, right-click it and choose Build), and it runs the tests after linking. A failing test fails the build. The preparation described in `windows/README.md` (in particular `build.h`) applies here as well.

From a command prompt:

    msbuild windows\vs2015\tests.vcxproj /p:Configuration=Release /p:Platform=x64

(with a newer Visual Studio, add the toolset it provides, for example `/p:PlatformToolset=v143`, as for the solution), and to run the tests again afterwards:

    windows\vs2015\bin64\povtests64.exe

### Unix

After the usual `unix/prebuild.sh` and `configure` steps:

    make unit-tests

builds the program in `tests/` and runs it. `make check` runs the unit tests, then renders a test scene and runs the render tests. Either target fails if a test fails. To run the tests again directly:

    tests/povtests

### Useful options

The program accepts Boost.Test's options, for example:

    povtests --list_content                     list all test suites and cases
    povtests --run_test=PathClass               run one suite
    povtests --run_test=Options/IniFile/Values  run one case
    povtests --log_level=test_suite             show each suite and case as it runs
    povtests --report_level=detailed            report every case

## Adding tests

1. Create `tests/source/tests_<topic>.cpp`, starting from one of the existing files. Keep the include order they state:

   ```cpp
   #include "base/configbase.h"   // always the first POV-Ray header
   #include "tests.h"             // next

   #include "base/whatever.h"     // what the tests need

   #include "base/povdebug.h"     // always the last header
   ```

2. Put the tests in a suite named after the topic, `BOOST_AUTO_TEST_SUITE( Topic )` ... `BOOST_AUTO_TEST_SUITE_END()`, with one `BOOST_AUTO_TEST_CASE` per behaviour. Prefer tables of inputs and expected results where many similar cases are checked; `BOOST_TEST_CONTEXT` names the failing row.

3. Add the file to `windows/vs2015/tests.vcxproj` and `tests.vcxproj.filters`. The Unix build picks up every `.cpp` file in `tests/source` when `unix/prebuild.sh` is run.

4. If the code under test needs another POV-Ray library, add it to the project's references on Windows and to `LDADD` in the `tests/Makefile.am` section of `unix/prebuild.sh`.

Tests that need files create them under the system's temporary directory and remove them again (see `ScratchTree` in `tests_filelookup.cpp`); they must not depend on files outside the repository or on the current directory they are started from.

## Where expected values come from

An expected value is what POV-Ray's documented rule says, never what the code returns today. The rule is found, in this order, in the user manual (`doc/html`), in `changes.txt`, or in a comment in the code that states what the code is meant to do. A check whose expectation comes from `changes.txt` or a code comment says so next to it, naming the entry or the function, and the commit where one made the change.

Where the code breaks its own rule and is not corrected yet, the check is marked as a known defect instead of being changed to match:

```cpp
KNOWN_DEFECT_EQUAL("the value runs on into the next option name, against Parse_INI_String_Smartmode's stated intent",
                   two.String(kPOVAttrib_InputFile), "a.pov");
KNOWN_DEFECT("what is wrong, and which rule says otherwise", predicate);
```

Both are defined in `tests/source/tests.h`, and each covers one check. While the defect exists the check fails as the mark says: it is printed as `KNOWN` with the reason, counted apart (the count is printed at the end of the run), and does not fail the run. Once the code is corrected the marked check passes, and that fails the run with the message "passes, but is marked as a known defect (take the KNOWN_DEFECT mark out)", so that a defect cannot be fixed, or a rule changed, without the mark being taken out. For a table of cases, give the row a reason string (as `PathCase::defect` in `tests_path.cpp` does) and check the row with the mark.

Where no documented rule exists for a behaviour, a test may still pin what the code does, so that a change to it is noticed; such a case carries the comment "pins current behaviour, no documented rule". If the behaviour is later documented, the comment goes and the expectation follows the rule (with a known-defect mark if the code does not). When a deliberate change to POV-Ray changes a pinned or documented behaviour, update the expectation in the same change and cite the `changes.txt` entry that describes it.

## Platform-specific expectations

Some behaviour differs by platform, for example the path syntax and whether `/` starts a switch. Such tests keep the expectations for each platform next to each other, selected by the same configuration macro the code itself uses (`POV_USE_DEFAULT_PATH_PARSER`, `POV_SLASH_IS_SWITCH_CHARACTER`, `POV_IS_PATH_SEPARATOR`), so that a reader sees both:

```cpp
#if POV_SLASH_IS_SWITCH_CHARACTER
    BOOST_CHECK_EQUAL(w.Int(kPOVAttrib_Width), 800);              // a switch
#else
    BOOST_CHECK_EQUAL(w.List(kPOVAttrib_IncludeIni), "/W800");    // a bare word: an INI file name
#endif
```

Where no POV-Ray macro decides the outcome because it comes from the operating system itself (for example how a test creates a directory), select by `_WIN32`.
