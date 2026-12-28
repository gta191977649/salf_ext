# VCS 手动存档

双击 `Start-VCS.cmd`，选择 Vice City Stories。完成首个任务 Soldier 后，步行走到兵营房间内的磁盘图标。上下选择槽位，回车进入确认页，再选 Yes。取消确认会退回列表，在列表按 Esc 可继续游戏。成功写入才推进六小时。

Load Game and Delete Game show four indicators in SALF order (SA, III, VC, VCS). Click the fourth dot to open Vice City Stories, or use Left from SA, Right from VC, or Tab. During VCS play the list opens on VCS. Move the cursor over a slot and click to enter confirmation. Press and release over the same choice to confirm. Right-click or press Esc to cancel. The VCS save list retains the native layout and its eight manual slots. The fourth indicator is a display choice only. SALF storage still receives IDs 0 through 2.

## 文件与兼容性

- 普通启动使用测试副本的 `build\sandbox\userfiles\GTAVCSsf1.b` 至 `GTAVCSsf8.b`。SA、III、VC 继续使用各自的文件名。备份时复制 VCS 的八个槽位中已有的文件即可。
- 这是当前扩展的美版 PS2 脚本存档格式，未实现 PS2 记忆卡导入、原版 SA 存档导入或自动存档。保留 SALF 原生页面的 Autosave 行。
- 写入先在同目录生成临时文件，刷新后回读校验，再替换目标文件。拒绝覆盖或删除校验失败的文件、硬链接和重解析点。若提示坏档，请先备份该文件再移出槽位目录。
- 依赖测试副本已验证的 SALF 1.0.0 和 `SavePages = 1`。列表、日期、光标、确认和结果页面由原生菜单绘制。扩展在绘制期间提供独立的槽位状态、任务名和日期，结束时恢复原缓冲区。

## 脚本与引擎

| 位置 | 实现和核对方式 |
| --- | --- |
| `src/Scripts/CommandsWorld.cpp` | 按模型名 PICKUPSAVE 处理 013F、0140、0141。原版 SAFEHOU 发出 0260，0261 等待保存或取消。 |
| `src/SaveGame/PcSave.cpp` | 按 MAIN.SCM 第二段表中的偏移读写本版 1,092 个持久变量。文件记录脚本摘要、玩家数据和校验值。 |
| `src/Core/Game.cpp` | 在 MAIN 首次执行前恢复变量，由原脚本选择 INITSAV。脚本重建线程和对象，存档中不使用宿主对象指针。 |
| `src/SaveGame/GameStorage.cpp` | 在脚本交回控制后恢复玩家、武器、进度统计、时间、天气、室内空间和出入口。 |
| `src/Frontend/SavePages.cpp` | SALF 原生读档、删档、保存页分别为 9、10、16。VCS 在自己的处理器中确认文件操作，避免把额外的游戏编号交给 SA 存档路径。 |

## 开发验证

运行 `.\run.ps1 -Test -NoLaunch` 做格式、八槽隔离和回归测试。实机脚本使用 `.\run.ps1 -SaveTest 模式`，按下表依次运行。每次关闭上一局测试窗口后再启动下一局。测试只使用 `build\save-regression\GTAVCSsf8.b`，请勿把玩家档案放在这个目录。

| 模式 | 核对项 |
| --- | --- |
| `store` | 从新游戏由原脚本完成 Soldier，自动走近磁盘，选择第八槽并确认。测试脚本缩短行程。 |
| `resume-cycle` | 从菜单读档，在游戏中改变装备和天气，再走到磁盘确认覆盖。 |
| `resume-cancel` | 重新读档，核对玩家状态，打开保存页后取消，检查文件摘要不变，走出兵营。 |
| `delete` | 从原生删除页确认删除第八槽，检查测试文件消失。 |

每次实机测试后、下一次启动前运行 `python -B tools/check_saves.py 模式` 核对菜单和脚本日志。若需检查取消时档案完全不变，先将测试槽位复制到 `build/before-cancel.b`，再启动 `resume-cancel`，完成后运行 `python -B tools/check_saves.py resume-cancel --before build/before-cancel.b`。

`build/runtime.log` 记录 SAVE、CONTROL、ENEX 和 GROUND 事件。菜单事件见 `build/sandbox/host.log` 的 SLOTS 行。当前实机验证范围为首个任务后的兵营存档点。
