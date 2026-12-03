# U++ SBOM Generator — Reference & Invariants

AI/human-maintainer reference for the SBOM generator. It documents **current
behavior** of `ide/Builders/SBOM.cpp` (plus the data model in `ide/Builders/Build.h`)
as a fidelity contract.

**Sync rule:** any commit that changes the behavior of SBOM generation MUST
update this file in the same commit. If a discrepancy between this file and
the code is found, the code wins and this file gets fixed.

Entry points live in `MakeBuild` (`Build.h`):

```cpp
Array<SBOMComponent> CreateSBOMComponents(const String& triplet, Gate<int, int> progress);
String               CreateSBOM(const Array<SBOMComponent>& cs, int mode);
String               CreateSBOM(const String& triplet, int mode); // compose both
```

All generation happens inside `class SBOMContext` (defined wholly in
`SBOM.cpp`); the `MakeBuild` methods only construct a host, a builder and the
context, then delegate. There is no persistent state between invocations:
one `SBOMContext` per `CreateSBOMComponents()` call, all caches
instance-scoped. Builds are serialized on one driving thread, so the caches
carry no locking.

---

## 1. Data model (`Build.h`)

`SBOMComponent` fields and their meaning:

| Field | Meaning |
|---|---|
| `name` | Component name; also the dedupe key inside the graph |
| `type` | CycloneDX component type; `"library"` default, `"application"` for wspc package 0, `"operating-system"` for the Windows node |
| `bom_ref` | CycloneDX `bom-ref`. Usually equals `name`, except embedded-fragment components which carry the ref from the fragment |
| `version` | Human-facing version string |
| `purl` | package URL (`pkg:github/…`, `pkg:deb/…`, `pkg:rpm/…`, `pkg:pacman/…`, `pkg:vcpkg/…`) |
| `sourceDistributions` | `Vector<Tuple<url, alg, checksum>>` — fetchable source artifacts |
| `pedigreeCommits/pedigreeRepoUrl/pedigreeNotes` | Upstream source-state provenance (vcpkg only, CycloneDX 1.7 pedigree) |
| `external` | Deployment tier, see below |
| `licenses` | Raw license strings; normalized at emission |
| `depends` | bom-refs of components this one depends on (directed edges) |
| `homepage`, `originUrl`, `vcsUrl`, `subpath` | External references / purl subpath |

### Tiers (`external`)

```cpp
enum {
    T_STATIC_IN_REPO = 0,            // "static-in-repo"              our own sources
    T_STATIC_VENDORED,               // "static-vendored"            vendored sources in our repos
    T_STATIC_THIRD_PARTY,            // "static-third-party"         pkg-manager static libs/headers
    T_DYNAMIC_BUNDLED,               // "dynamic-bundled"            .so/.dll shipped by us
    T_DYNAMIC_PLATFORM,              // "dynamic-platform"            assumed provided by target OS
    T_DYNAMIC_PLATFORM_TRANSITIVE,   // "dynamic-platform-transitive" NEEDED-closure of the above
    T_COUNT
};
```

Higher tier ⇒ weaker coupling to the product. Emission never *lowers*
importance: `SBOM_BASE` cuts at `T_DYNAMIC_BUNDLED`, `SBOM_FULL` emits
everything, `SBOM_CONTAINER` clamps every tier above bundled down to
`T_DYNAMIC_BUNDLED` (except the `operating-system` node, which keeps its raw
tier) while still walking the full graph.

### Export modes

- `SBOM_BASE` — depth limit `T_DYNAMIC_BUNDLED` (VEX/CRA-minimal).
- `SBOM_FULL` — depth limit `T_DYNAMIC_PLATFORM_TRANSITIVE` (everything).
- `SBOM_CONTAINER` — full graph, tiers clamped to `T_DYNAMIC_BUNDLED`.

---

## 2. Fixed environment (computed once, in the `SBOMContext` ctor)

- `bm = GetMethodVars(mk.method)`; `cc = builder.CompilerName()`.
- One `PackageConfig(wspc, 0, …)` call decides:
  - `link_mode`: `LINK_DYNAMIC` iff cfg has `SHARED` or `SO` (and not
    `PORTABLE_HYBRID`), else `LINK_STATIC`.
  - `win_target`: always true when compiling **on** Windows
    (`PLATFORM_WIN32`); on POSIX it is true iff cfg contains `WIN32`
    (cross-build).
