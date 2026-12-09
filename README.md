# OES / A311D 飞牛影视 G12B Vulkan 硬解增强包 (`oes.g12b-vk-hwaccel`)

仓库地址：<https://github.com/yszpatt/OESFNOS-GVNPU>

面向 **网心云 OES（Amlogic A311D / `g12b` / `Mali-G52`）** 在新版飞牛系统与新版飞牛影视上的硬件解码/转码增强补丁包，已打包为标准飞牛 `.fpk` 安装包，**免重启安装、隔离部署、不修改 `/boot`、卸载可无损还原**。

---

## 一、实测环境与前置依赖总览

> 请先核对下方实测环境与前置基础包要求，再安装本增强包：

| 项目 | 实测版本 / 说明 | 备注 / 项目地址 |
| :--- | :--- | :--- |
| **硬件设备 / SoC** | 网心云 OES（Amlogic A311D / `g12b` / `Mali-G52` / `aarch64`） | 64 位 ARM 架构 |
| **底层发行版** | `Debian GNU/Linux 12 (bookworm)` | 系统 glibc `2.36` |
| **飞牛系统 (fnOS)** | **`fnOS 1.2.1202`** | 已在该版本完成全流程实测验证 |
| **Linux 内核** | **`6.18.18.c1278-trim`** | `#1278 SMP PREEMPT aarch64 GNU/Linux` |
| **飞牛影视 (`trim.media`)** | **`0.9.9`**（内置 **`mediasrv 0.8.46`**、FFmpeg 8 / `libavcodec.so.62`） | 最低关联版本参考：`os_min_version="0.9.25"` |
| **前置基础硬解包（必装）** | **`trim.hwaccel-a311d`（实测已装 `v6.2.16`，适配 `v6.2.16+` / `v6.3.x`）** | **基础包 GitHub：<https://github.com/wangjunbo0625/oes-a311d-hwaccel>** |
| **Mali Vulkan 用户态库** | Mali-G52 `r44p0`（`gondul/r44p0/wayland/libMali_dmaheap.so`） | 来源：<https://github.com/CoreELEC/opengl-meson> |
| **本增强包仓库** | `oes.g12b-vk-hwaccel`（`v1.0.0`） | GitHub：<https://github.com/yszpatt/OESFNOS-GVNPU> |

---

## 二、背景与解决的问题

