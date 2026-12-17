<p align="center">
  <img width="100%" src="https://capsule-render.vercel.app/api?type=rect&color=0:0d1117,50:8b5cf6,100:0d1117&height=2" alt="divider" />
</p>

<h3 align="center">Dual-Mode PPS Charging (<code>charge_mode</code>)</h3>

| Mode | Value | Profile | Step Current (`<4220 / <4300 / <4385 mV` / Final) | Thermal Throttle |
| :--- | :---: | :--- | :--- | :---: |
| **Mode A** *(default)* | `0` | Daily | `13A / 10A / 8A / 6A` | `45.0 °C` |
| **Mode B** | `1` | Boost / Cooler | `13A / 12A / 10A / 7A` | `46.5 °C` |

> [!IMPORTANT]
> Peak FCC raised to `13000 mA` (`6.5 A` input limit, `4472 mV` CV, `>100` cycle cap removed, `mi_thermald` early throttle bypassed in normal zone). Hardware **`sc8551` OVP/OCP** and **`48.0 °C` hard cutoff** remain intact.

<p align="center">
  <img width="100%" src="https://capsule-render.vercel.app/api?type=rect&color=0:0d1117,50:8b5cf6,100:0d1117&height=2" alt="divider" />
</p>

<h3 align="center">Runtime Tunables & Build</h3>

```bash
# Switch PPS charging profile (0 = Mode A daily, 1 = Mode B boost/cooler)
echo 1 > /sys/module/pd_policy_manager/parameters/charge_mode

# Switch TCP congestion control (cubic | bbr | bbr3)
sysctl -w net.ipv4.tcp_congestion_control=bbr3

# Switch block I/O scheduler (mq-deadline | adios | ssg)
echo adios > /sys/block/sda/queue/scheduler
```

<details>
<summary><strong>Build From Source (Clang 22.1.7 / LLVM=1 / ThinLTO)</strong></summary>

```bash
# 1. Clone branch (17 or 17-susfs)
git clone --depth=1 -b 17 https://github.com/RvlDX/EscapeV-Kernel.git
cd EscapeV-Kernel

# 2. Export Clang toolchain
export PATH="/path/to/llvm/bin:$PATH"
export ARCH=arm64 SUBARCH=arm64

# 3. Configure & compile Image + dtbs
make O=out ARCH=arm64 CC=clang LLVM=1 LLVM_IAS=1 \
  CROSS_COMPILE=aarch64-linux-gnu- CROSS_COMPILE_ARM32=arm-linux-gnueabi- \
  veux_defconfig

make -j$(nproc) O=out ARCH=arm64 CC=clang LLVM=1 LLVM_IAS=1 \
  CROSS_COMPILE=aarch64-linux-gnu- CROSS_COMPILE_ARM32=arm-linux-gnueabi- \
  KCFLAGS="-Wno-error" Image dtbs
```

Outputs: `out/arch/arm64/boot/Image` and `out/arch/arm64/boot/dts/vendor/xiaomi/veux.dtb` (rename `veux.dtb` -> `dtb` for AnyKernel3).

</details>

<p align="center">
  <img width="100%" src="https://capsule-render.vercel.app/api?type=rect&color=0:0d1117,50:8b5cf6,100:0d1117&height=2" alt="divider" />
</p>

<h3 align="center">Credits & Upstream</h3>

<p align="center">
  <a href="https://github.com/VoltageOS-Devices/kernel_xiaomi_sm6375">VoltageOS SM6375</a> &bull;
  <a href="https://github.com/firelzrd">Masahito Suzuki (BORE / ADIOS)</a> &bull;
  Sultan Alsawaf (SBalance) &bull;
  <a href="https://github.com/backslashxx/KernelSU">backslashxx KernelSU</a> &bull;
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
