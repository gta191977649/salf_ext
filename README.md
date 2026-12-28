# SALF VCS 单机实验版

[English test build and cutscene checks](docs/test-build.md)

这是美版 PS2 SLUS-21590 的单机兼容原型。独立 SA + SALF 副本通过 Mission Pack 4 启动 VCS。解释器直接读取安装目录中的 PS2 原版 `data/main.scm`，按脚本的任务表加载任务，未改写字节码。使用独立档案。

## 启动

双击 Start-VCS.cmd，或在 PowerShell 输入以下两行。当前已经安装好副本，无须重新提取素材。

```powershell
Set-Location -LiteralPath D:\dev\salf_ext
.\run.ps1
```

在 SALF 菜单选择 Vice City Stories，确认新游戏。首次安装或修复时将美版 PS2 镜像放在 `build\sandbox\update\gtavcs\gtavcs.iso`。已转换完成的测试副本不需要镜像。开发工具的原始输入路径仍为 `D:\ps2_game\Grand Theft Auto - Vice City Stories (USA).iso`。当前 ASI 可独立安装核心档案，完整的地图、角色、载具和骨架适配仍依赖开发工具预生成。详见[资源目录和验证](docs/pc-assets.md)。

开场依次播放车队、办公室、室外对白。空格或回车跳过当前段，退格键连续跳到交接。回到第三人称后用 WASD 移动。退出请关闭测试窗口。

## VCS 存档

完成首个任务 Soldier 后，在兵营房间里步行碰到磁盘图标，选择 1 至 8 号槽位并确认。成功保存后游戏时间前进六小时。按 Esc 取消会回到游戏。

在 SALF 的「载入游戏」或「删除游戏」页面，从 SA 按左键、从 VC 按右键或直接按 Tab 切到 VCS。上下键选择，回车确认。VCS 使用测试副本 `build\sandbox\userfiles\GTAVCSsf1.b` 至 `GTAVCSsf8.b`，与 SA、III、VC 分开。当前支持手动存档。详见[存档机制和验证](docs/saves.md)。

## 控制台和地图

Both launchers start with the console closed. Press F10 to open or close it.

The [VCS pager](docs/pager.md) uses the original PS2 HUD and font textures. Run `.\run.ps1 -DebugConsole -PagerTest` for the isolated amount and clear checks.

地图沿用 SA 左下角雷达，底图来自 VCS。靠近出入口会看到 SA 原生黄色箭头，步行到箭头下可触发切换。开车或骑车时，按左右方括号键或滚动鼠标滚轮切换电台。台名取自 ISO 的 AMERICAN.GXT。测试副本只将宿主的音乐总线设为静音，VCS 电台跟随游戏中的音乐音量。

