param(
    [switch] $Quiet
)

$ErrorActionPreference = "Stop"
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$root = $PSScriptRoot
Set-Location $root
$state = Join-Path $root ".install"
$clang = Join-Path $root "bin\clang"
$mingit = Join-Path $root "bin\mingit"
$vcpkg = Join-Path $root "vcpkg"

New-Item -ItemType Directory -Force -Path $state | Out-Null

if (-not (Test-Path (Join-Path $root "mkumk_blitz.cpp")) -or
    -not (Test-Path (Join-Path $root "uppsrc"))) {
    throw "This does not look like a U++ source tree."
}

$arch = $env:PROCESSOR_ARCHITEW6432
if (-not $arch) {
    $arch = $env:PROCESSOR_ARCHITECTURE
}

switch ($arch) {
    "AMD64" {
        $llvmArch = "x86_64"
        $triplet = "x64-mingw-static-release"
        $buildMethod = "CLANGx64"
        $mingitPattern = "MinGit-*-64-bit.zip"
    }
    "ARM64" {
        $llvmArch = "aarch64"
        $triplet = "arm64-mingw-static"
        $buildMethod = "CLANGarm64"
        $mingitPattern = "MinGit-*-arm64.zip"
    }
    default {
        throw "Unsupported architecture '$arch'."
    }
}

$env:VCPKG_DEFAULT_TRIPLET = $triplet
$env:VCPKG_DEFAULT_HOST_TRIPLET = $triplet

if (-not $Quiet) {
    Write-Host "============================================================"
    Write-Host "  U++ installer"
    Write-Host "  Root: $root"
    Write-Host "============================================================"
    Write-Host "Detected architecture : $arch"
    Write-Host "llvm-mingw variant    : ucrt-$llvmArch"
    Write-Host "vcpkg triplet         : $triplet"
    Write-Host "U++ build method      : $buildMethod"
}

function Test-Step([string] $Name) {
    Test-Path (Join-Path $state "done-$Name")
}

function Complete-Step([string] $Name) {
    Set-Content -Path (Join-Path $state "done-$Name") -Value "done"
}

# MinGit
if (-not (Test-Step "mingit")) {
    if (-not (Test-Path (Join-Path $mingit "cmd\git.exe"))) {
        $release = Invoke-RestMethod "https://api.github.com/repos/git-for-windows/git/releases/latest"
        $asset = $release.assets |
            Where-Object { $_.name -like $mingitPattern -and $_.name -notlike "*busybox*" } |
            Select-Object -First 1
        if (-not $asset) {
            throw "Could not find a MinGit asset matching '$mingitPattern'."
        }

        $archive = Join-Path $state "mingit.zip"
        Invoke-WebRequest -Uri $asset.browser_download_url -OutFile $archive
        Remove-Item -Recurse -Force -ErrorAction SilentlyContinue (Join-Path $state "mingit_stage")
        Expand-Archive -Path $archive -DestinationPath (Join-Path $state "mingit_stage")
        if (Test-Path $mingit) {
            Remove-Item -Recurse -Force $mingit
        }
        New-Item -ItemType Directory -Force -Path $mingit | Out-Null
        Get-ChildItem -LiteralPath (Join-Path $state "mingit_stage") |
            ForEach-Object {
                Copy-Item -LiteralPath $_.FullName -Destination $mingit -Recurse -Force
            }
        Remove-Item -Force $archive
        Remove-Item -Recurse -Force (Join-Path $state "mingit_stage")
    }

    if (-not (Test-Path (Join-Path $mingit "cmd\git.exe"))) {
        throw "MinGit installation did not produce cmd\git.exe."
    }
    Complete-Step "mingit"
}

# llvm-mingw
if (-not (Test-Step "clang")) {
    if (-not (Test-Path (Join-Path $clang "bin\clang++.exe"))) {
        $archive = Join-Path $state "llvm-mingw.zip"
        $url = "https://github.com/ultimatepp/llvm-mingw/releases/download/nightly/llvm-mingw-nightly-ucrt-$llvmArch.zip"
        Invoke-WebRequest -Uri $url -OutFile $archive
        $stage = Join-Path $state "llvm_stage"
        Remove-Item -Recurse -Force -ErrorAction SilentlyContinue $stage
        Expand-Archive -Path $archive -DestinationPath $stage
        if (Test-Path $clang) {
            Remove-Item -Recurse -Force $clang
        }
        $clangDir = Get-ChildItem -Directory $stage | Select-Object -First 1
        if ($clangDir) {
            Move-Item $clangDir.FullName $clang
        } else {
            New-Item -ItemType Directory -Force -Path $clang | Out-Null
            Get-ChildItem -LiteralPath $stage |
                ForEach-Object {
                    Copy-Item -LiteralPath $_.FullName -Destination $clang -Recurse -Force
                }
        }
        Remove-Item -Force $archive
        Remove-Item -Recurse -Force $stage
    }

    if (-not (Test-Path (Join-Path $clang "bin\clang++.exe"))) {
        throw "llvm-mingw installation did not produce bin\clang++.exe."
    }
    Complete-Step "clang"
}

