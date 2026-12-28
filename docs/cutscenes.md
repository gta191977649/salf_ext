# 《Soldier》过场转换与验收

游戏通过 PS2 原版脚本的 `01CB` 读取过场名称。安装程序直接从 `PS2/MOCAPPS2.DIR` 和 `PS2/MOCAPPS2.IMG` 生成 `anim/cuts.dir` 和 `anim/cuts.img`。运行时从 CUT 获取原点与字幕时间，从 DAT 采样镜头，并按 IFP 校验动画名称。SA 播放的适配骨架动作仍由 `vcoffice.ifp` 提供。人物轨迹和面部数据在 `.install/retarget/jera1`。下述开发工具生成的 `camera.bin` 和 `cues.tsv` 用于独立比对。详见[运行目录](pc-assets.md)。

在工程根目录运行以下命令。工具以只读方式打开美版 SLUS-21590 的本地镜像。输出目录为 `build/cinematics/jera1/`。该目录含从游戏转换的数据，只供本地测试，不应加入源码包。

```powershell
python -B tools/player_assets.py --player-only
python -B tools/cutscenes.py --iso "D:\ps2_game\Grand Theft Auto - Vice City Stories (USA).iso"
python -B -m unittest discover -s tests -p test_cutscenes.py -v
```

若 `build/player/vcsconv.exe` 已生成，可跳过第一条。第二条指定的 ISO 路径也是默认值。转换工具读取 `tools/disc.py` 的 ISO 接口和 SCM 任务表，使用本机 Python、NumPy、FFmpeg、`D:\dev\MTA-VCS\tools` 及该项目的 `street.img` 作为 SA 骨骼层级参考。可用 `--converter`、`--ffmpeg` 和 `--mta-tools` 更换位置。不会调用 MTA 客户端或修改 MTA 项目。

11 个镜像成员在传给原生模型转换器前均按 SHA-256 校验。首次运行生成缓存。再次运行比对镜像成员、脚本、工具与输出文件的摘要，只有匹配时才复用缓存。`--force` 会重新转换。缓存记录最后写入 `manifest.json`。

## 三段镜头的来源

| 区段 | 来源 | 运行时应做的事 |
|---|---|---|
| 军车与基地 | 第 7 个索引的任务段，开始于 `MAIN.SCM` 文件偏移 261174 | 按脚本执行 11 组固定机位与瞄准命令，处理插值、等待和车辆事件。 |
| 办公室 | `JERA1.CUT`、`JERA1.CAM`、`JERA1.ANIM` 及对应对白 | 任务调用共享例程请求过场，镜头、演员、语音和字幕使用同一时间轴。 |
| 室外对话 | 同一任务的另外 2 组镜头与 4 条对白 | 由脚本触发对白、移动和转向，播放结束后继续执行任务。 |

`script-cameras.json` 是从镜像的第 7 号任务段提取的静态索引。`missionOffset` 相对该任务起始点，`fileOffset` 是 SCM 文件偏移。以 `00B9` 和 `00BA` 配对定位，`02B4` 提供插值时间。索引中的相邻行不代表固定间隔。游戏运行时仍需按原始控制流处理等待和分支。

本版 `MAIN.SCM` 内含任务文本键 `JER_A1` 和过场键 `JERA1`。不要假定运行中的脚本名称等于文本键。`INTRO.CAM` 的轨迹靠近原点，对应测试模型 `cstester`。未发现它用于基地开场的证据。工具没有把启动影片或这个镜头文件当成《Soldier》的车队镜头。此处的路径判读来自静态分析，不能代替实机执行记录。

## 播放接口

- `camera.bin` 的小端头为 `<4sIff`，依次是 `CAM1`、8413 个样本、每秒 60 帧和 140.200012 秒。每帧为 `<8f`，依次是相机位置 XYZ、目标位置 XYZ、滚转角和视场角（度）。位置均已加场景原点。第零帧和最后一帧分别对应开始和结束。需要精确插值时，`scene.json` 还保留原始四条曲线及其切线控制点。
- `dialogue.wav` 是镜像中办公室双声道流转换得到的 32 kHz PCM16，长度 140.224 秒。末尾比轨迹多约 24 毫秒。用镜头更新状态判断剧情结束。`cues.tsv` 为 UTF-8 无表头，34 行由制表符分隔，字段依次为开始毫秒、结束毫秒、字幕键和文本。
- `scene.json` 的 `actors.bindings` 对应 `models/` 中同名 DFF、TXD 和类型文件。两个角色和可动转椅使用骨骼层级，其他四个道具使用刚体方式。`actors.ifp` 是 ANP3 动画包，局部姿态按每秒 60 帧采样。兼容参考转换器的动画包含填充轨道，应用时按模型骨骼标签映射。
- `faces/csjerry.bin` 和 `faces/csplr.bin` 是从原生 PS2 模型、蒙皮和 ANIM 轨道计算的 FAC1 数据。每名演员有 22 条面部轨道和 306 个受影响顶点，共 8,413 个 60 Hz 采样。每个采样的顶点记录由三个 16 位位置偏移和三个 16 位法线分量构成。偏移单位为 1/262144 米。载入前校验文件头、顶点顺序、模型编号和静止位置。
- `tools/facial.py` 还原原始层级，包括嘴角子骨骼。先在头部绑定空间计算各骨骼的蒙皮位移，在颈部交界处求解身体与头部的混合旋转。实际打入 IMG 的 `faces/*.dff` 将原有面部权重并到头骨，避免二次施加下颌动画。`src/Animation/FacialAnimation.cpp` 按当前对白采样写入两名演员各自的网格。身体仍由 SA 的 32 节点骨架驱动。仅 JERA1 的两名室内演员使用这一机制。
- 参考检查在 16 个采样点比较编码后的位置和 PS2 完整骨骼蒙皮结果，接受的误差上限为 0.005 毫米。它只验证顶点转换。游戏自身渲染帧请用 `-Probe` 或 `-OfficeAt 36` 复核。
- `roots.bin` 以 `CSM1` 和小端 `u16` 轨道数开头。每条轨道依次含带零终止符的 ASCII 名称、`<HHHB`（通道数 1、根节点标签 0、键数、步幅 16）与 `<H7e` 键。每个键含每秒 120 帧的时间戳、半精度四元数 XYZW 和局部位置 XYZ。角色根节点的朝向已经由 IFP 处理，刚体使用根轨迹的旋转。所有根轨迹位置都需加一次 `scene.json` 中的 `offset`。较短的道具动画应保持尾帧。
- `exterior/bindings.json` 是脚本分支 40–43 的语音关联，含发言角色全局变量、字幕键、文本和时长。四个 WAV 直接从 `M_LOOKUP.BIN` 和 `SFX67_PS.SDT/RAW` 解码，为 12 kHz 单声道 PCM16。播放时间由任务调度。

## 验证边界

实际转换对照了 7 个绑定、60 条姿态轨道和 3039 个蒙皮顶点，核对了镜头曲线、根轨迹、音频长度和字幕时间。转换过程参考本机 `import_cutscene.py`、`import_cutscene_actors.py`、`check_cutscene_native.py` 与 `playback_c.lua`。测试含 4 项合成数据检查和 4 项缓存检查，缺少缓存时后 4 项会明确跳过。

这些检查验证数据与转换，不证明 SA 已渲染角色或正确播放对白。场景摆放、追踪实际脚本分支、同步播放、过场退出和输入恢复都需要在独立测试宿主内另验。
