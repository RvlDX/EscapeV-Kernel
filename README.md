<p align="center">
  <img width="100%" src="https://capsule-render.vercel.app/api?type=waving&color=0:0f172a,50:4c1d95,100:8b5cf6&height=210&section=header&text=EscapeV%20Experimental%206.1&fontSize=52&fontColor=ffffff&animation=fadeIn&fontAlignY=35&desc=Linux%206.1.182%20-%20veux%20%2F%20peux%20(sm6375)&descAlignY=56&descSize=15" alt="EscapeV Experimental 6.1" />
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Linux_6.1.182-0d1117?style=for-the-badge&amp;logo=linux&amp;logoColor=FCC624" alt="Linux 6.1.182" />
  <img src="https://img.shields.io/badge/ARM64_GKI-0d1117?style=for-the-badge&amp;logo=android&amp;logoColor=a78bfa" alt="ARM64 GKI" />
  <img src="https://img.shields.io/badge/SM6375_%2F_veux_%2F_peux-0d1117?style=for-the-badge&amp;logo=qualcomm&amp;logoColor=4F8BFF" alt="SM6375 / veux / peux" />
  <img src="https://img.shields.io/badge/Clang_r487747c-0d1117?style=for-the-badge&amp;logo=llvm&amp;logoColor=FFFFFF" alt="Clang r487747c" />
  <img src="https://img.shields.io/badge/Onefac_modules-0d1117?style=for-the-badge&amp;logo=linux&amp;logoColor=38BDF8" alt="Onefac modules" />
</p>

<p align="center">
  <img width="100%" src="https://capsule-render.vercel.app/api?type=rect&color=0:0d1117,50:8b5cf6,100:0d1117&height=2" alt="" />
</p>

# EscapeV Experimental 6.1

`17-experimental-6.1` is a standalone Linux **6.1.182** Android GKI port for SM6375 (`veux` / `peux`). It has a separate build and boot path. Use only a ROM whose kernel, modules, and device trees match this port.

| Component | This branch |
|---|---|
| Kernel suffix | `-EscapeV-Experimental-6.1` |
| Workflow | [6.1 build workflow](.github/workflows/build-6.1.yml), Ubuntu 22.04, AOSP Clang `r487747c` |
| Kernel configuration | ARM64 `gki_defconfig` with vendor configuration applied by CI |
| External trees | Onefac SM6375 devicetrees and modules; default branch `lineage-24.0` for both |
| Module controls | `build_oot_modules` defaults on; `merge_builtin` defaults off |
| Packaging | AnyKernel3 ZIP with a raw `Image`, merged `veux` DTB, and the first-stage/recovery module bundle. CI also provides a separate module archive. |

