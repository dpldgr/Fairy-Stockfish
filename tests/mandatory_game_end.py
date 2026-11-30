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

[ply-cap-draw:chess]
gamePlyLimitRule = 4

[ply-cap-win:ply-cap-draw]
gamePlyLimitValue = win

[ply-cap-loss:ply-cap-draw]
gamePlyLimitValue = loss

[ply-cap-off:ply-cap-draw]
gamePlyLimitRule = 0

[ply-cap-mate:ply-cap-draw]
gamePlyLimitRule = 3
stalemateValue = loss

[invalid-ply-cap:chess]
gamePlyLimitRule = -1

[invalid-ply-cap-value:chess]
gamePlyLimitRule = 4
gamePlyLimitValue = none

[invalid-ply-cap-format:chess]
gamePlyLimitRule = invalid

[material-stock:chess]
insufficientMaterialCombos = {K,k} {N, k, K}

[material-finite-hand:material-stock]
pieceDrops = true

[material-two-knights:material-finite-hand]
insufficientMaterialCombos = {K,k,N,N}

[material-recycling:material-finite-hand]
capturesToHand = true

[material-free-drops:ataxx]
insufficientMaterialCombos = {P,P,p,p}

[material-disabled:material-finite-hand]
insufficientMaterialCombos = -

[material-queen:chess]
insufficientMaterialCombos = {K,k,Q}
stalemateValue = loss

[material-over-cap:material-stock]
gamePlyLimitRule = 1
gamePlyLimitValue = loss

[material-search-over-cap:material-queen]
gamePlyLimitRule = 1
gamePlyLimitValue = loss

[material-with-flag:kingofthehill]
insufficientMaterialCombos = {K,k}

[invalid-material-symbol:chess]
insufficientMaterialCombos = {K,k,Z}

