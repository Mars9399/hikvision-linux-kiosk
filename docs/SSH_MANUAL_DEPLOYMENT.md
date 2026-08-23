# SSH 手工部署指南

本文说明如何通过 SSH 将海康录像机 Linux 监控终端部署到一台全新的 x86_64 Ubuntu 电脑。示例以 Ubuntu 24.04 LTS、程序 1.0.1 和专用 Xorg kiosk 为基准。

## 1. 部署原则

- 程序只预览和回放录像机中的视频，不在终端持续录像。
- 海康威视 HCNetSDK、PlayM4/MediaPlayControl 和 SADP SDK 必须从海康威视开放平台下载，并遵守厂商许可。
- 厂商 SDK、录像机密码和码流验证码不得提交到 Git 仓库，也不得打入公开发布包。
- 先手工启动并验证画面，再启用开机直达监控界面。
- 设备凭据使用 `/etc/hikvision-kiosk/secret.env` 保存，文件权限必须为 `0600`。

## 2. 部署前检查

在管理电脑上连接目标机器。第一次连接时，应通过可信渠道核对 SSH 主机指纹后再接受，不要忽略指纹变化警告。

```sh
ssh cctv@172.16.1.178
```

登录后检查系统、架构、空间、内存、网络和显卡：

```sh
hostnamectl
uname -m
cat /etc/os-release
df -h /
free -h
ip -brief address
lspci -nn | grep -Ei 'vga|3d|display'
```

要求：

- `uname -m` 为 `x86_64`；
- Ubuntu 推荐 24.04 LTS；
- 至少保留 4 GB 磁盘空间；
- 4 GB 内存的机器建议保留 swap；
- 终端到录像机的 SDK 服务端口通常为 TCP 8000，网络必须可达；
- SADP 搜索依赖局域网广播，跨 VLAN 或经过路由时可能只能使用已知 IP 连接。

## 3. 准备部署文件

需要准备：

1. `guiyi-hikvision-kiosk_1.0.1_amd64.deb`；
2. 官方 x86_64 Linux HCNetSDK 解压目录；
3. 官方 x86_64 Linux SADP SDK 解压目录。

HCNetSDK 目录至少应包含：

- `HCNetSDK.h`；
- `LinuxPlayM4.h`；
- `libhcnetsdk.so`；
- `libPlayCtrl.so`；
- `HCNetSDKCom` 及厂商随附依赖库。

SADP 目录至少应包含 `Sadp.h` 和 `libSadp.so` 或 `libsadp.so`。

如果没有现成的 Debian 包，可在一台已安装官方 SDK 的 Ubuntu 24.04 x86_64 构建机上生成：

```sh
git clone --branch v1.0.1 --depth 1 \
  https://github.com/Mars9399/hikvision-linux-kiosk.git
cd hikvision-linux-kiosk
sudo apt update
sudo apt install --no-install-recommends \
  build-essential cmake ninja-build pkg-config qt6-base-dev libswscale-dev \
  dpkg-dev
sudo sh scripts/install-vendor-sdk.sh \
  --sdk-dir /path/to/HCNetSDK \
  --sadp-dir /path/to/SADP
sh scripts/build-release.sh
sha256sum dist/guiyi-hikvision-kiosk_1.0.1_amd64.deb
```

构建完成后，`dist/` 中的 Debian 包不含厂商 SDK。

## 4. 上传文件

先在目标机器创建临时目录：

```sh
ssh cctv@172.16.1.178 'mkdir -p /home/cctv/deploy/vendor'
```

从管理电脑上传程序和已经解压的官方 SDK：

```sh
scp guiyi-hikvision-kiosk_1.0.1_amd64.deb \
  cctv@172.16.1.178:/home/cctv/deploy/
scp -r /path/to/HCNetSDK \
  cctv@172.16.1.178:/home/cctv/deploy/vendor/HCNetSDK
scp -r /path/to/SADP \
  cctv@172.16.1.178:/home/cctv/deploy/vendor/SADP
```

建议在上传前后分别执行 `sha256sum`，确认 Debian 包没有在传输中损坏。

## 5. 最小化安装系统组件

重新通过 SSH 登录目标机器：

```sh
ssh cctv@172.16.1.178
cd /home/cctv/deploy
sudo apt update
sudo apt install -y --no-install-recommends \
  ./guiyi-hikvision-kiosk_1.0.1_amd64.deb \
  fcitx5 fcitx5-chinese-addons fcitx5-frontend-qt6 \
  fonts-noto-cjk \
  xserver-xorg-legacy xserver-xorg-input-libinput xfonts-base
```

`fonts-noto-cjk` 是中文界面必需组件。缺少该包时，汉字通常显示为方框。

