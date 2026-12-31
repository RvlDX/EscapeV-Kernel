<p align="center">
  <img width="100%" src="https://capsule-render.vercel.app/api?type=waving&color=0:0f172a,50:4c1d95,100:8b5cf6&height=210&section=header&text=EscapeV-Kernel&fontSize=52&fontColor=ffffff&animation=fadeIn&fontAlignY=35&desc=Linux%205.4.302%20-%20veux%20%2F%20peux%20(sm6375)&descAlignY=56&descSize=15" alt="EscapeV-Kernel Banner" />
</p>

# EscapeV Testing Build

`testing-build` is a standalone Linux **5.4.302** test branch for `veux` and `peux` (SM6375). It uses stable VS revision [`0c7b2a03b`](https://github.com/RvlDX/EscapeV-Kernel/commit/0c7b2a03b64513dfa4a7d3ea4faa97f9af9a058517f40a5653b5894a9e1c7e99) as its source baseline.

| Component | This branch |
|---|---|
| Base scheduler / memory | CFS + BORE 5.1.0, classic reclaim and `kshrinkd` |
| Root stack | SukiSU-Nova with SUSFS v2.4.0; KPM and SUSFS `OPEN_REDIRECT` off |
| Manager signer entries | SukiSU/Nova, MidoriSU, BakaSU, KernelSU and KowSU |
| Storage trial | FUSE ABI 7.46, including the legacy Android passthrough path |
| Inherited patches | LZ4 1.12.0, NoMount 2.4.1, ARM64 `strncmp` boundary fix, 844.8 MHz GPU OPP, `CEILING=40 ms`, `mod_percent=125` |

Manager compatibility code keeps signature checks and adds two read-only queries for an authenticated manager or root. The signer list does not certify every manager APK or prove that Zygisk works after a full reboot.

## Build and test

Select `testing-build` in **Build EscapeV Kernel** under [GitHub Actions](https://github.com/RvlDX/EscapeV-Kernel/actions?query=branch%3Atesting-build). The workflow uses Clang 22.1.7, builds the kernel and DTBs, skips KernelPatch with `CONFIG_KPM` off, and uploads `EscapeV-testing-build-<date>.zip` directly. Compare the SHA-256 in the run summary. `release` and `skip_telegram` are available. CI packaging disables DTBO erasure.

Use a known-good recovery path. Test a full reboot before changing any manager or module option; then check recovery entry, sideload and ordinary access to shared storage separately. For FUSE, compare opening media and transferring a large file under the same ROM. If a test fails, report the exact build SHA, ROM, recovery, manager APK version and whether it was a full or soft reboot.

<h3 align="center">Credits & Upstream</h3>

<p align="center">
  <a href="https://github.com/VoltageOS-Devices/kernel_xiaomi_sm6375">VoltageOS SM6375</a> &bull;
  <a href="https://github.com/firelzrd">Masahito Suzuki (BORE / ADIOS)</a> &bull;
  Sultan Alsawaf (SBalance) &bull;
  <a href="https://github.com/SukiSU-Nova/SukiSU-Nova">SukiSU-Nova</a> &bull;
  <a href="https://gitlab.com/simonpunk/susfs4ksu">simonpunk (SUSFS)</a> &bull;
  <a href="https://github.com/maxsteeel/nomount">NoMount</a> &bull;
  <a href="https://github.com/google/bbr">Google BBRv3</a> &bull;
  <a href="https://github.com/lz4/lz4">LZ4</a> &bull;
  <a href="https://github.com/ARM-software/optimized-routines">ARM Routines</a>
</p>

<p align="center">
  <img width="100%" src="https://capsule-render.vercel.app/api?type=waving&color=0:8b5cf6,50:4c1d95,100:0f172a&height=90&section=footer" alt="Footer" />
</p>
