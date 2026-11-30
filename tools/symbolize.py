"""Resolve a dfm-crash-1 report with its matching local PDB. No symbol server."""
import argparse
import ctypes as C
from ctypes import wintypes as W
from pathlib import Path
import re
import struct


def pdb_identity(path):
    data = path.read_bytes()
    if data[:32] != b'Microsoft C/C++ MSF 7.00\r\n\x1aDS\0\0\0':
        raise ValueError('Expected an MSF 7 PDB')
    block, _, blocks, size, _, block_map = struct.unpack_from('<6I', data, 32)
    if block < 512 or block > 65536 or blocks * block > len(data) or size > len(data):
        raise ValueError('Malformed PDB directory')
    count = (size + block - 1) // block
    pages = struct.unpack_from(f'<{count}I', data, block_map * block)
    directory = b''.join(data[p * block:(p + 1) * block] for p in pages)[:size]
    streams, = struct.unpack_from('<I', directory)
    if streams < 2 or streams > len(directory) // 4 - 1:
        raise ValueError('Malformed PDB streams')
    sizes = struct.unpack_from(f'<{streams}I', directory, 4)
    offset = 4 + streams * 4
    for i, size in enumerate(sizes[:2]):
        count = 0 if size == 0xffffffff else (size + block - 1) // block
        pages = struct.unpack_from(f'<{count}I', directory, offset)
        offset += count * 4
        if i == 1:
            info = b''.join(data[p * block:(p + 1) * block] for p in pages)[:size]
            _, _, age = struct.unpack_from('<III', info)
            return info[12:28].hex().upper(), age


class Symbol(C.Structure):
    _fields_ = [('size', W.ULONG), ('type', W.ULONG), ('reserved', C.c_ulonglong * 2),
                ('index', W.ULONG), ('length', W.ULONG), ('base', C.c_ulonglong), ('flags', W.ULONG),
                ('value', C.c_ulonglong), ('address', C.c_ulonglong), ('register', W.ULONG),
                ('scope', W.ULONG), ('tag', W.ULONG), ('name_len', W.ULONG), ('max_name', W.ULONG), ('name', C.c_char * 1)]


class Line(C.Structure):
    _fields_ = [('size', W.DWORD), ('key', C.c_void_p), ('line', W.DWORD), ('file', C.c_char_p), ('address', C.c_ulonglong)]


def symbolize(report, pdb):
    if report.stat().st_size > 8192:
        raise ValueError('Report too large')
    text = report.read_text(encoding='ascii')
    fields = dict(line.split('=', 1) for line in text.splitlines() if '=' in line)
    guid, age = pdb_identity(pdb)
    if fields.get('format') != 'dfm-crash-1' or fields.get('pdb_guid', '').upper() != guid or int(fields['pdb_age']) != age:
        raise ValueError('PDB GUID/Age does not match the report')
    print(f'PDB match: {guid}, age {age}')
    dbg = C.WinDLL('dbghelp.dll', use_last_error=True)
    handle = W.HANDLE(0xDF01)
    dbg.SymSetOptions.argtypes = [W.DWORD]
    # Lines, no environment paths, no prompts, no symsrv auto-detection, exact symbols.
    dbg.SymSetOptions(0x10 | 0x1000 | 0x80000 | 0x2000000 | 0x400 | 0x200)
    dbg.SymInitializeW.argtypes = [W.HANDLE, W.LPCWSTR, W.BOOL]
    dbg.SymLoadModuleExW.argtypes = [W.HANDLE, W.HANDLE, W.LPCWSTR, W.LPCWSTR, C.c_ulonglong, W.DWORD, C.c_void_p, W.DWORD]
    dbg.SymLoadModuleExW.restype = C.c_ulonglong
    dbg.SymFromAddr.argtypes = [W.HANDLE, C.c_ulonglong, C.POINTER(C.c_ulonglong), C.POINTER(Symbol)]
    dbg.SymGetLineFromAddr64.argtypes = [W.HANDLE, C.c_ulonglong, C.POINTER(W.DWORD), C.POINTER(Line)]
    dbg.SymCleanup.argtypes = [W.HANDLE]
    if not dbg.SymInitializeW(handle, str(pdb.parent), False):
        raise C.WinError(C.get_last_error())
    try:
        base = dbg.SymLoadModuleExW(handle, None, str(pdb), 'dio-file-manager.exe', 0x10000000, int(fields['image_size']), None, 0)
        if not base:
            raise C.WinError(C.get_last_error())
        for label, entries in [('fault_ip', fields['fault_ip']), ('frame', fields.get('frames', ''))]:
            for entry in entries.split():
                match = re.fullmatch(r'dio-file-manager\.exe\+0x([0-9A-Fa-f]+)', entry)
                if not match:
                    print(f'{label}: {entry}')
                    continue
                address = base + int(match[1], 16)
                storage = C.create_string_buffer(C.sizeof(Symbol) + 2048)
                symbol = C.cast(storage, C.POINTER(Symbol))
                symbol.contents.size, symbol.contents.max_name = C.sizeof(Symbol), 2048
                displacement = C.c_ulonglong()
                name = 'unresolved'
                if dbg.SymFromAddr(handle, address, C.byref(displacement), symbol):
                    name = C.string_at(C.addressof(storage) + Symbol.name.offset, symbol.contents.name_len).decode('utf-8', 'replace')
                line = Line(); line.size = C.sizeof(line); delta = W.DWORD()
                location = ''
                if dbg.SymGetLineFromAddr64(handle, address, C.byref(delta), C.byref(line)):
                    location = f' ({line.file.decode("utf-8", "replace")}:{line.line})'
                print(f'{label}: {entry} {name}{location}')
    finally:
        dbg.SymCleanup(handle)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('report', type=Path)
    parser.add_argument('pdb', type=Path)
    args = parser.parse_args()
    try:
        symbolize(args.report.resolve(), args.pdb.resolve())
    except (OSError, ValueError, KeyError, struct.error) as error:
        parser.exit(1, f'{error}\n')


if __name__ == '__main__':
    main()