$gitExe = Join-Path $mingit "cmd\git.exe"
$vcpkgExe = Join-Path $vcpkg "vcpkg.exe"

# vcpkg
if (-not (Test-Step "vcpkg")) {
    if (-not (Test-Path $vcpkgExe)) {
        if (Test-Path $vcpkg) {
            Remove-Item -Recurse -Force $vcpkg
        }
        & $gitExe clone --depth 1 https://github.com/microsoft/vcpkg.git $vcpkg
        if ($LASTEXITCODE -ne 0) {
            throw "Could not clone vcpkg."
        }
        Push-Location $vcpkg
        try {
            & .\bootstrap-vcpkg.bat -disableMetrics
            if ($LASTEXITCODE -ne 0) {
                throw "Could not bootstrap vcpkg."
            }
        } finally {
            Pop-Location
        }
    }
    if (-not (Test-Path $vcpkgExe)) {
        throw "vcpkg bootstrap did not produce vcpkg.exe."
    }
    Complete-Step "vcpkg"
}

# vcpkg packages
if (-not (Test-Step "pkgs")) {
    $env:PATH = "$(Join-Path $clang 'bin');$(Join-Path $mingit 'cmd');$env:PATH"
    Push-Location $vcpkg
    try {
        $vcpkgLog = Join-Path $state "vcpkg-install.log"
        # openssl mingwarm64 overlay port (see ports\sync-openssl-overlay.ps1)
        & (Join-Path $root "ports\sync-openssl-overlay.ps1") -Root $root
        $env:VCPKG_OVERLAY_PORTS = (Join-Path $root "ports")
        & $vcpkgExe install bzip2 libjpeg-turbo liblzma libpng lz4 openssl pcre2 xxhash zlib zstd --triplet $triplet *> $vcpkgLog
        $vcpkgExitCode = $LASTEXITCODE
        if ($vcpkgExitCode -ne 0) {
            Get-Content -Path $vcpkgLog -Tail 50 | Write-Host
            throw "Could not install vcpkg packages (exit code $vcpkgExitCode). See $vcpkgLog."
        }
    } finally {
        Pop-Location
    }
    Complete-Step "pkgs"
}

$libDir = Join-Path $vcpkg "installed\$triplet\lib"
$includeDir = Join-Path $vcpkg "installed\$triplet\include"
$cxx = Join-Path $clang "bin\clang++.exe"

# umk
if (-not (Test-Step "umk")) {
    $libZ = Join-Path $libDir "libz.a"
    if (-not (Test-Path $libZ)) { $libZ = Join-Path $libDir "libzlib.a" }
    if (-not (Test-Path $libZ)) { $libZ = Join-Path $libDir "libzs.a" }
    $libPng = Join-Path $libDir "libpng.a"
    if (-not (Test-Path $libPng)) { $libPng = Join-Path $libDir "libpng16.a" }

    $requiredLibs = @(
        $libZ, $libPng,
        "libbz2.a", "liblzma.a", "libpcre2-8.a", "libpcre2-32.a",
        "liblz4.a", "libzstd.a", "libxxhash.a"
    )
    foreach ($lib in $requiredLibs) {
        $libPath = if ([IO.Path]::IsPathRooted($lib)) { $lib } else { Join-Path $libDir $lib }
        if (-not (Test-Path $libPath)) {
            throw "Required static library '$lib' was not found in $libDir."
        }
    }

    $clangArgs = @(
        "-O2", "-std=c++17", "-DflagMAIN", "-DflagWIN32",
        "-Iuppsrc", "-I.", "-I$includeDir",
        "mkumk_blitz.cpp",
        "uppsrc/Draw/FontCR.cpp",
        "uppsrc/Core/heaputil.cpp", "uppsrc/Core/hheap.cpp", "uppsrc/Core/sheap.cpp",
        "uppsrc/Core/lheap.cpp", "uppsrc/Core/heap.cpp", "uppsrc/Core/heapdbg.cpp",
        "uppsrc/Core/String.cpp", "uppsrc/Core/CharSet.cpp", "uppsrc/Core/CvFlt.cpp",
        "uppsrc/Core/xxHash_chk.cpp", "uppsrc/Core/Http.cpp",
        "-L$libDir", "-o", "umk.exe", "-static",
        $libZ, $libPng,
        (Join-Path $libDir "libbz2.a"),
        (Join-Path $libDir "liblzma.a"),
        (Join-Path $libDir "libpcre2-8.a"),
        (Join-Path $libDir "libpcre2-32.a"),
        (Join-Path $libDir "liblz4.a"),
        (Join-Path $libDir "libzstd.a"),
        (Join-Path $libDir "libxxhash.a"),
        "-lgdi32", "-luser32", "-lusp10", "-lole32", "-loleaut32", "-luuid",
        "-lws2_32", "-ladvapi32", "-lmpr", "-lwinmm"
    )
    Remove-Item -Force -ErrorAction SilentlyContinue (Join-Path $root "umk.exe")
    & $cxx @clangArgs
    if ($LASTEXITCODE -ne 0 -or -not (Test-Path (Join-Path $root "umk.exe"))) {
        throw "Building umk failed."
    }
    Complete-Step "umk"
}