- `dep_keys = TargetDependencyKeys(win_target)` — when targeting Windows the
  external-dependency key set is **exactly** `{"VCPKG","WIN32"}` regardless of
  the host; otherwise `GetExternalDependenciesKeys()` (host keys). Reason: the
  host's package-manager keys would select Debian entries in a Linux→Windows
  cross build.
- `msvc` (BUILDER starts with `MSC`), `clang` (BUILDER == `CLANG`),
  `md` ("MD" in mainconfigparam).
- `git`: `bin/mingit/cmd/git.exe` inside theIDE install on Windows, fallback
  to `git` on PATH; plain `git` on POSIX.

Runtime versions of LLVM/Clang and mingw-w64 CRT are **not probed**; the
llvm-mingw components come from the toolchain's own SBOM
(§ stage 5c). MSVC CRT/SDK probing is retained (§ Windows toolchain).

---

## 3. Stage pipeline

`CreateSBOMComponents()` is the driver. Conceptually it is a pipeline of
stages over shared state (`cs`, `ci_ext`, `decls`, `own_ci`, memos). The
refactor extracts the stages into private methods; as of this revision the
graph plumbing, `GatherOwnPackages()`, `ResolveDeclarations()`,
`ExpandWinVcpkg()`, `AddMsvcCrt()`, `AddLlvmMingwToolchain()`,
`AddWindowsPlatformNode()`, `ClosePosixNeeded()`, `AddPosixBaseline()`
and `ApplyLicenseOverrides()` are extracted. The driver is pure stage
sequencing (~50 lines); all stages return `bool` (`false` = cancelled,
the driver clears `cs` and returns empty).

Shared graph plumbing used by every stage (member methods):

- `AddDependency(m, ref)` — directed-edge recorder. Drops self-edges;
  deduplicates via `deps_done` keyed `"from\vto"`.
- `CompIdxExt(nm, fresh&)` — **mandatory** choke point for creating any
  component. Returns the `cs` index for `nm`, adding a new slot (and setting
  `fresh=true`) on first sight. Everything must go through this or
  duplicates enter the graph.
- `RefOf(nm)` — canonical bom-ref for a possibly-existing component name
  (fragment components may carry `bom_ref != name`). Unknown names are
  returned unchanged; new components are always created with `bom_ref = nm`.
- `TierByName(s)` — inverse of `sbom_tier[]`; −1 if unknown.
- `Tick()` — progress/cancel gate (`progress_done`/`progress_total`,
  `progress_gate`). Every stage calls `Tick()` inside its loops and aborts
  the whole run (returns cleared `cs`) when it fires.

### Stage 1 — init

`own_ci.SetCount(wspc.GetCount(), -1)` (package → `cs` index),
`all_host = AllHostPackagesList()`, wire `progress_gate`.

### Stage 2 — GatherOwnPackages()

`bool GatherOwnPackages()` — one pass over all wspc packages. Returns
`false` on cancel; the driver turns that into a cleared, empty result.
Also collects `decls[]` and `override_licenses` (decl collection shares
the single per-package `PackageConfig` call, so it lives here rather than
in its own stage).

Per wspc package `i`:

- One `SBOMComponent`: `name = bom_ref = PkgName(n)` (canonicalized,
  case-fold-safe on Windows, repo-prefix aware); `type = "application"` for
  package 0.
- Git identity via `GitRepoTopLevel(PackageDirectory(n))` →
  `GitResolveCommit(root)` (abbrev sha, full sha, unix ts, describe).
  `version = GitDescribe(commit)` (describe output, else
  `yyyymmdd-g<abbrev>` from the commit date, else bare abbrev sha).
  GitHub-derived `pkg:github/owner/repo@sha[#subpath]` purl and a
  `/archive/<sha>.zip` source distribution when the origin parses as GitHub;
  non-GitHub origins get a plain clone-URL distribution and no purl.
- `uses` → dependency edges (by package name through `RefOf`/`AddDependency`).
- Embedded `sbom.json` fragments from package files: filename `sbom.json`
  (always) or `<name>.sbom.json` gated by `MatchWhen(stem, keyset)`, where
  keyset = `dep_keys` ∪ this package's resolved config (native target only).
  Three reader shapes:
  - Full CycloneDX document (root `components` array) → `ReadCDXDocument`:
    walks `components[]` (+ one nesting level), then applies `dependencies[]`
    edges **after** all components so declaration order never matters.
    Fragment-local refs resolve through `cdx_ref_idx`; refs naming workspace
    packages resolve via `own_ci` scan; unknown refs stay raw and are dropped
    at emission (alive-set filter) unless a later block defines them.
  - Array of SPDX-ish component objects → `ReadComponent` per element.
  - Single SPDX-ish component object → `ReadComponent`.
  Missing `upp:deployment-mode` property defaults to `T_DYNAMIC_BUNDLED`.
