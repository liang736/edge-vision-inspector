#!/usr/bin/env bash
set -euo pipefail
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
cd "$ROOT"

export IMX6ULL_SYSROOT="${IMX6ULL_SYSROOT:-/opt/fsl-imx-x11/4.1.15-2.1.0/sysroots/cortexa7hf-neon-poky-linux-gnueabi}"
if [ -x /opt/gcc-arm-8.3/bin/arm-linux-gnueabihf-g++ ]; then
  export EVI_ARM_CXX="/opt/gcc-arm-8.3/bin/arm-linux-gnueabihf-g++"
fi

cmake -S . -B build-arm \
  -DCMAKE_TOOLCHAIN_FILE="$ROOT/cmake/toolchain-imx6ull-gcc7.cmake" \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build-arm -j"$(nproc)"

echo "=== ARM ELF 架构校验 ==="
file build-arm/inspector_ui build-arm/inspector_cli

if command -v qemu-arm >/dev/null 2>&1; then
  echo "=== qemu-arm 离线运行板端单测（真实 Poky 4.1.15 OpenCV 3.1 + glibc 2.23） ==="
  qemu-arm -L "$IMX6ULL_SYSROOT" ./build-arm/gen_demo_samples data/samples config/templates
  for t in test_common test_rules test_store test_capture test_hal_ops test_http_ops test_ui_headless; do
    echo ">>> Running $t (ARM under qemu-arm)..."
    qemu-arm -L "$IMX6ULL_SYSROOT" "./build-arm/$t"
  done
  qemu-arm -L "$IMX6ULL_SYSROOT" ./build-arm/inspector_ui \
    --config config/inspector.json --headless --dump-ui docs/ui_preview.png
fi

echo "=== 打包板端部署包与 OTA manifest.json ==="
mkdir -p dist/pkg/bin dist/pkg/config/recipes dist/pkg/config/templates dist/pkg/data/samples
cp build-arm/inspector_ui build-arm/inspector_cli dist/pkg/bin/
cp config/inspector.json dist/pkg/config/
cp config/recipes/default_pcb.json dist/pkg/config/recipes/
cp -r config/templates/* dist/pkg/config/templates/ 2>/dev/null || true
cp -r data/samples/* dist/pkg/data/samples/ 2>/dev/null || true
cp deploy/edge-inspector.init dist/pkg/

tar -czf dist/edge-inspector-arm.tar.gz -C dist/pkg .
SHA=$(sha256sum build-arm/inspector_ui | awk '{print $1}')
cat > dist/manifest.json <<EOF
{
  "version": "1.0.0",
  "binary_url": "/inspector_ui",
  "sha256": "$SHA"
}
EOF
echo "=== ARM 交叉编译与打包完成: dist/edge-inspector-arm.tar.gz (sha256=$SHA) ==="
