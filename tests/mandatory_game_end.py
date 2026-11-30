#!/usr/bin/env python3
"""Exercise automatic endings through the UCI position and go commands."""

import os
from pathlib import Path
import subprocess
import tempfile
import unittest


ENGINE = Path(os.environ.get("STOCKFISH", Path(__file__).resolve().parents[1] / "src" / "stockfish"))
QUIET_FEN = "7k/8/8/8/3K4/8/8/Q7 b - - {} 80"
CYCLE = " g1f3 g8f6 f3g1 f6g8"
VARIANTS = """
[mandatory-moves:chess]
nMoveRule = 1
nMoveRuleMandatory = 2
nFoldRule = 0

[mandatory-folds:chess]
nMoveRule = 0
nFoldRule = 2
nFoldRuleMandatory = 3

[mandatory-only:chess]
nMoveRule = 0
nMoveRuleMandatory = 2
nFoldRule = 0

[mandatory-disabled:chess]
nMoveRule = 0
nFoldRule = 0

[mandatory-perpetual:chess]
nMoveRule = 0
nFoldRuleMandatory = 4
perpetualCheckIllegal = true

[invalid-moves:chess]
nMoveRuleMandatory = 49

[invalid-folds:chess]
nFoldRuleMandatory = 2

[invalid-fold-overflow:chess]
nFoldRuleMandatory = 256
"""


class MandatoryGameEnd(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(temp.cleanup)
        cls.config = Path(temp.name) / "variants.ini"
        cls.config.write_text(VARIANTS, encoding="utf-8")
        cls.engine = subprocess.Popen([str(ENGINE.resolve())], stdin=subprocess.PIPE,
                                      stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        cls.addClassCleanup(cls.close_engine)
        cls.send("setoption name Use NNUE value false")
        cls.send(f"setoption name VariantPath value {cls.config}")
        cls.send("uci")
        cls.options = cls.read_until("uciok")

    @classmethod
    def close_engine(cls):
        if cls.engine.poll() is None:
            cls.send("quit")
            cls.engine.wait(timeout=10)
        cls.engine.stdin.close()
        cls.engine.stdout.close()

    @classmethod
    def send(cls, command):
        cls.engine.stdin.write(command + "\n")
        cls.engine.stdin.flush()

    @classmethod
    def read_until(cls, prefix):
        lines = []
        for line in cls.engine.stdout:
            lines.append(line.strip())
            if line.startswith(prefix):
                return lines
        raise RuntimeError(f"Engine exited without {prefix!r}")

    def search(self, position, variant="chess"):
        self.send(f"setoption name UCI_Variant value {variant}")
        self.send(f"position {position}")
        self.send("go depth 1")
        return self.read_until("bestmove ")

    def assert_end(self, position, score="cp 0", variant="chess"):
        lines = self.search(position, variant)
        self.assertIn(f"info depth 0 score {score}", lines)
        self.assertEqual(lines[-1], "bestmove (none)")

    def assert_can_play(self, position, variant="chess"):
        self.assertNotEqual(self.search(position, variant)[-1], "bestmove (none)")

    def test_default_move_limit_and_checkmate_precedence(self):
        self.assert_can_play("fen " + QUIET_FEN.format(100))
        self.assert_can_play("fen " + QUIET_FEN.format(149))
        self.assert_end("fen " + QUIET_FEN.format(150))
        self.assert_end("fen 7k/5Q2/5K2/8/8/8/8/8 w - - 149 80 moves f7g7", "mate 0")

    def test_default_repetition_and_fresh_position(self):
        self.assert_can_play("startpos moves" + CYCLE * 2)
        self.assert_can_play("startpos moves" + CYCLE * 3)
        self.assert_end("startpos moves" + CYCLE * 4)
        self.assert_can_play("startpos")

    def test_custom_thresholds_and_opt_out(self):
        self.assert_can_play("fen " + QUIET_FEN.format(3), "mandatory-moves")
        self.assert_end("fen " + QUIET_FEN.format(4), variant="mandatory-moves")
        self.assert_end("fen " + QUIET_FEN.format(4), variant="mandatory-only")
        self.assert_can_play("fen " + QUIET_FEN.format(150), "mandatory-disabled")
        self.assert_can_play("startpos moves" + CYCLE, "mandatory-folds")
        self.assert_end("startpos moves" + CYCLE * 2, variant="mandatory-folds")
        self.assert_can_play("startpos moves" + CYCLE * 4, "mandatory-disabled")

    def test_perpetual_check_retains_decisive_result(self):
        position = "fen 4k3/8/4R3/8/8/8/8/K7 b - - 0 1 moves"
        cycle = " e8d8 e6d6 d8e8 d6e6"
        self.assert_can_play(position + cycle * 2, "mandatory-perpetual")
        self.assert_end(position + cycle * 3, "mate 0", "mandatory-perpetual")

    def test_invalid_thresholds_are_rejected(self):
        options = " ".join(self.options)
        for variant in ("mandatory-moves", "mandatory-folds", "mandatory-disabled"):
            self.assertIn(f"var {variant} ", options)
        for variant in ("invalid-moves", "invalid-folds", "invalid-fold-overflow"):
            self.assertNotIn(f"var {variant} ", options)


if __name__ == "__main__":
    unittest.main()