- Native target only (`!win_target`): collect declarations into `decls[]`
  from `static_library` / `dynamic_library` / `library` and from
  `pkg-config --libs` outputs (`-l<x>` tokens).
- External dependencies (`RequiredExternalDependenciesInfo` under `eff_keys`):
  `name|alternatives` sets pick the first host-valid alternative (native);
  on `win_target` only an **installed vcpkg port** is valid and otherwise
  the whole alternative-set is skipped. Emits a dependency edge +
  `DECL_EXTERNAL_DEPENDENCY`; `license` overrides stored in
  `override_licenses`.

### Stage 3 — ResolveDeclarations()

Posix force-populates the file-owner DB first when the package manager is
RPM/PACMAN (it is used heavily below). (Decl *collection* happened in
stage 2; this stage resolves and tiers the collected `decls[]`.)

Owner resolution is memoized in `file_owner_memo` (`GetResolvedOwner`):
`FindSoPath` → realpath (batched in `candidate_files`/
`resolved_file_to_base`) → `OwnerOfFileFast` (DB) → `OwnerOfFile` (per-tool
fallback). Host ownership describes the **host**; for `win_target` it always
returns empty — never resolve target libraries against the POSIX host FS.

Per `Decl`:

- `DECL_EXTERNAL_DEPENDENCY` → tier `VcpkgTier(link_mode)` on win_target
  (`T_STATIC_THIRD_PARTY` if static, else `T_DYNAMIC_BUNDLED`), else
  `T_STATIC_THIRD_PARTY`.
- Otherwise: dynamic query (`ext` `.so`/`.dll`, or `DECL_DYNAMIC_LIBRARY`,
  or `DECL_LIBRARY` while `LINK_DYNAMIC`) resolves the owning package;
  static-side queries resolve via `StaticOwner` (`cc
  -print-file-name=lib<x>.a` → owning package). `DeclTier` assigns the tier
  (explicit static file → `T_STATIC_THIRD_PARTY`; explicit dynamic file or
  forced-dynamic → dyn tier; others follow `link_mode`). A
  `T_DYNAMIC_PLATFORM` hit renames the component to the **owning package**,
  not the bare soname.
- Cross-static special case (`win_target`, non-dynamic): tier
  `T_STATIC_THIRD_PARTY`, name kept verbatim, no host FS probing.
- Fresh components: `bom_ref = name`, `FillPkgMeta` on native RPM/DPKG for
  static/platform tiers; `VcpkgFillFromInstalledList` on win_target.
- Dependency edge from the declaring package via `RefOf`.

### Stage 4 — ExpandWinVcpkg() (win_target only)

`bool ExpandWinVcpkg()` — returns `true` immediately when `!win_target`
(guard inside the method); `false` on cancel. BFS over `DECL_EXTERNAL_DEPENDENCY` names:

- For each name, read vcpkg's installed-port SPDX
  (`<vcpkg>/installed/<triplet>/share/<name>/vcpkg.spdx.json`),
  `SPDXRef-port` entry fills version/license/homepage/origin/purl on the
  existing component.
- `vcpkg depend-info` expands the closure; new ports inherit the **parent
  port's tier** (hoisted *before* any `cs.Add()` — `m` dangles after
  vector growth) and get `VcpkgFillFromInstalledList`; edges from parent.
  `vcpkg-*` pseudo-deps are skipped.
- `SPDXRef-resource-*` entries contribute `(url, alg, checksum)` source
  distributions.
- Pedigree: `VcpkgPedigreeCommit` resolves the upstream source state
  (evidence precedence: declared commit pin for the component's **own**
  repo → purl hex pin → tag via `ls-remote`, cached in `tag_commit_cache`).
  Hex pins naming foreign repos are nested materials and never become this
  component's pedigree. Notes distinguish tag-resolved vs declared pins.

### Stage 5a — AddMsvcCrt() (win_target && msvc)

