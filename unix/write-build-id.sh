#!/bin/sh

# Find out which commit is being built, for the version that the program shows.
#
#   write-build-id.sh SOURCE [HEADER]
#
# SOURCE is the top directory of the source code. The identifier is written to HEADER as a definition of the macro
# POV_RAY_BUILD_ID, or to the standard output if no HEADER is given. A header that says the same already is left alone,
# so that this can run in every build without anything being compiled again.
#
# The identifier is the date and time of the commit in UTC and the first 8 digits of its hash, for example
# `20261227.1947.220ec27b`, with `.modified` at the end if a file that git knows differs from the commit. A version that
# ends in a number, such as `beta.3`, and one without a pre-release part belong to a single commit with a tag, and get
# none. An identifier in the environment variable POV_RAY_BUILD_ID is used in place of all this.
#
# tools/windows/write-build-id.ps1 does the same for Visual Studio. Both have to write the same text.

source="$1"
header="$2"

LC_ALL=C
export LC_ALL

# Make an identifier of the time (in seconds since 1970) and the hash of a commit. The calendar is worked out here because
# the options of `date` for this differ between systems. Years are counted from the 1st of March, after the leap day.
IdFromCommit() {
  hash=`echo "$2" | cut -c 1-8`
  minutes=$(($1 % 86400 / 60))
  days=$(($1 / 86400 + 719468))
  era=$((days / 146097))
  dayofera=$((days - era * 146097))
  yearofera=$(((dayofera - dayofera / 1460 + dayofera / 36524 - dayofera / 146096) / 365))
  dayofyear=$((dayofera - (365 * yearofera + yearofera / 4 - yearofera / 100)))
  month=$(((5 * dayofyear + 2) / 153))
  day=$((dayofyear - (153 * month + 2) / 5 + 1))
  year=$((yearofera + era * 400))
  if test $month -lt 10 ; then
    month=$((month + 3))
  else
    month=$((month - 9))
    year=$((year + 1))
  fi
  printf '%04d%02d%02d.%02d%02d.%s\n' $year $month $day $((minutes / 60)) $((minutes % 60)) "$hash"
}

# Ask git. Fails if SOURCE is not the top directory of a clone, and if git is missing or refuses.
IdFromGit() {
  (
    cd "$source" || exit 1
    # The hook of some repository may have started this build, and git would then look into that one.
    unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE
    # Others may be working in this clone: do not lock its index just to refresh it.
    GIT_OPTIONAL_LOCKS=0
    export GIT_OPTIONAL_LOCKS
    # Git refuses to look into a clone that belongs to somebody else, as in a `make install` by root, because its settings
    # can make git run a program. But whoever gets here is running this script and the makefiles from the same place.
    here="safe.directory=`pwd -P`"
    # Without a .git of its own, git would report an enclosing clone.
    prefix=`git -c "$here" rev-parse --show-prefix` || exit 1
    test x"$prefix" = x"" || exit 1
    commit=`git -c "$here" rev-list --timestamp --max-count=1 HEAD` || exit 1
    changes=`git -c "$here" status --porcelain --untracked-files=no` || exit 1
    # Whoever builds has to fill in their name in build.h with some compilers; that is not a change to the program.
    changes=`echo "$changes" | grep -v '^.. source/base/build\.h$'`
    id=`IdFromCommit $commit`
    if test x"$changes" = x"" ; then
      echo "$id"
    else
      echo "$id.modified"
    fi
  ) 2> /dev/null
}

prerelease=`sed -n 's,^ *#define  *POV_RAY_PRERELEASE  *"\([^"]*\)".*,\1,p' "$source/source/base/version.h"` || exit 1
if echo "$prerelease" | grep '\.[0-9][0-9]*$' > /dev/null ; then
  tagged=yes
elif test x"$prerelease" = x"" ; then
  tagged=yes
else
  tagged=no
fi

if test x"$POV_RAY_BUILD_ID" != x"" ; then
  id="$POV_RAY_BUILD_ID"
elif test $tagged = yes ; then
  id=""
elif test -f "$source/VERSION_BUILD" ; then
  # A source package made with `make dist`. This comes before git, because a distribution may keep the package in a
  # repository of its own.
  id=`cat "$source/VERSION_BUILD"`
else
  id=`IdFromGit`
  if test x"$id" = x"" ; then
    # `git archive`, and so the ZIP file from GitHub, writes the commit into this file.
    commit=`grep '^[0-9][0-9]* [0-9a-f]*$' "$source/tools/git/commit.txt" 2> /dev/null`
    if test x"$commit" != x"" ; then
      id=`IdFromCommit $commit`
    else
      id="unknown"
    fi
  fi
fi

case "$id" in
  *[!0-9A-Za-z.-]*)
    echo "error: a build identifier can have only letters, digits, dots and hyphens, not '$id'" 1>&2
    exit 1 ;;
esac

if test x"$header" = x"" ; then
  if test x"$id" != x"" ; then
    echo "$id"
  fi
  exit 0
fi

text="// Written in each build by unix/write-build-id.sh or tools/windows/write-build-id.ps1. Do not edit."
if test x"$id" != x"" ; then
  text="$text
#ifndef POV_RAY_BUILD_ID
    #define POV_RAY_BUILD_ID \"$id\"
#endif"
fi
if test x"$text" != x"`cat "$header" 2> /dev/null`" ; then
  echo "Build identifier: ${id:-none, the version says which commit this is}"
  printf '%s\n' "$text" > "$header" || exit 1
fi