F10 使用 [imgui-console](https://github.com/rmxbalanque/imgui-console) 原生窗口。默认的 Console 标签页只显示严重错误和手动命令回显。在底部 Input 输入命令并回车，Tab 补全，上下键查历史。单击 SCM Opcodes 或按 F7 切换实时指令表。Filter 按文本筛选，点击一行查看详情。F6 冻结或继续更新表格，F8 导出 `build/opcodes.tsv`。冻结期间游戏和后台统计继续运行。

| 命令 | 用途 |
|---|---|
| `help`、`clear` | 查看命令或清空窗口内容 |
| `stats`、`threads`、`pos` | 指令分类计数、当前线程、玩家坐标 |
| `op 028E` | 查询指令首次调用、最近地址和执行次数 |
| `handled`、`missing`、`unknown`、`faults` | 列出已处理、缺少处理器、签名未知、执行失败的指令 |
| `watch 0377`、`watch MISSING` | 切到实时表格，按十六进制 opcode 或状态筛选 |
| `freeze`、`live`、`dump` | 冻结表格、恢复实时表格并重置筛选、保存统计 |
| `model 252` | 查询 VCS 模型号对应的 SA 槽位 |
| `radio`、`tune 8` | 查询电台或在车内切台。0 到 8 为原版电台，9 关台 |
| `timecyc`、`weather 4`、`weather -1` | 显示 VCS 天气状态、按原 ID 强制天气或恢复自然变化 |
| `skip` | 向当前任务请求跳过本段开场 |

实时表格显示指令编号、状态、操作名、执行次数、线程、任务编号和最近脚本偏移。汇总按 opcode 和状态分别统计，覆盖所有调用。VM 表示解释器已执行，HOST 表示宿主处理器已接管，部分处理器仅近似实现原版行为。MISSING 表示参数可解析且当前调用缺少实现。[SCM error handling and strict mode](docs/test-build.md#script-errors-during-play)

## 开发

在项目根目录直接使用 Ninja。参阅[源码结构、动作覆盖与审计](docs/architecture.md)。首次构建前请确认 `build.ninja` 的工具链和 ImGui 路径与本机一致。

| Ninja 命令 | 用途 |
|---|---|
| `ninja` | 增量编译 ASI、Mod Loader 插件和 SCM 工具 |
| `ninja headers` | 检查每个项目头文件能否单独编译 |
| `ninja test` | 运行离线测试，使用现有开发缓存和测试副本 |
| `ninja verify-ifp` | 重新读取 PS2 美版 ISO，校验移动、手势和办公室动作库 |
| `ninja install` | 编译并部署到独立沙盒 |

### 启动和回归

| 命令 | 用途 |
|---|---|
| `.\run.ps1 -Prepare -Test -NoLaunch` | 读取 ISO、转换资源、准备测试副本、编译并离线测试 |
| `.\run.ps1 -Build -Test` | 调用 Ninja 增量构建并部署，测试后启动 |
| `.\run.ps1 -OfficeAt 36` | 单独预览 JERA1，从第 36 秒播放到结尾。允许 0 至 139 秒，跳过车队且不会开始室外任务 |
| `.\run.ps1 -MissionTail` | 用原任务复测室内外衔接，办公室从第 138 秒起播，恢复控制后模拟前进 780 毫秒 |
| `.\run.ps1 -DebugConsole` | Enable debug logging with the F10 console initially closed |
| `.\run.ps1 -ConsoleTest` | 用测试副本自身的窗口消息连续跳过三段开场，打开 F10，输入指令并验证两个标签页，完成后恢复普通游戏输入 |
| `python -B tools/check_console.py` | 本轮日志出现 UI_TEST end 后检查 CdStream、控制台和指令表，并归档 12 张游戏帧和结果到 `build/console-test` |
| `.\run.ps1 -MissionTest` | 自动请求跳过开场，按原任务目标测试上车、机场、海上、返营、结算及离开营房 |
| `python -B tools/check_mission.py` | 等到日志出现 GROUND after-exit 后校验原盘脚本、阶段、过场、奖励和碰撞，归档到 `build/mission-test` |
| `.\run.ps1 -WorldTest` | 交出控制后暂停任务解释器，逐向测试出入口、黄色箭头、角色及车辆坐标和地板碰撞。该模式专用于验证，结束后关闭测试窗口 |
| `python -B tools/check_world.py` | 等到日志出现 WORLD_TEST end 后校验出入口和 SA 实际坐标，归档到 `build/world-test` |
| `.\run.ps1 -Smoke` | 依次触发三段跳过、输入命令、切换标签页、上车切台、按 ID 请求模型、测试持枪 |
| `.\run.ps1 -Probe` | 完整开场回归，自动截取指定时刻的游戏画面，恢复控制两秒后在引擎里模拟前进 780 毫秒 |
| `.\run.ps1 -MenuTest -WeatherTest` | 从 SALF 菜单进入，播放完整开场并轮测天气和时段 |
| `.\tools\verify_opening.ps1` | 等待当前完整回归跑到玩家可移动，写入 `build\opening-verification.json`，不关闭游戏 |
| `python -B tools/check_run.py --require-input` | 仅验收完整回归，检查交接后玩家实际位移和地面碰撞 |
| `python -B tools/check_run.py` | 依次检查本次运行日志里的开场事件 |
| `python -B tools/sandbox.py --verify` | 比较初始快照。用户在快照后修改设置也会报差异 |
| `build\scm.exe scan build/disc 7` | 扫描全部段，并打印第 7 段反汇编 |

测试插件在单机副本初始化前把 CdStream 的信号量名称参数改为 NULL。每次启动会在 `build/sandbox/host.log` 记录匿名对象和句柄继承状态。新的信号量只用于当前进程，其他客户端、服务器和原版游戏文件保持原样。

日常双击入口不会自动输入或记录画面。调试入口把选定帧保存到 `build\sandbox\probe`，再次调试前把上一次的帧归档到 `build\probe-日期-时间`。调试预览有单独标记，不能通过完整开场验收。

项目路径和二进制版本已锁定。使用本机现有 Python、NumPy、Pillow、FFmpeg、Sanny Builder 的 vcs_psp 指令表、LLVM MinGW i686 编译器及 D:\dev 下的 MTA-VCS 和 mta_map_tools 转换代码。资源重建使用本机提供的 SA 骨架参考。运行时从安装目录读取原版任务字节码，校验长度和 SHA-256。build 目录包含本机转换缓存和游戏文件，请勿打包分发。

## 实现范围

- 原版 MAIN 的入口和全部 101 段可解析。解码成功不等于每条指令都已实现。离线 strict 模式在遇到第一条宿主指令时中止，audit 模式只用于观察控制流。
- Both launchers use gameplay mode. Check `build/runtime.log` for `UNBOUND` and `SUSPENDED` entries. Use `.\run.ps1 -DebugConsole -Strict` for a session that stops on any unsupported command.
- 独立目录 `update\gtavcs` 挂载 MAINLA、BEACH 和 MALL 的 10,809 个实例，含 6,877 个建筑、1,534 个静态物件、280 个普通可动物件、2,118 个可破坏物件和 1,150 条原生 LOD 关联。分成 4 个 IPL，保留 212 块水面和基于 64 张原版图块生成的雷达。路网、交通、存档和部分物理、特效还不完整。
- 室内外使用原始 PS2 XYZ。只在测试副本的 VCS 插件内取消 SA 的行人和车辆地下回拉，同时保留 SALF 原有处理器。实际脚本调用、室内坐标与测试限制见 [地图和回归说明](docs/world.md)。
- 首个任务由原始字节码触发过场、控制权交接和结算。测试模式会自动上车、游泳，并将载具或角色送至部分原脚本目标附近。正常启动无这些辅助。GameText 和 HUD 使用 SA 原生显示。
- Victor、士兵、Sarge、Jerry、办公室、角色动作和对白使用本地镜像转换数据。办公室两名演员的面部按原 PS2 骨骼和权重驱动。人物与武器模型从镜像转换。85 个载具车体直接从镜像转换，包含军车 Barracks。其余已绑定载具使用本机已有适配，底盘骨架和碰撞仍依赖 SA 兼容数据。SA 仍提供底盘行为、驾驶动作、持枪动作和车辆名称。车队按脚本中的坐标和速度行驶，转弯、镜头插值和部分行为使用近似实现。步行和 HUD 沿用 SA。
- `build/roster/roster.json` 记录模型来源、映射和暂缺条目。159 个人物、109 个载具、38 个武器类模型已绑定。24 条同名运动动画在沙盒的 ped.ifp 中替换，其他动作沿用宿主。15、369 无独立模型流，143、365 源记录暂不兼容，279、280 还缺飞行载具适配。非同类武器槽的攻击行为仍需逐个适配。
- 控制台源码位于 `vendor/imgui-console`，基于上游提交 `7840945b5a20ea9f4e83f98d1ad3d9379aede3ed`，保留 MIT 许可。Dear ImGui 依赖位于本机 `D:/dev/roadwars_godot/platform/godot/third_party/imgui`。
- 参阅 [宿主](docs/host.md)、[角色与场景](docs/player.md) 和 [过场转换](docs/cutscenes.md)。
