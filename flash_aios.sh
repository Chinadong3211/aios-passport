#!/bin/bash
# 只更新 AIOS 所在 slot_a + 分区表 + otadata，保留启动动画 bootloader / factory / slot_b。
# 用法: ./flash_aios.sh <串口>，例如 ./flash_aios.sh /dev/ttyUSB0 或 /dev/cu.usbmodemXXXX
# 需要已经 source ESP-IDF 5.5.3 的 export.sh（idf.py 与 python -m esptool 可用）。
set -euo pipefail
cd "$(dirname "$0")"
PORT="${1:-}"
if [ -z "$PORT" ]; then
  echo "用法: $0 <串口>"
  echo "  macOS 示例: $0 /dev/cu.usbmodem1201"
  echo "  Linux 示例: $0 /dev/ttyUSB0"
  exit 2
fi
BAUD="${BAUD:-460800}"
ESPTOOL_PY="${ESPTOOL_PY:-python}"
APP=build/aios_passport.bin
PT=build/partition_table/partition-table.bin
OTA=tools/otadata-slot-a.bin
[ -f "$APP" ] || { echo "缺少 $APP，请先执行 idf.py build"; exit 1; }
[ -f "$PT" ] || { echo "缺少 $PT，请先执行 idf.py build"; exit 1; }
[ -f "$OTA" ] || { echo "缺少 $OTA"; exit 1; }

# 1) 完整备份。备份文件含有 NVS（Wi-Fi 密码、DeepSeek API Key 等），请勿上传或提交到 Git。
BD="device-backup-$(date +%Y%m%d-%H%M%S)"
mkdir -p "$BD"
echo "[*] 备份当前 8MB Flash -> $BD/full-flash-before-aios.bin（含设备密钥，请本地保管）"
"$ESPTOOL_PY" -m esptool --chip esp32c3 -p "$PORT" -b "$BAUD" read_flash 0x0 0x800000 "$BD/full-flash-before-aios.bin"

# 2) 只写入分区表、otadata、slot_a 应用
echo "[*] 刷写分区表 / otadata / slot_a（不触碰 bootloader、factory、slot_b）"
"$ESPTOOL_PY" -m esptool --chip esp32c3 -p "$PORT" -b "$BAUD" write_flash \
  0x8000 "$PT" \
  0xd0000 "$OTA" \
  0xe0000 "$APP"

echo "[+] 完成。设备热点: AIOS-Passport / 密码: aipassport / http://192.168.4.1/"