较老的 Intel 集成显卡，例如 H55/第一代 Core 平台，再安装：

```sh
sudo apt install -y --no-install-recommends \
  xserver-xorg-video-intel mesa-va-drivers i965-va-driver
```

现代 Intel 或 AMD 显卡通常优先使用内核 modesetting 和 Mesa 驱动，不应机械安装旧版 `xserver-xorg-video-intel`。NVIDIA 机器应使用与硬件和 Ubuntu 版本匹配的驱动。

验证中文字体：

```sh
fc-match 'sans-serif:lang=zh-cn'
fc-list :lang=zh-cn family | head
```

正常情况下应匹配到 `Noto Sans CJK SC` 或其他包含简体中文字形的字体。

## 6. 安装官方 SDK

```sh
sudo hikvision-kiosk-install-sdk \
  --sdk-dir /home/cctv/deploy/vendor/HCNetSDK \
  --sadp-dir /home/cctv/deploy/vendor/SADP
```

安装工具会把 SDK 放入：

- `/opt/hikvision/sdk`；
- `/opt/hikvision/sadp`。

检查程序和 SDK 动态库：

```sh
export LD_LIBRARY_PATH=/opt/hikvision/sdk/lib:/opt/hikvision/sdk/lib/HCNetSDKCom:/opt/hikvision/sadp/lib
ldd /usr/local/bin/hikvision-kiosk | grep 'not found' || true
ldd /opt/hikvision/sdk/lib/libhcnetsdk.so | grep 'not found' || true
ldd /opt/hikvision/sdk/lib/libPlayCtrl.so | grep 'not found' || true
QT_QPA_PLATFORM=offscreen /usr/local/bin/hikvision-kiosk --version
```

三条 `ldd` 命令不应输出 `not found`，版本应为 `1.0.1`。无显示器环境执行版本命令时，厂商播放库可能输出显卡或 X11 探测警告，这不等于 kiosk 实际启动失败。

## 7. 配置录像机与界面

编辑常规配置：

```sh
sudoedit /etc/hikvision-kiosk/config.ini
```

常用配置示例：

```ini
[device]
address=录像机IP
port=8000
username=admin
channels=1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16
auto_channels=true
stream_type=1

[ui]
fullscreen=true
auto_preview=true
show_cursor=true
default_layout=4
```

通道也可以在设备登录后自动识别。海康录像机的数字通道可能从 33 开始，应以 SDK 返回的实际通道号为准。

编辑凭据文件：

```sh
sudoedit /etc/hikvision-kiosk/secret.env
```

文件格式：

```ini
HIKVISION_PASSWORD=录像机密码
HIKVISION_VERIFICATION_CODE=录像机标签上的验证码
```

校正权限：

```sh
sudo chown root:root /etc/hikvision-kiosk/secret.env
sudo chmod 0600 /etc/hikvision-kiosk/secret.env
sudo chown root:hikvision-kiosk /etc/hikvision-kiosk/config.ini
sudo chmod 0640 /etc/hikvision-kiosk/config.ini
```

不要在文档、截图、Shell 历史、Git 提交或聊天记录中保存实际密码和验证码。

## 8. 手工启动验证

先不要修改默认启动目标，手工启动服务：

```sh
sudo systemctl daemon-reload
sudo systemctl start hikvision-kiosk.service
systemctl status hikvision-kiosk.service --no-pager
systemctl show hikvision-kiosk.service \
  -p ActiveState -p SubState -p StatusText -p NRestarts \
  -p WatchdogTimestampMonotonic -p MemoryCurrent -p TasksCurrent
```

成功状态应满足：

- `ActiveState=active`；
- `SubState=running`；
- `StatusText=Preview client is running`；
- `NRestarts=0`；
- 等待 10 至 20 秒后，`WatchdogTimestampMonotonic` 持续变化。

查看日志：

```sh
sudo journalctl -u hikvision-kiosk.service -n 200 --no-pager
sudo tail -n 200 /var/log/hikvision-kiosk/sdk/session.log
sudo tail -n 100 /var/lib/hikvision-kiosk/.local/share/xorg/Xorg.0.log
```

录像机连接成功后，`session.log` 中应出现 `PlayM4 system header`、`decoder ready` 和通道尺寸信息。未接摄像机的通道可能记录离线错误，界面只会显示“通道不可用或无信号”。

中文界面能显示后，在输入框中按 `Ctrl+Space` 开启或关闭拼音输入法。

## 9. 启用开机直接进入监控

只有手工启动、中文、画面和输入设备都确认正常后，才执行：

```sh
sudo hikvision-kiosk-enable-boot
systemctl is-enabled hikvision-kiosk.service
systemctl get-default
sudo reboot
```

重启后应显示：

