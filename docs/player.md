# Victor 与巴克斯特堡资源

在 `D:\dev\salf_ext` 运行以下命令。工具只读打开本机美版 PS2 镜像，输出到 `build/player/`。这些文件含本地游戏数据，只用于该用户的本机测试。

```powershell
python -B tools/player_assets.py --iso "D:\ps2_game\Grand Theft Auto - Vice City Stories (USA).iso"
python -B -m unittest discover -s tests -p "test_player*.py" -v
```

本机已在 Python 3.14.4、Pillow 11.3 和 LLVM-MinGW i686 环境下运行。默认读取 `D:\dev\MTA-VCS\tools` 的行人处理器和 `D:\dev\mta_map_tools` 的 PS2 区域转换库。可用 `--dev-root` 改变两个源码目录的共同父目录。首次运行从本机 librw 和 librwgta 源码编译 D3D9 版 `vcsconv.exe`，可用 `--compiler` 指向 i686-w64-mingw32-clang++.exe。修改原生转换器源码后使用 `--rebuild-converter`。

## 输入、缓存和实测结果

- `tools/disc.py` 的只读接口定位 `MAIN.SCM`、`PS2/GAME.DTZ`、`GTA3PS2.IMG`、`MAINLA.LVZ`、`MAINLA.IMG`。每个文件先比对完整 SHA-256。脚本从原任务表读取 `INITPLA`，定位 `CREATE_PLAYER` 参数来确定区域中心，仅用于资源选取和碰撞检测。执行任务和创建角色仍由插件负责。
- 本机镜像的第 4 号任务文件偏移 260875 处给出坐标 `(-1709.46948, -306.71759, 14.86540)`，玩家写入全局变量 677。流式资源表指向公共库第 23 扇区的 `plr` 模型及第 0 扇区的纹理，均来自当前 ISO。
- `player.json` 记录源摘要、位置、资源索引、转换数量和输出摘要。重复运行会检查镜像、Python 转换工具、原生转换器、参数、可用 ID 以及输出文件。重复转换得到相同的 DFF、TXD、IFP 和地图摘要。使用 `--force` 重新生成。
- `--player-only` 只处理角色与动作，使用单独的 `player-only.json`，适合先准备过场工具。完整地形测试需先运行默认转换。

## 游戏接入

| 文件 | 内容 |
|---|---|
| victor.dff、victor.txd | 军装行人模型。32 个 SA 骨骼节点，1149 个顶点全部带有合法蒙皮权重，8 张 D3D9 纹理。应使用行人模型加载方式，不能直接替换 CJ 的分件服装文件。 |
| vcsvic.ifp | ANP3 动画块 `vcsvic`。源自动作组 30，包括 `ped_idle_stance`、`ped_walk_player`、`ped_run_player` 和 `ped_sprint_civi`。 |
| baxter.img | SA VER2 格式。默认含 81 个 DFF、2 个 TXD 及 `bxbase.col`。碰撞库内有 8441 个三角形和 277 个盒子。 |
| baxter.ide、baxter.ipl | 103 个地图摆放。默认从 19000 开始分配并跳过本机 SA 已声明的模型号。导出前扫描 `--sa` 下 data 目录的 IDE。 |
| baxter.json | PS2 模型号、实体号、SA 模型号、位置、IPL 四元数、室内号、出生地面射线结果。 |
| baxter.col | IMG 内 `bxbase.col` 的无填充副本，用于离线验证。运行时只加载一次。 |

地图包只供隔离测试副本引用。分别在其数据清单的 IMG、IDE、IPL 区段加入相应文件，确保对象定义先于放置记录生效。清单中模型号仅避开已扫描的 IDE，若还有其他运行时插件分配相同 ID，可通过 `--first-id` 更改起点。工具不会修改任何游戏目录。

地面区域以脚本角色初始位置为中心，默认半径 320 米。PS2 渲染网格和碰撞体的原点可能不同，模型选择同时检查两个范围。原位置缺少高精度外景网格的区域、过场车队、动态对象和整座城市均需另行处理。独立测试场景还须避免 SA 原生地图与 VCS 场景重叠。默认保持原坐标，若用 `--z-offset` 生成高空测试区域，游戏端须对玩家、镜头和道具施加相同偏移。

办公室采用 MAINLA 的场景替换记录 702504715，将源实体 5793 的室外 1518 和室内 6466 分别导出到测试副本的区域 0 和 2。这个区域编号是插件约定。游戏端须在镜头进入办公室时切换区域，回到室外时还原。办公室模型使用 6 个原生碰撞盒。

## 验证边界

八项离线测试检查了原始出生点、输出摘要、骨架与蒙皮、动画轨道时序、地图文件相互引用、四元数、损坏数据和地面。测试对生成的 COL3 进行世界坐标射线检测，出生地、办公室门外及车队路段的六个采样点均有向上地面。出生点地面高度为 13.58536，低于脚本位置约 1.28。离线通过只能证明文件结构和局部地面覆盖，游戏端仍需确认实际加载、光照、碰撞、移动和镜头切换。
