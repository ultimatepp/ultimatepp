<#
.SYNOPSIS
  Builds/refreshes a local vcpkg OVERLAY PORT of openssl carrying the
  mingwarm64 Configure-target backport (required by arm64-mingw-static /
  arm64-mingw-dynamic on OpenSSL 3.5.x LTS, where upstream never shipped
  that target - it exists only in the 3.6+ and 4.x branches).

.DESCRIPTION
  Location contract: this script MUST live at  <root>\ports\  where
  <root> is the U++ source tree root (same directory as install.ps1).
  It derives <root> from its own location, so the whole tree stays
  relocatable; there are no hardcoded paths and no dependency on any
  specific drive or folder name. It may also be called with -Root
  explicitly (install.ps1 does this, passing its own $PSScriptRoot).

  Run this AFTER cloning or updating the vcpkg checkout in <root>\vcpkg,
  and again whenever the openssl port changes upstream (e.g. 3.5.11).
  install.ps1 runs it automatically right before the vcpkg install
  step (see the snippet in .EXAMPLE below).

  What it does, in order:
    1. Restores the openssl port inside the vcpkg registry clone to its
       pristine upstream state, so local modifications never conflict
       with future "git pull"s of the vcpkg clone.
    2. Mirrors the pristine upstream port to <root>\ports\openssl.
    3. (Re)writes mingwarm64-backport.patch into the overlay port.
    4. Injects the PATCHES entry into the overlay portfile.cmake.
    5. Sets port-version in the overlay vcpkg.json to upstream + 1,
       so the overlay always wins version comparison and any change
       upstream triggers a rebuild.
    6. Prints the activation instructions for vcpkg.

  The patch is a verbatim backport of the mingwarm64 target block from
  OpenSSL 3.6.5's Configurations/10-main.conf. It only ADDS a Configure
  target that does not exist in 3.5.x; every other triplet compiles
  identical code.

  Updating across 3.5.x releases:
    - vcpkg pins the port, e.g. 3.5.10 -> 3.5.11: update the vcpkg
      clone, rerun this script, rebuild. Nothing else to do.
    - If upstream renames/removes the "unix/no-static-libs-for-shared.patch"
      PATCHES entry, the script throws - re-anchor the injection below.
    - If the patch itself stops applying (visible in
      vcpkg\buildtrees\openssl\config-*-err.log), OpenSSL changed the
      code around the mingw64 block; refresh the patch context lines.
      3.5.x is frozen for features, so this is unlikely.
    - RETIREMENT: once the pinned OpenSSL release contains mingwarm64
      natively (grep the extracted source in vcpkg\buildtrees\openssl\src
      for "mingwarm64" after a build), delete <root>\ports\openssl and
      remove the overlay activation from install.ps1 - the registry
      port takes over.

.PARAMETER Root
  U++ source tree root (contains install.ps1, vcpkg\, ports\).
  Default: parent directory of this script's own location.

.EXAMPLE
  Standalone:   .\ports\sync-openssl-overlay.ps1
  From install.ps1 (recommended, placed at the top of the "pkgs" step):

      # --- openssl mingwarm64 overlay (see ports\sync-openssl-overlay.ps1) ---
      & (Join-Path $root "ports\sync-openssl-overlay.ps1") -Root $root
      $env:VCPKG_OVERLAY_PORTS = (Join-Path $root "ports")

  ...and after the vcpkg install step completes:

      Remove-Item Env:VCPKG_OVERLAY_PORTS -ErrorAction SilentlyContinue

  Setting the env var covers ALL vcpkg invocations (install, remove,
  manifest or classic mode) without threading --overlay-ports through
  every single call site.
#>
param(
    [string] $Root
)

$ErrorActionPreference = 'Stop'

# Derive root from script location: <root>\ports\sync-openssl-overlay.ps1
if (-not $Root) {
    $Root = Split-Path -Parent (Split-Path -Parent $PSCommandPath)
}

$vcpkgRoot = Join-Path $Root 'vcpkg'
$srcPort   = Join-Path $vcpkgRoot 'ports\openssl'
$ovRoot    = Join-Path $Root 'ports'          # overlay-ports points HERE
$dstPort   = Join-Path $ovRoot 'openssl'

if (-not (Test-Path (Join-Path $srcPort 'portfile.cmake'))) {
    throw "Upstream openssl port not found at '$srcPort'. Update the vcpkg clone first."
}

# ---------------------------------------------------------------------------
# 1. Pristine-ify the registry clone (idempotent, keeps future pulls clean)
# ---------------------------------------------------------------------------
$git = Join-Path $Root 'bin\mingit\cmd\git.exe'
if (-not (Test-Path $git)) { $git = 'git' }
try {
    & $git -C $vcpkgRoot checkout -- ports/openssl 2>$null
    if ($LASTEXITCODE -ne 0) {
        Write-Warning "git checkout -- ports/openssl failed in the registry clone (exit $LASTEXITCODE)."
    }
} catch {
    Write-Warning "Could not git-revert ports/openssl in the registry clone: $_"
}
Remove-Item (Join-Path $srcPort 'mingwarm64-backport.patch') -ErrorAction SilentlyContinue

