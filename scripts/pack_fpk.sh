#!/bin/bash
# 可重复构建 fnOS .fpk 安装包并生成校验文件
set -eu

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
FPK_DIR="$ROOT/fpk"
DIST_DIR="$ROOT/dist"

cd "$FPK_DIR"
[ -f manifest ] || { echo "!! 缺少 $FPK_DIR/manifest" >&2; exit 1; }

VER="$(sed -n '1p' manifest | sed -n 's/^version="\([^"]*\)"$/\1/p')"
APPNAME="$(sed -n 's/^appname="\([^"]*\)"$/\1/p' manifest | head -n 1)"
[ -n "$VER" ] || { echo "!! manifest 第 1 行读不到 version=\"x.y.z\"" >&2; exit 1; }
[ -n "$APPNAME" ] || { echo "!! manifest 缺少 appname" >&2; exit 1; }

# 1. 校验 manifest（严格遵循飞牛应用中心解析要求）
python3 - "$VER" <<'PY'
import sys
ver = sys.argv[1]
raw = open("manifest", "rb").read()
lines = raw.split(b"\n")
n_nl = raw.count(b"\n")
assert 10 <= n_nl <= 40, f"manifest 行数异常: {n_nl}"
assert lines[0] == f'version="{ver}"'.encode(), f"version 行不符: {lines[0]}"
kv = {}
for L in lines:
    s = L.decode("utf-8")
    if '="' in s:
        kv[s.split('="', 1)[0]] = s
for need in ("appname", "display_name", "desc", "changelog", "arch", "os_min_version"):
    assert need in kv, f"manifest 缺字段: {need}"
assert lines[2].startswith(b'desc="'), f"第 3 行应为 desc: {lines[2][:40]}"
assert b"\n" not in lines[2], "desc 内含换行"
desc_len = len(lines[2]) + 1
assert desc_len <= 2116, f"desc 超长 {desc_len} B（上限 2116）"
print(f"manifest 校验通过: 行数={n_nl} desc={desc_len}B {kv['appname']}")
PY

# 2. 校验脚本权限与语法
chmod 0755 cmd/main cmd/install_init cmd/install_callback cmd/upgrade_init cmd/upgrade_callback cmd/uninstall_init cmd/uninstall_callback
chmod 0755 app/bin/oes-g12b-vk-verify
chmod 0644 config/privilege config/resource app/icd/mali_g12b_icd.aarch64.json app/src/oes_g12b_enc_shim.c
chmod 0755 app/lib/libMali_r44p0_dmaheap.so app/lib/oes_g12b_enc_shim.so

for s in cmd/* app/bin/* "$0"; do
    bash -n "$s"
done
echo "脚本语法校验通过"

# 3. 校验关键载荷存在
for req in \
    app/lib/libMali_r44p0_dmaheap.so \
    app/lib/oes_g12b_enc_shim.so \
    app/icd/mali_g12b_icd.aarch64.json \
    app/bin/oes-g12b-vk-verify \
    ICON.PNG ICON_256.PNG; do
    [ -f "$req" ] || { echo "!! 缺少关键文件: $FPK_DIR/$req" >&2; exit 1; }
done

# 4. 打 app.tgz 与 .fpk（gzip 压缩 tar，无 ./ 前缀）
mkdir -p "$DIST_DIR"
rm -f app.tgz app.tgz.new
tar --numeric-owner -czf app.tgz.new -C app .
mv -f app.tgz.new app.tgz
chmod 0644 app.tgz

OUT_FPK="$DIST_DIR/oes-g12b-vk-hwaccel.v${VER}.fpk"
rm -f "$OUT_FPK" "${OUT_FPK}.new"
tar --numeric-owner -czf "${OUT_FPK}.new" manifest cmd config app.tgz ICON.PNG ICON_256.PNG
mv -f "${OUT_FPK}.new" "$OUT_FPK"
chmod 0644 "$OUT_FPK"
rm -f app.tgz

# 5. 生成 SHA256SUMS.txt
(
    cd "$DIST_DIR"
    sha256sum "$(basename "$OUT_FPK")" > SHA256SUMS.txt
)
(
    cd "$FPK_DIR/app"
    sha256sum lib/libMali_r44p0_dmaheap.so lib/oes_g12b_enc_shim.so icd/mali_g12b_icd.aarch64.json bin/oes-g12b-vk-verify
) | sed 's|^|#|' >> "$DIST_DIR/SHA256SUMS.txt"

echo "打包完成: $OUT_FPK"
ls -lh "$OUT_FPK"
cat "$DIST_DIR/SHA256SUMS.txt"
