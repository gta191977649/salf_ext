# SALF VCS 源码导览与审计

2026-12-27，适用本机 SA 1.0 US x86、SALF 1.0.0、VCS PS2 美版 SLUS-21590 和独立测试副本。

## 编译

在 `D:\dev\salf_ext` 运行 Ninja。工程只有一份手写的 `build.ninja`，可单独编译每个翻译单元，Clang 的 depfile 用于增量编译。链接通过响应文件传参。当前工具链和 ImGui 目录在文件开头的 `bin` 和 `gui` 中。安装脚本也从本机读取 ImGui 许可证。无需生成解决方案。

| 命令 | 产物或检查 |
|---|---|
| `ninja` 或 `ninja all` | 编译 ASI、Mod Loader 插件和离线脚本工具 |
| `ninja vcs` | `build/SALF.VCS.asi` |
| `ninja modloader` | `build/vcs.modloader.dll` |
| `ninja scm` | `build/scm.exe` |
| `ninja headers` | 分别对 50 个项目头文件进行语法检查 |
| `ninja test` | 脚本、存档、安装数据和 Python 测试，需本机测试资源 |
| `ninja verify-ifp` | 读取本机美版 ISO，在临时目录中重建并比较动画，详见下文 |
| `ninja install` | 先检查沙盒目录，再把插件和许可安装到 `build/sandbox` |
| `.\run.ps1 -Build -Test -NoLaunch` | 通过 Ninja 构建、部署及测试 |
| `ninja -t compdb cxx cc` | 输出供编辑器使用的编译数据库 |

新建 .cpp 后要加到对应目标的编译和链接列表。新建 .h 后要加入 `headers`。格式规则见 `.clang-format`。工程的引擎接口依赖 32 位指针和指定可执行文件版本。原游戏、第三方依赖与本机转换产物在维护范围之外。

## 从功能找代码

参考本机 `D:\dev\VCSPC\VCS PC` 的类名、文件名和职责划分。类使用 C 前缀，数据结构用 t 前缀，枚举用 e 前缀，方法用 PascalCase。实例成员以 `m_` 开头，类静态状态以 `ms_` 开头。磁盘布局、外部回调和脚本日志保留各自的接口约定。按功能分目录，可以从 .h 声明转到对应的 .cpp 实现。

