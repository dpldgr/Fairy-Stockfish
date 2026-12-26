#!/usr/bin/env python3
"""STOCKFISH=/path/to/128-cell-bmi2 python3 tests/variant_stride.py"""
import os
from pathlib import Path
import re
import subprocess
import tempfile


def geometry_section(files, ranks):
    rows = [f'{files - 1}k', *[str(files)] * (ranks - 3), f'1R{files - 2}', f'K{files - 1}']
    return (
        f'[geometry-{files}x{ranks}:chess]\nmaxFile = {files}\nmaxRank = {ranks}\n'
        f'castling = false\nstartFen = {"/".join(rows)} w - - 0 1\n'
    )


def check():
    fixtures = Path(__file__).resolve().parent / 'fixtures'
    shapes = [(f, r) for f in range(8, 17) for r in range(8, 17) if f * r <= 128]
    invalid_shapes = [(7, 8), (8, 7), (9, 15), (16, 9)]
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
                variants = next(line.split(' var ')[1:] for line in options
                                if line.startswith('option name UCI_Variant '))
                for files, ranks in invalid_shapes:
                    assert f'geometry-{files}x{ranks}' not in variants

                cases = [('chess', 8, 8, 8902), ('chess-8x16', 8, 16, 8900),
                         ('chess-16x8', 16, 8, 31496), ('chess', 8, 8, 8902)]
                for name, files, ranks, nodes in cases:
                    lines = command(f'setoption name UCI_Variant value {name}\n'
                                    'position startpos\ngo perft 3', 'Nodes searched:')
                    assert f'info string {name} uses {files}x{ranks} geometry' in lines, lines
                    assert lines[-1] == f'Nodes searched: {nodes}', lines

                for files, ranks in shapes:
                    name = f'geometry-{files}x{ranks}'
                    lines = command(f'setoption name UCI_Variant value {name}\n'
                                    'position startpos\ngo perft 1', 'Nodes searched:')
                    assert f'info string {name} uses {files}x{ranks} geometry' in lines, lines
                    moves = {m[1] for line in lines if (m := re.fullmatch(r'([^: ]+): 1', line))}
                    expected = {'a1a2', 'a1b1'}
                    expected.update(f'b2b{r}' for r in range(1, ranks + 1) if r != 2)
                    expected.update(f'b2{chr(97 + f)}2' for f in range(files) if f != 1)
                    assert moves == expected, (name, moves ^ expected)
            finally:
                if engine.poll() is None:
                    engine.stdin.write('quit\n')
                    engine.stdin.flush()
                    engine.wait(timeout=20)

    print(f'Geometry switching, chess perft, and edge-to-edge moves on {len(shapes)} rectangles passed')


if __name__ == '__main__':
    check()