`bool AddMsvcCrt()` — guard inside the method (`!(win_target && msvc)` →
`return true`); no Tick sites, never cancels.
`crt_dyn = (link_mode == LINK_DYNAMIC) || md` — builder-resolved truth, no
flag re-parsing.

- `com.microsoft.vcruntime`: `T_DYNAMIC_PLATFORM` + VC-redist name when
  dynamic; `T_STATIC_THIRD_PARTY` + statically-linked name when `/MT`.
  Version from `MsvcCrtVersion()`.
- Static UCRT slice `com.microsoft.ucrt` only when `!crt_dyn` (the `/MT`
  binary embeds it); version from `WindowsSdkVersion()`.
- Both CRT slices get an edge to `com.microsoft.windows` (the OS node):
  dynamic vcruntime imports UCRT api sets → ucrtbase; static CRT/UCRT call
  kernel32/ntdll. No phantom UCRT component in dynamic mode; the SDK never
  appears as a component (build provenance only).

### Stage 5b — AddLlvmMingwToolchain() (win_target)

`bool AddLlvmMingwToolchain()` — guard inside; no Tick sites, never cancels.
Runs for **every** Windows-target build, deliberately NOT an `else` of the
MSVC block: `libclang.dll` ships from the installed llvm-mingw even in
MSC-built IDEs. Trigger: `clang` build method, or some existing edge targets
a core ref (e.g. `ide/clang`'s `WIN32.sbom.json` declares
`org.llvm.llvm-project`).

- Source of truth: the toolchain's own CycloneDX document
  `bin/clang/sbom/sbom.cdx.json` (native Windows; inside theIDE install) /
  `/opt/llvm-mingw/sbom/sbom.cdx.json` (POSIX cross). Read fresh each run;
  absence ⇒ silently no toolchain components.
- Only core refs are selected: `org.llvm.llvm-project` (LLVM/clang,
  compiler-rt, libc++, libunwind) and `org.mingw.w64` (CRT). Auxiliary tools
  in the same document (lldb-mi, GNU make, python, …) are ignored. The two
  halves stay separate: independently versioned and CVE-tracked.
- Deployment tier decided here, not by the file: `T_STATIC_THIRD_PARTY`
  when the CLANG method linked these runtimes into the binary;
  `T_DYNAMIC_BUNDLED` when the toolchain contributed bundled DLLs (e.g.
  libclang.dll in an MSC build).
- `CDXExtRefs` folds the first of vcs/distribution into `originUrl`; this
  stage restores the split afterwards: `vcs` → `vcsUrl` (upstream repo),
  `distribution` → `originUrl` (llvm-mingw aggregate).
- Edges: main app → each core component (clang builds only), and each core
  component → `com.microsoft.windows` (CRT calls ucrtbase; libunwind
  unwinds through ntdll).

### Stage 5c — platform node (win_target)

`com.microsoft.windows`, type `operating-system`, `T_DYNAMIC_PLATFORM`,
edge from main app. Emitted after CRT/toolchain blocks so their
already-recorded OS edges land on an existing node; emission never clamps
its tier.

### Stage 5d — ClosePosixNeeded() (PLATFORM_POSIX, !win_target)

`bool ClosePosixNeeded()` — guard inside (`win_target` → `return true`);
`false` on cancel. Defined and called under `#ifdef PLATFORM_POSIX`.
Dynamic NEEDED closure, BFS in rounds, batched:

- Seed: for each dynamic decl with a resolved owner, its realpath.
- Per round: one `readelf -d` batch (`BatchReadelfNeeded`; single-file
  invocation drops the `File:` header) and one `readlink -f` batch for the
  round's soname→file mapping — trim then split with a
  count==args guard (without the pre-trim the count is args+1 and every
  transitive silently loses its owner).
- Owner per soname: owner of the realpath (fast DB), else soname owner DB
  (RPM provides / DPKG shlibs). New owners become components at
  `T_DYNAMIC_PLATFORM_TRANSITIVE` with `FillPkgMeta`; edges from the
  depending package; newly found files enqueue (closure keyed on realpath).

### Stage 5e — AddPosixBaseline() (PLATFORM_POSIX, !win_target, !msvc)

`bool AddPosixBaseline()` — guard inside; `false` on cancel; under
`#ifdef PLATFORM_POSIX` like the closure.

- `PORTABLE_HYBRID`: single glibc/libc6 platform component (name by package
  manager: `glibc` on RPM/PACMAN, `libc6` on DPKG), edge from main app.
