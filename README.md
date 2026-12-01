# 海康录像机 Linux 监控终端

面向 x86_64 专用监控电脑的全屏客户端，可连接海康威视 NVR/DVR，完成实时预览、录像机端回放和常用操作。程序不在本机录像，可由 systemd 在 Linux 核心启动后直接进入监控界面，无需桌面环境。

> 当前版本：1.0.6。推荐部署在 Ubuntu 24.04 LTS x86_64 + Xorg。本项目不是海康威视官方产品。

项目地址：[github.com/Mars9399/hikvision-linux-kiosk](https://github.com/Mars9399/hikvision-linux-kiosk)

完整部署步骤见：[SSH 手工部署指南](docs/SSH_MANUAL_DEPLOYMENT.md)。

## 功能

- SADP 局域网设备搜索，支持 IP、用户名、密码及码流验证码。
- 1/4/9/16 画面、自适应比例、双击单画面、分组和可选轮巡；非全通道且未轮巡时可右键为画面指定通道。
- 单画面可在高清主码流与流畅子码流之间切换，返回多画面后自动恢复默认码流。
- 实时预览只显示录像机码流，不在客户端保存录像；每通道只保留最新待显示帧。
- 按录像机时间回放，支持时间线点击/拖动、步进、暂停、继续及官方 0.25×–8×倍速。
- 将指定时间段原始录像导出到 `/media`、`/run/media` 或 `/mnt` 下的外部存储。
- 抓图、关键帧刷新、云台、网络流量、设置、关机和重启。
- 标题、Logo、默认布局等终端参数设置；密码和验证码写入受限配置文件。
- Xorg kiosk 开机启动、15 秒界面心跳自恢复、Fcitx 5 中文输入及恢复桌面的安全脚本。

## 第三方 SDK

仓库和发布包不包含海康威视 HCNetSDK、PlayM4/MediaPlayControl 或 SADP SDK。请从[海康威视开放平台](https://open.hikvision.com/)下载与 x86_64 Linux 匹配的版本，并遵守厂商许可。

安装工具需要在解压目录中找到：

- `HCNetSDK.h`、`LinuxPlayM4.h`、`libhcnetsdk.so`、`libPlayCtrl.so`；
- `Sadp.h`、`libSadp.so`；
- HCNetSDK 随附的 `HCNetSDKCom` 和依赖库。

## Debian/Ubuntu 安装

```sh
sudo apt install ./guiyi-hikvision-kiosk_1.0.6_amd64.deb fonts-noto-cjk
sudo hikvision-kiosk-install-sdk \
  --sdk-dir /path/to/extracted/HCNetSDK \
  --sadp-dir /path/to/extracted/SADP
sudoedit /etc/hikvision-kiosk/config.ini
sudoedit /etc/hikvision-kiosk/secret.env
```

`secret.env` 示例（不要提交到版本库）：

```ini
HIKVISION_PASSWORD=设备密码
HIKVISION_VERIFICATION_CODE=机身标签上的验证码
```

先手动测试：

```sh
sudo systemctl start hikvision-kiosk
sudo systemctl status hikvision-kiosk
```

确认正常后再替代桌面并开机启动：

```sh
sudo hikvision-kiosk-enable-boot
sudo reboot
```

恢复原桌面启动：

```sh
sudo hikvision-kiosk-restore-desktop
sudo reboot
```

中文输入使用 `Ctrl+Space` 开启或关闭，默认输入法为拼音。

旧款 Intel 核显若在长期多路预览时出现整机硬锁，可先启用随包提供的可回退软件解码配置：

```sh
sudo cp /usr/local/share/hikvision-kiosk/stability/runtime-software-decode.env \
  /etc/hikvision-kiosk/runtime.env
sudo systemctl restart hikvision-kiosk
```

该配置只禁用海康播放库的 VAAPI 解码探测，不禁用 Xorg 的正常 i915 显示驱动。
支持 Intel TCO 的机器还可从同一 `stability` 目录安装硬件看门狗示例。Ubuntu可能默认
阻止该驱动自动加载，因此示例使用开机服务显式加载；启用前必须先手工加载并确认
`/dev/watchdog0` 的身份为 `iTCO_wdt`。

## 源码构建

Ubuntu 24.04：

```sh
sudo apt install build-essential cmake ninja-build pkg-config \
  qt6-base-dev libswscale-dev fonts-noto-cjk \
  xinit xserver-xorg x11-xserver-utils sudo
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DHIKVISION_SDK_ROOT=/path/to/HCNetSDK \
  -DHIKVISION_SADP_ROOT=/path/to/SADP
cmake --build build
sudo sh scripts/install.sh \
  --sdk-dir /path/to/HCNetSDK \
  --sadp-dir /path/to/SADP
```

生成不含厂商 SDK 的 Debian 包：

```sh
sh scripts/build-release.sh
```

## 运行与安全说明

- 默认安装不会自动禁用桌面；只有显式执行启用脚本才会修改启动目标。
- 设备密码和验证码应只保存在 `/etc/hikvision-kiosk/secret.env`，权限为 `0600`。
- 导出的是录像机原始 PS 录像，不代表在终端持续录像。
- 多画面建议使用子码流；双击进入单画面后可按需切换高清主码流。
- 单画面约 10 FPS；4/9/16 画面分别约 4 / 2.5 / 2 FPS；过期界面帧会被丢弃，不影响录像机原始码流。
- 翻页后会停止不可见通道解码；启用软件解码配置时默认布局不超过 4 画面。
- systemd 在启动预热完成后监控 15 秒界面心跳；无响应时会重启完整 Xorg 会话。
- 不可用或无信号通道只显示友好提示，不显示底层 SDK 错误。
- 诊断日志位于 `journalctl -u hikvision-kiosk` 和配置的 SDK 日志目录。
- 若出现“运行一段时间整机重启”，先区分服务会话恢复与真整机复位，见 [重启排查说明](docs/REBOOT_DIAGNOSIS.md)；可在目标机运行 `scripts/diagnose-reboot.sh` 采集证据。

## 许可

本项目自有源码采用 [MIT License](LICENSE)。海康威视 SDK、Qt、FFmpeg/libswscale、Linux、systemd、Xorg 和 Fcitx 5 适用各自许可证，详见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
