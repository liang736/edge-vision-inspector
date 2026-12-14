#!/usr/bin/env bash
set -euo pipefail
if [ $# -lt 1 ]; then
  echo "Usage: $0 <board_ip> [ssh_user]"
  echo "Example: $0 192.168.10.104 root"
  exit 1
fi
BOARD_IP="$1"
SSH_USER="${2:-root}"
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
PKG="$ROOT/dist/edge-inspector-arm.tar.gz"
[ -f "$PKG" ] || { echo "请先运行 bash scripts/build_imx6ull.sh 生成部署包"; exit 1; }

SSH_OPTS="-o HostKeyAlgorithms=+ssh-rsa -o PubkeyAcceptedKeyTypes=+ssh-rsa -o PubkeyAcceptedAlgorithms=+ssh-rsa"
echo ">>> 上传部署包到 ${SSH_USER}@${BOARD_IP}:/tmp/edge-inspector-arm.tar.gz ..."
scp -O $SSH_OPTS "$PKG" "${SSH_USER}@${BOARD_IP}:/tmp/edge-inspector-arm.tar.gz"

echo ">>> 在板端安装至 /opt/edge-inspector 并启动 SysVinit 服务..."
ssh $SSH_OPTS "${SSH_USER}@${BOARD_IP}" <<'REMOTE'
set -e
mkdir -p /opt/edge-inspector/releases/v1.0.0 /opt/edge-inspector/data /opt/edge-inspector/config
tar -xzf /tmp/edge-inspector-arm.tar.gz -C /opt/edge-inspector/releases/v1.0.0
cp -rn /opt/edge-inspector/releases/v1.0.0/config/* /opt/edge-inspector/config/
cp -rn /opt/edge-inspector/releases/v1.0.0/data/* /opt/edge-inspector/data/ 2>/dev/null || true
ln -sfn releases/v1.0.0 /opt/edge-inspector/current
sed 's/\r$//' /opt/edge-inspector/releases/v1.0.0/edge-inspector.init > /etc/init.d/edge-inspector
chmod +x /etc/init.d/edge-inspector /opt/edge-inspector/current/bin/*
/etc/init.d/edge-inspector restart
sleep 2
/etc/init.d/edge-inspector status
REMOTE
echo "=== 刷板部署完成！可在板子 1024x600 触屏操作，或浏览器访问 http://${BOARD_IP}:8080/api/status ==="