在安装前置基础包 **[wangjunbo0625/oes-a311d-hwaccel](https://github.com/wangjunbo0625/oes-a311d-hwaccel)**（`trim.hwaccel-a311d`）打通内核 VPU/HEVC 驱动、`/dev/video26`（`aml-vcodec-dec`）、`/dev/video0`（`oes-venc-enc`）后，新版飞牛影视 **`trim.media 0.9.9` / `mediasrv 0.8.46`** 将 Amlogic G12B 转码管线切换为 **V4L2 DRM PRIME 解码 -> Mali Vulkan (`hwmap` + `scale_vulkan` + `tonemap=bt2390`) -> 硬件编码器**，导致以下 4 个关键阻塞点：

1. **缺少 Mali-G52 Vulkan 用户态驱动（ICD）**  
   系统仅含 Panfrost Mesa 库，在厂商 `mali_kbase` 内核（无 `/dev/dri/renderD128`）下无法创建 Vulkan 设备，`mediasrv` 报错 `gpu not working`。
   - **本包方案**：将 `CoreELEC/opengl-meson` 的 Mali-G52 `r44p0` 用户态库（`libMali_r44p0_dmaheap.so`）与 `/usr/share/vulkan/icd.d/mali_g12b_icd.aarch64.json` 隔离部署在 `/usr/local/lib/mali-g12b/`，不覆盖系统 Mesa 库，完整提供 `VK_EXT_external_memory_dma_buf` 与 `VK_KHR_sampler_ycbcr_conversion`。

2. **旧编码器名称与 Vulkan 硬件帧格式不兼容**  
   `mediasrv 0.8.46` 查找 `libamvenc264` / `libamvenc265` 并指定 `/dev/amvenc_avc`、向编码器送入 `AV_PIX_FMT_VULKAN` 硬件帧；而当前底层驱动提供的是标准 V4L2 M2M 设备 `/dev/video0` 与 `h264_v4l2m2m`。
   - **本包方案**：通过 `LD_PRELOAD` 注入自研轻量垫片 [oes_g12b_enc_shim.c](src/oes_g12b_enc_shim.c) 编译产物 `oes_g12b_enc_shim.so`：
     - 将 `libamvenc264` 重定向至 `h264_v4l2m2m`（可通过 `OES_G12B_ENC264` 覆盖）；
     - 将 `v4l2_device` 的 `/dev/amvenc_avc` / `/dev/HevcEnc` 改写为 `/dev/video0`；
     - 在 `avcodec_open2` / `avcodec_send_frame` / `avcodec_free_context` 中自动将 Vulkan 硬件帧通过 `av_hwframe_transfer_data` 下载为 CPU `NV12` 帧送入 V4L2 编码器。

3. **4K HEVC 10-bit 触发 `oes_avfix` + `NV21M` 双重冲突**  
   原 `oes-vdec-fix.conf` 中 `OES_AVFIX=1`、`OES_AVFIX_DEPTH=8`、`OES_AVFIX_HDR10=1` 会将 10-bit HEVC 强制切回 CPU 软解，导致 `hwmap=mode=read+direct,format=vulkan` 等待帧超时 40s（`receive_from_worker timeout 40000 ms`）；若仅放开深度/HDR 开关但保留 `OES_AVFIX=1`，`oes_avfix.so` 会通知 `oes_vdec_fix.so` 把 CAPTURE 格式改为 `NV21M`，导致 Vulkan `hwmap` 报错 `[AVHWFramesContext] Unsupported pixel format: nv21!`（`errno -22`）。
   - **本包方案**：在 `oes-vdec-fix.conf` 中设置 `OES_AVFIX=0`、`OES_AVFIX_DEPTH=10`、`OES_AVFIX_HDR10=0`、`OES_VDEC_FIX_MAIN10=0`，固定走 `NV12M` + DRM PRIME 零拷贝进入 Mali Vulkan。

4. **Wave420L (`hevc_v4l2m2m`) 与 HEVC 解码并发冲突**  
   实测 4K HEVC 10-bit 硬解并发启用 `hevc_v4l2m2m`（Wave420L）编码时会触发 `[w4enc] VPU_EncOpen 失败 0x10` 与 `[VDI] vdi_wait_vpu_busy timeout`；改走 HCODEC（`h264_v4l2m2m`）则稳定出流且色彩准确。
   - **本包方案**：`oes_g12b_enc_shim.so` 默认对 `libamvenc265` 返回 `NULL`（使 `mediasrv` 识别 `enc 0x2`，统一采用稳定的 HCODEC H.264 硬件编码）；如需调试开启，可设置环境变量 `OES_G12B_ENC265=hevc_v4l2m2m`。

---

## 三、已实测硬解能力与已知边界

### 已验证正常场景
- **1080p H.264 SDR 8-bit**：`h264_v4l2m2m` 硬解 -> Mali Vulkan 缩放 -> HCODEC `h264_v4l2m2m` 硬编输出（720p/1080p 均已在实机飞牛影视网页播放验证通过）。
- **4K HEVC 10-bit HDR10 / Main 10**：`hevc_v4l2m2m` 硬解 (`3840x2160` / `3840x1600`) -> Mali Vulkan `scale_vulkan` + `tonemap=bt2390:target_peak=100` HDR 色调映射 -> HCODEC `h264_v4l2m2m` 硬编输出（1080p / 720p / 360p 等转码档位已用实片 2160p HDR MKV 实机播放验证通过）。

### 已知边界（重要）
1. **转码最高输出 1080p（网页端无法通过转码输出 4K「原画」）**  
   A311D HCODEC 硬编及 `mediasrv 0.8.46` 的 G12B 管线将转码输出上限锁定在 **`1920x1080`**。如果在网页端（如 Firefox / Chrome）播放浏览器无法直解的 **4K MKV / HEVC 10-bit / EAC-3 Atmos** 片源，在 1080p 下点击切换「原画」时会提示「切换分辨率失败」（`mediasrv.log` 记录 `already using the transcoding quality (1920:800, 10000000 bps)`）。
   - **网页端观看 4K**：选择 **1080p 及以下清晰度** 即可流畅硬解转码播放。
   - **观看 4K 原画（不转码直连）**：请使用飞牛影视 **手机 App / TV 端 / PC 客户端**，或使用 **mpv / VLC** 等支持原始音视频格式的客户端直出播放。
2. **仅使用 H.264 硬编（`enc 0x2`）**  
   如前所述，默认屏蔽 `libamvenc265` 以规避 Wave420L 与 HEVC 解码并发死锁；H.264 硬编画质与速度在 1080p 档位已完整可用。
3. **FFmpeg ABI 绑定范围**  
   `oes_g12b_enc_shim.so` 基于飞牛影视当前内置 FFmpeg 8（`libavcodec.so.62` / `libavutil.so.60`）结构体偏移（`AVCodec->name=0`、`AVCodecContext->codec=16`、`pix_fmt=136`、`hw_frames_ctx=552`、`AVFrame->format=116`）编译；若未来飞牛影视大幅升级底层 FFmpeg 主版本，需按新头文件重新核对偏移并重编垫片。

---

## 四、安装步骤

1. **先安装前置基础包**：前往基础包项目 **[wangjunbo0625/oes-a311d-hwaccel](https://github.com/wangjunbo0625/oes-a311d-hwaccel)** 下载并安装 `trim.hwaccel-a311d`（实测 `v6.2.16`，适配 `v6.2.16+` / `v6.3.x`），**按其提示重启设备并确认 `/dev/mali0`、`/dev/video26`、`/dev/video0`、`oes-venc-enc` 均正常就绪**。
2. **下载本增强包**：从本仓库下载 [dist/oes-g12b-vk-hwaccel.v1.0.0.fpk](dist/oes-g12b-vk-hwaccel.v1.0.0.fpk)（可通过 [dist/SHA256SUMS.txt](dist/SHA256SUMS.txt) 校验文件 SHA256）。
3. **飞牛应用中心安装**：打开飞牛 **应用中心 -> 手动安装**，上传 `oes-g12b-vk-hwaccel.v1.0.0.fpk` 并确认安装。
4. **免重启生效**：安装回调会自动完成文件部署、备份并修改配置、重启 `oes-venc-enc` 与 `mediasrv`。
5. **确认影视开关**：打开 **飞牛影视网页端设置**，确认已开启 **硬件加速 / GPU 转码**，即可开始播放测试。

---

## 五、安装后验证

SSH 登录 OES 设备执行一键诊断命令：

```bash
sudo oes-g12b-vk-verify
```

期望在输出中看到：
- 关键设备存在：`/dev/mali0`、`/dev/video26`、`/dev/video0`、`/dev/dma_heap/default_cma_region`
- Vulkan 探测（如系统装有 `vulkaninfo`）：`deviceName = Mali-G52`、`driverVersion = 44.0.0`、`apiVersion = 1.3.231`
- 服务状态：`oes-venc-enc: active`、`mediasrv: active`
- `/usr/trim/logs/mediasrv.log` 含：
  - `v4l2 mem2mem in working, decoder '/dev/video26', encoder '/dev/amvenc_avc', dec 0x15e, enc 0x2`
  - `gpu in working, device_id 0, device 'Amlogic G12B VPU / Mali-G52', vendor 'Amlogic V4L2', card_path '/dev/amvenc_avc'`
  - `gpu enable: true, selected sequence list: [1]`
- `/var/log/oes-mediasrv-hdr.log` 含：
  - `[g12b-enc-shim] redirect libamvenc264 -> h264_v4l2m2m`
  - `[g12b-enc-shim] disable libamvenc265 (force HCODEC H.264)`
- 最终结论：`结论: PASS（组件部署完整且 mediasrv 运行中）`

---

## 六、部署改动与文件清单

本增强包严格遵守非侵入原则，**不修改 `/boot`、不修改内核镜像、不替换 `/usr/lib/aarch64-linux-gnu/` 系统 Mesa 库**，全部文件清单如下：

| 路径 | 作用 | 说明 |
| :--- | :--- | :--- |
| `/usr/local/lib/mali-g12b/libMali_r44p0_dmaheap.so` | Mali-G52 r44p0 Vulkan 驱动 | 原子部署，隔离存放 |
| `/usr/local/lib/mali-g12b/oes_g12b_enc_shim.so` | `mediasrv` 编码器桥接垫片 | 原子部署，处理 `libamvenc264`、`/dev/video0` 与 Vulkan 帧下载 |
| `/usr/local/lib/mali-g12b/oes_g12b_enc_shim.c` | 垫片 C 源码参考 | 便于审计与本地按需重编 |
| `/usr/share/vulkan/icd.d/mali_g12b_icd.aarch64.json` | Vulkan ICD 注册文件 | `api_version: "1.3.0"` 指向上述 Mali 库 |
| `/usr/local/bin/oes-g12b-vk-verify` | 一键诊断与重打补丁脚本 | 支持 `--reapply` |
| `/etc/systemd/system/mediasrv.service.d/oes-vdec-fix.conf` | 更新服务环境变量 | 在 `LD_PRELOAD` 首位插入 `oes_g12b_enc_shim.so`，置 `OES_AVFIX=0`、`OES_AVFIX_DEPTH=10`、`OES_AVFIX_HDR10=0`、`OES_VDEC_FIX_MAIN10=0`；原文件备份在 `/usr/local/lib/mali-g12b/backups/oes-vdec-fix.conf.orig` |
| `/usr/trim/etc/mediasrv.conf` | 开启影视 GPU 配置 | 设置 `gpu.enable = true`、`selectedGpuSequence = 1`；原文件备份在 `/usr/local/lib/mali-g12b/backups/mediasrv.conf.orig` |
| `/var/log/oes-g12b-vk-hwaccel.log` | 持久化安装/卸载日志 | 超过 2MB 自动保留尾部 1MB |

> 若未安装 `oes-a311d-hwaccel` 提供的 `oes-vdec-fix.conf`，安装脚本会改为写入独立文件 `/etc/systemd/system/mediasrv.service.d/z-oes-g12b-vk.conf`，卸载时自动删除。

---

## 七、升级维护与卸载回滚

- **当你升级或重装基础包 `trim.hwaccel-a311d`（`oes-a311d-hwaccel`）后**：  
  基础包升级会覆盖 `/etc/systemd/system/mediasrv.service.d/oes-vdec-fix.conf`。请在基础包升级并重启完成后执行一条命令重新应用本补丁：
  ```bash
  sudo oes-g12b-vk-verify --reapply
  ```
  或在飞牛应用中心重新安装/升级本 `.fpk`。
- **卸载与无损回滚**：  
  在 **飞牛应用中心** 直接卸载「**OES G12B影视硬解增强**」。卸载脚本会自动：
  1. 从 `/usr/local/lib/mali-g12b/backups/oes-vdec-fix.conf.orig` 还原原配置（或精确剥离 `oes_g12b_enc_shim.so` 与环境变量修改）；
  2. 移除 `/usr/share/vulkan/icd.d/mali_g12b_icd.aarch64.json`、`/usr/local/bin/oes-g12b-vk-verify` 与 `/usr/local/lib/mali-g12b/`；
  3. 执行 `systemctl daemon-reload` 并重启 `mediasrv` 使回滚立即生效。

---

## 八、常见问题排障

1. **查看实时错误日志**：
   ```bash
   tail -n 50 /usr/trim/logs/mediasrv.log
   tail -n 50 /var/log/oes-mediasrv-hdr.log
   cat /var/log/oes-g12b-vk-hwaccel.log
   ```
2. **临时测试 `hevc_v4l2m2m`（Wave420L）编码器**：  
   垫片保留了环境变量开关：若显式设置 `OES_G12B_ENC265=hevc_v4l2m2m`（或 `OES_G12B_ENC264` 自定义编码器名），会优先按环境变量转发。正常使用建议保持默认禁用 `libamvenc265`。
3. **升级完 `trim.hwaccel-a311d` 后播放 4K HDR 突然变回 `nv21!` 报错或 40s 超时**：  
   这是因为基础包覆盖了 `oes-vdec-fix.conf`，执行 `sudo oes-g12b-vk-verify --reapply` 即可恢复。
4. **为何手工命令行用非 root 用户测试硬编报错 `Permission denied`？**  
   `/dev/video*` 设备节点权限为 `root:video` (`660`/`640`)，`mediasrv` 以 root 权限运行；CLI 实测编码需配合 `sudo` 执行。

---

## 九、从源码重新打包构建 `.fpk`

在任意 Linux 构建机上（需安装 `bash`、`python3`、`tar`、`gzip`）：

```bash
bash scripts/pack_fpk.sh
```

脚本会自动执行：
1. 校验 [fpk/manifest](fpk/manifest) 格式、行数与 `desc` 长度上限（<= 2116B，无跨行）；
2. 对 `fpk/cmd/*`、`fpk/app/bin/*` 执行 `bash -n` 语法校验并规范文件权限；
3. 按飞牛应用中心要求（`app.tgz` + gzip 压缩 tar，无 `./` 前缀）产出 [dist/oes-g12b-vk-hwaccel.v1.0.0.fpk](dist/oes-g12b-vk-hwaccel.v1.0.0.fpk) 与 [dist/SHA256SUMS.txt](dist/SHA256SUMS.txt)。

若需要在 OES 设备上重新编译 [src/oes_g12b_enc_shim.c](src/oes_g12b_enc_shim.c)：

```bash
gcc -shared -fPIC -O2 -Wall -pthread -o fpk/app/lib/oes_g12b_enc_shim.so src/oes_g12b_enc_shim.c -ldl
```

---

## 十、致谢与许可说明

- 基础内核模块、VPU/V4L2 驱动、状态面板与前置脚本来源于：**[wangjunbo0625/oes-a311d-hwaccel](https://github.com/wangjunbo0625/oes-a311d-hwaccel)**。
- Mali-G52 `r44p0` Vulkan 用户态驱动来源于：**[CoreELEC/opengl-meson](https://github.com/CoreELEC/opengl-meson)**。
- 本仓库自研源码与脚本遵循仓库根目录的 `LICENSE`（Apache-2.0），第三方闭源驱动归属见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