| 原位置 | 新入口 | 职责 |
|---|---|---|
| plugin/main.cpp | [Main.cpp](../src/Main.cpp)、[Game.cpp](../src/Core/Game.cpp) | 接入宿主，CGame 管理一局的脚本、世界和调试状态 |
| plugin/host.cpp | [Host.cpp](../src/Platform/SA/Host.cpp)、[CdStream.cpp](../src/Platform/SA/CdStream.cpp)、[DLCManager.cpp](../src/Platform/SALF/DLCManager.cpp) | 版本检查、独立读盘队列、DLC 资源路径 |
| scm/vm.hpp、runner.hpp | [ScriptImage.cpp](../src/Scripts/ScriptImage.cpp)、[Script.cpp](../src/Scripts/Script.cpp) | CScriptImage 按原任务表取段，CScriptVM 解码，CRunningScript 保存执行状态，CTheScripts 调度 |
| bridge/stage.hpp、mission_ops.inl、world.inl | [ScriptCommands.cpp](../src/Scripts/ScriptCommands.cpp)、[World.h](../src/World/World.h) | CWorld 组合人物、车辆、物件、天气、镜头、出入口和过场。Commands*.cpp 按指令职责拆分 |
| bridge/cinema.hpp、face.hpp | [CutsceneManager.cpp](../src/Cutscenes/CutsceneManager.cpp)、[FacialAnimation.cpp](../src/Animation/FacialAnimation.cpp) | CCutsceneMgr 负责场景、镜头和时间同步，CFacialAnimation 负责面部变形 |
| bridge/radio.hpp、climate.hpp | [Audio.cpp](../src/Audio/Audio.cpp)、[Weather.cpp](../src/Renderer/Weather.cpp) | 电台、语音和 CTimeCycle 天气采样 |
| VCS world rendering | [CustomBuildingRenderer.cpp](../src/Renderer/CustomBuildingRenderer.cpp), [CarFXRenderer.cpp](../src/Renderer/CarFXRenderer.cpp), [shaders](../src/Shader) | [Buildings, vehicles, water, player lighting and map coronas](world-rendering.md) |
| VCS post effects | [PostEffects.cpp](../src/Renderer/PostEffects.cpp), [PostEffects.hlsl](../src/Shader/PostEffects.hlsl) | [GS radiosity, colour, trails and GPU tests](post-effects.md) |
| plugin/setup.hpp、slot_pages.inl | [Frontend.cpp](../src/Frontend/Frontend.cpp)、[SavePages.cpp](../src/Frontend/SavePages.cpp)、[LoadingScreen.cpp](../src/Frontend/LoadingScreen.cpp) | 菜单、CMenuManager 存档页和安装进度，保留 SALF 原生槽位绘制 |
| save.hpp、plugin/save_game.inl | [PcSave.cpp](../src/SaveGame/PcSave.cpp)、[GenericGameStorage.cpp](../src/SaveGame/GenericGameStorage.cpp)、[GameStorage.cpp](../src/SaveGame/GameStorage.cpp) | 文件编解码、存档事务和玩家恢复 |
| install/*.hpp | [Installer.cpp](../src/Installer/Installer.cpp)、[IsoReader.cpp](../src/Installer/IsoReader.cpp)、[Overrides.cpp](../src/Installer/Overrides.cpp) | CGameInstaller 安装、校验和恢复，CISOReader 读取光盘，单独解析覆盖文件 |
| plugin/live.hpp、console.hpp | [DebugMenu.cpp](../src/Debug/DebugMenu.cpp)、[Console.h](../src/Debug/Console.h) | F10 的 Console 与 SCM Opcodes，沿用 imgui-console |
| plugin/*test.hpp、cli.cpp | [游戏内测试](../tests/InGame)、[离线工具](../tools/Build/Scm.cpp) | 场景驱动只在测试参数下运行。单元和集成测试分列 tests/Unit 与 tests/Integration |

原先 37 个项目源码文件整理为 51 个 .cpp 和 50 个 .h。Python 资源工具、部署工具、验证脚本分别在 `tools/Assets`、`tools/Build`、`tools/Validation`，旧命令路径保留兼容入口。`vendor` 延用上游布局。

## 脚本和宿主的边界

1. [VCS 指令](../src/Scripts/ScriptCommands.h)按美版原脚本编号命名。签名和参数读取独立于分发。MAIN.SCM 保留原字节和地址，运行时按任务索引读段。
2. [SA 指令](../src/Platform/SA/ScriptOpcodes.h)使用单独命名空间和枚举类型。[CScriptEngine](../src/Platform/SA/ScriptEngine.h)只接受 SA 枚举，避免把 VCS 数值交给 SA 同号指令。新增指令时核对参数和返回变量，再把处理器挂到对应的 Commands 文件。
3. SA 公用地址和 SALF 存档页偏移分别集中在 [Addresses.h](../src/Platform/SA/Addresses.h) 和 [Offsets.h](../src/Platform/SALF/Offsets.h)。具体调用点校验仍由平台适配器管理。
4. 脚本持有的车辆、行人、物件、标记、球体和火焰按创建者登记。任务重开会分配新编号，嵌套工作线程继承所属任务。回收时只处理当前所有者的句柄。任务段号仍用于追踪和测试，不用于决定是否开放整组处理器。

## First installation of PS2 vehicle assets

The menu's [native installer](../src/Installer/VehicleConverter.cpp) reads the US `PS2/GAME.DTZ`
model directory and retains the 111 vehicle IDs, chassis types and automobile attachment positions
in `.install/source/vehicles.bin`. It checks the base roster before applying mods, matches
`models.tsv` to `vehicles.ide` and checks both IMG directories. Missing car frames are appended
without renumbering existing frames. Replacing an older archive requires the existing backup confirmation.

The [development converter](../tools/Assets/roster.py) still produces the base mesh, texture,
collision and animation pack. It uses the PS2 streams, shared wheels, local compatibility models and
SA definitions. The native core alone cannot generate this entire pack from an empty directory.
The 109 mapped vehicles include 24 compatibility bodies. Two flight models remain unbound.

Run `ninja verify-first-install` to test an isolated copy of the US disc, cancellation, resume,
an empty model cache, the native seat check, repair of stripped frames and reuse without the ISO.
The test requires the development converter and local model inputs. Temporary assets are removed
afterwards. The report is `build/vehicle-audit/first-install.csv`. Use `ninja verify-vehicles`
to check the installed sandbox separately. Neither command tests player input.

## 动作数据实际覆盖范围

`ninja verify-ifp` 会使用配置的 ISO 路径并逐条验证当前沙盒。也可用 `python -B -m tools.Validation.check_ifp --iso "路径"` 选择本机美版镜像。复核只读取现有安装，临时生成文件位于 build 下。此检查用于未覆盖资源的开发副本，玩家主动替换的动作也会报告差异。

| 目标 | 转换与加载路径 | 本机复核 |
|---|---|---|
| `anim/ped.ifp` | [roster.py](../tools/Assets/roster.py) 从 PS2 动画块生成 ANP3，再按同名条目替换。DLCManager 在 VCS 激活时将 SA 的动画文件打开请求指向该文件 | 顺序保持 SA 的 294 个槽位。24 条匹配 ISO 新转换结果，270 条保留原 SA 数据。上下载具、武器动作仍用宿主资源 |
| `models/baxter.img → vcposes.ifp` | [cast.py](../tools/Assets/cast.py) 从 PS2 动画组提取任务所用的 12 条序列，数据表记录组、动作 ID 和标志。[CommandsAudio.cpp](../src/Scripts/CommandsAudio.cpp) 请求并检查动画块，调用 SA 的 BlendAnimation | 复核 12 条记录与 ID 绑定，jaw_test 仅含下颌标签 8 |
| `models/baxter.img → vcoffice.ifp` | [sandbox.py](../tools/Build/sandbox.py) 根据 JERA1 角色缓存和实际 DFF 骨架选轨。CCutsceneMgr 调用 SA 任务播放，并按音频时钟同步时间 | 共 3 个 32 骨骼轨道集，分别为 csplr、csjerry 和 cs_swivchair。角色与道具的场景位姿另外读取，面部仍需 FAC1 权重 |
| `anim/cuts.img` | [CutsceneData.cpp](../src/Cutscenes/CutsceneData.cpp) 读取过场资源，检查镜头、字幕和剪辑名 | JERA1 有 7 个场景对象、8,413 个镜头采样、34 条字幕。此对象数与 SA 播放的骨骼动画条数含义不同 |

移动库共转换 28 条。`jog_maleb`、`skate_skate_idle`、`skate_skate_run`、`skate_skate_sprint` 无同名 SA 槽位，保留在开发缓存中。当前离线安装器仍依赖开发工具生成部分模型和动画。文件和骨骼验证无法证明每条动作的姿态、口型及游戏行为完全还原。

## 审计与实机回归

- 修改前结构以 .hpp 和 .inl 拼接多段脚本、界面和世界实现。当前各头文件独立编译，脚本测试、离线工具和游戏共用同一套 VM 实现。旧代码存于本机 `build/before-ninja-20261227-203356`。
- 初次拆分暴露了存档目录数组退化成指针的长度问题，CFileMgr 的档案路径保留数组长度。存档文件签名和持久变量顺序不变。存档和取消使用 `build/save-regression`，未写玩家槽位。
- 机场对白期间有一次宿主崩溃，位置在 SA 的动画速度提取路径。可淡出的循环动作现在通过 [CAnimBlendAssociation](../src/Animation/AnimBlendAssociation.h) 保留基础动作。随后两次自动任务回归均通过该位置并结算。这是复测结果，尚不能排除偶发问题。
- 任务测试走原版脚本的条件与奖励，测试代码负责跳过开场和辅助移动。[任务报告](../build/mission-test/report.json)记录 JER_A01 的 50 美元奖励和 ARMYH 室内外地面高度。实机存档并读回后取消保存，文件 SHA-256 保持不变。
- [缺失指令](../build/mission-test/unbound.tsv) 分开记录任务段地址和共享例程地址。该轮任务段内有 21 种未完整处理的 opcode，算上共享例程，任务线程涉及 65 种、598 个调用位置。包括 015F 设置人物动作组和 042B 查询人物动作组。转换成功的 IFP 仍依赖相应运行时指令才能正确切组。
- 任务全线程的状态表统计到 52 种 VM、181 种 HOST、142 种 MISSING，同一指令可能因参数不同进入多个分类。部分 HOST 处理为兼容性近似。指令缺失、未知签名和执行异常保持分开显示。
- [控制台报告](../build/console-test/result.json) 记录 F10、两个标签页、12 次命令输入、冻结与实时更新、筛选和导出。匿名 CdStream 队列验证通过。测试没有操作其他游戏进程。

- [办公室预览日志](../build/ninja-office.log) 从第 36 秒开始，在采样 8,412 到达末帧，SA 报告 3 个动作激活，Victor 与 Jerry 各有 6,251 次面部更新。该检查覆盖后半段，未逐帧对照 PS2 实机画面。
- 本次 Ninja 构建及 [测试日志](../build/ninja-final.log) 包括 45 个 Python 测试、C++ 单元测试和已安装核心资源的 101 段验证。原目录的 2,233 个文件均与基线一致。用户目录有 5/6 项与旧基线一致，既有差异为 gta_sa.set，未覆盖或还原。
