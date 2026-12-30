# Find out which commit is being built, for the version that the program shows.
#
#   powershell -ExecutionPolicy Bypass -File write-build-id.ps1 -Source ..\.. -Header ..\povconfig\build_id.h
#
# This is `unix/write-build-id.sh` for Visual Studio; see there for what it does. Both have to write the same text.
#
# An identifier can also be given as the macro POV_RAY_BUILD_ID in PovBuildDefs. The compiler has it from there; it is
# written to the header for the resource compiler, which does not. That is not done for a release, because the name of
# the installer is made from the version in the file properties.
#
# -VisualStudio is the directory of Visual Studio, which has a git of its own. It is used if there is none in the path.
#
# The exit code is 1 if this computer does not let PowerShell run the script (then the header is as it was), and 2 if the
# given identifier is wrong or the header cannot be written.

param ([string]$Source, [string]$Header, [string]$VisualStudio)

if ($ExecutionContext.SessionState.LanguageMode -ne 'FullLanguage') {
    Write-Host 'warning: this computer does not let PowerShell run all of write-build-id.ps1'
    exit 1
}

$Header = [IO.Path]::Combine((Get-Location).ProviderPath, $Header)

# Make an identifier of the time (in seconds since 1970) and the hash of a commit.
function IdFromCommit ([string]$commit) {
    $seconds, $hash = $commit -split ' '
    $time = (New-Object DateTime 1970, 1, 1, 0, 0, 0, ([DateTimeKind]::Utc)).AddSeconds([double]$seconds)
    return $time.ToString('yyyyMMdd.HHmm', [Globalization.CultureInfo]::InvariantCulture) + '.' + $hash.Substring(0, 8)
}

# Ask git. Returns nothing if this is not the top directory of a clone, and if git is missing or refuses.
function IdFromGit {
    $git = 'git'
    if (-not (Get-Command $git -CommandType Application -ErrorAction SilentlyContinue)) {
        $git = "$VisualStudio\Common7\IDE\CommonExtensions\Microsoft\TeamFoundation\Team Explorer\Git\cmd\git.exe"
        if (-not (Test-Path -LiteralPath $git)) { return }
    }
    # The hook of some repository may have started this build, and git would then look into that one.
    $env:GIT_DIR = $null
    $env:GIT_WORK_TREE = $null
    $env:GIT_INDEX_FILE = $null
    # Others may be working in this clone: do not lock its index just to refresh it.
    $env:GIT_OPTIONAL_LOCKS = '0'
    # Git refuses to look into a clone that belongs to somebody else, because its settings can make git run a program. But
    # whoever gets here is running this script and the projects from the same place.
    $here = 'safe.directory=' + ((Get-Location).ProviderPath -replace '\\', '/')
    # Without a .git of its own, git would report an enclosing clone.
    $prefix = & $git -c $here rev-parse --show-prefix 2> $null
    if (($LASTEXITCODE -ne 0) -or $prefix) { return }
    $commit = & $git -c $here rev-list --timestamp --max-count=1 HEAD 2> $null
    if (($LASTEXITCODE -ne 0) -or -not $commit) { return }
    $changes = & $git -c $here status --porcelain --untracked-files=no 2> $null
    if ($LASTEXITCODE -ne 0) { return }
    # Whoever builds has to fill in their name in build.h; that is not a change to the program.
    $changes = $changes | Where-Object { $_ -cnotmatch '^.. source/base/build\.h$' }
    $id = IdFromCommit $commit
    if ($changes) { $id += '.modified' }
    return $id
}

Set-Location -LiteralPath $Source -ErrorAction Stop

$prerelease = ''
foreach ($line in [IO.File]::ReadAllLines([IO.Path]::Combine((Get-Location).ProviderPath, 'source\base\version.h'))) {
    if ($line -cmatch '^ *#define +POV_RAY_PRERELEASE +"([^"]*)"') { $prerelease = $matches[1] }
}
$tagged = ($prerelease -eq '') -or ($prerelease -match '\.[0-9]+$')

$id = ''
if ($env:POV_RAY_BUILD_ID) {
    $id = $env:POV_RAY_BUILD_ID
} elseif (-not $tagged) {
    if ($env:PovBuildDefs -cmatch '(^|;) *POV_RAY_BUILD_ID=\\*"([^"\\]+)') {
        $id = $matches[2]
    } else {
        $id = IdFromGit
    }
    if (-not $id) {
        # `git archive`, and so the ZIP file from GitHub, writes the commit into this file.
        $commit = Get-Content -LiteralPath 'tools\git\commit.txt' -ErrorAction SilentlyContinue |
                  Where-Object { $_ -cmatch '^[0-9]+ [0-9a-f]+$' }
        if ($commit) { $id = IdFromCommit $commit } else { $id = 'unknown' }
    }
}

if ($id -cmatch '[^0-9A-Za-z.-]') {
    Write-Host "error: a build identifier can have only letters, digits, dots and hyphens, not '$id'"
    exit 2
}

$text = "// Written in each build by unix/write-build-id.sh or tools/windows/write-build-id.ps1. Do not edit.`n"
if ($id) {
    $text += "#ifndef POV_RAY_BUILD_ID`n    #define POV_RAY_BUILD_ID `"$id`"`n#endif`n"
}
if (-not (Test-Path -LiteralPath $Header) -or ([IO.File]::ReadAllText($Header) -cne $text)) {
    if ($id) { Write-Host "Build identifier: $id" } else { Write-Host 'Build identifier: none, the version says which commit this is' }
    try {
        [IO.File]::WriteAllText($Header, $text, [Text.Encoding]::ASCII)
    } catch {
        Write-Host "error: $($_.Exception.GetBaseException().Message)"
        exit 2
    }
}
