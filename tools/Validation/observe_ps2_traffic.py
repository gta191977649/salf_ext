"""Observe a fresh US VCS boot through PCSX2's read-only PINE commands on Windows."""
import argparse
import collections
import ctypes
from ctypes import wintypes
import json
from pathlib import Path
import shutil
import socket
import struct
import subprocess
import tempfile
import time
import zlib

from tools.Assets.disc import Disc, EXE, EXPECTED, ISO, ROOT, check, sha, u32


OUT = ROOT / "build/traffic-ps2"
GAME_DTZ = "570a7504048e8a0187b04b20fec63fc57c404c74b84e7d3ee19df8daab1a365b"
PCSX2 = Path(r"D:\Game\pcsx2")
GRAPH, THRESHOLDS, PED_GROUPS = 0x487490, 0x487498, 0x488014
CLOCK, SERVICES, WATER = 0x4CD104, 0x48A61C, 0x48A9C0


def stage(source, directory, port, confirm):
    """Use a clean portable instance. Never load an existing profile, card or savestate."""
    executable = directory / "pcsx2-qt.exe"
    for item in [source / executable.name, source / "qt.conf", *source.glob("*.dll")]:
        shutil.copyfile(item, directory / item.name)
    for folder in ("QtPlugins", "resources", "D3D12", "translations"):
        shutil.copytree(source / folder, directory / folder)
    (directory / "bios").mkdir()
    shutil.copyfile(source / "bios/scph39001.bin", directory / "bios/scph39001.bin")
    (directory / "portable.txt").touch()
    (directory / "inis").mkdir()
    bindings = "Cross = Keyboard/K\nUp = Keyboard/U\nStart = Keyboard/J" if confirm else ""
    (directory / "inis/PCSX2.ini").write_text(f"""[UI]
SettingsVersion = 1
SetupWizardIncomplete = false
ConfirmShutdown = false
InhibitScreensaver = false
PauseOnFocusLoss = false

[Filenames]
BIOS = scph39001.bin

[EmuCore]
EnablePINE = true
PINESlot = {port}
EnablePatches = false
EnableCheats = false
EnableWideScreenPatches = false
EnableNoInterlacingPatches = false
EnableDiscordPresence = false
HostFs = false
SaveStateOnShutdown = false

[MemoryCards]
Slot1_Enable = false
Slot2_Enable = false

[Achievements]
Enabled = false

[InputSources]
Keyboard = {str(confirm).lower()}
Mouse = false
SDL = false
DInput = false
XInput = false

[Pad1]
Type = DualShock2
{bindings}

[Hotkeys]
Screenshot = Keyboard/F8

[SPU2/Output]
OutputMuted = true
Backend = Null

[Logging]
EnableFileLogging = true
EnableTimestamps = true
EnableEEConsole = true
EnableControllerLogs = true
""", encoding="ascii")
    return executable


def verify_child(process, executable):
    check(process.poll() is None, f"PCSX2 exited with {process.returncode}")
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    handle = ctypes.c_void_p(int(process._handle))
    name = ctypes.create_unicode_buffer(32768)
    size = ctypes.c_ulong(len(name))
    check(kernel.GetProcessId(handle) == process.pid and
          kernel.QueryFullProcessImageNameW(handle, 0, name, ctypes.byref(size)) and
          Path(name.value).resolve() == executable.resolve(), "PCSX2 child identity mismatch")


def wait_for_pine(process, executable, port):
    # Only connect to a loopback listener owned by this launch.
    query = (f"Get-NetTCPConnection -State Listen -LocalPort {port} -LocalAddress 127.0.0.1 "
             "-ErrorAction SilentlyContinue | Select-Object -ExpandProperty OwningProcess")
    for _ in range(8):
        time.sleep(.5)
        verify_child(process, executable)
        pid = subprocess.run(["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", query],
                             capture_output=True, text=True, timeout=12,
                             creationflags=subprocess.CREATE_NO_WINDOW).stdout.strip()
        if pid:
            check(pid == str(process.pid), "PINE listener belongs to another process")
            verify_child(process, executable)
            return socket.create_connection(("127.0.0.1", port), timeout=4)
    raise TimeoutError("No isolated PINE listener")


