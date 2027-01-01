# SCM Debugger

Press F10 and choose **SCM Debugger**. The header shows the source game, thread number and name. Use the thread menu to inspect the call stack or select another thread. The list follows execution until you select a row or scroll up. **Follow** returns to recent events.

## Investigate a stalled mission

1. Select the mission thread. Check the remaining wait time or last condition. Repeated paths at the end of the visible history fold into one pass. The count applies to that window. A repeated wait can be normal.
2. Click an instruction name. The inspector shows the source opcode and operands. For a comparison, check the raw result, NOT flag and combined condition. For a branch, check its actual destination. `HOST` means a handler accepted the invocation. Its condition can still be false.
3. Inspect the recorded SA calls in order. For example, VCS `0048 CREATE_CAR` and LCS `00A5 CREATE_CAR` can issue SA `00A5`. SA output slots show integer bits. The SA comparison flag is meaningful for conditional commands. Some handlers call native functions without issuing an SA script command.
4. Select a variable to watch its live value or use **Previous write** to inspect its last observed script write. Local labels use the resolved local array slot. The thread and call frame distinguish reused slots. An operand snapshot belongs to the selected event. A watch shows the current value. Direct engine changes and timer increments may have no script writer.
5. Select an entity link or open **More → Elements**. Check the original instruction, ownership changes, validity and recent references. Losing mission ownership does not prove destruction. A missing pool reference establishes invalidity at the time of the check. The debugger cannot infer the cause from that sample alone.

Press T to show the pointer. Hover an SCM summary to see its event number. Click the row or submit `trace 123` with its event number.
The summary keeps the displayed instruction, arguments and SA calls even after the execution ring wraps.
Clicking selects that snapshot while the game continues. Its handle may have been reused and live watches
may already differ. A refreshed row replaces its previous snapshot. A page held open for browsing keeps
its own copy. Once a snapshot expires, a manual trace lookup may only find an entity origin.

## Execution controls

| Control | Effect |
|---|---|
| IP button | Toggle a breakpoint at the original hexadecimal script address. **More → Breakpoints** also accepts a hex address. |
| Pause | Stop at an instruction boundary or at the end of the update if no instruction runs. Keep F10 available while all SCM threads and normal game simulation are paused. |
| Step or F9 while paused | Execute one instruction. A yield stops after the instruction. The next step after a yield follows normal scheduling and can enter another thread. |
| More → Step over or Step out | Run until the same thread returns to the selected stack depth or an earlier breakpoint fires. |
| More → Advance one game frame | Finish pending work and advance to the next game update. The 30 Hz SCM scheduler can run many instructions or none. |
| Continue or F5 | Resume from the same position. Escape also resumes. F10 resumes and closes the window. |
| F6 | Freeze only the SCM Opcodes table. Execution and counters continue. |

A breakpoint stops before the marked instruction executes. The background is a captured frame and may predate the current instruction. Inspect the recorded results to check a step. Fatal SCM errors retain their original stop policy.

## History and export

The session holds the latest 8,192 events across threads. The list shows up to 512 for the selected thread. A selected snapshot, entity history and variable origins can outlast those rows. A title change starts a new session.

Use **More → Record all threads** before reproducing a problem. **Stop recording** closes the TSV file. The header identifies the game, script checksum and build time. Rows contain event and thread numbers, VM time, script addresses, opcode, status, comparison, operands, SA calls and entity events. Operand values preserve raw bits. The file starts at the first instruction recorded after enabling capture. Long recordings can grow quickly.

Look for `VCS-trace-*.tsv` or `LCS-trace-*.tsv` in the runtime log directory, including the active multi-instance profile. F8 still exports the aggregate opcode table.

## Validation

Run `ninja all headers`, `ninja test` and `ninja progress`. The console unit test checks a stopped instruction, a negated comparison, repeated writes, a yield, history rollover and trace export. After installing the sandbox build, run one background check at a time from the project root.

```powershell
python -B -m tools.Validation.background -stories-background-test -stories-probe -stories-multi -stories-menu-test -stories-scm-test -stories-debug -stories-strict -stories-auto
python -B -m tools.Validation.background -stories-background-test -stories-probe -stories-multi -stories-menu-test -stories-scm-test -stories-debug -stories-strict -stories-lcs-install -stories-lcs-story
```

Match the printed PID to the latest `HOST attaching pid=` in the test profile. Check the runtime log for `SCM_TEST PASS` and subsequent simulation ticks. The probe checks the T cursor, a live jump to the displayed event, stable VM and SA clocks across paused draws, one instruction step and a one-frame advance. It cannot certify mission completion. Close only the verified test PID from this run.
