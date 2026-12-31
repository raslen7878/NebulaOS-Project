#!/usr/bin/env python3
"""Boots NebulaOS in QEMU, types shell commands and checks the serial log.

Uses a fresh copy of the boot disk every time, so no real data is touched.
"""
import gzip, os, shutil, subprocess, sys, tempfile, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
KERNEL = os.path.join(ROOT, "build", "nebula.elf")
IMAGE = os.path.join(ROOT, "iso", "boot", "nebula-disk.img.gz")
KEYS = {" ": "spc", "/": "slash", ".": "dot", "-": "minus"}
failed = []


def check(name, ok):
    print(("  ok    " if ok else "  FAIL  ") + name, flush=True)
    if not ok:
        failed.append(name)


class VM:
    boots = 0

    def __init__(self, disk, log, extra=()):
        VM.boots += 1
        log = log.replace(".log", f"-boot{VM.boots}.log")
        self.log = log
        open(log, "w").close()
        self.p = subprocess.Popen(
            ["qemu-system-i386", "-kernel", KERNEL,
             "-drive", f"file={disk},format=raw,if=ide",
             "-display", "none", "-serial", f"file:{log}",
             "-monitor", "stdio", *extra],
            stdin=subprocess.PIPE, stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL, text=True)

    def read(self):
        with open(self.log, errors="replace") as f:
            return f.read()

    def wait(self, text, seconds=60):
        end = time.time() + seconds
        while time.time() < end and self.p.poll() is None:
            if text in self.read():
                return True
            time.sleep(0.5)
        return text in self.read()

    def show(self, tag):
        """Print what a test program itself reported."""
        lines = [l for l in self.read().splitlines() if l.startswith(tag)]
        bad = [l for l in lines if "FAIL" in l or "done" in l]
        for line in bad or [f"{tag} no output, see {self.log}"]:
            print("        " + line)

    def type(self, command):
        for ch in command + "\n":
            key = "ret" if ch == "\n" else KEYS.get(ch, ch)
            self.p.stdin.write(f"sendkey {key}\n")
            self.p.stdin.flush()
            time.sleep(0.15)

    def stop(self):
        if self.p.poll() is None:
            self.p.kill()
        self.p.wait()


def boot(disk, log, extra=()):
    vm = VM(disk, log, extra)
    up = vm.wait("shell initialized")
    time.sleep(3)                       # let the desktop take the keyboard
    return vm, up


def main():
    for path in (KERNEL, IMAGE):
        if not os.path.exists(path):
            sys.exit(f"missing {path}: run 'make' and tools/make_boot_disk.sh")
    tmp = tempfile.mkdtemp()
    disk, log = os.path.join(tmp, "disk.img"), os.path.join(tmp, "serial.log")
    with gzip.open(IMAGE) as src, open(disk, "wb") as dst:
        shutil.copyfileobj(src, dst)
    vm = None
    try:
        print("boot 1: file system")
        vm, up = boot(disk, log)
        check("boots to the shell", up)
        vm.type("fstest")
        ok = vm.wait("fstest: done, 0 failed")
        check("fstest: 0 failed", ok)
        if not ok:
            vm.show("fstest:")
        vm.stop()

        print("boot 2: persistence, then a deliberate panic")
        vm, up = boot(disk, log)
        check("boots again", up)
        vm.type("fstest")
        vm.wait("fstest: done")
        check("file survived the reboot", "ok   PERSISTED" in vm.read())
        check("fstest: 0 failed", "fstest: done, 0 failed" in vm.read())
        if "fstest: done, 0 failed" not in vm.read():
            vm.show("fstest:")
        vm.type("crashtest")
        check("panic screen reached", vm.wait("SYSTEM HALTED"))
        check("crash log written", vm.wait("[crashlog] saved"))
        vm.stop()

        print("boot 3: crash log, audio and NVMe")
        nvme = os.path.join(tmp, "nvme.img")
        with open(nvme, "wb") as f:
            f.truncate(64 << 20)
        vm, up = boot(disk, log, ["-device", "intel-hda", "-device", "hda-duplex",
                                  "-drive", f"file={nvme},format=raw,if=none,id=n",
                                  "-device", "nvme,drive=n,serial=x"])
        check("boots", up)
        check("audio driver matched", "[match] hda: ok" in vm.read())
        check("NVMe driver matched", "[match] nvme: ok" in vm.read())
        vm.type("crashlog")
        check("previous panic is shown", vm.wait("CRASHTEST: REQUESTED", 20))
    finally:
        if vm:
            vm.stop()
    if failed:
        print(f"\n{len(failed)} FAILED, serial logs kept in {tmp}")
        return 1
    shutil.rmtree(tmp)
    print("\nall tests passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