- 服务为 `enabled`；
- 默认目标为 `multi-user.target`；
- 约 30 至 60 秒进入全屏监控界面；
- SSH 仍可正常连接。

重启验证：

```sh
systemd-analyze
systemctl show hikvision-kiosk.service \
  -p ActiveState -p SubState -p Result -p NRestarts \
  -p StatusText -p WatchdogTimestampMonotonic -p MemoryCurrent
free -h
```

## 10. 更新版本

上传新的同架构 Debian 包后执行：

```sh
sudo apt install -y --no-install-recommends ./新的安装包.deb
sudo systemctl restart hikvision-kiosk.service
systemctl status hikvision-kiosk.service --no-pager
```

程序升级不会主动覆盖现有 `config.ini`、`secret.env` 和界面设置。厂商 SDK 只有版本不兼容或官方明确要求时才需要重新安装。

## 11. 恢复命令行或桌面启动

临时停止监控：

```sh
sudo systemctl stop hikvision-kiosk.service
```

取消开机监控并恢复安装前的默认目标：

```sh
sudo hikvision-kiosk-restore-desktop
sudo reboot
```

如果机器原本没有安装桌面环境，恢复 `graphical.target` 不会自动安装桌面；应根据需要安装显示管理器，或改回命令行目标：

```sh
sudo systemctl set-default multi-user.target
```

## 12. 常见问题

### 汉字显示为方框

```sh
sudo apt install -y --no-install-recommends fonts-noto-cjk
sudo fc-cache -f
sudo systemctl restart hikvision-kiosk.service
fc-match 'sans-serif:lang=zh-cn'
```

### 中文输入法不能切换

确认组件和进程：

```sh
dpkg -l | grep -E 'fcitx5|chinese-addons|frontend-qt6'
systemd-cgls /system.slice/hikvision-kiosk.service
```

服务进程组中应出现 `fcitx5 --replace -d`。默认快捷键为 `Ctrl+Space`。

### Xorg 无法启动

```sh
sudo journalctl -u hikvision-kiosk.service -b --no-pager
sudo grep -E '\(EE\)|failed|denied' \
  /var/lib/hikvision-kiosk/.local/share/xorg/Xorg.0.log
id hikvision-kiosk
```

`hikvision-kiosk` 用户应属于 `video`、`render`、`input` 和 `audio` 中系统存在的组。老 Intel 显卡还应确认 `i965-va-driver` 和 `xserver-xorg-video-intel` 已安装。

### 服务反复重启

```sh
systemctl show hikvision-kiosk.service \
  -p Result -p NRestarts -p ExecMainStatus -p OOMPolicy
sudo journalctl -u hikvision-kiosk.service -b -n 300 --no-pager
sudo dmesg -T | grep -Ei 'oom|killed process|gpu|drm|hang'
free -h
```

15 秒界面心跳超时或超过 3 GB 服务内存上限时，systemd 会终止并重启完整 Xorg 会话。不要关闭 4 GB 机器的 swap。

### SADP 搜不到录像机

- 确认目标网卡与录像机处于同一二层广播网络；
- 检查有线和无线网卡是否接错网段；
- 检查防火墙是否阻止 SADP；
- 跨 VLAN 时直接输入录像机 IP 和 SDK 端口连接。

## 13. 部署完成后的清理

确认运行稳定后，删除目标机器上的上传副本和 SDK 解压临时目录：

```sh
rm -f /home/cctv/deploy/guiyi-hikvision-kiosk_1.0.1_amd64.deb
rm -rf /home/cctv/deploy/vendor
sudo apt-get clean
```

删除前应再次确认路径严格位于 `/home/cctv/deploy`。不要删除 `/opt/hikvision`、`/etc/hikvision-kiosk` 或 `/var/lib/hikvision-kiosk`。

## 14. 本次部署记录

- 目标地址：`172.16.1.178`；
- 主机名：`hjcctv2`；
- SSH ED25519 指纹：`SHA256:NWq8vCv32bb1z72A3Sb/lBX25ih5UoDroqtlMx+gBeI`；
- 系统：Ubuntu 24.04.4 LTS x86_64；
- 硬件：4 核、约 4 GB 内存、Intel H55 集成显卡；
- 程序：`guiyi-hikvision-kiosk 1.0.1 amd64`；
- 中文字体：Noto Sans CJK SC；
- 中文输入法：Fcitx 5 拼音，`Ctrl+Space` 切换；
- 开机目标：`multi-user.target`；
- 服务：已启用并通过实际重启验证；
- 重启后约 50 秒进入运行状态，14 路有效通道已收到并解码码流，两路未接入通道按离线处理；
- 验证时服务内存约 700 MB、swap 未使用、看门狗心跳正常、自动重启次数为 0。
