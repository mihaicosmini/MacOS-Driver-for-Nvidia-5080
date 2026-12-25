# MacOS Driver for Nvidia 5080

> **This is an unofficial modified copy of [nullmoth/nvidia-macos-driver](https://github.com/nullmoth/nvidia-macos-driver), based on release 3.4.1 (commit f2ca179).**
> It is not affiliated with or endorsed by NullMoth Systems. Please do not send them bug reports about builds made from here.
>
> Changes made here, all in the Metal plugin (`plugin/`):
>
> - **WindowServer memory growth.** The image, view and memory history tables kept every dead record for the life of the process.
>   They now keep all live records and the newest 32,768 dead ones. On an RTX 5080 (macOS 26.7.4), WindowServer had reached 13 GB after
>   about 14 hours; with the change it stayed at about 1.2 GB over the first half hour. Test: `tools/test_slots.c`.
> - **ASTC decoder of the iOS Simulator.** The translator refused the Simulator's `astc` kernel, which reads a 16-byte union through
>   bytes, and Simulator processes then crashed with `SIGFPE`. The plugin rewrites such a module and tries again
>   (`plugin/nvmtl_byte_union.h`). On the GPU the output matches ImageIO within 1/255 for 4x4 and 8x8 blocks.
>   **Not yet tried inside the Simulator itself.** Test: `tools/test_byte_union.c`.
> - **Kernels that encode commands on the GPU.** They wrote to a made-up address and the process lost the GPU. The commands now
>   go to real memory; they still do not run. Test: `tools/check_gpu_commands.m`, on the card.
> - **CPU use of Chromium and Electron apps.** Their GPU helper polled for as long as the card worked on a frame; it now sleeps on
>   the completion event, as WindowServer does (`plugin/nvmtl_browser_wait.h`). Test: `tools/test_browser_wait.c`.
> - **Apps with a libLLVM of their own.** `DYLD_LIBRARY_PATH` puts such a library in place of Apple's, and the first OpenGL draw
>   hung or crashed. The Android Emulator stopped this way with Hardware graphics. The shaders are now lowered in
>   `nvmtl-air-dis`, so that program has to be rebuilt too (`build/build_air_dis.sh`). Test: `tools/check_foreign_llvm.sh`.
> - **Reads through a pointer the shader did not choose.** For `p = c ? a : b + k` the generated code read both addresses, so an
>   out-of-range `k` that the shader had guarded against faulted the GPU channel. The unchosen index is now 0
>   (`plugin/nvmtl_select_guard.h`). Tests: `tools/test_select_guard.c`, and `tools/repro_select_unchosen.m` on the card.
> - **Integer functions that refused the whole shader.** `clz(uint3)`, `rotate(uint2, ...)`, `mulhi` and `madsat` outside a 32-bit
>   scalar, `median3` of integers, `reverse_bits(ulong)` and others had no translation. They are now added to the module
>   (`plugin/nvmtl_air_builtins.h`). Tests: `tools/test_air_builtins.c`, and `tools/check_int_builtins.py` on the card.
> - **Float functions with wrong results.** With fast math `tanh` gave NaN for large arguments, `atan2(0, 0)` gave 2.356, `fmod(245, 245)`
>   gave 245, and `asinh` and `acosh` overflowed. `nextafter`, `sinpi` of a vector and `ldexp` of a half refused the whole shader
>   (`plugin/nvmtl_air_math.h`). Tests: `tools/test_air_math.c`, and `tools/check_math_functions.py` on the card.
> - **SIMD-group and quad-group functions, and `atomic_float`.** `simd_product`, the prefix products, rotations up and any atomic load,
>   store or exchange of a float refused the whole shader. In a kernel, `quad_sum`, `quad_min` and `quad_max` counted threads that
>   were not active (`plugin/nvmtl_air_groups.h`). Tests: `tools/test_air_groups.c`, and `tools/check_group_functions.m` on the card.
> - **Atomics on textures.** Every add, min, max, exchange and the like on a 2D, 2D array or 3D texture refused the whole shader
>   (`plugin/nvmtl_texture_atomics.h`). Tests: `tools/test_texture_atomics.c`, and `tools/check_texture_atomics.m` on the card.
> - **Queries that refused the whole shader:** `get_array_size` of a depth array, `simd_active_threads_mask`, and `all` and `any` of a
>   SIMD-group vote (`plugin/nvmtl_air_queries.h`). Tests: `tools/test_air_queries.c`, and `tools/check_queries.m` on the card.
> - **Sampler arrays.** An `array<sampler, N>` argument with an index known only on the card refused the whole shader
>   (`plugin/nvmtl_sampler_arrays.h`). Tests: `tools/test_sampler_arrays.c`, and `tools/check_sampler_arrays.m` on the card.
> - **Pointer arithmetic on buffers.** The distance between two pointers was always 0, an address a shader wrote to memory was 0,
>   and `p < end` refused the shader (`plugin/nvmtl_air_addresses.h`). Tests: `tools/test_air_addresses.c`, and
>   `tools/check_buffer_addresses.m` on the card.
> - **Arrays of textures in argument buffers.** Every element but the first read as 0, for a constant and for a run-time index,
>   and an argument encoder wrote only the first one. A shader that only asked for a size, or only read depth, got 0
>   (`plugin/nvmtl_argument_arrays.h`). Tests: `tools/test_argument_arrays.c`,
>   and `tools/check_argument_arrays.m` on the card.
> - **Textures chosen when the shader runs.** A choice by a branch and a condition together refused the shader, and one of four
>   by conditions alone read 0. The background shader of the iOS Simulator wallpaper is one (`plugin/nvmtl_texture_choice.h`).
>   Tests: `tools/test_texture_choice.c`, and `tools/check_texture_choice.m` on the card.
>
> Only source is published here, no installer. On a system with NMTrust, a plugin you build yourself loads only after its
> code hash is in the trust list. Use at your own risk and keep a way to boot without it.
>
> The changes were written with an AI tool (Claude Code). Licences are unchanged: see [License](#license); `plugin/` is PolyForm
> Noncommercial 1.0.0, © NullMoth Systems, and `translator/` is LGPL-3.0-or-later.

# NullMoth NVIDIA Driver for macOS

A Metal driver for NVIDIA GeForce cards on macOS 15 Sequoia (Intel Macs and OpenCore PCs). It is open source; the
kernel extensions, the Metal plugin and the shader translator are in this repository. The 1401 app that installs it
(Mac and Windows) is its own project: [1401](https://github.com/nullmoth/1401).

Supported cards are Turing and newer: GTX 16, RTX 20, 30, 40 and 50, TITAN RTX, Quadro RTX and the T-series. Most
testing is done on an RTX 5060, so other cards may have problems that haven't been found yet. See
[card support](docs/CARD-SUPPORT.md) for what has been reported working.

- Changes: [CHANGELOG.md](CHANGELOG.md), downloads on the [releases page](https://github.com/nullmoth/nvidia-macos-driver/releases)
- Problems: [troubleshooting](docs/TROUBLESHOOTING.md), then Send logs from the 1401 app
- Installing macOS from Windows: [1401](https://github.com/nullmoth/1401)
- How it works: [docs/HOW-IT-WORKS.md](docs/HOW-IT-WORKS.md)
- Contributing: [CONTRIBUTING.md](CONTRIBUTING.md)

If your PC doesn't boot macOS with OpenCore yet, set that up first with the
[OpenCore Install Guide](https://dortania.github.io/OpenCore-Install-Guide/), then install the driver.

Support the work: https://buymeacoffee.com/nullmoth

| | |
|---|---|
| macOS | 15.5 Sequoia or later (tested 15.7.x and 15.8.1), or 26 Tahoe, x86_64 |
| GPUs | NVIDIA Turing and later; developed on an RTX 5060 |
| Metal | Metal 3: argument buffers tier 2, ray tracing, mesh shaders, MPS, MetalFX path |
| Also | OpenGL (through Apple's GL-on-Metal), OpenCL, Core Image, Core ML |

## How it works

```
Metal app ─► NVMTLDriver.bundle ─► translator (Apple AIR → SPIR-V) ─► NVK (Mesa Vulkan + NAK compiler) ─► kexts ─► GPU
```

| Component | Path on disk | Source |
|---|---|---|
| Metal driver plugin | `/Library/GPUBundles/NVMTLDriver.bundle` | `plugin/` |
| Shader translator | inside the plugin (`libnvmtl_translate.dylib`) | `translator/` (LGPL-3.0, based on metal2vulkan) |
| Vulkan back end (NVK) | `/Library/GPUBundles/nvmtl/` | `nvk/nvk-macos.patch` and the chain in `build/build_nvk.sh` on Mesa `90a959eb` (26.3.0-rc3) |
| Kernel extensions | `/Library/Extensions/NVRM, NVAccel, NVRMFB, NVRMAGDC` | `kexts/` |
| GPU firmware (GSP) | `/Library/NullMoth/nvfw/nvidia/620.70.06` | NVIDIA, unmodified; fetched from NVIDIA's driver package at install (`package/fw_fetch.sh`) |

The kernel side runs NVIDIA's own open GPU kernel modules (r610) under macOS. NVRMFB is the display framebuffer,
NVAccel the accelerator WindowServer composites through, NVRMAGDC the display-policy shim.

## Install — by hand

Use the 1401 Mac app below unless you manage your OpenCore config yourself. `install.sh` installs the driver files but
does not change OpenCore, and the driver does not start until OpenCore has these settings:

- `boot-args` include `nvfb=1 nvaccel=1 nvfbheads=4 -nvkmsnosmooth amfi_get_out_of_my_way=0x1 amfi=0x80
  ipc_control_port_options=0`, and not `nv_disable=1` or `-wegnoegpu` (both hide the NVIDIA card)
- `csr-active-config` includes the bits `0x0A43`
- `Misc > Security > SecureBootModel` is `Disabled`
- `Lilu.kext` and `AMFIPass.kext` are in `Kernel > Add` and enabled

Download `nullmoth-nvidia-<version>.tar.gz` from **Releases**, then:

```bash
tar -xzf nullmoth-nvidia-*.tar.gz && cd pkgroot
shasum -a 256 -c SHA256SUMS
sudo ./install.sh
sudo shutdown -r now
```

Every file must say OK in the check. `install.sh` copies the files and rebuilds the Auxiliary Kernel Collection; the
restart is required, because logging out does not load the driver. (Paste the lines without anything after them: the
Terminal on macOS does not treat `#` as a comment, so a pasted comment becomes part of the command.)

macOS asks you to **allow the extensions** in System Settings → Privacy & Security the first time. Allow, then reboot again.

## 1401 Mac app (recommended)

Download the latest `1401-Mac-<version>.dmg` from **Releases**, open it, and run **1401** (the driver package is inside the disk
image, so nothing else to download). Follow its steps. A supported setup must use a verified or explicitly selected OpenCore partition. The app finds the OpenCore that started your Mac (in `EFI/OC` or `EFI/BOOT`, on an
EFI or FAT32 partition), shows every change before making it, backs the config up, installs the driver, and adds
**1401: Remove NVIDIA driver** to the OpenCore boot picker. Choosing that entry removes the driver at the next start and
puts the Mac back exactly as it was before the install, OpenCore config included, then restarts by itself. The app also
maps your USB ports and, if the driver ever crashes the Mac, offers to make a crash report you can upload yourself
(it never sends anything on its own).

If something goes wrong, open 1401 > Crash report > Send logs to NullMoth. It uploads what 1401 did, the driver's
state, crash reports and OpenCore's startup log, with names, serial numbers and addresses removed, and gives you a
report ID to put in your issue or in Discord.

Keep the USB stick or disk that OpenCore started from plugged in while the app runs, and for every restart after:
that is the config the app changes. The app never copies OpenCore to your internal disk. The first start with the
driver pauses for up to a minute at "PCI configuration end" while the GPU comes up.

## Wiring into an existing OpenCore setup

The kexts install into `/Library/Extensions` and load from the Auxiliary Kernel Collection — **do not** also inject
them from `EFI/OC/Kexts`. OpenCore only needs to set SIP and boot-args.

**`NVRAM → Add → 7C436110-AB2A-4BBB-A880-FE41995C9F82`**

| Key | Value | Why |
|---|---|---|
| `csr-active-config` | `<430A0000>` (Data) | the tested value: unsigned kexts, plus what root patches need |
| `boot-args` | `nvfb=1 nvaccel=1 nvfbheads=4 -nvkmsnosmooth amfi_get_out_of_my_way=0x1 amfi=0x80 ipc_control_port_options=0` | framebuffer + accelerator, 4 display heads; the AMFI args let WindowServer load the driver bundle |

Optional boot arguments, for troubleshooting:

| boot-arg | Effect |
|---|---|
| `-nvrmnoflip` | keeps the composited frame on the copy path: NVRM never turns on zero-copy scan-out (`debug.nvaccel_iop_flip`), so the display reads a finished copy instead of the surface the GPU may still be drawing. Try it first when the desktop flashes or tears while the cursor moves. |
| `-nvrmnogo` | the driver idles until `nvrmctl go <pass>` instead of starting the GPU itself. |
| `-nvrmnobootscreen` | do not snapshot the boot screen. |
| `-nvrmnopm` | turns off system sleep support: NVRM stays out of the power tree, as before it had one. A Mac that sleeps then comes back without the GPU. See [docs/SLEEP-WAKE.md](docs/SLEEP-WAKE.md). |

Add every key you set to `NVRAM → Delete` as well, so the values are rewritten each boot.

| Setting | Value | Why |
|---|---|---|
| `UEFI → Quirks → ResizeGpuBars` | keep the existing value | Forced resizing can stop firmware before the picker; `-1` preserves firmware sizing |
| `Booter → Quirks → ResizeAppleGpuBars` | keep the existing value | Large firmware BARs can stop PCI configuration; `0` is the installer-safe small-BAR setting |
| `Kernel → Block` | `com.apple.iokit.IONDRVSupport`, Strategy `Exclude` | otherwise the firmware framebuffer takes display index 0 from NVRMFB |
| `Misc → Security → SecureBootModel` | `Disabled` | Apple Secure Boot refuses kexts Apple did not sign |

The macOS **installer** uses `ResizeAppleGpuBars` `0`, `ResizeGpuBars` `-1`, and IONDRVSupport
not excluded: it runs on the firmware framebuffer. The Mac app keeps your existing BAR settings when it installs or
updates the driver, and the driver sets up the BAR itself after macOS starts, so don't copy BAR values from someone
else's board.

Also required:
- **BIOS:** Above 4G Decoding ON (the card maps memory above 4 GB), CSM OFF.
- **SMBIOS:** a Mac model that runs macOS 15 with a discrete GPU (tested: `iMacPro1,1`, which 1401 uses).
- **Remove** any `nv_disable=1`, WhateverGreen NVIDIA patches, or `agdpmod=pikera` for this card.
- **With WhateverGreen installed** (for an Intel or AMD GPU), add `gfxrst=4` to boot-args. Without it, WhateverGreen's
  boot screen copy can read freed memory when the NVIDIA display opens, and the Mac panics.
- **No `DeviceProperties`** are needed for the NVIDIA card.

Verify after the reboot:

```bash
kmutil showloaded --list-only | grep nullmoth
system_profiler SPDisplaysDataType | head -20
```

The first shows 4 lines; the second shows your GeForce with Metal: supported.

## Dual boot

Nothing in the driver touches other disks. OpenCore's picker boots Windows (`ScanPolicy` 0 or including NTFS) and Linux
(`OpenLinuxBoot.efi` in `UEFI → Drivers`, `LauncherOption = Full`) alongside macOS.

## Local AI (llama.cpp on the GPU)

The driver bundles **[Hackintosh-cuda](https://github.com/GeekAudio/Hackintosh-cuda) by [GeekAudio](https://github.com/GeekAudio)**, which runs
llama.cpp's CUDA backend on NVIDIA GPUs under macOS through NVK. The installer stages it in `/Library/NullMoth/ai`
(`NULLMOTH_AI=0` skips it). After the restart that loads the driver, run `/Library/NullMoth/ai/ai_install.sh` as
yourself; it installs for your account and runs a short GPU test.

On an RTX 5060 with Qwen3-8B (Q4_K_M), generation runs at about 75 tokens/s, about 140 tokens/s with a speculative
drafter (`llama-infer-fast`), and over 400 tokens/s when editing code. `get-models.sh` downloads Qwen3-8B and its
drafter with checksums, or any GGUF from Hugging Face with `--hf <repo> <file>`. Hackintosh-cuda is GeekAudio's work
under the PolyForm Noncommercial License 1.0.0; NullMoth contributed the RTX 5060 speed work in this version.

## Uninstall

```bash
sudo ./uninstall.sh && sudo shutdown -r now
```

## Build from source

Requires Xcode 16, Rust (stable), Meson/Ninja, and NVIDIA's `open-gpu-kernel-modules` at tag `620.70.06`.

```bash
build/build_xlate.sh
RELEASE=1 build/build_plugin.sh
build/build263.sh
build/accel_build.sh <src> <out>
build/accel_build_all.sh kexts/NVRM <out>
```

In order: the translator (`libnvmtl_translate.dylib`); the plugin (`NVMTLDriver.bundle`; `RELEASE=1` strips every
diagnostic); NVK (`build/build_nvk.sh`: the patch chain on Mesa `90a959eb`, 26.3.0-rc3); the kexts; and NVAccel for macOS 15 and 26
(`NM_TAHOE=1`), written to `<out>/15` and `<out>/26`.

Rebuild both accelerators whenever `nvrm_vram_abi.h` or `nvrm_gpuva_abi.h` changes: an accelerator built against an
older ABI loads, but NVRMFB refuses all its VRAM requests and the desktop stays black.

## License

Free of charge, source code included. Nobody may sell it or use it to make money.

- `plugin/`, `kexts/`, `build/`, `package/`: PolyForm Noncommercial 1.0.0 (see `LICENSE`), © NullMoth Systems.
  Personal, research, educational and non-profit use is allowed; any commercial use is not.
- `translator/`: LGPL-3.0-or-later (see `translator/LICENSE`): it is based on metal2vulkan, whose licence carries over.
- `nvk/`: changes to Mesa (MIT).
- GSP firmware: NVIDIA's redistributable firmware licence.

See `NOTICE` for third-party credits.
