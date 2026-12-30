"""Sample the small cache tests under a Windows job memory limit (x64 CPython)."""

import argparse
import csv
import ctypes as ct
from ctypes import wintypes as wt
from datetime import datetime
import json
import os
from pathlib import Path
import subprocess as sp
import sys
import tempfile
import time

if sys.platform != "win32" or ct.sizeof(ct.c_void_p) != 8:
    sys.exit("Requires 64-bit Python on Windows.")
import _winapi
import msvcrt

MiB = 1 << 20
GiB = 1 << 30
k32 = ct.WinDLL("kernel32", use_last_error=True)
k32.CreateJobObjectW.restype = wt.HANDLE
k32.ResumeThread.restype = wt.DWORD


class JobLimits(ct.Structure):
    # JOBOBJECT_EXTENDED_LIMIT_INFORMATION, including the basic and I/O fields.
    _fields_ = [
        ("process_time", ct.c_int64), ("job_time", ct.c_int64), ("flags", wt.DWORD),
        ("min_ws", ct.c_size_t), ("max_ws", ct.c_size_t), ("processes", wt.DWORD),
        ("affinity", ct.c_size_t), ("priority", wt.DWORD), ("scheduling", wt.DWORD),
        ("io", ct.c_uint64 * 6), ("process_limit", ct.c_size_t), ("job_limit", ct.c_size_t),
        ("peak_process", ct.c_size_t), ("peak_job", ct.c_size_t),
    ]


class Performance(ct.Structure):
    _fields_ = [("size", wt.DWORD)] + [
        (name, ct.c_size_t) for name in
        "committed limit peak physical available cache kernel paged nonpaged page_size".split()
    ] + [("handles", wt.DWORD), ("processes", wt.DWORD), ("threads", wt.DWORD)]


class ProcessMemory(ct.Structure):
    _fields_ = [("size", wt.DWORD), ("faults", wt.DWORD)] + [
        (name, ct.c_size_t) for name in
        "peak_ws ws peak_paged paged peak_nonpaged nonpaged pagefile peak_pagefile private".split()
    ]


def check(value):
    if not value:
        raise ct.WinError(ct.get_last_error())
    return value


