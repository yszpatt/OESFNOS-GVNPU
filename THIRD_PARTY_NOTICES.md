# Third-Party Notices and Attributions

## 1. ARM Mali-G52 Userspace Driver (`libMali_r44p0_dmaheap.so`)

- **Path**: `fpk/app/lib/libMali_r44p0_dmaheap.so`
- **SHA256**: `82cfedb0987ec13573ec4c25330b4627c9543b8a994886e1c2d1b62d5a9966c1`
- **Origin**: CoreELEC/opengl-meson (`gondul/r44p0/wayland/libMali_dmaheap.so`)
  - Repository: <https://github.com/CoreELEC/opengl-meson>
- **License Notice**:  
  Copyright (c) ARM Limited. All rights reserved.  
  The Apache License 2.0 in `LICENSE` applies strictly to the original C shim source, packaging scripts, and documentation authored in this repository and does not supersede or extend rights over ARM Limited's proprietary Mali userspace binary beyond its original distribution terms.

## 2. Upstream Prerequisite Project (`oes-a311d-hwaccel`)

- **Repository**: <https://github.com/wangjunbo0625/oes-a311d-hwaccel>
- **Role**: Provides the foundational Amlogic A311D (`g12b`) kernel modules, VPU/V4L2 decoder & encoder services (`trim.hwaccel-a311d`), `oes_vdec_fix.so`, and fnOS UI integration that this enhancement package depends on.