CI checks module vermagic and generates dependency metadata for the module bundle. Open [GitHub Actions](https://github.com/RvlDX/EscapeV-Kernel/actions?query=branch%3A17-experimental-6.1) and dispatch the 6.1 workflow on `17-experimental-6.1`; use its run summary to check artifact SHA-256 values. Do not mix packaged modules or device trees from unrelated kernel builds.

> [!WARNING]
> This branch's installer modifies `boot` and `vendor_boot` and **erases the selected slot's DTBO**. It is not a drop-in update for arbitrary ROMs. Keep matching ROM backups and verify a recovery path before testing. A successful CI build does not prove boot, display, recovery, or ROM compatibility.

<p align="center">
  <img width="100%" src="https://capsule-render.vercel.app/api?type=rect&color=0:0d1117,50:8b5cf6,100:0d1117&height=2" alt="" />
</p>

<h3 align="center">Build pipeline</h3>

| Stage | What CI does |
|---|---|
| Configure | Start from ARM64 `gki_defconfig` and merge `arch/arm64/configs/vendor/veux_GKI.config` and the vendor configuration selected by the workflow. |
| Toolchain | Use AOSP Clang `r487747c` on Ubuntu 22.04. |
| Device trees | Fetch the Onefac device-tree source and merge the `veux` DTB before packaging. |
| Modules | Build the selected in-tree and Onefac out-of-tree modules, check vermagic, and generate `depmod` metadata. |
| Boot and recovery | Bundle the first-stage and recovery modules and their load lists for the vendor ramdisk. |
| Artifacts | Upload the direct AnyKernel3 ZIP and a separate module archive, with checksums in the run summary. |

Do not substitute the kernel Image or `.ko` files from a different build. Test display, recovery entry and module loading separately on a matching ROM. This branch does not inherit the 5.4 installer or configuration.

<p align="center">
  <img width="100%" src="https://capsule-render.vercel.app/api?type=rect&color=0:0d1117,50:8b5cf6,100:0d1117&height=2" alt="" />
</p>

## Android Common Kernel contribution guide

<details>
<summary>Original submission guidelines</summary>

# How do I submit patches to Android Common Kernels

1. BEST: Make all of your changes to upstream Linux. If appropriate, backport to the stable releases.
   These patches will be merged automatically in the corresponding common kernels. If the patch is already
   in upstream Linux, post a backport of the patch that conforms to the patch requirements below.
   - Do not send patches upstream that contain only symbol exports. To be considered for upstream Linux,
additions of `EXPORT_SYMBOL_GPL()` require an in-tree modular driver that uses the symbol -- so include
the new driver or changes to an existing driver in the same patchset as the export.
   - When sending patches upstream, the commit message must contain a clear case for why the patch
is needed and beneficial to the community. Enabling out-of-tree drivers or functionality is not
not a persuasive case.

2. LESS GOOD: Develop your patches out-of-tree (from an upstream Linux point-of-view). Unless these are
   fixing an Android-specific bug, these are very unlikely to be accepted unless they have been
   coordinated with kernel-team@android.com. If you want to proceed, post a patch that conforms to the
   patch requirements below.

# Common Kernel patch requirements

- All patches must conform to the Linux kernel coding standards and pass `scripts/checkpatch.pl`
- Patches shall not break gki_defconfig or allmodconfig builds for arm, arm64, x86, x86_64 architectures
(see  https://source.android.com/setup/build/building-kernels)
- If the patch is not merged from an upstream branch, the subject must be tagged with the type of patch:
`UPSTREAM:`, `BACKPORT:`, `FROMGIT:`, `FROMLIST:`, or `ANDROID:`.
- All patches must have a `Change-Id:` tag (see https://gerrit-review.googlesource.com/Documentation/user-changeid.html)
- If an Android bug has been assigned, there must be a `Bug:` tag.
- All patches must have a `Signed-off-by:` tag by the author and the submitter

Additional requirements are listed below based on patch type

## Requirements for backports from mainline Linux: `UPSTREAM:`, `BACKPORT:`

- If the patch is a cherry-pick from Linux mainline with no changes at all
    - tag the patch subject with `UPSTREAM:`.
    - add upstream commit information with a `(cherry picked from commit ...)` line
    - Example:
        - if the upstream commit message is
```
        important patch from upstream

        This is the detailed description of the important patch

        Signed-off-by: Fred Jones <fred.jones@foo.org>
```
>- then Joe Smith would upload the patch for the common kernel as
```
        UPSTREAM: important patch from upstream

        This is the detailed description of the important patch

        Signed-off-by: Fred Jones <fred.jones@foo.org>

        Bug: 135791357
        Change-Id: I4caaaa566ea080fa148c5e768bb1a0b6f7201c01
        (cherry picked from commit c31e73121f4c1ec41143423ac6ce3ce6dafdcec1)
        Signed-off-by: Joe Smith <joe.smith@foo.org>
```

- If the patch requires any changes from the upstream version, tag the patch with `BACKPORT:`
instead of `UPSTREAM:`.
    - use the same tags as `UPSTREAM:`
    - add comments about the changes under the `(cherry picked from commit ...)` line
    - Example:
```
        BACKPORT: important patch from upstream

        This is the detailed description of the important patch

        Signed-off-by: Fred Jones <fred.jones@foo.org>

        Bug: 135791357
        Change-Id: I4caaaa566ea080fa148c5e768bb1a0b6f7201c01
        (cherry picked from commit c31e73121f4c1ec41143423ac6ce3ce6dafdcec1)
        [joe: Resolved minor conflict in drivers/foo/bar.c ]
        Signed-off-by: Joe Smith <joe.smith@foo.org>
```

## Requirements for other backports: `FROMGIT:`, `FROMLIST:`,

- If the patch has been merged into an upstream maintainer tree, but has not yet
been merged into Linux mainline
    - tag the patch subject with `FROMGIT:`
    - add info on where the patch came from as `(cherry picked from commit <sha1> <repo> <branch>)`. This
must be a stable maintainer branch (not rebased, so don't use `linux-next` for example).
    - if changes were required, use `BACKPORT: FROMGIT:`
    - Example:
        - if the commit message in the maintainer tree is
```
        important patch from upstream

        This is the detailed description of the important patch

        Signed-off-by: Fred Jones <fred.jones@foo.org>
```
>- then Joe Smith would upload the patch for the common kernel as
```
        FROMGIT: important patch from upstream

        This is the detailed description of the important patch

        Signed-off-by: Fred Jones <fred.jones@foo.org>

        Bug: 135791357
        (cherry picked from commit 878a2fd9de10b03d11d2f622250285c7e63deace
         https://git.kernel.org/pub/scm/linux/kernel/git/foo/bar.git test-branch)
        Change-Id: I4caaaa566ea080fa148c5e768bb1a0b6f7201c01
        Signed-off-by: Joe Smith <joe.smith@foo.org>
```


- If the patch has been submitted to LKML, but not accepted into any maintainer tree
    - tag the patch subject with `FROMLIST:`
    - add a `Link:` tag with a link to the submittal on lore.kernel.org
    - add a `Bug:` tag with the Android bug (required for patches not accepted into
a maintainer tree)
    - if changes were required, use `BACKPORT: FROMLIST:`
    - Example:
```
        FROMLIST: important patch from upstream

        This is the detailed description of the important patch

        Signed-off-by: Fred Jones <fred.jones@foo.org>

        Bug: 135791357
        Link: https://lore.kernel.org/lkml/20190619171517.GA17557@someone.com/
        Change-Id: I4caaaa566ea080fa148c5e768bb1a0b6f7201c01
        Signed-off-by: Joe Smith <joe.smith@foo.org>
```

## Requirements for Android-specific patches: `ANDROID:`

- If the patch is fixing a bug to Android-specific code
    - tag the patch subject with `ANDROID:`
    - add a `Fixes:` tag that cites the patch with the bug
    - Example:
```
        ANDROID: fix android-specific bug in foobar.c

        This is the detailed description of the important fix

        Fixes: 1234abcd2468 ("foobar: add cool feature")
        Change-Id: I4caaaa566ea080fa148c5e768bb1a0b6f7201c01
        Signed-off-by: Joe Smith <joe.smith@foo.org>
```

- If the patch is a new feature
    - tag the patch subject with `ANDROID:`
    - add a `Bug:` tag with the Android bug (required for android-specific features)

</details>
