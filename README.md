# Tappo 宝箱助手

面向 Windows x64 的非官方托盘工具。桌宠有可领取的宝箱且可用计数达到 1000 时，助手通过 Windows UI Automation 调用桌宠自己的开箱按钮。每次开箱都会消耗桌宠计数。

## 使用

1. 启动 Wuwa Tappo，完成登录，让桌宠显示在桌面上。适配目标为国服 1.0.6。
2. 双击 `TappoHelper.exe`。程序启动后即开始自动检查，可以把鼠标放在系统托盘的宝箱图标上查看状态、下次检查时间和本次已确认的箱数。
3. 单击或右击图标，可暂停、继续、立即检查并领取，或退出。退出后停止自动检查。程序不会设置开机自启。

只想检查识别效果时，可以运行 `.\TappoHelper.exe --inspect`。托盘菜单会标注“只读”，此模式不领取宝箱。

## 怎样判断能否开箱

- 只检查 `WuwaTappo.exe` 的主窗口，在 WebView2 的 `pet-dock-content` 中读取计数。仅调用可见、启用且类名精确匹配 `reward-btn` 的按钮。无需固定桌宠位置，也无需开启“始终显示宝箱”。
- 两箱都可用时先开一箱，等动画结束，再核对计数和按钮数量是否同时减少。确认后重新读取剩余按钮。计数只够一箱时遵循桌宠当前显示的选项。
- 通常每 60 秒检查一次。识别到两个倒计时，或在 30 分钟内连续确认两次领取后，休眠到较早的一箱预计刷新。调用失败或无法确认结果时，自动检查间隔延长至 5 分钟。
- 不记录键鼠输入，不模拟按键，不移动鼠标，不截图，不修改桌宠文件，不读取账号凭据，不自行连接游戏服务器。操作由桌宠处理。

## 排查

| 托盘显示 | 建议 |
| --- | --- |
| 等待桌宠窗口 | 确认桌宠正在运行并可见。 |
| 未读到桌宠计数 | 等待桌宠加载完成，检查是否隐藏、处于全屏模式，或更新后界面发生变化。 |
| 等待宝箱刷新 | 当前未找到可领取按钮。开启桌宠的“始终显示宝箱”可以查看冷却时间。 |
| 按钮调用失败 | 确认桌宠与助手在同一 Windows 会话中，检查 WebView2 和桌宠版本。 |
| 领取结果未确认 | 检查桌宠的计数、网络和登录状态。助手只统计界面已确认的次数。 |

## 从源码构建

在 Windows x64 使用 Zig 0.14.1 和 PowerShell。第一次构建需要生成本地编译缓存，可能耗时几分钟。

```powershell
.\build.ps1
# 如果 zig.exe 不在 PATH 中，可以指定绝对路径
.\build.ps1 -Zig 'D:\Tools\zig\zig.exe'
```

构建脚本将编译警告视为错误，执行逻辑与模拟界面测试，生成 `build\TappoHelper.exe` 和 `build\check.exe`。成品可以单独运行，无需安装 Zig。

```powershell
# 默认只读，输出当前余额、按钮数和建议检查间隔
.\build\check.exe
# 允许实际领取至多一箱，随后退出
.\build\check.exe --once
```

运行命令行检查前请退出自动领取实例。检查工具与自动领取实例共用互斥锁。模拟测试不访问实际桌宠。

## 使用 GitHub Actions

在 [Windows build and release](https://github.com/KinnariyaMamaTanha/wuwa-tappo-helper/actions/workflows/release.yml) 页面点击 **Run workflow**，选中 `main` 后运行。运行成功后，从页面底部的 **Artifacts** 下载 `TappoHelper-Windows-x64`，解压即可得到程序和校验文件。手动构建保留 7 天，不创建 Release。

正式发布时，在包含工作流的目标提交上创建并推送新标签。以 `v0.1.1` 为例，先确认本地 `main` 指向准备发布的提交。

```powershell
git switch main
git pull --ff-only
git log -1 --oneline
git tag -a v0.1.1 -m "Tappo 宝箱助手 v0.1.1"
git push origin v0.1.1
```

只有新建并推送 `v主版本.次版本.修订号` 格式的标签才会发布。工作流在 Windows 上校验 Zig、执行测试并编译，在 Linux 上重新下载构建产物、核对 SHA-256 和程序架构，然后创建 [Release](https://github.com/KinnariyaMamaTanha/wuwa-tappo-helper/releases)。普通分支推送不会触发此流程。

如果运行失败，打开失败的步骤查看日志。网络问题可以在原运行页面选择 **Re-run all jobs**。如果需要修改源码，请提交修复并使用新的版本号，保留已有标签和发行版。

## 代码结构

- `desktop.h` 负责进程和窗口验证、控件缓存与调用。
- `logic.h` 负责解析计数、倒计时、判断可领取状态和计算检查间隔。
- `engine.h` 负责一次检查、调用与结果确认。
- `main.c` 实现托盘菜单和后台等待线程，`check.c` 提供命令行诊断。
- `tests.c` 覆盖计数边界、双箱、暂停、延迟、调用失败、界面缺失和只读模式。