def boot_button(process, executable, button):
    """Address the boot prompt in this process only. Never focus a window or use global input."""
    verify_child(process, executable)
    query = f"(Get-Process -Id {process.pid}).Threads.Id"
    threads = subprocess.check_output(["powershell.exe", "-NoProfile", "-NonInteractive",
                                       "-Command", query], creationflags=subprocess.CREATE_NO_WINDOW)
    user = ctypes.WinDLL("user32", use_last_error=True)
    candidates = []

    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def collect(handle, _):
        pid = wintypes.DWORD()
        handle = wintypes.HWND(handle)
        user.GetWindowThreadProcessId(handle, ctypes.byref(pid))
        name, title = ctypes.create_unicode_buffer(256), ctypes.create_unicode_buffer(256)
        if (pid.value == process.pid and user.GetClassNameW(handle, name, len(name)) and
                name.value.startswith("Qt") and user.GetWindowTextW(handle, title, len(title))):
            candidates.append((handle.value, title.value))
        return True

    verify_child(process, executable)
    for tid in threads.split():
        user.EnumThreadWindows(int(tid), collect, 0)
    matches = [handle for handle, title in candidates if "Vice City Stories" in title]
    check(len(matches) == 1, f"Cannot identify isolated render window {candidates!r}")
    target = matches[0]

    def owned(target):
        verify_child(process, executable)
        pid = wintypes.DWORD()
        name = ctypes.create_unicode_buffer(256)
        thread = user.GetWindowThreadProcessId(wintypes.HWND(target), ctypes.byref(pid))
        check(thread and pid.value == process.pid and
              user.GetClassNameW(wintypes.HWND(target), name, len(name)) and name.value.startswith("Qt"),
              "Boot input target is not the isolated Qt instance")
        return thread

    thread = owned(target)
    key = {"Cross": ord("K"), "Up": ord("U"), "Start": ord("J"), "Snapshot": 0x77}[button]
    scan = user.MapVirtualKeyW(key, 0)
    for message, flags in ((0x100, 0), (0x101, 0xC0000000)):
        check(owned(target) == thread, "Test window changed")
        check(user.PostMessageW(wintypes.HWND(target), message, key, 1 | (scan << 16) | flags),
              "Window did not accept boot input")
        if not flags:
            time.sleep(.18)


class Observer:
    """PCSX2 PINE protocol. Use only version, disc identity and EE RAM reads."""
    def __init__(self, connection):
        self.connection = connection

    def receive(self, length):
        result = bytearray()
        while len(result) < length:
            block = self.connection.recv(length - len(result))
            check(block, "PCSX2 closed the connection")
            result.extend(block)
        return bytes(result)

    def query(self, data):
        self.connection.sendall(struct.pack("<I", len(data) + 4) + data)
        size, status = struct.unpack("<IB", self.receive(5))
        check(5 <= size < 1 << 20 and not status, "PINE request failed")
        return self.receive(size - 5)

    def identity(self):
        return {key: self.query(bytes([code]))[4:].rstrip(b"\0").decode("utf-8")
                for key, code in (("version", 8), ("serial", 12), ("crc", 13))}

    def read(self, address, length):
        check(0x100000 <= address and address + length <= 0x2000000, "Outside VCS EE RAM")
        first = address & ~7
        last = (address + length + 7) & ~7
        result = bytearray()
        for begin in range(first, last, 8192):
            end = min(begin + 8192, last)
            part = self.query(b"".join(struct.pack("<BI", 3, pos) for pos in range(begin, end, 8)))
            check(len(part) == end - begin, "Short PINE read")
            result.extend(part)
        return bytes(result[address - first:address - first + length])

    def word(self, address):
        return u32(self.read(address, 4), 0)


