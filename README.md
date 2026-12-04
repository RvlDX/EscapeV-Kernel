# EscapeV-Kernel for POCO X4 Pro 5G / Redmi Note 11 Pro 5G (veux / peux)

Linux `5.4.302` kernel for Qualcomm Snapdragon 695 (`sm6375` / `blair`), based on [`VoltageOS-Devices/kernel_xiaomi_sm6375`](https://github.com/VoltageOS-Devices/kernel_xiaomi_sm6375) (`17`)

## Branches
- **`17`** — Normal variant (`-EscapeV`) with **backslashxx KernelSU** (`32731`, `CONFIG_KSU_TAMPER_SYSCALL_TABLE=y`, manager `me.weishu.kernelsu`) + **[NoMount](https://github.com/maxsteeel/nomount) v23**
- **`17-susfs`** *(current)* — SUSFS variant (`-EscapeV-SUSFS`) with **[SukiSU-Nova](https://github.com/SukiSU-Nova/SukiSU-Nova)** (`com.sukisu.nova`, `CONFIG_KPM=n`) + **SUSFS v2.4.0** + **[NoMount](https://github.com/maxsteeel/nomount) v23**

## Backports
- **BORE 5.1.0 & Cambyses** — Backported Masahito Suzuki's Burst-Oriented Response Enhancer (`CONFIG_SCHED_BORE=y`, preserving `10 ms` wakeup granularity) and Cambyses load balancing (`LB_ROTATE_BLOCK`, `LB_CONCEDE_CHEAPEST`), alongside VoltageOS base **CASS** (`CONFIG_SCHED_CASS=y`)
- **Sultan SBalance IRQ Balancer** — Adapted in-kernel deferrable IRQ balancer (`POLL_MSEC=3000`, `THRESH=1024`) with `CONFIG_SBALANCE_EXCLUDE_CPUS="6-7"`
- **ADIOS `3.3.0` & Samsung SSG** — Backported Masahito Suzuki's Adaptive Deadline I/O Scheduler and Samsung Generic I/O scheduler (`CONFIG_MQ_IOSCHED_ADIOS=y`, `CONFIG_MQ_IOSCHED_SSG=y`; boot default stays `mq-deadline`)
- **[TCP BBRv3](https://github.com/google/bbr)** — Backported `bbr3` congestion control (`CONFIG_TCP_CONG_BBR3=y`) + `FQ` / `CoDel` / `FQ_CoDel`; boot default stays `CUBIC` + `pfifo_fast` (switch via `sysctl -w net.ipv4.tcp_congestion_control=bbr3`)
- **[LZ4](https://github.com/lz4/lz4) `1.10.0` & [ARM64 String/CSUM Routines](https://github.com/ARM-software/optimized-routines)** — Upgraded LZ4 with ARM64 NEON/SIMD decompressor (`-DLZ4_FAST_DEC_LOOP=1`), backported ARM64 `memcpy`/`memcmp`/`memchr`/`strcmp`/`strlen`/`strncmp`/`csum.c`, and 4x `DC ZVA` `clear_page.S`
- **[Swappiness 0–200](https://docs.kernel.org/admin-guide/sysctl/vm.html#swappiness)** — Extended `memory.swappiness` range to `200`, `sysctl_vfs_cache_pressure=135`, plus `kshrinkd()` priority wrap, `shrinker_rwsem`, `zs_compact()`, and `zram_reset_device()` lock fixes

## Features & Changes
- **[SukiSU-Nova](https://github.com/SukiSU-Nova/SukiSU-Nova), SUSFS `v2.4.0` & [NoMount](https://github.com/maxsteeel/nomount)** — Integrated SukiSU-Nova (`com.sukisu.nova`, `CONFIG_KSU_FEATURE_ADBROOT=y`, `CONFIG_KPM=n`), inline SUSFS `v2.4.0` hooks (`SUS_PATH`, `SUS_MOUNT`, `SUS_KSTAT`, `SUS_MAP`, `SPOOF_UNAME`, `SPOOF_CMDLINE_OR_BOOTCONFIG`, `HIDE_KSU_SUSFS_SYMBOLS`, `PRIORITY_UID_FILTER`, `ENABLE_LOG`), and in-tree NoMount v23 VFS redirection (`CONFIG_NOMOUNT=y`, `CONFIG_MODULES=y`)
- **Unlocked Little-Core Frequency Range** — Removed `qcom,cpufreq-table-0` whitelist in `blair.dtsi` so `qcom-cpufreq-hw` exposes the full hardware OPP LUT (`qcom,cpufreq-table-1` intact), paired with a per-policy `schedutil` `1.25x` DVFS headroom LUT (quadratic taper below 15% util)
- **Display, GPU & Touch Latency Tuning** — Pinned `msm_drm` IRQ to CPU 7 and `kgsl_3d0_irq` to CPU 6; elevated `goodix_gtx8` touch IRQ to `SCHED_FIFO` RT priority `55` with `50 us` touch-only PM-QoS DMA latency (`100 ms` idle / suspend release)
- **Dual-Mode PPS Charging (`charge_mode`)** — Raised peak FCC to `13000 mA` (`6.5 A` input limit, `4472 mV` CV, `>100` cycle cap removed, `mi_thermald` early throttle bypassed in normal zone, `sc8551` hardware OVP/OCP & `48.0 C` cutoff intact); runtime switch at `/sys/module/pd_policy_manager/parameters/charge_mode`: `0` (default, `13/10/8/6A`, throttle `45.0 C`) or `1` (boost/cooler, `13/12/10/7A`, throttle `46.5 C`)
- **Memory & Kernel Baseline** — Enabled `CONFIG_IO_URING=y`, `CONFIG_USERFAULTFD=y`, `CONFIG_HZ_300=y`, and Netfilter `TTL`/`HL` targets; disabled `WQ_POWER_EFFICIENT_DEFAULT`, `UBSAN`, `DEBUG_INFO`, `MEMCG`, and `VMAP_STACK` for VoltageOS `fscrypt`/`kshrinkd` stability
- **Compiler Tuning** — Built with Clang `LLVM=1` `LLVM_IAS=1` (`CONFIG_THINLTO=y`) and `-march=armv8.2-a+lse -mtune=cortex-a55`
