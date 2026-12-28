# 独立 VCS Mission Pack

本机的 `D:\dev\salf_ext\build\sandbox\SALF-VCS.exe` 是独立 SA + SALF 测试进程。启动脚本检查路径、游戏、SALF 和测试插件。扩展仅在这个路径生效。请勿将测试插件放进日常安装或联机客户端。

## 如何加载

1. `tools/sandbox.py` 建立独立副本与 `userfiles` 档案目录。SA 的 `data\script\main.scm`、`gta.dat`、`default.dat` 和 `peds.ide` 保持原样。SA 和 SALF 二进制版本固定，窗口有独立的单实例标识。
2. `tools/mission_pack.py` 生成 `userfiles\MPACK\MPACK4` 中的 MPACK.DAT、TEXT.GXT 和 SCR.SCM。专用启动器在 SA 新游戏流程选择包 4。原生脚本线程 VCSBOOT 写入 VCS4 标记后结束。扩展检查实际打开的 SCR.SCM、包编号和标记，禁止回退到 SA 主线。这是自动选择的独立入口，未给 SALF 的游戏选择页新增菜单项。
3. 地图从 `update\gtavcs\data\gta_vcs.dat`、独立的角色定义、分区和流式目录加载。共享引擎模型数据按原扇区读取。两个专用索引屏蔽 SA 的流式 IPL、路网、任务脚本和雷达瓦片。没有加载 SA 城市的 IPL。雷达载入从 PS2 提取的 144 个瓦片。路网仍使用空白占位。SA 的区域进度与军事区不应在基地施加通缉。
4. 解释器从提取后保持原样的 data/main.scm 读取 248,547 字节的常驻脚本和 8 字节头。原版 0289 命令触发按段读取。任务 7 从 MAIN.SCM 内偏移 261174 起读 23532 字节。各段独立校验、缓存和寻址。101 个段的离线全扫描与游戏按需加载互相独立。宿主的初始相机和地图入口保留 SALF 既有回调。
5. 进入办公室时，室内模型为 bx6466，外墙模型为 bx1518。办公室只用于过场，所有人物和道具由动作控制。打包时保留 bx6466 的可视边界，省去它的六个室内碰撞盒，避免室外出生点被室内墙体占据。其余地图碰撞逐字节保留。室外地面是 bx1513。

## 诊断

`build\sandbox\host.log` 记录每次进程的装载路径和测试帧，`build\runtime.log` 记录最近一次任务，启动前的副本为 `build\previous.log`。检查 HOST FAIL、FAULT、HALT 和 BLOCKED。若看到 PREVIEW，说明是开发快测，不能用于验收完整任务。可用 `python -B tools/sandbox.py --verify` 对照初始游戏和存档快照。该命令不会还原文件。
