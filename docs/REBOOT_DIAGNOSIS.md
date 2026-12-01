# 整机重启 vs 软件会话恢复：排查说明

本项目有多层“恢复”机制，表面上都很像“重启”，判定时必须先分清层级。

## 1. 三种不同的“重启”

| 现象 | 实际动作 | 典型原因 | 归类 |
| --- | --- | --- | --- |
| 画面黑一下后回到监控界面，SSH 不断 | `systemd` 仅重启 `hikvision-kiosk` 控制组（Xorg+客户端） | 15 秒界面心跳超时、OOM、进程崩溃 | **软件会话恢复** |
| 整机重新过 BIOS/POST，SSH 会断开 | `systemctl reboot` 或内核/看门狗触发重启 | 界面点“重启”、硬件看门狗超时、内核 panic | **软件触发的整机重启** 或 **看门狗/内核** |
| 突然断电感、无关机日志、再上电 | 电源丢失、主板复位、硬锁后冷启动 | PSU、内存/MCE、核显硬锁、过热保护 | **硬件/供电** |

`hikvision-kiosk.service` 中的 `WatchdogSec=15s` **只会杀掉并重启服务进程组**，不会单独执行 `systemctl reboot`。  
若安装并启用了 `RuntimeWatchdogSec`（Intel TCO `iTCO_wdt`），则内核硬件看门狗在用户态长期无法喂狗时**会整机复位**。

## 2. 推荐采集命令

在管理机上对问题主机（示例 `172.16.1.175`）与正常对照机（文档中曾用 `172.16.1.178`）分别执行：

```sh
scp scripts/diagnose-reboot.sh cctv@172.16.1.175:/tmp/
ssh -t cctv@172.16.1.175 'sudo bash /tmp/diagnose-reboot.sh problem-175'

scp scripts/diagnose-reboot.sh cctv@172.16.1.178:/tmp/
ssh -t cctv@172.16.1.178 'sudo bash /tmp/diagnose-reboot.sh healthy-178'
```

或一条管道：

```sh
ssh cctv@172.16.1.175 'sudo bash -s -- problem-175' < scripts/diagnose-reboot.sh
```

脚本会在 `/tmp/hikvision-reboot-diag-*-*.tar.gz` 生成归档。

## 3. 判定清单

按顺序看归档中的文件：

1. `01-reboot-history.txt`  
   - 若 `last -x reboot` / `journalctl --list-boots` 显示周期性整机启动 → 真整机重启。  
   - 若几乎没有 reboot 记录，但服务 `NRestarts` 很高 → 只是软件会话恢复。

2. `04-reboot-keywords.txt` 与 `02-prev-boot-tail.txt`  
   - 有完整 `systemd-shutdown` / `Starting Reboot` → 有序软件重启。  
   - 上一启动日志突然截断、无 shutdown 序列 → 倾向掉电/硬复位/硬锁。  
   - 出现 `Hardware Error` / `mce` / `EDAC` / `thermal` / `I/O error` → 硬件侧。  
   - 出现 `Watchdog missed` + `RuntimeWatchdog` → 硬件看门狗触发的整机复位（常由 GPU/内核调度卡死引起，根因可能仍在驱动/硬件）。

3. `06-kiosk-service.txt`  
   - `Result=watchdog` / `NRestarts` 攀升且无整机 reboot → 软件心跳问题。  
   - 内存接近 `MemoryMax=3G` 或 OOM → 软件资源问题。

4. `07-stability-config.txt`  
   - 老款 Intel 核显且未启用 `runtime-software-decode.env` → 优先试软件解码配置（见 README）。  
   - 对照机启用了软件解码/看门狗而问题机没有，或反过来，都要记下来。

5. `09-hardware-health.txt`  
   - SMART 失败、异常高温、MCE → 硬件。  
   - 与对照机同软件版本、同配置，仅本机整机复位 → 强烈指向本机硬件/供电/散热。

## 4. 与本仓库已知风险的对应关系

- **老 Intel H55/i915 + VAAPI**：长期多路预览可能整机硬锁。缓解：复制  
  `/usr/local/share/hikvision-kiosk/stability/runtime-software-decode.env`  
  到 `/etc/hikvision-kiosk/runtime.env` 后重启服务。
- **默认 16 画面 / 轮巡后残留解码（≤1.0.3）**：翻页只关闭界面投递、不停止 PlayM4 直播时，会逐渐叠满全部通道；再叠加 16 画面网格，老款双核机可在数小时内硬锁，随后被 `RuntimeWatchdogSec` 整机复位。1.0.4 起隐藏通道会退役解码，软件解码配置下默认布局上限为 4。
- **同机 Grafana/Prometheus**：4 GB 内存机器上 Grafana 常占接近 1 GB，会挤占解码余量；对照机若未跑这套监控栈，不能只比 kiosk 版本。
- **服务 WatchdogSec=15s**：界面卡死只恢复会话，不算电脑硬件重启。
- **可选 RuntimeWatchdogSec=30s**：内核级整机复位；启用前必须确认 `/dev/watchdog0` 为 `iTCO_wdt`。硬锁时通常看不到 `Watchdog missed` 日志（系统已无法写 journal）。

## 5. 结论怎么写

- **软件问题**：仅服务反复拉起；或有序 `systemctl reboot`；或可通过软件解码/降负载消除。  
- **硬件问题**：无序掉电式重启；MCE/SMART/过热；对照机同配置稳定而本机不稳；软件解码后仍硬锁。  
- **软硬交叉**：GPU hang → 硬件看门狗复位：表现是整机重启，诱因是驱动/GPU 路径，需同时试软件解码并检查散热/电源。
