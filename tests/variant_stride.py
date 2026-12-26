#!/usr/bin/env python3
"""STOCKFISH=/path/to/128-cell-bmi2 python3 tests/variant_stride.py"""
import os
from pathlib import Path
import re
import subprocess
import tempfile


def geometry_section(files, ranks):
    if files < 1 or ranks < 1 or (files == 1 and ranks == 1):
        rows = ['R']
    elif ranks == 1:
        rows = [f'R{files - 2 or ""}r']
    else:
        empty = files - 1 or ''
        rows = [f'{empty}r', *[str(files)] * (ranks - 2), f'R{empty}']
    return (
        f'[geometry-{files}x{ranks}:chess]\nmaxFile = {files}\nmaxRank = {ranks}\n'
        f'king = -\npieceToCharTable = -\ncastling = false\nstartFen = {"/".join(rows)} w - - 0 1\n'
    )


def check():
    fixtures = Path(__file__).resolve().parent / 'fixtures'
    capacity = int(os.environ.get('BITBOARD_SIZE', '128'))
    assert capacity in (128, 192, 256)
    shapes = [(f, r) for f in range(1, 17) for r in range(1, 17) if f * r <= capacity]
    # Test boards sharing an internal layout together to avoid redundant initialization.
    shapes.sort(key=lambda size: tuple(max(8, axis) for axis in size))
    invalid_shapes = [(0, 8), (8, 0), (17, 1), (1, 17)]
    if capacity < 256:
        invalid_shapes.append((16, capacity // 16 + 1))
    small_builtins = {
        'ataxx', 'clobber', 'dobutsu', 'gardner', 'gorogoro', 'isolation',
        'isolation7x7', 'judkins', 'kyotoshogi', 'losalamos', 'micro', 'mini',
        'minishogi', 'minixiangqi', 'snailtrail', 'torishogi', 'yarishogi',
    }
    env = os.environ.copy()
    env.pop('FAIRY_STOCKFISH_VARIANT_PATH', None)
    env.pop('FSF_STRIDE_TEST_VARIANT', None)

    with tempfile.TemporaryDirectory() as temp:
        config = Path(temp) / 'geometry.ini'
        config.write_text('\n'.join([
            (fixtures / 'chess-8x16.ini').read_text(),
            (fixtures / 'chess-16x8.ini').read_text(),
            *(geometry_section(f, r) for f, r in shapes + invalid_shapes),
        ]))
        with subprocess.Popen([os.environ['STOCKFISH']], stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              text=True, env=env) as engine:
            def command(text, reply):
                engine.stdin.write(text + '\n')
                engine.stdin.flush()
                lines = []
                for line in engine.stdout:
                    lines.append(line.rstrip())
                    if line.startswith(reply):
                        return lines
                raise AssertionError('\n'.join(lines))

            try:
                options = command(f'load {config}\nuci', 'uciok')
                variants = set(next(line.split(' var ')[1:] for line in options
                                    if line.startswith('option name UCI_Variant ')))
                assert small_builtins <= variants, small_builtins - variants
                for files, ranks in invalid_shapes:
                    assert f'geometry-{files}x{ranks}' not in variants

                cases = [
                    ('chess', 8, 8, 3, 8902), ('chess-8x16', 8, 16, 3, 8900),
                    ('chess-16x8', 16, 8, 3, 31496), ('geometry-1x16', 8, 16, 2, 105),
                    ('geometry-16x1', 16, 8, 2, 105), ('chess', 8, 8, 3, 8902),
                ]
                for name, files, ranks, depth, nodes in cases:
                    lines = command(f'setoption name UCI_Variant value {name}\n'
                                    f'position startpos\ngo perft {depth}', 'Nodes searched:')
                    assert f'info string {name} uses {files}x{ranks} geometry' in lines, lines
                    assert lines[-1] == f'Nodes searched: {nodes}', lines

                for files, ranks in shapes:
                    name = f'geometry-{files}x{ranks}'
                    lines = command(f'setoption name UCI_Variant value {name}\n'
                                    'position startpos\ngo perft 1', 'Nodes searched:')
                    assert f'info string {name} uses {max(8, files)}x{max(8, ranks)} geometry' in lines, lines
                    moves = {m[1] for line in lines if (m := re.fullmatch(r'([^: ]+): 1', line))}
                    expected = {f'a1a{r}' for r in range(2, ranks + 1)}
                    expected.update(f'a1{chr(97 + f)}1' for f in range(1, files))
                    assert moves == expected, (name, moves ^ expected)
            finally:
                if engine.poll() is None:
                    engine.stdin.write('quit\n')
                    engine.stdin.flush()
                    engine.wait(timeout=20)

    print(f'Geometry switching, chess perft, and edge-to-edge moves on {len(shapes)} rectangles passed')


if __name__ == '__main__':
    check()
