#!/usr/bin/env python3
"""Build link-only stub dylibs for iPhone OS from the undefined symbols of
the given objects (no iPhone SDK needed). Each stub has the real library's
install name; dyld binds to the real library on the device."""
import os, subprocess, sys

NM = os.environ.get('NM', 'arm-apple-darwin11-nm')
LD = os.environ.get('LD64', 'arm-apple-darwin11-ld')
INT = os.environ.get('INSTALL_NAME_TOOL', 'arm-apple-darwin11-install_name_tool')
CLANG = os.environ.get('CLANG', 'clang')
DATA = {'_mach_task_self_', '___stderrp', '___stdoutp'}
LIBS = {
    'libobjc': '/usr/lib/libobjc.A.dylib',
    'UIKit': '/System/Library/Frameworks/UIKit.framework/UIKit',
    'Foundation': '/System/Library/Frameworks/Foundation.framework/Foundation',
    'CoreGraphics': '/System/Library/Frameworks/CoreGraphics.framework/CoreGraphics',
    'libSystem': '/usr/lib/libSystem.B.dylib',
}

def lib_for(sym):
    s = sym[1:]
    if s.startswith(('objc_', 'sel_', 'class_', 'object_', 'method_', 'ivar_', 'protocol_')): return 'libobjc'
    if s.startswith('UI'): return 'UIKit'
    if s.startswith('NS'): return 'Foundation'
    if s.startswith('CG'): return 'CoreGraphics'
    return 'libSystem'

def main():
    out, objs = sys.argv[1], sys.argv[2:]
    os.makedirs(out, exist_ok=True)
    syms = set()
    for o in objs:
        for line in subprocess.check_output([NM, '-u', o], text=True).split():
            syms.add(line.strip())
    syms.discard('dyld_stub_binder')
    groups = {k: [] for k in LIBS}
    for s in sorted(syms):
        groups[lib_for(s)].append(s)
    groups['libSystem'].append('_dyld_stub_binder_')  # placeholder, replaced below
    order = ['libSystem'] + [k for k in LIBS if k != 'libSystem']
    for name in order:
        src = os.path.join(out, name + '.c')
        with open(src, 'w') as f:
            if name == 'libSystem':
                f.write('void stub_binder(void) __asm__("dyld_stub_binder"); void stub_binder(void) {}\n')
            for s in groups[name]:
                if s == '_dyld_stub_binder_': continue
                c = s[1:]
                if s in DATA: f.write(f'int {c}_v __asm__("{s}") = 0;\n')
                else: f.write(f'void {c}_f(void) __asm__("{s}"); void {c}_f(void) {{}}\n')
        obj = src[:-2] + '.o'
        subprocess.check_call([CLANG, '-target', 'armv6-apple-ios3.1', '-O1', '-c', src, '-o', obj])
        dylib = os.path.join(out, name + '.dylib')
        args = [LD, '-arch', 'armv6', '-dylib', '-iphoneos_version_min', '3.1', obj, '-o', dylib]
        if name == 'libSystem':
            args[6:6] = ['-install_name', '/usr/lib/system/libsystem_kernel.dylib']
            subprocess.check_call(args)
            subprocess.check_call([INT, '-id', LIBS[name], dylib])
        else:
            args[6:6] = ['-install_name', LIBS[name], os.path.join(out, 'libSystem.dylib')]
            subprocess.check_call(args)
        print(f'  stub {name}: {len(groups[name])} symbols')

main()
