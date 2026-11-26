# POV-Ray Unit Tests

The unit tests check single pieces of POV-Ray's code (classes and functions) in isolation, without rendering a scene. They use [Boost.Test](https://www.boost.org/doc/libs/release/libs/test/) in its header-only form, so they need nothing beyond the Boost headers the build already requires.

All test sources are in `tests/source`; they build into one program, `povtests` (on Windows `povtests64.exe` or `povtests32.exe`), which runs every test and exits with a non-zero code if any fails. The program is never installed.

| File | Covers |
|---|---|
| `tests_main.cpp` | the test module itself, and sanity checks of the basic integer types |
| `tests_safemath.cpp` | `base/safemath.h` |
| `tests_path.cpp` | `pov_base::Path`: how path strings are split and rendered |
| `tests_options.cpp` | the render option parser: command-line strings and INI files |
| `tests_filelookup.cpp` | how the front end finds files that scenes read, and INI files |
| `povms_hooks.cpp` | not tests: stand-ins for the POVMS system hooks that the VFE layer normally provides |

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

builds the program in `tests/` and runs it. `make check` runs the unit tests and then renders a test scene. Either target fails if a test fails. To run the tests again directly:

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

Every expectation is taken from running the code, not from reading it: a test records what the code does. Where a planned change will alter the behaviour, the case carries the comment "behaviour under review", so that the change is made as a deliberate edit of the expectation.

## Platform-specific expectations

Some behaviour differs by platform, for example the path syntax and whether `/` starts a switch. Such tests keep the expectations for each platform next to each other, selected by the same configuration macro the code itself uses (`POV_USE_DEFAULT_PATH_PARSER`, `POV_SLASH_IS_SWITCH_CHARACTER`, `POV_IS_PATH_SEPARATOR`), so that a reader sees both:

```cpp
#if POV_SLASH_IS_SWITCH_CHARACTER
    BOOST_CHECK_EQUAL(w.Int(kPOVAttrib_Width), 800);              // a switch
#else
    BOOST_CHECK_EQUAL(w.List(kPOVAttrib_IncludeIni), "/W800");    // a bare word: an INI file name
#endif
```

Where no POV-Ray macro decides the outcome because it comes from the operating system itself (for example whether `fopen` opens a directory), select by `_WIN32`.