[invalid-material-syntax:chess]
insufficientMaterialCombos = {K,k,}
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

    def search(self, position, variant="chess", searchmove=None):
        self.send(f"setoption name UCI_Variant value {variant}")
        self.send(f"position {position}")
        self.send("go depth 1" + (f" searchmoves {searchmove}" if searchmove else ""))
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

    def test_ply_cap_at_root(self):
        before = "startpos moves e2e4 d7d5 e4d5"
        at = before + " d8d5"
        self.assert_can_play(before, "ply-cap-draw")
        self.assert_end(at, variant="ply-cap-draw")
        self.assert_end("fen " + QUIET_FEN.format(0), variant="ply-cap-draw")
        self.assert_can_play(at, "ply-cap-off")

    def test_ply_cap_search_scores(self):
        position = "fen 7k/8/8/8/3K4/8/8/Q7 b - - 0 2"
        for variant, score in (("ply-cap-draw", "cp 0"), ("ply-cap-win", "mate -1"),
                               ("ply-cap-loss", "mate 1")):
            with self.subTest(variant=variant):
                lines = self.search(position, variant, "h8g7")
                self.assertTrue(any(f" score {score} " in line for line in lines), lines)
                self.assertEqual(lines[-1], "bestmove h8g7")

    def test_ply_cap_does_not_filter_perft_moves(self):
        position = "fen 7k/8/8/8/3K4/8/8/Q7 b - - 0 3"
        self.assert_end(position, variant="ply-cap-draw")
        self.send("go perft 1")
        self.assertEqual(self.read_until("Nodes searched:")[-1], "Nodes searched: 3")

    def test_ordinary_endings_take_precedence_over_ply_cap(self):
        mate_in_one = "fen 7k/5Q2/5K2/8/8/8/8/8 w - - 0 2"
        lines = self.search(mate_in_one, "ply-cap-mate", "f7g7")
        self.assertTrue(any(" score mate 1 " in line for line in lines), lines)
        self.assert_end(mate_in_one + " moves f7g7", "mate 0", "ply-cap-mate")
        self.assert_end("fen 7k/5Q2/6K1/8/8/8/8/8 b - - 0 2", "mate 0", "ply-cap-mate")

    def test_invalid_ply_caps_are_rejected(self):
        options = " ".join(self.options)
        for variant in ("ply-cap-draw", "ply-cap-win", "ply-cap-loss", "ply-cap-off"):
            self.assertIn(f"var {variant} ", options)
        for variant in ("invalid-ply-cap", "invalid-ply-cap-value", "invalid-ply-cap-format"):
            self.assertNotIn(f"var {variant} ", options)

    def test_orthodox_insufficient_material(self):
        for variant in ("chess", "fischerandom"):
            with self.subTest(variant=variant):
                self.assert_end("fen 7k/8/8/8/3K4/8/8/8 w - - 0 1", variant=variant)
                self.assert_end("fen 7k/8/8/8/3K4/8/8/1N6 w - - 0 1", variant=variant)
                self.assert_end("fen 7k/8/8/8/3K4/8/8/2B5 w - - 0 1", variant=variant)
                self.assert_end("fen 7k/8/8/8/3K4/8/8/b1B5 w - - 0 1", variant=variant)
                self.assert_can_play("fen 7k/8/8/8/3K4/8/8/1bB5 w - - 0 1", variant)
                self.assert_can_play("fen 7k/8/8/8/3K4/8/8/1N1N4 w - - 0 1", variant)

    def test_opt_in_material_and_exact_coloured_counts(self):
        white_knight = "fen 7k/8/8/8/3K4/8/8/1N6 b - - 0 1"
        self.assert_can_play(white_knight, "ply-cap-off")
        self.assert_end(white_knight, variant="material-stock")
        self.assert_can_play(white_knight.replace("1N6", "1n6"), "material-stock")
        self.assert_can_play(white_knight.replace("1N6", "1N1N4"), "material-stock")
        self.assert_can_play("fen 7k/8/8/8/3K4/8/8/8 w - - 0 1", "kingofthehill")

    def test_material_with_finite_starting_hands(self):
        pocket_knight = "fen 7k/8/8/8/3K4/8/8/8[N] w - - 0 1"
        self.assert_end(pocket_knight, variant="material-finite-hand")
        self.assert_end(pocket_knight + " moves N@b1", variant="material-finite-hand")
        self.assert_can_play(pocket_knight, "material-disabled")
        self.assert_can_play(pocket_knight.replace("8[N]", "1N6[n]"), "material-finite-hand")
        self.assert_end(pocket_knight.replace("8[N]", "1N6[N]"), variant="material-two-knights")

    def test_material_with_replenishable_hands(self):
        empty_hands = "fen 7k/8/8/8/3K4/8/8/8[] w - - 0 1"
        self.assert_can_play(empty_hands, "material-recycling")
        self.assert_can_play("startpos", "material-free-drops")

    def test_material_draw_during_search(self):
        position = "fen 7k/8/8/3r4/3Q4/8/8/K7 w - - 0 1"
        for variant in ("material-queen", "material-search-over-cap"):
            with self.subTest(variant=variant):
                lines = self.search(position, variant, "d4d5")
                self.assertTrue(any(" score cp 0 " in line for line in lines), lines)
                self.assertEqual(lines[-1], "bestmove d4d5")
        self.assert_end("fen 7k/8/8/8/3K4/8/8/8 b - - 0 1", variant="material-over-cap")

    def test_ordinary_endings_take_precedence_over_material(self):
        mate = "fen 7k/5Qp1/5K2/8/8/8/8/8 w - - 0 1"
        lines = self.search(mate, "material-queen", "f7g7")
        self.assertTrue(any(" score mate 1 " in line for line in lines), lines)
        self.assert_end(mate + " moves f7g7", "mate 0", "material-queen")
        self.assert_end("fen 7k/5Q2/6K1/8/8/8/8/8 b - - 0 1", "mate 0", "material-queen")
        self.assert_end("fen 7k/8/8/8/3K4/8/8/8 b - - 0 1", "mate 0", "material-with-flag")

    def test_material_draw_does_not_filter_perft_moves(self):
        self.assert_end("fen 7k/8/8/8/3K4/8/8/8 w - - 0 1")
        self.send("go perft 1")
        self.assertEqual(self.read_until("Nodes searched:")[-1], "Nodes searched: 8")

    def test_invalid_material_combinations_are_rejected(self):
        options = " ".join(self.options)
        self.assertIn("var material-stock ", options)
        self.assertNotIn("var invalid-material-symbol ", options)
        self.assertNotIn("var invalid-material-syntax ", options)


if __name__ == "__main__":
    unittest.main()