def headroom(starting=False):
    p = Performance(ct.sizeof(Performance))
    check(k32.K32GetPerformanceInfo(ct.byref(p), p.size))
    free = p.available * p.page_size
    commit = (p.limit - p.committed) * p.page_size
    # Reserve a quarter of installed RAM, bounded for small and large hosts.
    reserve = min(18 * GiB, max(3 * GiB, p.physical * p.page_size // 4))
    if starting and (free < reserve + 4 * GiB or commit < reserve + 5 * GiB):
        raise RuntimeError(f"Insufficient headroom before launch ({free/GiB:.2f} GiB RAM, "
                           f"{commit/GiB:.2f} GiB commit available)")
    return free, commit, reserve


def system_times():
    idle, kernel, user = (ct.c_uint64() for _ in range(3))
    check(k32.GetSystemTimes(ct.byref(idle), ct.byref(kernel), ct.byref(user)))
    return kernel.value + user.value, idle.value


def sample(process, log, cap, timeout):
    start = previous = time.perf_counter()
    last_cpu = peak_ws = peak_private = 0
    minimum_commit = minimum_free = None
    processors = os.cpu_count() or 1
    previous_total, previous_idle = initial_total, initial_idle = system_times()
    writer = csv.writer(log)
    writer.writerow(["local_time", "elapsed_s", "cpu_pct", "working_MiB", "private_MiB",
                     "system_free_MiB", "system_commit_free_MiB", "system_cpu_pct"])
    while True:
        done = _winapi.WaitForSingleObject(process.value, 100) == 0
        now = time.perf_counter()
        elapsed = now - start
        birth, end, kernel, user = (ct.c_uint64() for _ in range(4))
        check(k32.GetProcessTimes(process, ct.byref(birth), ct.byref(end),
                                  ct.byref(kernel), ct.byref(user)))
        cpu = (kernel.value + user.value) / 1e7
        total, idle = system_times()
        if done:
            mean = 100 * (1 - (idle - initial_idle) / (total - initial_total)) if total > initial_total else None
            return dict(exit_code=_winapi.GetExitCodeProcess(process.value), elapsed_s=elapsed,
                        cpu_pct=100 * cpu / processors / elapsed, system_cpu_pct=mean,
                        peak_ws_MiB=peak_ws / MiB,
                        sampled_peak_private_MiB=peak_private / MiB,
                        minimum_system_free_MiB=minimum_free,
                        minimum_system_commit_free_MiB=minimum_commit)
        mem = ProcessMemory(ct.sizeof(ProcessMemory))
        if not k32.K32GetProcessMemoryInfo(process, ct.byref(mem), mem.size):
            if _winapi.WaitForSingleObject(process.value, 0) == 0:
                continue
            raise ct.WinError(ct.get_last_error())
        free, commit, reserve = headroom()
        minimum_free = free / MiB if minimum_free is None else min(minimum_free, free / MiB)
        minimum_commit = commit / MiB if minimum_commit is None else min(minimum_commit, commit / MiB)
        pct = 100 * (cpu - last_cpu) / processors / (now - previous)
        system_pct = 100 * (1 - (idle - previous_idle) / (total - previous_total)) if total > previous_total else None
        writer.writerow([datetime.now().astimezone().isoformat(timespec="milliseconds"),
                         elapsed, pct, mem.ws / MiB, mem.private / MiB, free / MiB, commit / MiB, system_pct])
        log.flush()
        previous, last_cpu = now, cpu
        previous_total, previous_idle = total, idle
        peak_ws = max(peak_ws, mem.peak_ws)
        peak_private = max(peak_private, mem.private)
        if min(free, commit) < reserve:
            raise RuntimeError(f"Stopped below the system reserve of {reserve/GiB:.2f} GiB")
        if mem.private >= 0.9 * cap:
            raise RuntimeError("Stopped at 90% of the process memory limit")
        if elapsed > timeout:
            raise RuntimeError("Benchmark timeout")


def monitor(command, output, cap, timeout):
    headroom(starting=True)
    job = wt.HANDLE(check(k32.CreateJobObjectW(None, None)))
    process = thread = None
    try:
        # PROCESS_MEMORY | JOB_MEMORY | KILL_ON_JOB_CLOSE. Never resume a child
        # until it belongs to this job and the limits have been read back.
        limits = JobLimits(flags=0x100 | 0x200 | 0x2000, process_limit=cap, job_limit=cap)
        info = JobLimits()
        check(k32.SetInformationJobObject(job, 9, ct.byref(limits), ct.sizeof(limits)))
        check(k32.QueryInformationJobObject(job, 9, ct.byref(info), ct.sizeof(info), None))
        if info.flags & limits.flags != limits.flags or (info.job_limit, info.process_limit) != (cap, cap):
            raise RuntimeError("Could not confirm job limits")
        with (output / "test.log").open("xb") as target, open(os.devnull, "rb") as source:
            si = sp.STARTUPINFO()
            si.dwFlags = sp.STARTF_USESTDHANDLES | sp.STARTF_USESHOWWINDOW
            si.wShowWindow = 0
            si.hStdInput = msvcrt.get_osfhandle(source.fileno())
            si.hStdOutput = si.hStdError = msvcrt.get_osfhandle(target.fileno())
            handles = [si.hStdInput, si.hStdOutput]
            for handle in handles:
                os.set_handle_inheritable(handle, True)
            si.lpAttributeList = {"handle_list": handles}
            env = dict(os.environ, TEMP=str(output), TMP=str(output))
            # CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT
            flags = 0x4 | 0x400 | 0x80000 | sp.CREATE_NO_WINDOW | sp.BELOW_NORMAL_PRIORITY_CLASS
            hp, ht, pid, _ = _winapi.CreateProcess(command[0], sp.list2cmdline(command), None,
                                                   None, True, flags, env, str(output), si)
            process, thread = wt.HANDLE(hp), wt.HANDLE(ht)
        check(k32.AssignProcessToJobObject(job, process))
        member = wt.BOOL()
        check(k32.IsProcessInJob(process, job, ct.byref(member)))
        headroom(starting=True)
        with (output / "samples.csv").open("x", newline="", encoding="utf-8") as log:
            if not member.value or k32.ResumeThread(thread) != 1:
                raise RuntimeError("Could not start a limited process")
            result = sample(process, log, cap, timeout)
        check(k32.QueryInformationJobObject(job, 9, ct.byref(info), ct.sizeof(info), None))
        result.update(pid=pid, job_limit_MiB=cap / MiB, job_peak_MiB=info.peak_job / MiB)
        return result
    finally:
        try:
            # The suspended child might not have joined the job if assignment failed.
            if process and _winapi.WaitForSingleObject(process.value, 0) == _winapi.WAIT_TIMEOUT:
                k32.TerminateProcess(process, 184)
                if _winapi.WaitForSingleObject(process.value, 5000) == _winapi.WAIT_TIMEOUT:
                    raise RuntimeError("Timed out waiting for benchmark shutdown")
        finally:
            for handle in (job, thread, process):
                if handle:
                    k32.CloseHandle(handle)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bin", type=Path, help="Directory containing the built benchmark executables")
    parser.add_argument("mode", choices=["cache", "recreate", "single", "pair"], nargs="?", default="cache")
    parser.add_argument("--rounds", type=int, help="1 to 128 cache cycles (default 8)")
    parser.add_argument("--out", type=Path, help="Parent directory for a new run folder (default TEMP)")
    parser.add_argument("--limit-mib", type=int, choices=[512, 768, 896], default=768)
    args = parser.parse_args()
    if args.mode in ("single", "pair"):
        if args.rounds is not None:
            parser.error("--rounds only applies to cache and recreate")
        name = "c2_navigation_bench.exe"
        options = [".", "--resume"] + (["--pair"] if args.mode == "pair" else [])
        timeout = 60
    else:
        rounds = 8 if args.rounds is None else args.rounds
        if not 1 <= rounds <= 128:
            parser.error("--rounds must be between 1 and 128")
        name = "c2_cache_bench.exe"
        options = [str(rounds)] + (["--recreate"] if args.mode == "recreate" else [])
        timeout = 60 + 10 * rounds
    exe = (args.bin / name).resolve()
    if not exe.is_file():
        parser.error(f"Build the test target first. Missing {exe}")
    if args.out is not None and not args.out.is_dir():
        parser.error("--out must be an existing directory")
    prefix = datetime.now().strftime("%Y%m%d-%H%M%S-cache-")
    output = Path(tempfile.mkdtemp(prefix=prefix, dir=args.out)).resolve()
    print(output, flush=True)
    result = dict(mode=args.mode, test=name, arguments=options, job_limit_MiB=args.limit_mib)
    try:
        result.update(monitor([str(exe), *options], output, args.limit_mib * MiB, timeout))
    except (OSError, RuntimeError, KeyboardInterrupt) as exc:
        result.update(error=str(exc) or type(exc).__name__)
    text = json.dumps(result, indent=2)
    (output / "result.json").write_text(text + "\n", encoding="utf-8")
    print(text)
    return 0 if result.get("exit_code") == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