# ---------------------------------------------------------------------------
# 2. Mirror upstream port -> overlay
# ---------------------------------------------------------------------------
New-Item -ItemType Directory -Force -Path $ovRoot | Out-Null
if (Test-Path $dstPort) { Remove-Item -Recurse -Force $dstPort }
Copy-Item -Recurse $srcPort $dstPort
Write-Host "Mirrored upstream openssl port to: $dstPort"

# ---------------------------------------------------------------------------
# 3. The backport patch (verbatim target block from OpenSSL 3.6.5)
# ---------------------------------------------------------------------------
$patchText = @'
--- a/Configurations/10-main.conf
+++ b/Configurations/10-main.conf
@@ -1748,6 +1748,24 @@
         shared_rcflag    => "--target=pe-x86-64",
         multilib         => "64",
     },
+
+    # Backport of the mingwarm64 target from the OpenSSL 3.6 branch
+    # (cf. https://github.com/openssl/openssl#10533). The 3.5.x LTS branch
+    # never received this target, which is required for MinGW-w64 ARM64
+    # builds, e.g. vcpkg's arm64-mingw-static triplet. Drop this patch when
+    # the port moves to a release that contains the target natively.
+    "mingwarm64" => {
+        inherit_from     => [ "mingw-common" ],
+        cflags           => "",
+        sys_id           => "MINGWARM64",
+        bn_ops           => add("SIXTY_FOUR_BIT"),
+        asm_arch         => 'aarch64',
+        uplink_arch      => 'armv8',
+        perlasm_scheme   => "win64",
+        shared_rcflag    => "",
+        multilib         => "-arm64",
+    },
+
 
 #### UEFI
     "UEFI" => {
'@
# git apply requires LF line endings in patch files (CRLF makes it
# reject the patch as corrupt); so keep the here-string's LF endings
# and do NOT normalize to CRLF.
$patchText = $patchText -replace "`r`n", "`n"
# Empty context lines in a unified diff must begin with a space; a
# truly empty line inside a hunk makes git apply fail with
# "corrupt patch". Re-space any line that ended up completely empty.
$patchText = $patchText -replace "(?m)^`n", " `n"
$patchPath = Join-Path $dstPort 'mingwarm64-backport.patch'
# WriteAllText (not Set-Content) so PowerShell cannot re-mangle the
# line endings on the way out. HERE-STRINGS DROP THE FINAL NEWLINE
# before the closing '@ -- a patch whose last hunk line is not
# newline-terminated is rejected by git apply as "corrupt patch" at
# the last line. Restore it explicitly.
if (-not $patchText.EndsWith("`n")) { $patchText += "`n" }
[IO.File]::WriteAllText($patchPath, $patchText)
Write-Host 'Wrote mingwarm64-backport.patch'

# ---------------------------------------------------------------------------
# 4. Inject the PATCHES entry into portfile.cmake
# ---------------------------------------------------------------------------
$portfile = Join-Path $dstPort 'portfile.cmake'
$pf = Get-Content $portfile -Raw
if ($pf -match 'mingwarm64-backport\.patch') {
    Write-Host 'PATCHES entry already present'
} else {
    if ($pf -notmatch 'unix/no-static-libs-for-shared\.patch') {
        throw "Injection anchor (unix/no-static-libs-for-shared.patch) not found in portfile.cmake - upstream changed the PATCHES list; re-anchor the injection."
    }
    $nl = if ($pf -match "`r`n") { "`r`n" } else { "`n" }
    $entry = '        mingwarm64-backport.patch # Backport mingwarm64 Configure target (needed for arm64-mingw-static)'
    $pf = $pf -replace '(unix/no-static-libs-for-shared\.patch)', ('$1' + $nl + $entry)
    Set-Content -Path $portfile -Value $pf -NoNewline
    Write-Host 'Injected PATCHES entry into portfile.cmake'
}

# ---------------------------------------------------------------------------
# 5. port-version = upstream + 1
# ---------------------------------------------------------------------------
$manifest = Join-Path $dstPort 'vcpkg.json'
$m = Get-Content $manifest -Raw
if ($m -match '"port-version"\s*:\s*(\d+)') {
    $newPv = [int]$Matches[1] + 1
    $m = $m -replace '"port-version"\s*:\s*\d+', ('"port-version": ' + $newPv)
} else {
    if ($m -notmatch '("version"\s*:\s*"[^"]+",)') {
        throw 'Could not find the "version" line in vcpkg.json to attach port-version.'
    }
    $nl2 = if ($m -match "`r`n") { "`r`n" } else { "`n" }
    $m = $m -replace '("version"\s*:\s*"[^"]+",)', ('$1' + $nl2 + '  "port-version": 1,')
}
Set-Content -Path $manifest -Value $m -NoNewline
Write-Host 'Set overlay port-version = upstream + 1'

Write-Host ''
Write-Host "Overlay port ready: $dstPort"
Write-Host "install.ps1 should set before any vcpkg call:"
Write-Host "    `$env:VCPKG_OVERLAY_PORTS = '$ovRoot'"