# TheIDE
if (-not (Test-Step "theide")) {
    $clangTriple = switch ($llvmArch) {
        "aarch64" { "aarch64-w64-mingw32" }
        "i686" { "i686-w64-mingw32" }
        default { "x86_64-w64-mingw32" }
    }
    $bmFile = Join-Path $root "_TEMP_.bm"
    @(
        'BUILDER = "CLANG";'
        'COMPILER = "";'
        'COMMON_OPTIONS = "";'
        'COMMON_CPP_OPTIONS = "-std=c++17";'
        'COMMON_C_OPTIONS = "";'
        'COMMON_LINK = "";'
        'COMMON_FLAGS = "";'
        'DEBUG_INFO = "2";'
        'DEBUG_BLITZ = "1";'
        'DEBUG_LINKMODE = "0";'
        'DEBUG_OPTIONS = "";'
        'DEBUG_FLAGS = "";'
        'DEBUG_LINK = "-Wl,--stack,20000000";'
        'RELEASE_BLITZ = "1";'
        'RELEASE_LINKMODE = "0";'
        'RELEASE_OPTIONS = "-O3 ";'
        'RELEASE_FLAGS = "";'
        'RELEASE_LINK = "-Wl,--stack,20000000";'
        'DEBUGGER = "gdb";'
        'ALLOW_PRECOMPILED_HEADERS = "1";'
        'DISABLE_BLITZ = "0";'
        'PATH = "${METHOD_DIR}/bin/clang/bin;${METHOD_DIR}/bin/clang/' + $clangTriple + '/bin";'
        'INCLUDE = "${METHOD_DIR}/vcpkg/installed/' + $triplet + '/include";'
        'LIB = "${METHOD_DIR}/vcpkg/installed/' + $triplet + '/lib";'
        'LINKMODE_LOCK = "0";'
    ) | Set-Content -Path $bmFile

    $env:PATH = "$(Join-Path $clang 'bin');$(Join-Path $mingit 'cmd');$env:PATH"
    $log = Join-Path $state "theide-build.log"
    & (Join-Path $root "umk.exe") "./uppsrc" "ide" "_TEMP_" "-brH" "./theide" *> $log
    $umkExitCode = $LASTEXITCODE
    Remove-Item -Force -ErrorAction SilentlyContinue $bmFile
    if ($umkExitCode -ne 0) {
        throw "Building TheIDE failed."
    }

    $candidates = @(
        (Join-Path $root "theide.exe"),
        (Join-Path $root "theide\theide.exe"),
        (Join-Path $root "theide\ide.exe"),
        (Join-Path $root "out\ide\theide.exe")
    )
    $theideExe = $candidates | Where-Object { Test-Path $_ } | Select-Object -First 1
    if (-not $theideExe) {
        throw "theide.exe was not produced."
    }
    if (-not (Test-Path (Join-Path $root "theide.exe"))) {
        Copy-Item $theideExe (Join-Path $root "theide.exe")
    }
    Complete-Step "theide"
}

if (-not $Quiet) {
    Write-Host "============================================================"
    Write-Host "  Installation finished successfully!"
    Write-Host "  umk.exe    : $(Join-Path $root 'umk.exe')"
    Write-Host "  theide.exe : $(Join-Path $root 'theide.exe')"
    Write-Host "  Toolchain  : $clang"
    Write-Host "  Git        : $mingit"
    Write-Host "  vcpkg      : $vcpkg (triplet $triplet)"
    Write-Host "============================================================"
}
