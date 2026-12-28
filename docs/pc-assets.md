# VCS 单机资源与运行方式

当前加载根目录为 `D:\dev\salf_ext\build\sandbox\update\gtavcs`。`D:\Game\gtasa_clean\update\gtavc` 和本机 20 周年版仅用于对照目录和档案格式。游戏不从这两个参考目录加载 VCS 天气、任务或过场。开发版限定在独立副本内。

## 安装与目录

把美版 SLUS-21590 命名为 `gtavcs.iso` 放在加载根目录。在 SALF 中选择 Vice City Stories。ASI 校验版本、转换核心档案并显示进度。完成后显示新游戏确认界面。安装成功后可以移走镜像，检查失败或修复时再放回。取消保留已完成的暂存文件，再次选择时按文件重新校验。修复覆盖已存在的资源前会要求确认并备份。

| 相对路径 | 数据与加载方式 |
|---|---|
| `data/gta_vcs.dat`、`data/default.dat`、`data/maps` | 原生加载清单、模型和场景定义、室内与入口 |
| `data/main.scm`、`data/script/missions.sha256` | 原版脚本和分段校验。通过原始任务表按需读取 101 个段 |
| `data/timecyc.dat`、`data/weather.dat` | VCS 色表、天气顺序和风力 |
| `models/gta3.img`、`models/gta3.dir` | 人物、车辆、武器和贴图。IMG 保留 SA 的 VER2 内置索引，外部 DIR 供按 VC 扇区格式读取的工具使用 |
| `models/city.img`、`models/baxter.img`、`models/radar.img` | 城市、基地与过场模型、144 张雷达瓦片 |
| `anim/ped.ifp`、`anim/cuts.dir`、`anim/cuts.img` | SA 兼容动作和 VC 格式过场档案。原版含 INTRO，共 49 组 CUT、DAT、IFP |
| `audio/JERA1.wav`、`audio/*.wav`、`audio/streams` | 开场对白、首任务 32 段语音、9 个原版电台流 |
| `text/american.gxt` | 原版文字、字幕和电台名的来源 |
| `txd`、`movies` | 保留目录，目前没有额外安装前端贴图和影片 |
| `.install`、`.mods` | 原始色表备份、安装暂存、宿主索引和骨架适配缓存，以及可重建的 Mod 覆盖档案 |

VCS 的 Mod 通过单机副本中的 Mod Loader 选择。示例路径为 `modloader/MyWeather/gtavcs/data/timecyc.dat`。更改后重新载入 VCS。使用 F10 的 `source timecyc.dat` 查看实际来源。避免直接覆盖基础档案。

## 天气

从 PS2/GAME.DTZ 提取 12,288 字节时间色表，原样保存在 `.install/source/timecyc.bin`。按天气分组生成 192 行、每行 56 列的 PC 文本，保留有符号雾距。`weather.dat` 包含连续 256 个小端 16 位天气 ID 和来自美版程序的 8 个单精度风力系数。转换不改原始文件。

| VCS ID | 天气 |
|---|---|
| 0 | 晴 |
| 1 | 多云 |
| 2 | 雨 |
| 3 | 雾 |
| 4 | 强晴 |
| 5 | 飓风 |
| 6 | 特殊色表，供场景使用 |
| 7 | 极晴 |

VCS 解释器响应强制天气、立即切换、释放、保存、恢复和额外色表指令。每帧按游戏时钟在相邻小时和相邻天气之间插值，将天空、灯光、阴影、云、水、雾和视距等数据传给 SA。雨、粒子和后处理仍由 SA 绘制，不能保证与 PS2 逐像素一致。

## 验收和限制

- `.\run.ps1 -Test -NoLaunch` 检查已安装文件，离线测试需要保留开发者原始镜像和转换缓存。游戏运行不需要这两项。
- `.\run.ps1 -MenuTest -WeatherTest` 从菜单进入，播放完整开场并在交接后测试 8 个天气和两个时段。使用 `python -B tools/check_weather.py` 检查 `build/runtime.log` 中的实际颜色和视距，测试画面位于 `build/sandbox/probe`。
- `.\run.ps1 -MenuTest -MissionTest` 自动跳过开场，辅助移动至任务目标，由原版 SCM 判断是否通过。结束后用 `python -B tools/check_mission.py` 核对任务结算与营房出入。
- ASI 目前负责脚本、GXT、天气、过场档案、雷达、电台和首任务语音。全新空目录还需要 `tools` 的开发转换步骤生成地图、角色、车辆、骨架与面部缓存。仅 JERA1 接上了实际过场播放。车辆物理沿用 SA，未验证全部任务或所有游戏之间的往返切换。
- 测试机原生 D3D9 设备初始化失败时，独立副本可使用本机 `gtasa_carcer_city` 中的 32 位 DXVK 2.6.1。通过 `Start-VCS.cmd` 或 `run.ps1` 启动，脚本仅对该副本的这一版 DXVK 排除发生崩溃的 Bandicam Vulkan 层。系统与其他游戏的录制设置保持原样。
