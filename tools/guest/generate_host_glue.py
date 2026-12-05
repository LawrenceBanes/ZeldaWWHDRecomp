#!/usr/bin/env python3
"""Generate the iOS host's game-function trampolines and numeric hook registry.

The input funcs.h is the game-free stubgen header distributed with the Apple runtime kit. It contains
names and addresses only; no translated game implementation is copied into the host build.
"""
import argparse
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/recomp"))
import builds

FUNC = re.compile(r"\bf_(?P<addr>[0-9A-Fa-f]{8})(?P<orig>_orig)?\s*\(")


def generate(funcs_header: pathlib.Path, output: pathlib.Path):
    declarations = funcs_header.read_text()
    functions = {(int(m.group("addr"), 16), bool(m.group("orig"))) for m in FUNC.finditer(declarations)}
    hooks, sites = set(), set()
    # The runtime is a single binary while the module may identify USA, EU or JP. Keep the union
    # of their canonical event names; absent port callbacks stay null and fail explicitly at dispatch.
    for build in builds.all_builds():
        entries, _ = builds.read_hooks(builds.hook_files(), build)
        for site, canonical, _, _ in entries:
            (sites if site else hooks).add(canonical)
    hooks = sorted(hooks)
    sites = sorted(sites)
    hook_set = set(hooks)
    output.mkdir(parents=True, exist_ok=True)
    with (output / "game_module_host_glue.cpp").open("w") as f:
        f.write('#include "game_module_host.h"\nextern "C" {\n#include "funcs.h"\n}\n\n')
        for address, original in sorted(functions):
            suffix = "_orig" if original else ""
            if original and address not in hook_set:
                raise SystemExit("funcs.h declares original body for non-hook %08X" % address)
            f.write('extern "C" void f_%08X%s(Cpu* c) { wwhd_game_module_call(c, 0x%08Xu, %s); }\n' %
                    (address, suffix, address, "1" if original else "0"))
    with (output / "game_module_host_events.cpp").open("w") as f:
        f.write('#include "game_module_host.h"\n\n')
        f.write('extern "C" {\n')
        for address in hooks:
            f.write('void hook_%08X(Cpu*) __attribute__((weak));\n' % address)
        for address in sites:
            f.write('void site_%08X(Cpu*) __attribute__((weak));\n' % address)
        f.write('}\n')
        f.write('static const WWHDModuleEvent events[] = {\n')
        for address in hooks:
            f.write('    {WWHD_GAME_EVENT_HOOK, 0x%08Xu, hook_%08X},\n' % (address, address))
        for address in sites:
            f.write('    {WWHD_GAME_EVENT_SITE, 0x%08Xu, site_%08X},\n' % (address, address))
        f.write('};\n')
        f.write('const WWHDModuleEvent* wwhd_game_module_events(unsigned* count) {\n')
        f.write('    if (count) *count = sizeof(events) / sizeof(events[0]);\n    return events;\n}\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--funcs", required=True, type=pathlib.Path)
    parser.add_argument("--output", required=True, type=pathlib.Path)
    args = parser.parse_args()
    generate(args.funcs, args.output)


if __name__ == "__main__":
    main()