def snapshot(observer, game, graph):
    # g3DTZ source/leeds/ResourceImage.cpp defines these root slots. GAME.DTZ
    # stores offsets from the image start. EE RAM holds relocated pointers.
    original = u32(game, 0x20)
    base = graph - original
    source = u32(game, original)
    header = observer.read(graph, 36)
    check(header[12:24] == game[original+12:original+24] and u32(header, 32) == 3177,
          "Wrong graph header")
    check(u32(header, 0) == base + source, "Unexpected node relocation")
    live = observer.read(u32(header, 0), 8387 * 10)
    groups = observer.word(PED_GROUPS)
    tables = {}

    def compare(name, pointer, size, count, stride=None, offset=0):
        src = u32(game, pointer)
        address = observer.word(base + pointer)
        check(address == base + src, f"Unexpected {name} relocation")
        step = stride or size
        length = count * step
        raw = game[src:src + length]
        ram = observer.read(address, length)
        changed = [i for i in range(count) if
                   raw[i*step+offset:i*step+offset+size] != ram[i*step+offset:i*step+offset+size]]
        tables[name] = dict(count=count, address=hex(address), changed_indices=changed)

    compare("lanes", original + 4, 4, 3177)
    compare("lane_indices", original + 8, 2, 6354)
    compare("adjacency", original + 0x7ba0, 2, 17652)
    compare("weights", original + 0x7ba4, 1, 17652)
    compare("vehicle_groups", 0x20 + 8*4, 100, 13)
    compare("vehicle_counts", 0x20 + 9*4, 4, 13)
    compare("ped_groups", 0x20 + 38*4, 64, 71)
    check(hex(groups) == tables["ped_groups"]["address"], "Ped group root mismatch")
    zones = u32(game, 0x20 + 10*4)
    compare("zone_day_night", zones + 16, 4, 168, stride=56, offset=40)
    compare("population", zones + 20, 72, 335)
    records = observer.read(base + u32(game, zones + 20), 335 * 72)
    tables["population"]["sha256"] = sha(records)
    models = u32(game, 0x20 + 7*4)
    ped_models = {}
    for index in range(170):
        model = u32(game, models + index*4)
        if model and game[model + 16] == 7:
            actual = observer.read(base + model + 0x34, 12)
            ped_models[index] = (actual[:4] == game[model+0x34:model+0x38] and
                                 actual[8:] == game[model+0x3c:model+0x40])
    tables["ped_types_and_driver_masks"] = dict(count=len(ped_models),
                                                 changed_indices=[i for i in ped_models if not ped_models[i]])
    limits = dict(pedestrian=observer.word(0x488004), interior=observer.word(0x488008),
                  vehicle=observer.word(0x48a9a8))
    ped_density, vehicle_density = struct.unpack("<ff", observer.read(0x48a67c, 8))
    counts = collections.defaultdict(collections.Counter)
    closure = bytearray()
    changes = []
    for index in range(8387):
        pos = index * 10
        row = game[source + pos:source + pos + 10]
        check(live[pos:pos + 8] == row[:8], f"Node layout mismatch at {index}")
        flags = struct.unpack_from("<H", live, pos + 8)[0]
        old = struct.unpack_from("<H", row, 8)[0]
        category = "pedestrian" if index >= 3079 else ("water" if old & 0x100 else "road")
        counts[category].update(nodes=1, edges=flags & 15, closed=bool(flags & 32),
                                disc_closed=bool(old & 32))
        closure.append(bool(flags & 32))
        if flags != old:
            changes.append([index, old, flags])
    return dict(graph=hex(graph), nodes=hex(u32(header, 0)), counts=counts, changed_flags=changes,
                closures_sha256=sha(closure), live_node_sha256=sha(live), limits=limits, ped_density=ped_density,
                vehicle_density=vehicle_density, tables=tables)


