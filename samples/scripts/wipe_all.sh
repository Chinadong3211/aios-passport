# 清空设备上固件自建的全部目录及其内容。
# 脚本自身会被删除，但迷你 Shell 会先把整份脚本读入内存，所以仍会继续执行到最后。
# 注意：/ 下另外手动散放的文件不会被自动识别；把它们的名字补到第二行 rm 命令即可。
echo "WIPE BEGIN"
rm -rf /scripts /packages /wallpapers /notes /apps /system
echo "WIPE DONE"
echo "---- remaining in / ----"
ls /
df
echo "重启后 /scripts /packages /wallpapers /notes /apps /system 会自动重建"