- Else `LINK_DYNAMIC`: the four runtimes `c`, `m`, `stdc++`, `gcc_s` as
  `T_DYNAMIC_PLATFORM` components (owner-resolved; RPM falls back to soname
  DB). Already-discovered transitive nodes are **upgraded** to
  `T_DYNAMIC_PLATFORM` (direct requirement outranks transitive discovery).
  Edges from main app.

### Stage 6 — ApplyLicenseOverrides()

`bool ApplyLicenseOverrides()` — extracted, never cancels.
`override_licenses` (from external-dependency info) replace the whole
license vector of the named component.

---

## 4. Package-manager families (reference)

All guards are `IsDPKG()/IsRPM()/IsPACMAN()` (host manager). BREW is a
future drop-in at the `IsDPKG()/IsRPM()` dispatch points.

**Neutral/ELF:** `LdconfigSoDB` — single `ldconfig -p` parse (soname⇒path;
"(libc6,…)" tag stripped). `FindSoPath` prefers exact `lib<x>.so`, then
`lib<x>.so.N`. `FindSonameFile` exact match then `.suffix` drift tolerance.
`CanonDir` lowercases on Windows (NTFS case-insensitivity vs. case-sensitive
map lookups).

**Ownership DBs** (lazy, loaded once): dpkg file lists
(`/var/lib/dpkg/info/*.list`, `":arch"` stripped, merged-usr alias, first
owner wins) · RPM `rpm -qa --qf '[%{FILENAMES}\t]'` · soname DB: RPM
`PROVIDENAME` (decorations like `()(64bit)` stripped), DPKG `*.shlibs`
(Debian Policy 8.6.4.2 format), PACMAN file DB. Per-tool fallbacks:
`rpm -qf`, `dpkg -S`, `pacman -Qo`.

**Metadata:** dpkg — memoized `dpkg-query -W` (version/homepage/arch/source);
purl `pkg:deb/<ns>/<name>@<ver>?arch=&distro=&upstream=`; license from
`/usr/share/doc/<pkg>/copyright` `License:` lines (SPDX-like check).
RPM — one `rpm -q --qf` per package (epoch, version-release, URL, arch,
license, source RPM); namespace from `/etc/os-release` (sles→suse special
case with `sle<ver>-sp<n>` distro). PACMAN — `pacman -Qi` parse; namespace
`arch`; distro from `VERSION_ID`/`BUILD_ID` else `rolling`. `FillPkgMeta` is
the dispatcher; it no-ops when purl/version already present (fragments win).

**Git:** `GitResolveCommit` — `log -1` (hash, sha, unix ts) + `describe`,
cached per repo root; failure ⇒ all-empty tuple. `GitDescribe` — describe
output, else `yyyymmdd-g<abbrev>` anchored on the commit date, else empty.
`GitRepoTopLevel` — walk up over cached repo tops, then one
`rev-parse --show-toplevel` + `remote.origin.url` per repo; **negative
results are never cached** (a subdir may itself be a repo). `GitTagCommit`
— `ls-remote refs/tags/<tag>^{}` then plain tag (annotated then
lightweight), 40–64-char hex guard; empty = unknown, never "not shipped".
`ParseGithubRepoId` — github.com origins only, owner/repo lowercased,
trailing `/`/`.git`/nested-path handled; non-GitHub ⇒ empty (no purl).

**Vcpkg:** `IsVcpkgPort`/`VcpkgFillFromInstalledList` consult the installed
list for the current `triplet`. `ParseGitRefURL` — `git+https://…@ref` with a
mandatory `@ref`; ports-tree refs (microsoft/vcpkg) excluded from pedigree.

**Windows toolchain probing (retained):** `MsvcCrtVersion` — `_VC_CRT_…_VERSION`
macros from `crtversion.h` found on the INCLUDE path; the header is
authoritative over the toolset folder name (CRT is serviced independently).
`WindowsSdkVersion` — `SDKManifest.xml` `PlatformIdentity` version, located by
walking up ≤6 levels from INCLUDE entries (the manifest sits above the
`Include\<ver>\{ucrt,um}` dirs).

---

## 5. Invariants register (do not break silently)

1. **Every component insertion goes through `CompIdxExt`** — it is the
   duplicate-component guard for the whole graph.