def observe(observer, game, seconds, report, boot):
    # The listener starts before PCSX2 has finished initializing its VM.
    deadline = time.monotonic() + 30
    while u32(observer.query(b"\x0f"), 0) != 0:
        check(time.monotonic() < deadline, "Timed out waiting for the VM to start")
        time.sleep(.25)
    identity = observer.identity()
    check(identity["serial"] == "SLUS-21590" and identity["crc"].lower() == "4f32a11f",
          f"Unexpected disc {identity}")
    report.update(identity)
    print(identity, flush=True)
    start = time.monotonic()
    report["samples"] = []
    report["boot_inputs"] = []
    # With both slots disconnected the US boot prompt defaults to "No".
    buttons = ["Up", "Cross", "Start", "Cross", "Start", "Cross"] if report["confirm_boot"] else []
    next_input = 0
    clock_started = False
    while time.monotonic() - start < seconds:
        elapsed = round(time.monotonic() - start, 3)
        graph = observer.word(GRAPH)
        if 0x100000 <= graph < 0x1FFFFDC and observer.read(graph + 12, 12) == struct.pack("<III", 8387, 3079, 5308):
            clock = observer.word(CLOCK)
            services = observer.read(SERVICES, 1)[0]
            water = observer.read(WATER, 1)[0]
            report["samples"].append(dict(elapsed_s=elapsed, clock=clock, services=services,
                                          water=water, derived_signal_tick=(clock & 0x7fff) >> 1))
            if "initial" not in report and 0x100000 <= observer.word(PED_GROUPS) < 0x2000000:
                report["thresholds"] = list(observer.read(THRESHOLDS, 4))
                report["initial"] = snapshot(observer, game, graph)
                print("Graph loaded", elapsed, report["initial"]["counts"], flush=True)
                next_input = elapsed + 15
            if clock and not clock_started:
                clock_started = True
                print("Clock active", elapsed, clock, flush=True)
            if buttons and not clock_started and next_input and elapsed >= next_input:
                check(observer.identity() == identity, "Disc changed before input")
                boot("Snapshot")
                button = buttons.pop(0)
                boot(button)
                report["boot_inputs"].append(dict(elapsed_s=elapsed, button=button))
                print("Isolated boot prompt", elapsed, button, flush=True)
                next_input = elapsed + (2 if button == "Up" else 12)
        time.sleep(.1)
    check("initial" in report, f"No VCS graph observed, last pointer {hex(graph)}")
    if report["confirm_boot"]:
        boot("Snapshot")
        time.sleep(.5)
    report["final"] = snapshot(observer, game, graph)
    report["clock_advanced"] = len({sample["clock"] for sample in report["samples"]}) > 1
    print("Clock advanced:", report["clock_advanced"])
    check(observer.identity() == identity, "Disc changed during observation")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pcsx2", type=Path, default=PCSX2)
    parser.add_argument("--iso", type=Path, default=ISO)
    parser.add_argument("--seconds", type=int, default=70)
    parser.add_argument("--confirm-boot", action="store_true",
                        help="Send at most three boot buttons only to the verified private PCSX2 window")
    args = parser.parse_args()
    check(1 <= args.seconds <= 600, "Choose 1 to 600 seconds")
    disc = Disc(args.iso)
    compressed = disc.file("PS2/GAME.DTZ")
    check(sha(disc.file("SLUS_215.90")) == EXE and sha(disc.file("MAIN.SCM")) == EXPECTED
          and sha(compressed) == GAME_DTZ, "Expected original SLUS-21590 US v1.00")
    game = zlib.decompress(compressed)
    OUT.mkdir(parents=True, exist_ok=True)
    run = Path(tempfile.mkdtemp(prefix="boot-", dir=OUT))
    print(run, flush=True)
    with socket.socket() as reservation:
        reservation.bind(("127.0.0.1", 0))
        port = reservation.getsockname()[1]
    report = dict(elf_sha256=EXE, main_scm_sha256=EXPECTED, game_dtz_sha256=GAME_DTZ,
                  mode="Isolated portable boot, automatic renderer, no cards, cheats or patches",
                  confirm_boot=args.confirm_boot)
    with tempfile.TemporaryDirectory(dir=run) as folder:
        work = Path(folder)
        executable = stage(args.pcsx2, work, port, args.confirm_boot)
        startup = subprocess.STARTUPINFO()
        startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startup.wShowWindow = subprocess.SW_HIDE
        process = subprocess.Popen([executable, "-portable", "-nogui", "-nofullscreen", "-fastboot",
                                    args.iso.resolve()], cwd=work, startupinfo=startup,
                                   creationflags=subprocess.CREATE_NO_WINDOW)
        report.update(pid=process.pid, executable=str(executable), executable_sha256=sha(executable.read_bytes()))
        try:
            with wait_for_pine(process, executable, port) as connection:
                observe(Observer(connection), game, args.seconds, report,
                        lambda button: boot_button(process, executable, button))
            report["completed"] = True
        finally:
            if process.poll() is None:
                verify_child(process, executable)
                process.terminate()
                process.wait(timeout=15)
            report["exited"] = process.poll() is not None
            for frame in (work / "snaps").glob("*.png"):
                shutil.copyfile(frame, run / frame.name)
            for log in (work / "logs").glob("*.txt"):
                shutil.copyfile(log, run / log.name)
            (run / "observation.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"Captured {len(report['samples'])} clock samples. NPC movement is not assessed.")


if __name__ == "__main__":
    main()
