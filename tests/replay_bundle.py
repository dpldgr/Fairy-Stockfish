#!/usr/bin/env python3
"""Test a bundled replay library with four live contexts.
Usage: python3 tests/replay_bundle.py /path/to/fsf-replay.dll
"""
import ctypes as c
from contextlib import ExitStack
from pathlib import Path
import sys
import tempfile


def declare_api(path):
    library = c.CDLL(str(path.resolve()))
    library.binz_replay_abi.restype = c.c_uint
    library.binz_replay_open.argtypes = [
        c.c_char_p, c.c_char_p, c.c_uint, c.c_uint, c.c_uint, c.c_uint, c.c_char_p, c.c_size_t,
    ]
    library.binz_replay_open.restype = c.c_void_p
    library.binz_replay_close.argtypes = [c.c_void_p]
    library.binz_replay_close.restype = None
    library.binz_replay_decode.argtypes = [
        c.c_void_p, c.c_char_p, c.c_uint, c.c_char_p, c.c_size_t, c.c_size_t,
        c.c_char_p, c.c_char_p, c.POINTER(c.c_uint16), c.c_size_t, c.c_char_p, c.c_size_t,
    ]
    library.binz_replay_decode.restype = c.c_bool
    return library


def variant_ini(path, files, ranks):
    fen = '/'.join([f'{files - 1}r', *[str(files)] * (ranks - 2), f'R{files - 1}'])
    path.write_text(
        f'[replay-test:chess]\nmaxFile = {files}\nmaxRank = {ranks}\nking = -\ncastling = false\n'
        f'startFen = {fen} w - - 0 1\n',
        encoding='utf-8',
    )


def check_moves(library, ctx, files, ranks, error):
    squares = files * ranks
    bits = (squares - 1).bit_length()
    descriptor = ((bits - 1) << 4) | 2  # Five piece types.
    first = (files - 1) << (8 + bits)  # White rook moves along rank one.
    second = ((squares - 1) << 8) | ((squares - 2) << (8 + bits))
    move_bits = 8 + 2 * bits
    moves = (first | (second << move_bits)).to_bytes((2 * move_bits + 7) // 8, 'little')
    row_length = squares + 14
    rows = (c.c_uint16 * (2 * row_length))()
    ok = library.binz_replay_decode(ctx, b'', descriptor, moves, len(moves), 2,
                                    b'\0', b'\1', rows, 2, error, len(error))
    assert ok, error.value
    for i, expected in enumerate(([0, squares - 1], [files - 1, squares - 1])):
        board = rows[i * row_length:i * row_length + squares]
        assert [square for square, piece in enumerate(board) if piece != 65535] == expected
    assert rows[0] == rows[row_length + files - 1]
    assert rows[squares - 1] == rows[row_length + squares - 1]
    assert rows[row_length - 1] == 0 and rows[2 * row_length - 1] == 1


def run(path):
    library = declare_api(path)
    assert library.binz_replay_abi() == 2
    error = c.create_string_buffer(512)
    contexts = []
    with tempfile.TemporaryDirectory() as root, ExitStack() as cleanup:
        for files, ranks in ((8, 8), (8, 16), (12, 16), (16, 16)):
            path = Path(root) / f'board-{files}x{ranks}.ini'
            variant_ini(path, files, ranks)
            args = (b'replay-test', str(path).encode('utf-8'), files, ranks)
            if files == ranks == 8:
                # A rejected open must not reserve a backend or keep its INI.
                invalid_path = Path(root) / 'rejected.ini'
                variant_ini(invalid_path, files, ranks)
                assert not library.binz_replay_open(b'replay-test', str(invalid_path).encode('utf-8'),
                                                    files, ranks, 4, 1, error, len(error))
            ctx = library.binz_replay_open(*args, 5, 1, error, len(error))
            assert ctx, (files, ranks, error.value)
            cleanup.callback(library.binz_replay_close, ctx)
            contexts.append((ctx, files, ranks))
        for ctx, files, ranks in reversed(contexts):
            check_moves(library, ctx, files, ranks, error)


if __name__ == '__main__':
    run(Path(sys.argv[1]))
    print('Replay parity on four live backends and retry after a rejected open passed')