2. **Edges** dedupe by `from\vto` and drop self-edges.
3. **`bom_ref` may differ from `name`** only for embedded-fragment and
   toolchain components; `RefOf`/`cdx_ref_idx`/`ResolveRef` are the only
   sanctioned ways to translate.
4. **`parent_tier` must be hoisted before `cs.Add()`** in the vcpkg
   expansion — `m` dangles after vector growth.
5. **Fragment `dependencies[]` edges are applied after all components**;
   unresolved refs travel as raw strings and are dropped at emission unless a
   later block (toolchain) defines them.
6. **Batched `readlink -f`**: trim-then-split-then-count-guard, or every
   transitive dependency loses its owner.
7. **Host ownership describes the host**: `GetResolvedOwner` returns empty on
   `win_target`; cross-build static decls never touch the host FS.
8. **win_target key set is `{"VCPKG","WIN32"}`**, never host keys.
9. **llvm-mingw block is not an `else` of the MSVC block** — libclang.dll
   is represented in MSC-built IDEs too.
10. **Direct platform requirement outranks transitive discovery** (upgrade
    `T_DYNAMIC_PLATFORM_TRANSITIVE` → `T_DYNAMIC_PLATFORM`).
11. **Tier clamp at emission skips `operating-system`** components.
12. **CycloneDX `dependsOn`:** empty array = "no dependencies", absent =
    "unknown" — always emit the entry.
13. **pkg:github identity is derived, never assumed**; monorepo packages
    differentiate via `#subpath`.
14. **Negative git-repo-top results are never cached**; ls-remote failures
    mean "unknown", never "absent".
15. **Tier default for fragments without `upp:deployment-mode`** is
    `T_DYNAMIC_BUNDLED`.
16. `StaticOwner` returns `base` unchanged on Windows targets — kept callable
    but unreachable; do not "fix" into a host lookup.
17. **dlopen'ed runtime libraries are invisible to the NEEDED closure**
    (`ClosePosixNeeded` walks `DT_NEEDED` only). A package that dlopens a
    runtime library must declare it in a `<name>.sbom.json` fragment
    (e.g. `ide/clang/LINUX.sbom.json` declares `libclang` as
    `dynamic-platform`; the Windows equivalent is covered by the
    llvm-mingw toolchain block instead). BSD/MACOS stems are not yet
    declared — `ide/clang` runtime is unreported on those hosts.

---

## 6. Emission (`CreateSBOM(cs, mode)`)

- Depth filter by mode (§ Tiers); first surviving component becomes the
  `metadata.component` (the main app), the rest go to `components[]`.
- Licenses: lowercase-canon lookup; ≥3-token operator expressions
  (`and/or/with`) are emitted as one `expression` with uppercased operators;
  single ids as `license.id` (when SPDX) else `license.name`.
- External refs: homepage → `website`, vcsUrl → `vcs`, originUrl →
  `distribution`, sourceDistributions → `source-distribution` with hashes
  (alg normalized `SHA256`→`SHA-256`; only hashed tuples emitted).
- Pedigree: `commits[].uid` (+`url` = repo `/commit/<sha>` when known,
  optional `notes`). Url is omitted rather than empty when the repo was not
  recoverable.
- Properties: `upp:deployment-mode` = `sbom_tier[tier_value]`, tier clamped by
  mode (OS node exempt).
- Metadata: build timestamp (ISO 8601 Z), tool `umk`/`TheIDE`, lifecycle
  `build`.
- Dependencies: only edges whose target survived the alive-set; every
  emitted component gets a `dependencies` entry (possibly empty, § inv. 12).

---

## 7. Pre-merge verification checklist

- Regenerate SBOMs for the relevant assembly/build configs and diff against
  a pre-change baseline (component set, tiers, edges — expect only
  whitespace/comment churn).
- Native Windows build: MSVC method (vcruntime/UCRT components), CLANG
  method (static toolchain tiers), MSC method with `ide/clang` fragment
  (**libclang.dll present, dynamic-bundled**).
- POSIX cross to Windows: toolchain components from
  `/opt/llvm-mingw/sbom/sbom.cdx.json`, no host Debian/RPM leakage into
  external dependencies.
- POSIX native: NEEDED closure intact (spot-check one deep transitive chain
  per package manager available), `PORTABLE_HYBRID` and dynamic baselines.
- Fragment graph: an embedded CycloneDX document with forward/backward refs
  and cross-workspace refs resolves with the expected edges.
