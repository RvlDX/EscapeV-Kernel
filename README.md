<p align="center">
  <img width="100%" src="https://capsule-render.vercel.app/api?type=waving&color=0:0f172a,50:4c1d95,100:8b5cf6&height=210&section=header&text=EscapeV-Kernel&fontSize=52&fontColor=ffffff&animation=fadeIn&fontAlignY=35&desc=Linux%205.4.302%20-%20veux%20%2F%20peux%20(sm6375)&descAlignY=56&descSize=15" alt="EscapeV-Kernel Banner" />
</p>

# EscapeV Kernel (ESS)

Linux 5.4.302 for **POCO X4 Pro 5G / Redmi Note 11 Pro 5G** (`veux` / `peux`, Snapdragon 695 / SM6375). This README describes branch `17-experimental-susfs`.

Current: SukiSU-Nova with SUSFS v2.4.0 and KPM. Its SUSFS source differs from VS despite the same version label.

## Main 5.4 builds

| Spec | [V](https://github.com/RvlDX/EscapeV-Kernel/tree/17) (`17`) | [VS](https://github.com/RvlDX/EscapeV-Kernel/tree/17-susfs) (`17-susfs`) | [ES](https://github.com/RvlDX/EscapeV-Kernel/tree/17-experimental) (`17-experimental`) | [ESS](https://github.com/RvlDX/EscapeV-Kernel/tree/17-experimental-susfs) (`17-experimental-susfs`) **(current)** |
| --- | --- | --- | --- | --- |
| Kernel suffix | -EscapeV | -EscapeV-SUSFS | -EscapeV-Experimental | -EscapeV-Experimental-SUSFS |
| CPU scheduler | CFS + BORE 5.1.0 | CFS + BORE 5.1.0 | EEVDF + BORE 7.0.6 | EEVDF + BORE 7.0.6 |
| Reclaim / VMA | Classic LRU + kshrinkd / red-black tree | Classic LRU + kshrinkd / red-black tree | MGLRU / Maple Tree + SPF | MGLRU / Maple Tree + SPF |
| Lazy RCU / nocb cmdline | No / no | No / no | Yes / rcu_nocbs=0-7 | Yes / rcu_nocbs=0-7 |
| MEMCG, swap accounting, tmpfs xattrs in defconfig | Not selected explicitly | Not selected explicitly | Selected | Selected |
| Root stack | KernelSU backslashxx | SukiSU-Nova | SukiSU-Nova | SukiSU-Nova |
| Root integration | Syscall-table configuration | SUSFS inline hooks | Manual hooks | SUSFS inline hooks |
| Manager signers in source | KernelSU, KowSU, MidoriSU | SukiSU/Nova, BakaSU, KowSU | SukiSU/Nova, MidoriSU, BakaSU, KernelSU, KowSU | SukiSU/Nova, MidoriSU, BakaSU, KernelSU, KowSU |
| SUSFS / OPEN_REDIRECT | Absent / N/A | v2.4.0 / off | Absent / N/A | v2.4.0 / on |
| KPM | Off | Off | On | On |
| FUSE ABI | 7.32 | 7.32 | 7.46 | 7.46 |
| LZ4 / NoMount | 1.12.0 / 2.4.1 | 1.12.0 / 2.4.1 | 1.12.0 / 2.4.1 | 1.12.0 / 2.4.1 |
| Zstd | Baseline implementation | Baseline implementation | 1.6.0 | 1.6.0 |
| ZRAM | Crypto API, default LZ4 | Crypto API, default LZ4 | Separate backends, default LZ4; multi-comp/writeback | Separate backends, default LZ4; multi-comp/writeback |
| ADIOS 3.3.0 policy | Available, no sda override | Available, no sda override | Preferred for sda | Preferred for sda |
| WBT and CAKE in defconfig | Not selected explicitly | Not selected explicitly | Selected | Selected |
| GPU OPP / governor defaults | 844.8 MHz / 40 ms / 125 | 844.8 MHz / 40 ms / 125 | 844.8 MHz / 40 ms / 125 | 844.8 MHz / 40 ms / 125 |
| K6S refresh modes declared | 60 / 120 Hz | 60 / 120 Hz | 60 / 90 / 120 Hz | 60 / 90 / 120 Hz |
| Kernel modules / unload | Yes / yes | Yes / yes | Yes / yes | Yes / yes |
| Force unload / modversions in defconfig | Both selected | Both selected | Neither selected explicitly | Neither selected explicitly |
| Panic timeout | -1 | -1 | 5 | 5 |
| Installer boot-argument merge | Append missing arguments | Append missing arguments | Clean stale flags before merge | Clean stale flags before merge |

Both SUSFS builds report v2.4.0, but their source is not identical. Listed manager signers are source declarations, not a guarantee that every APK version works. Module and memory settings refer to the device defconfig, not to measured runtime. Panic timeout does not control a normal restart.

## Features in this branch

- EEVDF, BORE 7.0.6, MGLRU, Maple Tree, speculative page faults and Lazy RCU.
- FUSE ABI 7.46, Zstandard 1.6.0, and separate ZRAM backends. The defconfig selects F2FS compression, EROFS DEFLATE/Zstd, WBT and CAKE.
- `schedutil` defaults are 500/9,500 µs (little) and 500/9,000 µs (big) when that governor is used.
- HZ 300, CASS, Cambyses, SBalance IRQ balancing, and the Goodix touchscreen tuning remain in this source.
- The Blair clock table and selected GPU bin include 844.8 MHz; governor defaults are `CEILING=40 ms` and `mod_percent=125`. An OPP entry does not guarantee the frequency on every device or ROM.
- BBR and BBR3 are available. CUBIC and `pfifo_fast` are the source defaults, subject to ROM settings.

The K6S 90 Hz mode is declared in the device tree, but display behavior has not been verified on all panels and ROMs.

## PPS charging profiles

| Profile | Voltage step thresholds | Nominal battery-current targets | Throttle begins |
|---|---|---|---|
| A (default) | 4175 / 4285 / 4385 mV | 13 / 10 / 8 / 6 A | 45.0 °C |
| B | 4220 / 4300 / 4385 mV | 13 / 12 / 10 / 7 A | 46.5 °C |

The experimental driver uses stepped thermal limits, voltage hysteresis and additional checks for the secondary charge pump. These are policy targets, not guaranteed measured current. Adapter, battery temperature and other limits still apply.

## Build and artifacts

1. Open [GitHub Actions](https://github.com/RvlDX/EscapeV-Kernel/actions?query=branch%3A17-experimental-susfs) and select branch `17-experimental-susfs` in **Build EscapeV Kernel**.
2. CI uses Clang 22.1.7 and ThinLTO, runs `veux_defconfig`, `olddefconfig` and `headers_install`, then builds `Image` and DTBs.
3. Download the direct AnyKernel3 ZIP from the run and compare its SHA-256 with the run summary. `release` is optional. The workflow can deliver to Telegram when secrets are configured; this variant does not expose `skip_telegram`.

The workflow patches the Image for KPM before packaging. A plain Image from a manual build does not reproduce this artifact.

The package targets `veux` / `peux`, and updates `boot` and `vendor_boot` on the selected slot. CI disables `erase_dtbo` during packaging; the raw template is not equivalent to the CI ZIP. Confirm ROM compatibility and retain matching stock boot images before testing. CI success does not verify restart, recovery sideload, or manager startup on a phone.

<h3 align="center">Credits &amp; Upstream</h3>

<p align="center">
  <a href="https://github.com/VoltageOS-Devices/kernel_xiaomi_sm6375">VoltageOS SM6375</a> &bull;
  <a href="https://github.com/firelzrd">Masahito Suzuki (BORE / ADIOS)</a> &bull;
  Sultan Alsawaf (SBalance) &bull;
  <a href="https://github.com/SukiSU-Nova/SukiSU-Nova">SukiSU-Nova</a> &bull;
  <a href="https://github.com/midori01/KernelSU">MidoriSU</a> &bull;
  <a href="https://gitlab.com/simonpunk/susfs4ksu">simonpunk (SUSFS)</a> &bull;
  <a href="https://github.com/maxsteeel/nomount">NoMount</a> &bull;
  <a href="https://github.com/google/bbr">Google BBRv3</a> &bull;
  <a href="https://github.com/lz4/lz4">LZ4</a> &bull;
  <a href="https://github.com/ARM-software/optimized-routines">ARM Routines</a>
</p>

<p align="center">
  <img width="100%" src="https://capsule-render.vercel.app/api?type=waving&color=0:8b5cf6,50:4c1d95,100:0f172a&height=90&section=footer" alt="Footer" />
</p>
