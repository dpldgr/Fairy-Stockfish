/*
  Fairy-Stockfish, a UCI chess variant playing engine derived from Stockfish
  Copyright (C) 2018-2022 Fabian Fichter

  Fairy-Stockfish is free software: you can redistribute it and/or modify
  it under the terms of the GNU General Public License as published by
  the Free Software Foundation, either version 3 of the License, or
  (at your option) any later version.

  Fairy-Stockfish is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  GNU General Public License for more details.

  You should have received a copy of the GNU General Public License
  along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#include <string>
#include <iostream>
#include <fstream>
#include <sstream>

#include "parser.h"
#include "piece.h"
#include "variant.h"


using std::string;

namespace Stockfish {

#ifdef FSF_RUNTIME_PIECE_SLOTS
PieceType KING = KING_TYPE_TAG;
PieceType CUSTOM_PIECES_END = PieceType(KING_TYPE_TAG - 1);
PieceType CUSTOM_PIECES_ROYAL = PieceType(KING_TYPE_TAG - 1);
int activePieceSetWords = PIECE_SET_WORDS;
#endif

VariantMap variants; // Global object

namespace {
    // Base variant
    template<int VariantFiles = 0, int VariantRanks = 0>
    Variant* variant_base() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = new Variant();
        }
        return v;
    }
    // Base for all fairy variants
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* chess_variant_base() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = variant_base<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "PNBRQ................Kpnbrq................k";
        }
        return v;
    }
    // Standard chess
    // https://en.wikipedia.org/wiki/Chess
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* chess_variant(bool orthodoxInsufficientMaterial = false) {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->nnueAlias = "nn-";
            v->orthodoxInsufficientMaterial = orthodoxInsufficientMaterial;
        }
        return v;
    }
    // Chess960 aka Fischer random chess
    // https://en.wikipedia.org/wiki/Fischer_random_chess
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* chess960_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant<VariantFiles, VariantRanks>(true)->init();
            v->chess960 = true;
            v->nnueAlias = "nn-";
        }
        return v;
    }
    // Standard chess without castling
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* nocastle_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant<VariantFiles, VariantRanks>()->init();
            v->startFen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w - - 0 1";
            v->castling = false;
        }
        return v;
    }
    // Armageddon Chess
    // https://en.wikipedia.org/wiki/Fast_chess#Armageddon
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* armageddon_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant<VariantFiles, VariantRanks>()->init();
            v->materialCounting = BLACK_DRAW_ODDS;
        }
        return v;
    }
    // Torpedo Chess
    // https://arxiv.org/abs/2009.04374
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* torpedo_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->doubleStepRegion[WHITE] = AllSquares;
            v->doubleStepRegion[BLACK] = AllSquares;
        }
        return v;
    }
    // Berolina Chess
    // https://www.chessvariants.com/dpieces.dir/berlin.html
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* berolina_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->remove_piece(PAWN);
            v->add_piece(CUSTOM_PIECE_1, 'p', "mfFcfeWimfnA");
            v->mainPromotionPawnType[WHITE] = v->mainPromotionPawnType[BLACK] = CUSTOM_PIECE_1;
            v->promotionPawnTypes[WHITE] = v->promotionPawnTypes[BLACK] = piece_set(CUSTOM_PIECE_1);
            v->enPassantTypes[WHITE] = v->enPassantTypes[BLACK] = piece_set(CUSTOM_PIECE_1);
            v->nMoveRuleTypes[WHITE] = v->nMoveRuleTypes[BLACK] = piece_set(CUSTOM_PIECE_1);
        }
        return v;
    }
    // Pawnsideways
    // https://arxiv.org/abs/2009.04374
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* pawnsideways_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->remove_piece(PAWN);
            v->add_piece(CUSTOM_PIECE_1, 'p', "fsmWfceFifmnD");
            v->mainPromotionPawnType[WHITE] = v->mainPromotionPawnType[BLACK] = CUSTOM_PIECE_1;
            v->promotionPawnTypes[WHITE] = v->promotionPawnTypes[BLACK] = piece_set(CUSTOM_PIECE_1);
            v->enPassantTypes[WHITE] = v->enPassantTypes[BLACK] = piece_set(CUSTOM_PIECE_1);
            v->nMoveRuleTypes[WHITE] = v->nMoveRuleTypes[BLACK] = piece_set(CUSTOM_PIECE_1);
        }
        return v;
    }
    // Pawnback
    // https://arxiv.org/abs/2009.04374
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* pawnback_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->remove_piece(PAWN);
            v->add_piece(CUSTOM_PIECE_1, 'p', "fbmWfceFifmnD");
            v->mobilityRegion[WHITE][CUSTOM_PIECE_1] = ("*2 *3 *4 *5 *6 *7 *8"_bb);
            v->mobilityRegion[BLACK][CUSTOM_PIECE_1] = ("*7 *6 *5 *4 *3 *2 *1"_bb);
            v->mainPromotionPawnType[WHITE] = v->mainPromotionPawnType[BLACK] = CUSTOM_PIECE_1;
            v->promotionPawnTypes[WHITE] = v->promotionPawnTypes[BLACK] = piece_set(CUSTOM_PIECE_1);
            v->enPassantTypes[WHITE] = v->enPassantTypes[BLACK] = piece_set(CUSTOM_PIECE_1);
            v->nMoveRuleTypes[WHITE] = v->nMoveRuleTypes[BLACK] = NO_PIECE_SET; // backwards pawn moves are reversible
        }
        return v;
    }
    // Legan Chess
    // https://en.wikipedia.org/wiki/Legan_chess
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* legan_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v =  chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->remove_piece(PAWN);
            v->add_piece(CUSTOM_PIECE_1, 'p', "mflFcflW");
            v->set_promotion_region(WHITE, "a8 b8 c8 d8 a7 a6 a5"_bb, PROMOTION_MANDATORY);
            v->set_promotion_region(BLACK, "e1 f1 g1 h1 h2 h3 h4"_bb, PROMOTION_MANDATORY);
            v->mainPromotionPawnType[WHITE] = v->mainPromotionPawnType[BLACK] = CUSTOM_PIECE_1;
            v->promotionPawnTypes[WHITE] = v->promotionPawnTypes[BLACK] = piece_set(CUSTOM_PIECE_1);
            v->nMoveRuleTypes[WHITE] = v->nMoveRuleTypes[BLACK] = piece_set(CUSTOM_PIECE_1);
            v->startFen = "knbrp3/bqpp4/npp5/rp1p3P/p3P1PR/5PPN/4PPQB/3PRBNK w - - 0 1";
            v->doubleStep = false;
        }
        return v;
    }
    // Pseudo-variant only used for endgame initialization
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* fairy_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->add_piece(SILVER, 's');
            v->add_piece(FERS, 'f');
            v->add_piece(ARCHBISHOP, 'a');
            v->add_piece(CHANCELLOR, 'c');
            v->add_piece(COMMONER, 'm');
        }
        return v;
    }
      // Raazuva (Maldivian Chess)
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* raazuvaa_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->startFen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w - - 0 1";
            v->castling = false;
            v->doubleStep = false;
        }
        return v;
    }
    // Makruk (Thai Chess)
    // https://en.wikipedia.org/wiki/Makruk
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* makruk_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->variantTemplate = "makruk";
            v->pieceToCharTable = "PN.R.M....SKpn.r.m....sk";
            v->remove_piece(BISHOP);
            v->remove_piece(QUEEN);
            v->add_piece(KHON, 's');
            v->add_piece(MET, 'm');
            v->startFen = "rnsmksnr/8/pppppppp/8/8/PPPPPPPP/8/RNSKMSNR w - - 0 1";
            v->set_promotion_region(WHITE, "*6 *7 *8"_bb, PROMOTION_MANDATORY);
            v->set_promotion_region(BLACK, "*3 *2 *1"_bb, PROMOTION_MANDATORY);
            v->promotionPieceTypes[WHITE] = piece_set(MET);
            v->promotionPieceTypes[BLACK] = piece_set(MET);
            v->doubleStep = false;
            v->castling = false;
            v->nMoveRule = 0;
            v->countingRule = MAKRUK_COUNTING;
        }
        return v;
    }
    // Makpong (Defensive Chess)
    // A Makruk variant used for tie-breaks
    // https://www.mayhematics.com/v/vol8/vc64b.pdf, p. 177
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* makpong_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = makruk_variant<VariantFiles, VariantRanks>()->init();
            v->makpongRule = true;
        }
        return v;
    }
    // Ouk Chatrang, Cambodian chess
    // https://en.wikipedia.org/wiki/Makruk#Cambodian_chess
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* cambodian_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = makruk_variant<VariantFiles, VariantRanks>()->init();
            v->startFen = "rnsmksnr/8/pppppppp/8/8/PPPPPPPP/8/RNSKMSNR w DEde - 0 1";
            v->gating = true;
            v->cambodianMoves = true;
            v->countingRule = CAMBODIAN_COUNTING;
            v->nnueAlias = "makruk";
        }
        return v;
    }
    // Kar Ouk
    // A variant of Cambodian chess where the first check wins
    // https://en.wikipedia.org/wiki/Makruk#Ka_Ouk
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* karouk_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = cambodian_variant<VariantFiles, VariantRanks>()->init();
            v->checkCounting = true;
        }
        return v;
    }
    // ASEAN chess
    // A simplified version of south-east asian variants
    // https://aseanchess.org/laws-of-asean-chess/
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* asean_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->remove_piece(BISHOP);
            v->remove_piece(QUEEN);
            v->add_piece(KHON, 'b');
            v->add_piece(MET, 'q');
            v->startFen = "rnbqkbnr/8/pppppppp/8/8/PPPPPPPP/8/RNBQKBNR w - - 0 1";
            v->promotionPieceTypes[WHITE] = piece_set(ROOK) | KNIGHT | KHON | MET;
            v->promotionPieceTypes[BLACK] = piece_set(ROOK) | KNIGHT | KHON | MET;
            v->doubleStep = false;
            v->castling = false;
            v->countingRule = ASEAN_COUNTING;
        }
        return v;
    }
    // Ai-wok
    // A makruk variant where the met is replaced by a super-piece moving as rook, knight, or met
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* aiwok_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = makruk_variant<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "PN.R...A..SKpn.r...a..sk";
            v->remove_piece(MET);
            v->add_piece(AIWOK, 'a');
            v->startFen = "rnsaksnr/8/pppppppp/8/8/PPPPPPPP/8/RNSKASNR w - - 0 1";
            v->promotionPieceTypes[WHITE] = piece_set(AIWOK);
            v->promotionPieceTypes[BLACK] = piece_set(AIWOK);
        }
        return v;
    }
    // Shatranj
    // The medieval form of chess, originating from chaturanga
    // https://en.wikipedia.org/wiki/Shatranj
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* shatranj_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->variantTemplate = "shatranj";
            v->pieceToCharTable = "PN.R.QB....Kpn.r.qb....k";
            v->remove_piece(BISHOP);
            v->remove_piece(QUEEN);
            v->add_piece(ALFIL, 'b');
            v->add_piece(FERS, 'q');
            v->startFen = "rnbkqbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBKQBNR w - - 0 1";
            v->promotionPieceTypes[WHITE] = piece_set(FERS);
            v->promotionPieceTypes[BLACK] = piece_set(FERS);
            v->doubleStep = false;
            v->castling = false;
            v->baringRule = true;
            v->stalemateValue = -VALUE_MATE;
            v->nMoveRule = 70;
        }
        return v;
    }
    // Chaturanga
    // The actual rules of the game are not known. This reflects the rules as used on chess.com.
    // https://en.wikipedia.org/wiki/Chaturanga
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* chaturanga_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = shatranj_variant<VariantFiles, VariantRanks>()->init();
            v->startFen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w - - 0 1";
            v->extinctionValue = VALUE_NONE;
            v->nnueAlias = "shatranj";
        }
        return v;
    }
    // Amazon chess
    // The queen has the additional power of moving like a knight.
    // https://www.chessvariants.com/diffmove.dir/amazone.html
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* amazon_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "PNBR..............AKpnbr..............ak";
            v->remove_piece(QUEEN);
            v->add_piece(AMAZON, 'a');
            v->startFen = "rnbakbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBAKBNR w KQkq - 0 1";
            v->promotionPieceTypes[WHITE] = piece_set(AMAZON) | ROOK | BISHOP | KNIGHT;
            v->promotionPieceTypes[BLACK] = piece_set(AMAZON) | ROOK | BISHOP | KNIGHT;
        }
        return v;
    }
    // Georgian chess
    // Traditional Georgian rules:
    // - Queen moves as an Amazon (Queen + Knight)
    // - No castling
    // - No en passant
    // Also see Murray p. 378
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* georgian_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = amazon_variant<VariantFiles, VariantRanks>()->init();
            v->startFen = "rnbakbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBAKBNR w - - 0 1";
            v->castling = false;
            v->enPassantRegion[WHITE] = v->enPassantRegion[BLACK] = 0; // no en passant
            v->nnueAlias = "amazon";
        }
        return v;
    }
    // Nightrider chess
    // Knights are replaced by nightriders.
    // https://en.wikipedia.org/wiki/Nightrider_(chess)
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* nightrider_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->remove_piece(KNIGHT);
            v->add_piece(CUSTOM_PIECE_1, 'n', "NN");
            v->promotionPieceTypes[WHITE] = piece_set(QUEEN) | ROOK | BISHOP | CUSTOM_PIECE_1;
            v->promotionPieceTypes[BLACK] = piece_set(QUEEN) | ROOK | BISHOP | CUSTOM_PIECE_1;
        }
        return v;
    }
    // Grasshopper chess
    // https://en.wikipedia.org/wiki/Grasshopper_chess
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* grasshopper_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->add_piece(CUSTOM_PIECE_1, 'g', "gQ");
            v->promotionPieceTypes[WHITE] |= CUSTOM_PIECE_1;
            v->promotionPieceTypes[BLACK] |= CUSTOM_PIECE_1;
            v->startFen = "rnbqkbnr/gggggggg/pppppppp/8/8/PPPPPPPP/GGGGGGGG/RNBQKBNR w KQkq - 0 1";
            v->doubleStep = false;
        }
        return v;
    }
    // Hoppel-Poppel
    // A variant from Germany where knights capture like bishops and vice versa
    // https://www.chessvariants.com/diffmove.dir/hoppel-poppel.html
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* hoppelpoppel_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->remove_piece(KNIGHT);
            v->remove_piece(BISHOP);
            v->add_piece(KNIBIS, 'n');
            v->add_piece(BISKNI, 'b');
            v->promotionPieceTypes[WHITE] = piece_set(QUEEN) | ROOK | BISKNI | KNIBIS;
            v->promotionPieceTypes[BLACK] = piece_set(QUEEN) | ROOK | BISKNI | KNIBIS;
        }
        return v;
    }
    // New Zealand
    // Knights capture like rooks and vice versa.
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* newzealand_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->remove_piece(ROOK);
            v->remove_piece(KNIGHT);
            v->add_piece(ROOKNI, 'r');
            v->add_piece(KNIROO, 'n');
            v->castlingRookPieces[WHITE] = v->castlingRookPieces[BLACK] = piece_set(ROOKNI);
            v->promotionPieceTypes[WHITE] = piece_set(QUEEN) | ROOKNI | BISHOP | KNIROO;
            v->promotionPieceTypes[BLACK] = piece_set(QUEEN) | ROOKNI | BISHOP | KNIROO;
        }
        return v;
    }
    // King of the Hill
    // https://lichess.org/variant/kingOfTheHill
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* kingofthehill_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->flagPiece[WHITE] = v->flagPiece[BLACK] = KING;
            v->flagRegion[WHITE] = ("*4 *5"_bb) & ("d* e*"_bb);
            v->flagRegion[BLACK] = ("*4 *5"_bb) & ("d* e*"_bb);
            v->flagMove = false;
        }
        return v;
    }
    // Racing Kings
    // https://lichess.org/variant/racingKings
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* racingkings_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->startFen = "8/8/8/8/8/8/krbnNBRK/qrbnNBRQ w - - 0 1";
            v->flagPiece[WHITE] = v->flagPiece[BLACK] = KING;
            v->flagRegion[WHITE] = "*8"_bb;
            v->flagRegion[BLACK] = "*8"_bb;
            v->flagMove = true;
            v->castling = false;
            v->checking = false;
            v->endgameEval = EG_EVAL_RK;
        }
        return v;
    }
    // Knightmate
    // https://www.chessvariants.com/diffobjective.dir/knightmate.html
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* knightmate_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->add_piece(COMMONER, 'm');
            v->remove_piece(KNIGHT);
            v->startFen = "rmbqkbmr/pppppppp/8/8/8/8/PPPPPPPP/RMBQKBMR w KQkq - 0 1";
            v->kingType = KNIGHT;
            v->castlingKingPiece[WHITE] = v->castlingKingPiece[BLACK] = KING;
            v->promotionPieceTypes[WHITE] = piece_set(COMMONER) | QUEEN | ROOK | BISHOP;
            v->promotionPieceTypes[BLACK] = piece_set(COMMONER) | QUEEN | ROOK | BISHOP;
        }
        return v;
    }
    // Misere chess
    // Get checkmated to win.
    // Variant used to run some selfmate analysis http://www.kotesovec.cz/gustav/gustav_alybadix.htm
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* misere_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->checkmateValue = VALUE_MATE;
            v->endgameEval = EG_EVAL_MISERE;
        }
        return v;
    }
    // Losers chess
    // https://www.chessclub.com/help/Wild17
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* losers_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->checkmateValue = VALUE_MATE;
            v->stalemateValue = VALUE_MATE;
            v->extinctionValue = VALUE_MATE;
            v->extinctionPieceTypes = piece_set(ALL_PIECES);
            v->extinctionPieceCount = 1;
            v->mustCapture = true;
        }
        return v;
    }
    // Giveaway chess
    // Antichess with castling.
    // https://www.chessvariants.com/diffobjective.dir/giveaway.old.html
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* giveaway_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->variantTemplate = "giveaway";
            v->remove_piece(KING);
            v->add_piece(COMMONER, 'k');
            v->castlingKingPiece[WHITE] = v->castlingKingPiece[BLACK] = COMMONER;
            v->promotionPieceTypes[WHITE] = piece_set(COMMONER) | QUEEN | ROOK | BISHOP | KNIGHT;
            v->promotionPieceTypes[BLACK] = piece_set(COMMONER) | QUEEN | ROOK | BISHOP | KNIGHT;
            v->stalemateValue = VALUE_MATE;
            v->extinctionValue = VALUE_MATE;
            v->extinctionPieceTypes = piece_set(ALL_PIECES);
            v->mustCapture = true;
            v->nnueAlias = "antichess";
            v->endgameEval = EG_EVAL_ANTI;
        }
        return v;
    }
    // Antichess
    // https://lichess.org/variant/antichess
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* antichess_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = giveaway_variant<VariantFiles, VariantRanks>()->init();
            v->startFen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w - - 0 1";
            v->castling = false;
            v->endgameEval = EG_EVAL_ANTI;
        }
        return v;
    }
    // Suicide chess
    // Antichess with modified stalemate adjudication.
    // https://www.freechess.org/Help/HelpFiles/suicide_chess.html
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* suicide_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = antichess_variant<VariantFiles, VariantRanks>()->init();
            v->stalematePieceCount = true;
            v->nnueAlias = "antichess";
            v->endgameEval = EG_EVAL_ANTI;
        }
        return v;
    }
    // Codrus
    // Lose the king to win. Captures are mandatory.
    // http://www.binnewirtz.com/Schlagschach1.htm
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* codrus_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = giveaway_variant<VariantFiles, VariantRanks>()->init();
            v->promotionPieceTypes[WHITE] = piece_set(QUEEN) | ROOK | BISHOP | KNIGHT;
            v->promotionPieceTypes[BLACK] = piece_set(QUEEN) | ROOK | BISHOP | KNIGHT;
            v->extinctionPieceTypes = piece_set(COMMONER);
        }
        return v;
    }
    // Extinction chess
    // https://en.wikipedia.org/wiki/Extinction_chess
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* extinction_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->remove_piece(KING);
            v->add_piece(COMMONER, 'k');
            v->castlingKingPiece[WHITE] = v->castlingKingPiece[BLACK] = COMMONER;
            v->promotionPieceTypes[WHITE] = piece_set(COMMONER) | QUEEN | ROOK | BISHOP | KNIGHT;
            v->promotionPieceTypes[BLACK] = piece_set(COMMONER) | QUEEN | ROOK | BISHOP | KNIGHT;
            v->extinctionValue = -VALUE_MATE;
            v->extinctionPieceTypes = piece_set(COMMONER) | QUEEN | ROOK | BISHOP | KNIGHT | PAWN;
        }
        return v;
    }
    // Kinglet
    // https://en.wikipedia.org/wiki/V._R._Parton#Kinglet_chess
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* kinglet_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = extinction_variant<VariantFiles, VariantRanks>()->init();
            v->promotionPieceTypes[WHITE] = piece_set(COMMONER);
            v->promotionPieceTypes[BLACK] = piece_set(COMMONER);
            v->extinctionPieceTypes = piece_set(PAWN);
        }
        return v;
    }
    // Three Kings Chess
    // https://github.com/cutechess/cutechess/blob/master/projects/lib/src/board/threekingsboard.h
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* threekings_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->remove_piece(KING);
            v->add_piece(COMMONER, 'k');
            v->castlingKingPiece[WHITE] = v->castlingKingPiece[BLACK] = COMMONER;
            v->startFen = "knbqkbnk/pppppppp/8/8/8/8/PPPPPPPP/KNBQKBNK w - - 0 1";
            v->extinctionValue = -VALUE_MATE;
            v->extinctionPieceTypes = piece_set(COMMONER);
            v->extinctionPieceCount = 2;
        }
        return v;
    }
    // Horde chess
    // https://en.wikipedia.org/wiki/Dunsany%27s_chess#Horde_chess
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* horde_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->startFen = "rnbqkbnr/pppppppp/8/1PP2PP1/PPPPPPPP/PPPPPPPP/PPPPPPPP/PPPPPPPP w kq - 0 1";
            v->doubleStepRegion[WHITE] |= "*1"_bb;
            v->enPassantRegion[WHITE] = "*6"_bb; // exclude en passant on second rank
            v->enPassantRegion[BLACK] = "*3"_bb; // exclude en passant on second rank
            v->extinctionValue = -VALUE_MATE;
            v->extinctionPieceTypes = piece_set(ALL_PIECES);
        }
        return v;
    }
    // Petrified
    // Sideways pawns + petrification on capture
    // https://www.chess.com/variants/petrified
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* petrified_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = pawnsideways_variant<VariantFiles, VariantRanks>()->init();
            v->remove_piece(KING);
            v->add_piece(COMMONER, 'k');
            v->castlingKingPiece[WHITE] = v->castlingKingPiece[BLACK] = COMMONER;
            v->extinctionValue = -VALUE_MATE;
            v->extinctionPieceTypes = piece_set(COMMONER);
            v->extinctionPseudoRoyal = true;
            v->petrifyOnCaptureTypes = piece_set(COMMONER) | QUEEN | ROOK | BISHOP | KNIGHT;
        }
        return v;
    }
    // Atomic chess without checks (ICC rules)
    // https://www.chessclub.com/help/atomic
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* nocheckatomic_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->variantTemplate = "atomic";
            v->remove_piece(KING);
            v->add_piece(COMMONER, 'k');
            v->castlingKingPiece[WHITE] = v->castlingKingPiece[BLACK] = COMMONER;
            v->extinctionValue = -VALUE_MATE;
            v->extinctionPieceTypes = piece_set(COMMONER);
            v->blastOnCapture = true;
            v->nnueAlias = "atomic";
        }
        return v;
    }
    // Atomic chess
    // https://en.wikipedia.org/wiki/Atomic_chess
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* atomic_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = nocheckatomic_variant<VariantFiles, VariantRanks>()->init();
            v->extinctionPseudoRoyal = true;
            v->endgameEval = EG_EVAL_ATOMIC;
        }
        return v;
    }

    // Atomar chess
    // https://web.archive.org/web/20230519082613/https://chronatog.com/wp-content/uploads/2021/09/atomar-chess-rules.pdf
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* atomar_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = nocheckatomic_variant<VariantFiles, VariantRanks>()->init();
            v->blastImmuneTypes = piece_set(COMMONER);
            v->mutuallyImmuneTypes = piece_set(COMMONER);
        }
        return v;
    }

    // Duck chess
    // https://duckchess.com/
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* duck_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks && IsAllVars)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->remove_piece(KING);
            v->add_piece(COMMONER, 'k');
            v->castlingKingPiece[WHITE] = v->castlingKingPiece[BLACK] = COMMONER;
            v->extinctionValue = -VALUE_MATE;
            v->extinctionPieceTypes = piece_set(COMMONER);
            v->wallingRule = DUCK;
            v->stalemateValue = VALUE_MATE;
            v->endgameEval = EG_EVAL_DUCK;
        }
        return v;
    }

    template<int VariantFiles = 6, int VariantRanks = 8>
    Variant* isolation_variant() { //https://boardgamegeek.com/boardgame/1875/isolation
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->maxRank = RANK_8;
            v->maxFile = FILE_F;
            v->reset_pieces();
            v->add_piece(CUSTOM_PIECE_1, 'p', "mK"); //move as a King, but can't capture
            v->startFen = "3p2/6/6/6/6/6/6/2P3 w - - 0 1";
            v->stalemateValue = -VALUE_MATE;
            v->wallingRule = STATIC;
            v->wallingRegion[WHITE] = v->wallingRegion[BLACK] = AllSquares ^ "c1 d8"_bb;
        }
        return v;
    }

    template<int VariantFiles = 7, int VariantRanks = 7>
    Variant* isolation7x7_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = isolation_variant<VariantFiles, VariantRanks>()->init();
            v->maxRank = RANK_7;
            v->maxFile = FILE_G;
            v->startFen = "3p3/7/7/7/7/7/3P3 w - - 0 1";
            v->wallingRegion[WHITE] = v->wallingRegion[BLACK] = AllSquares ^ "d1 d7"_bb;
        }
        return v;
    }

    template<int VariantFiles = 7, int VariantRanks = 7>
    Variant* snailtrail_variant() { //https://boardgamegeek.com/boardgame/37135/snailtrail
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->maxRank = RANK_7;
            v->maxFile = FILE_G;
            v->reset_pieces();
            v->add_piece(CUSTOM_PIECE_1, 'p', "mK"); //move as a King, but can't capture
            v->startFen = "6p/7/7/7/7/7/P6 w - - 0 1";
            v->stalemateValue = -VALUE_MATE;
            v->wallingRule = PAST;
        }
        return v;
    }

    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* joust_variant() { //https://www.chessvariants.com/programs.dir/joust.html
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            //This page mainly describes a variant where position on home row is randomized, but also a variant where they start in the centre(implemented here)
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->reset_pieces();
            v->add_piece(CUSTOM_PIECE_1, 'n', "mN"); //move as a Knight, but can't capture
            v->startFen = "8/8/8/4n3/3N4/8/8/8 w - - 0 1";
            v->stalemateValue = -VALUE_MATE;
            v->wallingRule = PAST;
        }
        return v;
    }

    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* fox_and_hounds_variant() { //https://boardgamegeek.com/boardgame/148180/fox-and-hounds
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->reset_pieces();
            v->add_piece(CUSTOM_PIECE_1, 'h', "mfF"); //Hound
            v->add_piece(CUSTOM_PIECE_2, 'f', "mF"); //Fox
            v->startFen = "1h1h1h1h/8/8/8/8/8/8/4F3 w - - 0 1";
            v->stalemateValue = -VALUE_MATE;
            v->flagPiece[WHITE] = CUSTOM_PIECE_2;
            v->flagRegion[WHITE] = "*8"_bb;
        }
        return v;
    }

    // Three-check chess
    // Check the king three times to win
    // https://lichess.org/variant/threeCheck
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* threecheck_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->startFen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 3+3 0 1";
            v->checkCounting = true;
        }
        return v;
    }
    // Five-check chess
    // Check the king five times to win
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* fivecheck_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = threecheck_variant<VariantFiles, VariantRanks>()->init();
            v->startFen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 5+5 0 1";
            v->nnueAlias = "3check";
        }
        return v;
    }
    // Crazyhouse
    // Chess with piece drops
    // https://en.wikipedia.org/wiki/Crazyhouse
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* crazyhouse_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->variantTemplate = "crazyhouse";
            v->startFen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR[] w KQkq - 0 1";
            v->pieceDrops = true;
            v->capturesToHand = true;
        }
        return v;
    }
    // Loop chess
    // Variant of crazyhouse where promoted pawns are not demoted when captured
    // https://en.wikipedia.org/wiki/Crazyhouse#Variations
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* loop_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = crazyhouse_variant<VariantFiles, VariantRanks>()->init();
            v->dropLoop = true;
            v->nnueAlias = "crazyhouse";
        }
        return v;
    }
    // Chessgi
    // Variant of loop chess where pawns can be dropped to the first rank
    // https://en.wikipedia.org/wiki/Crazyhouse#Variations
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* chessgi_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = loop_variant<VariantFiles, VariantRanks>()->init();
            v->firstRankPawnDrops = true;
            v->nnueAlias = "crazyhouse";
        }
        return v;
    }
    // Bughouse
    // A four player variant where captured pieces are introduced on the other board
    // https://en.wikipedia.org/wiki/Bughouse_chess
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* bughouse_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = crazyhouse_variant<VariantFiles, VariantRanks>()->init();
            v->variantTemplate = "bughouse";
            v->twoBoards = true;
            v->capturesToHand = false;
            v->stalemateValue = -VALUE_MATE;
        }
        return v;
    }
    // Koedem (Bughouse variant)
    // http://schachclub-oetigheim.de/wp-content/uploads/2016/04/Koedem-rules.pdf
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* koedem_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = bughouse_variant<VariantFiles, VariantRanks>()->init();
            v->remove_piece(KING);
            v->add_piece(COMMONER, 'k');
            v->castlingKingPiece[WHITE] = v->castlingKingPiece[BLACK] = COMMONER;
            v->mustDrop = true;
            v->mustDropType = COMMONER;
            v->extinctionValue = -VALUE_MATE;
            v->extinctionPieceTypes = piece_set(COMMONER);
            v->extinctionOpponentPieceCount = 2; // own all kings/commoners
        }
        return v;
    }
    // Pocket Knight chess
    // Each player has an additional knight in hand which can be dropped at any move
    // https://www.chessvariants.com/other.dir/pocket.html
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* pocketknight_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->variantTemplate = "bughouse";
            v->pocketSize = 2;
            v->startFen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR[Nn] w KQkq - 0 1";
            v->pieceDrops = true;
            v->capturesToHand = false;
        }
        return v;
    }
    // Placement/Pre-chess
    // A shuffle variant where the players determine the placing of the back rank pieces
    // https://www.chessvariants.com/link/placement-chess
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* placement_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->variantTemplate = "bughouse";
            v->startFen = "8/pppppppp/8/8/8/8/PPPPPPPP/8[KQRRBBNNkqrrbbnn] w - - 0 1";
            v->mustDrop = true;
            v->pieceDrops = true;
            v->capturesToHand = false;
            v->set_drop_region(WHITE, "*1"_bb);
            v->set_drop_region(BLACK, "*8"_bb);
            v->dropOppositeColoredBishop = true;
            v->castlingDroppedPiece = true;
            v->nnueAlias = "nn-";
        }
        return v;
    }
    // Sittuyin (Burmese chess)
    // Regional chess variant from Myanmar, similar to Makruk but with a setup phase.
    // https://en.wikipedia.org/wiki/Sittuyin
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* sittuyin_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = makruk_variant<VariantFiles, VariantRanks>()->init();
            v->variantTemplate = "bughouse";
            v->pieceToCharTable = "PN.R.F....SKpn.r.f....sk";
            v->startFen = "8/8/4pppp/pppp4/4PPPP/PPPP4/8/8[KFRRSSNNkfrrssnn] w - - 0 1";
            v->add_piece(MET, 'f');
            v->mustDrop = true;
            v->pieceDrops = true;
            v->capturesToHand = false;
            v->set_drop_region(WHITE, "*1 *2 *3"_bb);
            v->set_drop_region(BLACK, "*8 *7 *6"_bb);
            v->sittuyinRookDrop = true;
            v->sittuyinPromotion = true;
            v->set_promotion_region(WHITE, "a8 b7 c6 d5 e5 f6 g7 h8"_bb, PROMOTION_OPTIONAL);
            v->set_promotion_region(BLACK, "a1 b2 c3 d4 e4 f3 g2 h1"_bb, PROMOTION_OPTIONAL);
            v->promotionLimit[FERS] = 1;
            v->immobilityIllegal = false;
            v->countingRule = ASEAN_COUNTING;
            v->nMoveRule = 50;
        }
        return v;
    }
    // S-Chess (aka Seirawan-, or SHarper chess)
    // 8x8 variant introducing the knighted pieces from capablanca chess
    // via gating when a piece first moves from its initial square.
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* seirawan_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->variantTemplate = "seirawan";
            v->pieceToCharTable = "PNBRQ.E..........H...Kpnbrq.e..........h...k";
            v->add_piece(ARCHBISHOP, 'h');
            v->add_piece(CHANCELLOR, 'e');
            v->startFen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR[HEhe] w KQBCDFGkqbcdfg - 0 1";
            v->gating = true;
            v->seirawanGating = true;
            v->promotionPieceTypes[WHITE] = piece_set(ARCHBISHOP) | CHANCELLOR | QUEEN | ROOK | BISHOP | KNIGHT;
            v->promotionPieceTypes[BLACK] = piece_set(ARCHBISHOP) | CHANCELLOR | QUEEN | ROOK | BISHOP | KNIGHT;
        }
        return v;
    }
    // S-House
    // A hybrid variant of S-Chess and Crazyhouse.
    // Pieces in the pocket can either be gated or dropped.
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* shouse_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = seirawan_variant<VariantFiles, VariantRanks>()->init();
            v->variantTemplate = "crazyhouse";
            v->pieceDrops = true;
            v->capturesToHand = true;
        }
        return v;
    }
    // Dragon Chess
    // 8x8 variant invented by Miguel Illescas:
    // https://www.edami.com/dragonchess/
    // Like regular chess, but with an extra piece, the dragon, which moves like
    // an archbishop (i.e. bishop+knight). The dragon can be dropped at an empty
    // square on the back rank instead of making a normal move.
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* dragon_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->variantTemplate = "bughouse";
            v->pieceToCharTable = "PNBRQ............D...Kpnbrq............d...k";
            v->add_piece(ARCHBISHOP, 'd');
            v->startFen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR[Dd] w KQkq - 0 1";
            v->pieceDrops = true;
            v->capturesToHand = false;
            v->set_drop_region(WHITE, "*1"_bb);
            v->set_drop_region(BLACK, "*8"_bb);
            v->promotionPieceTypes[WHITE] = piece_set(ARCHBISHOP) | QUEEN | ROOK | BISHOP | KNIGHT;
            v->promotionPieceTypes[BLACK] = piece_set(ARCHBISHOP) | QUEEN | ROOK | BISHOP | KNIGHT;
        }
        return v;
    }
    // Paradigm chess30
    // 8x8 variant with a bishop+horse hybrid piece replacing bishops
    // https://www.chessvariants.com/rules/paradigm-chess30
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* paradigm_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->remove_piece(BISHOP);
            v->add_piece(CUSTOM_PIECE_1, 'b', "BnN");
            v->promotionPieceTypes[WHITE] = piece_set(QUEEN) | CUSTOM_PIECE_1 | ROOK | KNIGHT;
            v->promotionPieceTypes[BLACK] = piece_set(QUEEN) | CUSTOM_PIECE_1 | ROOK | KNIGHT;
        }
        return v;
    }
    // Base used for most shogi variants
    template<int VariantFiles = 5, int VariantRanks = 5>
    Variant* minishogi_variant_base() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = variant_base<VariantFiles, VariantRanks>()->init();
            v->variantTemplate = "shogi";
            v->maxRank = RANK_5;
            v->maxFile = FILE_E;
            v->reset_pieces();
            v->add_piece(SHOGI_PAWN, 'p');
            v->add_piece(SILVER, 's');
            v->add_piece(GOLD, 'g');
            v->add_piece(BISHOP, 'b');
            v->add_piece(DRAGON_HORSE, 'h');
            v->add_piece(ROOK, 'r');
            v->add_piece(DRAGON, 'd');
            v->add_piece(KING, 'k');
            v->startFen = "rbsgk/4p/5/P4/KGSBR[-] w 0 1";
            v->pieceDrops = true;
            v->capturesToHand = true;
            v->set_promotion_region(WHITE, rank_bb(RANK_5), PROMOTION_OPTIONAL);
            v->set_promotion_region(BLACK, "*1"_bb, PROMOTION_OPTIONAL);
            v->doubleStep = false;
            v->castling = false;
            v->promotedPieceType[SHOGI_PAWN] = GOLD;
            v->promotedPieceType[SILVER]     = GOLD;
            v->promotedPieceType[BISHOP]     = DRAGON_HORSE;
            v->promotedPieceType[ROOK]       = DRAGON;
            v->dropNoDoubled = SHOGI_PAWN;
            v->immobilityIllegal = true;
            v->shogiPawnDropMateIllegal = true;
            v->stalemateValue = -VALUE_MATE;
            v->nFoldRule = 4;
            v->nMoveRule = 0;
            v->perpetualCheckIllegal = true;
        }
        return v;
    }
    // Minishogi
    // 5x5 variant of shogi
    // https://en.wikipedia.org/wiki/Minishogi
    template<int VariantFiles = 5, int VariantRanks = 5>
    Variant* minishogi_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = minishogi_variant_base<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "P.BR.S...G.+.++.+Kp.br.s...g.+.++.+k";
            v->pocketSize = 5;
            v->nFoldValue = -VALUE_MATE;
            v->nFoldValueAbsolute = true;
            v->nnueAlias = "minishogi";
        }
        return v;
    }
    // Kyoto shogi
    // 5x5 variant of shogi with pieces alternating between promotion and demotion
    // https://en.wikipedia.org/wiki/Kyoto_shogi
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* kyotoshogi_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = minishogi_variant_base<VariantFiles, VariantRanks>()->init();
            v->add_piece(LANCE, 'l');
            v->add_piece(SHOGI_KNIGHT, 'n');
            v->startFen = "p+nks+l/5/5/5/+LSK+NP[-] w 0 1";
            v->set_promotion_region(WHITE, AllSquares, PROMOTION_MANDATORY);
            v->set_promotion_region(BLACK, AllSquares, PROMOTION_MANDATORY);
            v->mandatoryPiecePromotion = true;
            v->pieceDemotion = true;
            v->dropPromoted = true;
            v->promotedPieceType[LANCE]        = GOLD;
            v->promotedPieceType[SILVER]       = BISHOP;
            v->promotedPieceType[SHOGI_KNIGHT] = GOLD;
            v->promotedPieceType[SHOGI_PAWN]   = ROOK;
            v->promotedPieceType[GOLD]         = NO_PIECE_TYPE;
            v->promotedPieceType[BISHOP]       = NO_PIECE_TYPE;
            v->promotedPieceType[ROOK]         = NO_PIECE_TYPE;
            v->immobilityIllegal = false;
            v->shogiPawnDropMateIllegal = false;
            v->dropNoDoubled = NO_PIECE_TYPE;
        }
        return v;
    }
    // Micro shogi
    // 4x5 shogi variant where pieces promoted and demote when capturing
    // https://en.wikipedia.org/wiki/Micro_shogi
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* microshogi_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = kyotoshogi_variant<VariantFiles, VariantRanks>()->init();
            v->maxFile = FILE_D;
            v->startFen = "kb+r+l/p3/4/3P/+L+RBK[-] w 0 1";
            v->set_promotion_region(WHITE, AllSquares, PROMOTION_MANDATORY);
            v->set_promotion_region(BLACK, AllSquares, PROMOTION_MANDATORY);
            v->piecePromotionOnCapture = true;
            v->promotedPieceType[LANCE]        = SILVER;
            v->promotedPieceType[BISHOP]       = GOLD;
            v->promotedPieceType[ROOK]         = GOLD;
            v->promotedPieceType[SHOGI_PAWN]   = SHOGI_KNIGHT;
            v->promotedPieceType[SILVER]       = NO_PIECE_TYPE;
            v->promotedPieceType[GOLD]         = NO_PIECE_TYPE;
            v->promotedPieceType[SHOGI_KNIGHT] = NO_PIECE_TYPE;
        }
        return v;
    }
    // Dobutsu
    // Educational shogi variant on a 3x4 board
    // https://en.wikipedia.org/wiki/D%C5%8Dbutsu_sh%C5%8Dgi
    template<int VariantFiles = 3, int VariantRanks = 4>
    Variant* dobutsu_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = minishogi_variant_base<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "C....E...G.+.....Lc....e...g.+.....l";
            v->pocketSize = 3;
            v->maxRank = RANK_4;
            v->maxFile = FILE_C;
            v->reset_pieces();
            v->add_piece(SHOGI_PAWN, 'c');
            v->add_piece(GOLD, 'h');
            v->add_piece(FERS, 'e');
            v->add_piece(WAZIR, 'g');
            v->add_piece(COMMONER, 'l');
            v->startFen = "gle/1c1/1C1/ELG[-] w 0 1";
            v->set_promotion_region(WHITE, "*4"_bb, PROMOTION_MANDATORY);
            v->set_promotion_region(BLACK, "*1"_bb, PROMOTION_MANDATORY);
            v->mandatoryPiecePromotion = true;
            v->immobilityIllegal = false;
            v->shogiPawnDropMateIllegal = false;
            v->extinctionValue = -VALUE_MATE;
            v->extinctionPieceTypes = piece_set(COMMONER);
            v->flagPiece[WHITE] = v->flagPiece[BLACK] = COMMONER;
            v->flagRegion[WHITE] = "*4"_bb;
            v->flagRegion[BLACK] = "*1"_bb;
            v->flagPieceSafe = true;
            v->dropNoDoubled = NO_PIECE_TYPE;
            v->nFoldValue = VALUE_DRAW;
            v->perpetualCheckIllegal = false;
        }
        return v;
    }
    // Goro goro shogi
    // https://en.wikipedia.org/wiki/D%C5%8Dbutsu_sh%C5%8Dgi#Variation
    template<int VariantFiles = 5, int VariantRanks = 6>
    Variant* gorogoroshogi_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = minishogi_variant_base<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "P....S...G.+....+Kp....s...g.+....+k";
            v->pocketSize = 3;
            v->maxRank = RANK_6;
            v->maxFile = FILE_E;
            v->startFen = "sgkgs/5/1ppp1/1PPP1/5/SGKGS[-] w 0 1";
            v->set_promotion_region(WHITE, "*5 *6"_bb, PROMOTION_OPTIONAL);
            v->set_promotion_region(BLACK, "*2 *1"_bb, PROMOTION_OPTIONAL);
        }
        return v;
    }
    // Judkins shogi
    // https://en.wikipedia.org/wiki/Judkins_shogi
    template<int VariantFiles = 6, int VariantRanks = 6>
    Variant* judkinsshogi_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = minishogi_variant_base<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "PNBR.S...G.++++.+Kpnbr.s...g.++++.+k";
            v->maxRank = RANK_6;
            v->maxFile = FILE_F;
            v->add_piece(SHOGI_KNIGHT, 'n');
            v->startFen = "rbnsgk/5p/6/6/P5/KGSNBR[-] w 0 1";
            v->set_promotion_region(WHITE, "*5 *6"_bb, PROMOTION_OPTIONAL);
            v->set_promotion_region(BLACK, "*2 *1"_bb, PROMOTION_OPTIONAL);
            v->promotedPieceType[SHOGI_KNIGHT] = GOLD;
        }
        return v;
    }
    // Tori shogi
    // https://en.wikipedia.org/wiki/Tori_shogi
    template<int VariantFiles = 7, int VariantRanks = 7>
    Variant* torishogi_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = variant_base<VariantFiles, VariantRanks>()->init();
            v->variantTemplate = "shogi";
            v->pieceToCharTable = "S.....FLR.C+.....+.PKs.....flr.c+.....+.pk";
            v->maxRank = RANK_7;
            v->maxFile = FILE_G;
            v->reset_pieces();
            v->add_piece(SHOGI_PAWN, 's');
            v->add_piece(KING, 'k');
            v->add_piece(CUSTOM_PIECE_1, 'f', "FsfW"); // falcon
            v->add_piece(CUSTOM_PIECE_2, 'c', "FvW"); // crane
            v->add_piece(CUSTOM_PIECE_3, 'l', "fRrbBlbF"); // left quail
            v->add_piece(CUSTOM_PIECE_4, 'r', "fRlbBrbF"); // right quail
            v->add_piece(CUSTOM_PIECE_5, 'p', "bFfD"); // pheasant
            v->add_piece(CUSTOM_PIECE_6, 'g', "fAbD"); // goose
            v->add_piece(CUSTOM_PIECE_7, 'e', "KbRfBbF2"); // eagle
            v->startFen = "rpckcpl/3f3/sssssss/2s1S2/SSSSSSS/3F3/LPCKCPR[-] w 0 1";
            v->pieceDrops = true;
            v->capturesToHand = true;
            v->set_promotion_region(WHITE, "*6 *7"_bb, PROMOTION_MANDATORY);
            v->set_promotion_region(BLACK, "*2 *1"_bb, PROMOTION_MANDATORY);
            v->doubleStep = false;
            v->castling = false;
            v->promotedPieceType[SHOGI_PAWN]    = CUSTOM_PIECE_6; // swallow promotes to goose
            v->promotedPieceType[CUSTOM_PIECE_1] = CUSTOM_PIECE_7; // falcon promotes to eagle
            v->mandatoryPiecePromotion = true;
            v->dropNoDoubled = SHOGI_PAWN;
            v->dropNoDoubledCount = 2;
            v->immobilityIllegal = true;
            v->shogiPawnDropMateIllegal = true;
            v->stalemateValue = -VALUE_MATE;
            v->nFoldValue = VALUE_MATE;
            v->nFoldRule = 4;
            v->nMoveRule = 0;
            v->perpetualCheckIllegal = true;
        }
        return v;
    }
    // EuroShogi
    // https://en.wikipedia.org/wiki/EuroShogi
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* euroshogi_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = minishogi_variant_base<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "PNBR.....G.++++Kpnbr.....g.++++k";
            v->maxRank = RANK_8;
            v->maxFile = FILE_H;
            v->add_piece(CUSTOM_PIECE_1, 'n', "fNsW");
            v->startFen = "1nbgkgn1/1r4b1/pppppppp/8/8/PPPPPPPP/1B4R1/1NGKGBN1[-] w 0 1";
            v->set_promotion_region(WHITE, "*6 *7 *8"_bb, PROMOTION_MANDATORY);
            v->set_promotion_region(BLACK, "*3 *2 *1"_bb, PROMOTION_MANDATORY);
            v->promotedPieceType[CUSTOM_PIECE_1] = GOLD;
            v->mandatoryPiecePromotion = true;
        }
        return v;
    }
    // Los Alamos chess
    // https://en.wikipedia.org/wiki/Los_Alamos_chess
    template<int VariantFiles = 6, int VariantRanks = 6>
    Variant* losalamos_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "PN.RQ................Kpn.rq................k";
            v->maxRank = RANK_6;
            v->maxFile = FILE_F;
            v->remove_piece(BISHOP);
            v->startFen = "rnqknr/pppppp/6/6/PPPPPP/RNQKNR w - - 0 1";
            v->set_promotion_region(WHITE, "*6"_bb, PROMOTION_MANDATORY);
            v->set_promotion_region(BLACK, "*1"_bb, PROMOTION_MANDATORY);
            v->promotionPieceTypes[WHITE] = piece_set(QUEEN) | ROOK | KNIGHT;
            v->promotionPieceTypes[BLACK] = piece_set(QUEEN) | ROOK | KNIGHT;
            v->doubleStep = false;
            v->castling = false;
        }
        return v;
    }
    // Gardner's minichess
    // https://en.wikipedia.org/wiki/Minichess#5%C3%975_chess
    template<int VariantFiles = 5, int VariantRanks = 5>
    Variant* gardner_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->maxRank = RANK_5;
            v->maxFile = FILE_E;
            v->startFen = "rnbqk/ppppp/5/PPPPP/RNBQK w - - 0 1";
            v->set_promotion_region(WHITE, "*5"_bb, PROMOTION_MANDATORY);
            v->set_promotion_region(BLACK, "*1"_bb, PROMOTION_MANDATORY);
            v->doubleStep = false;
            v->castling = false;
        }
        return v;
    }
    // Almost chess
    // Queens are replaced by chancellors
    // https://en.wikipedia.org/wiki/Almost_chess
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* almost_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "PNBR............CKpnbr............ck";
            v->remove_piece(QUEEN);
            v->add_piece(CHANCELLOR, 'c');
            v->startFen = "rnbckbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBCKBNR w KQkq - 0 1";
            v->promotionPieceTypes[WHITE] = piece_set(CHANCELLOR) | ROOK | BISHOP | KNIGHT;
            v->promotionPieceTypes[BLACK] = piece_set(CHANCELLOR) | ROOK | BISHOP | KNIGHT;
        }
        return v;
    }
    // Sort of almost chess
    // One queen is replaced by a chancellor
    // https://en.wikipedia.org/wiki/Almost_chess#Sort_of_almost_chess
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* sortofalmost_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant<VariantFiles, VariantRanks>();
            v->pieceToCharTable = "PNBRQ...........CKpnbrq...........ck";
            v->add_piece(CHANCELLOR, 'c');
            v->startFen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBCKBNR w KQkq - 0 1";
            v->promotionPieceTypes[WHITE] = piece_set(CHANCELLOR) | ROOK | BISHOP | KNIGHT;
            v->promotionPieceTypes[BLACK] = piece_set(QUEEN) | ROOK | BISHOP | KNIGHT;
        }
        return v;
    }
    // Chigorin chess
    // Asymmetric variant with knight vs. bishop movements
    // https://www.chessvariants.com/diffsetup.dir/chigorin.html
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* chigorin_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "PNBR............CKpnbrq............k";
            v->add_piece(CHANCELLOR, 'c');
            v->startFen = "rbbqkbbr/pppppppp/8/8/8/8/PPPPPPPP/RNNCKNNR w KQkq - 0 1";
            v->promotionPieceTypes[WHITE] = piece_set(CHANCELLOR) | ROOK | KNIGHT;
            v->promotionPieceTypes[BLACK] = piece_set(QUEEN) | ROOK | BISHOP;
        }
        return v;
    }
    // Perfect chess
    // https://www.chessvariants.com/diffmove.dir/perfectchess.html
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* perfect_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->add_piece(CHANCELLOR, 'c');
            v->add_piece(ARCHBISHOP, 'm');
            v->add_piece(AMAZON, 'g');
            v->startFen = "cmqgkbnr/pppppppp/8/8/8/8/PPPPPPPP/CMQGKBNR w KQkq - 0 1";
            v->promotionPieceTypes[WHITE] = piece_set(AMAZON) | CHANCELLOR | ARCHBISHOP | QUEEN | ROOK | BISHOP | KNIGHT;
            v->promotionPieceTypes[BLACK] = piece_set(AMAZON) | CHANCELLOR | ARCHBISHOP | QUEEN | ROOK | BISHOP | KNIGHT;
            v->castlingRookPieces[WHITE] = v->castlingRookPieces[BLACK] |= piece_set(CHANCELLOR);
        }
        return v;
    }
    // Spartan chess
    // https://www.chessvariants.com/rules/spartan-chess
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* spartan_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = threekings_variant<VariantFiles, VariantRanks>()->init();
            v->add_piece(DRAGON, 'g');
            v->add_piece(ARCHBISHOP, 'w');
            v->add_piece(CUSTOM_PIECE_1, 'h', "fmFfcWimA");
            v->add_piece(CUSTOM_PIECE_2, 'l', "FAsmW");
            v->add_piece(CUSTOM_PIECE_3, 'c', "WD");
            v->startFen = "lgkcckwl/hhhhhhhh/8/8/8/8/PPPPPPPP/RNBQKBNR w KQ - 0 1";
            v->mainPromotionPawnType[BLACK] = CUSTOM_PIECE_1;
            v->promotionPawnTypes[BLACK] = piece_set(CUSTOM_PIECE_1);
            v->nMoveRuleTypes[BLACK] = piece_set(CUSTOM_PIECE_1);
            v->promotionPieceTypes[BLACK] = piece_set(COMMONER) | DRAGON | ARCHBISHOP | CUSTOM_PIECE_2 | CUSTOM_PIECE_3;
            v->promotionLimit[COMMONER] = 2;
            v->enPassantRegion[WHITE] = 0;
            v->enPassantRegion[BLACK] = 0;
            v->extinctionPieceCount = 0;
            v->extinctionPseudoRoyal = true;
            v->dupleCheck = true;
        }
        return v;
    }
    // Shatar (Mongolian chess)
    // https://en.wikipedia.org/wiki/Shatar
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* shatar_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "PNBR..........J......Kpnbr..........j......k";
            v->remove_piece(QUEEN);
            v->add_piece(BERS, 'j');
            v->startFen = "rnbjkbnr/ppp1pppp/8/3p4/3P4/8/PPP1PPPP/RNBJKBNR w - - 0 1";
            v->promotionPieceTypes[WHITE] = piece_set(BERS);
            v->promotionPieceTypes[BLACK] = piece_set(BERS);
            v->doubleStep = false;
            v->castling = false;
            v->extinctionValue = VALUE_DRAW; // Robado
            v->extinctionPieceTypes = piece_set(ALL_PIECES);
            v->extinctionPieceCount = 1;
            v->shatarMateRule = true;
        }
        return v;
    }
    // Coregal chess
    // Queens are also subject to check and checkmate
    // https://www.chessvariants.com/winning.dir/coregal.html
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* coregal_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->extinctionValue = -VALUE_MATE;
            v->extinctionPieceTypes = piece_set(QUEEN);
            v->extinctionPseudoRoyal = true;
            v->extinctionPieceCount = 64; // no matter how many queens, all are royal
        }
        return v;
    }
    // Clobber
    // https://en.wikipedia.org/wiki/Clobber
    template<int VariantFiles = 5, int VariantRanks = 6>
    Variant* clobber_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "P.................p.................";
            v->maxRank = RANK_6;
            v->maxFile = FILE_E;
            v->reset_pieces();
            v->add_piece(CLOBBER_PIECE, 'p');
            v->startFen = "PpPpP/pPpPp/PpPpP/pPpPp/PpPpP/pPpPp w 0 1";
            v->doubleStep = false;
            v->castling = false;
            v->stalemateValue = -VALUE_MATE;
            v->immobilityIllegal = false;
        }
        return v;
    }
    // Breakthrough
    // https://en.wikipedia.org/wiki/Breakthrough_(board_game)
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* breakthrough_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "P.................p.................";
            v->reset_pieces();
            v->add_piece(BREAKTHROUGH_PIECE, 'p');
            v->startFen = "pppppppp/pppppppp/8/8/8/8/PPPPPPPP/PPPPPPPP w 0 1";
            v->doubleStep = false;
            v->castling = false;
            v->stalemateValue = -VALUE_MATE;
            v->flagPiece[WHITE] = v->flagPiece[BLACK] = BREAKTHROUGH_PIECE;
            v->flagRegion[WHITE] = "*8"_bb;
            v->flagRegion[BLACK] = "*1"_bb;
        }
        return v;
    }
    // Ataxx
    // https://en.wikipedia.org/wiki/Ataxx
    template<int VariantFiles = 7, int VariantRanks = 7>
    Variant* ataxx_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "P.................p.................";
            v->maxRank = RANK_7;
            v->maxFile = FILE_G;
            v->reset_pieces();
            v->add_piece(CUSTOM_PIECE_1, 'p', "mDmNmA");
            v->startFen = "P5p/7/7/7/7/7/p5P w 0 1";
            v->pieceDrops = true;
            v->doubleStep = false;
            v->castling = false;
            v->immobilityIllegal = false;
            v->stalemateValue = -VALUE_MATE;
            v->stalematePieceCount = true;
            v->passOnStalemate[WHITE] = true;
            v->passOnStalemate[BLACK] = true;
            v->enclosingDrop = ATAXX;
            v->flipEnclosedPieces = ATAXX;
            v->materialCounting = UNWEIGHTED_MATERIAL;
            v->adjudicateFullBoard = true;
            v->nMoveRule = 0;
            v->freeDrops = true;
        }
        return v;
    }
    // Flipersi
    // https://en.wikipedia.org/wiki/Reversi
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* flipersi_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "P.................p.................";
            v->maxRank = RANK_8;
            v->maxFile = FILE_H;
            v->reset_pieces();
            v->add_piece(IMMOBILE_PIECE, 'p');
            v->startFen = "8/8/8/8/8/8/8/8[PPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPpppppppppppppppppppppppppppppppp] w 0 1";
            v->pieceDrops = true;
            v->doubleStep = false;
            v->castling = false;
            v->immobilityIllegal = false;
            v->stalemateValue = -VALUE_MATE;
            v->stalematePieceCount = true;
            v->passOnStalemate[WHITE] = false;
            v->passOnStalemate[BLACK] = false;
            v->enclosingDrop = REVERSI;
            v->enclosingDropStart = "d4 e4 d5 e5"_bb;
            v->flipEnclosedPieces = REVERSI;
            v->materialCounting = UNWEIGHTED_MATERIAL;
            v->adjudicateFullBoard = true;
        }
        return v;
    }
    // Flipello
    // https://en.wikipedia.org/wiki/Reversi#Othello
    template<int VariantFiles = 8, int VariantRanks = 8>
    Variant* flipello_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = flipersi_variant<VariantFiles, VariantRanks>()->init();
            v->startFen = "8/8/8/3pP3/3Pp3/8/8/8[PPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPpppppppppppppppppppppppppppppppppppppppppppppppppppppppppppp] w 0 1";
            v->passOnStalemate[WHITE] = true;
            v->passOnStalemate[BLACK] = true;
        }
        return v;
    }
    // Minixiangqi
    // http://mlwi.magix.net/bg/minixiangqi.htm
    template<int VariantFiles = 7, int VariantRanks = 7>
    Variant* minixiangqi_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->variantTemplate = "xiangqi";
            v->pieceToCharTable = "PN.R.....K.C.pn.r.....k.c.";
            v->maxRank = RANK_7;
            v->maxFile = FILE_G;
            v->reset_pieces();
            v->add_piece(ROOK, 'r');
            v->add_piece(HORSE, 'n', 'h');
            v->add_piece(KING, 'k');
            v->add_piece(CANNON, 'c');
            v->add_piece(SOLDIER, 'p');
            v->startFen = "rcnkncr/p1ppp1p/7/7/7/P1PPP1P/RCNKNCR w - - 0 1";
            v->mobilityRegion[WHITE][KING] = ("*1 *2 *3"_bb) & ("c* d* e*"_bb);
            v->mobilityRegion[BLACK][KING] = ("*5 *6 *7"_bb) & ("c* d* e*"_bb);
            v->kingType = WAZIR;
            v->doubleStep = false;
            v->castling = false;
            v->stalemateValue = -VALUE_MATE;
            //v->nFoldValue = VALUE_MATE;
            v->perpetualCheckIllegal = true;
            v->flyingGeneral = true;
        }
        return v;
    }
    // Shogi (Japanese chess)
    // https://en.wikipedia.org/wiki/Shogi
    template<int VariantFiles = 9, int VariantRanks = 9>
    Variant* shogi_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = minishogi_variant_base<VariantFiles, VariantRanks>()->init();
            v->maxRank = RANK_9;
            v->maxFile = FILE_I;
            v->add_piece(LANCE, 'l');
            v->add_piece(SHOGI_KNIGHT, 'n');
            v->startFen = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL[-] w 0 1";
            v->set_promotion_region(WHITE, "*7 *8 *9"_bb, PROMOTION_OPTIONAL);
            v->set_promotion_region(BLACK, "*3 *2 *1"_bb, PROMOTION_OPTIONAL);
            v->promotedPieceType[LANCE]        = GOLD;
            v->promotedPieceType[SHOGI_KNIGHT] = GOLD;
        }
        return v;
    }
    // Check-Shogi
    // Shogi variant with check counting enabled
    template<int VariantFiles = 9, int VariantRanks = 9>
    Variant* checkshogi_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = shogi_variant<VariantFiles, VariantRanks>()->init();
            v->checkCounting = true;
        }
        return v;
    }
    // Sho-Shogi
    // 16-th century shogi variant with one additional piece and no drops
    // https://en.wikipedia.org/wiki/Sho_shogi
    template<int VariantFiles = 9, int VariantRanks = 9>
    Variant* shoshogi_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = shogi_variant<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "PNBRLSE..G.+.++.++Kpnbrlse..g.+.++.++k";
            v->remove_piece(KING);
            v->add_piece(COMMONER, 'k');
            v->add_piece(CUSTOM_PIECE_1, 'e', "FsfW"); // drunk elephant
            v->startFen = "lnsgkgsnl/1r2e2b1/ppppppppp/9/9/9/PPPPPPPPP/1B2E2R1/LNSGKGSNL w 0 1";
            v->capturesToHand = false;
            v->pieceDrops = false;
            v->promotedPieceType[CUSTOM_PIECE_1] = COMMONER;
            v->castlingKingPiece[WHITE] = v->castlingKingPiece[BLACK] = COMMONER;
            v->extinctionValue = -VALUE_MATE;
            v->extinctionPieceTypes = piece_set(COMMONER);
            v->extinctionPseudoRoyal = true;
            v->extinctionPieceCount = 0;
        }
        return v;
    }
    // Yari shogi
    // https://en.wikipedia.org/wiki/Yari_shogi
    template<int VariantFiles = 7, int VariantRanks = 9>
    Variant* yarishogi_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = variant_base<VariantFiles, VariantRanks>()->init();
            v->variantTemplate = "shogi";
            v->pieceToCharTable = "PNBR.......++++Kpnbr.......++++k";
            v->maxRank = RANK_9;
            v->maxFile = FILE_G;
            v->reset_pieces();
            v->add_piece(KING, 'k');
            v->add_piece(SHOGI_PAWN, 'p');
            v->add_piece(ROOK, 'l');
            v->add_piece(CUSTOM_PIECE_1, 'n', "fRffN"); // Yari knight
            v->add_piece(CUSTOM_PIECE_2, 'b', "fFfR"); // Yari bishop
            v->add_piece(CUSTOM_PIECE_3, 'r', "frlR"); // Yari rook
            v->add_piece(CUSTOM_PIECE_4, 'g', "WfFbR"); // Yari gold
            v->add_piece(CUSTOM_PIECE_5, 's', "fKbR"); // Yari silver
            v->startFen = "rnnkbbr/7/ppppppp/7/7/7/PPPPPPP/7/RBBKNNR[-] w 0 1";
            v->set_promotion_region(WHITE, "*7 *8 *9"_bb, PROMOTION_OPTIONAL);
            v->set_promotion_region(BLACK, "*3 *2 *1"_bb, PROMOTION_OPTIONAL);
            v->promotedPieceType[SHOGI_PAWN] = CUSTOM_PIECE_5;
            v->promotedPieceType[CUSTOM_PIECE_1] = CUSTOM_PIECE_4;
            v->promotedPieceType[CUSTOM_PIECE_2] = CUSTOM_PIECE_4;
            v->promotedPieceType[CUSTOM_PIECE_3] = ROOK;
            v->pieceDrops = true;
            v->capturesToHand = true;
            v->doubleStep = false;
            v->castling = false;
            v->dropNoDoubled = SHOGI_PAWN;
            v->immobilityIllegal = true;
            v->shogiPawnDropMateIllegal = false;
            v->stalemateValue = -VALUE_MATE;
            v->nFoldRule = 3;
            v->nMoveRule = 0;
            v->perpetualCheckIllegal = true;
        }
        return v;
    }
    // Okisaki shogi
    // https://en.wikipedia.org/wiki/Okisaki_shogi
    template<int VariantFiles = 10, int VariantRanks = 10>
    Variant* okisakishogi_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = minishogi_variant_base<VariantFiles, VariantRanks>()->init();
            v->maxRank = RANK_10;
            v->maxFile = FILE_J;
            v->add_piece(CUSTOM_PIECE_1, 'l', "vR"); // Vertical slider
            v->add_piece(KNIGHT, 'n');
            v->add_piece(QUEEN, 'q');
            v->startFen = "lnsgkqgsnl/1r6b1/pppppppppp/10/10/10/10/PPPPPPPPPP/1B6R1/LNSGQKGSNL[-] w 0 1";
            v->set_promotion_region(WHITE, "*8 *9 *10"_bb, PROMOTION_OPTIONAL);
            v->set_promotion_region(BLACK, "*3 *2 *1"_bb, PROMOTION_OPTIONAL);
            v->promotedPieceType[CUSTOM_PIECE_1] = GOLD;
            v->promotedPieceType[KNIGHT] = GOLD;
        }
        return v;
    }
    // Capablanca chess
    // https://en.wikipedia.org/wiki/Capablanca_chess
    template<int VariantFiles = 10, int VariantRanks = 8>
    Variant* capablanca_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "PNBRQ..AC............Kpnbrq..ac............k";
            v->maxRank = RANK_8;
            v->maxFile = FILE_J;
            v->castlingKingsideFile = FILE_I;
            v->castlingQueensideFile = FILE_C;
            v->add_piece(ARCHBISHOP, 'a');
            v->add_piece(CHANCELLOR, 'c');
            v->startFen = "rnabqkbcnr/pppppppppp/10/10/10/10/PPPPPPPPPP/RNABQKBCNR w KQkq - 0 1";
            v->promotionPieceTypes[WHITE] = piece_set(ARCHBISHOP) | CHANCELLOR | QUEEN | ROOK | BISHOP | KNIGHT;
            v->promotionPieceTypes[BLACK] = piece_set(ARCHBISHOP) | CHANCELLOR | QUEEN | ROOK | BISHOP | KNIGHT;
        }
        return v;
    }
    // Capahouse
    // Capablanca chess with crazyhouse-style piece drops
    // https://www.pychess.org/variant/capahouse
    template<int VariantFiles = 10, int VariantRanks = 8>
    Variant* capahouse_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = capablanca_variant<VariantFiles, VariantRanks>()->init();
            v->startFen = "rnabqkbcnr/pppppppppp/10/10/10/10/PPPPPPPPPP/RNABQKBCNR[] w KQkq - 0 1";
            v->pieceDrops = true;
            v->capturesToHand = true;
        }
        return v;
    }
    // Capablanca random chess (CRC)
    // Shuffle variant of capablanca chess
    // https://en.wikipedia.org/wiki/Capablanca_random_chess
    template<int VariantFiles = 10, int VariantRanks = 8>
    Variant* caparandom_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = capablanca_variant<VariantFiles, VariantRanks>()->init();
            v->chess960 = true;
            v->nnueAlias = "capablanca";
        }
        return v;
    }
    // Gothic chess
    // Capablanca chess with changed starting position
    // https://www.chessvariants.com/large.dir/gothicchess.html
    template<int VariantFiles = 10, int VariantRanks = 8>
    Variant* gothic_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = capablanca_variant<VariantFiles, VariantRanks>()->init();
            v->startFen = "rnbqckabnr/pppppppppp/10/10/10/10/PPPPPPPPPP/RNBQCKABNR w KQkq - 0 1";
            v->nnueAlias = "capablanca";
        }
        return v;
    }
    // Janus chess
    // 10x8 variant with two archbishops per side
    // https://en.wikipedia.org/wiki/Janus_Chess
    template<int VariantFiles = 10, int VariantRanks = 8>
    Variant* janus_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "PNBRQ............J...Kpnbrq............j...k";
            v->maxRank = RANK_8;
            v->maxFile = FILE_J;
            v->castlingKingsideFile = FILE_I;
            v->castlingQueensideFile = FILE_B;
            v->add_piece(ARCHBISHOP, 'j');
            v->startFen = "rjnbkqbnjr/pppppppppp/10/10/10/10/PPPPPPPPPP/RJNBKQBNJR w KQkq - 0 1";
            v->promotionPieceTypes[WHITE] = piece_set(ARCHBISHOP) | QUEEN | ROOK | BISHOP | KNIGHT;
            v->promotionPieceTypes[BLACK] = piece_set(ARCHBISHOP) | QUEEN | ROOK | BISHOP | KNIGHT;
        }
        return v;
    }
    // Modern chess
    // 9x9 variant with archbishops
    // https://en.wikipedia.org/wiki/Modern_chess
    template<int VariantFiles = 9, int VariantRanks = 9>
    Variant* modern_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "PNBRQ..M.............Kpnbrq..m.............k";
            v->maxRank = RANK_9;
            v->maxFile = FILE_I;
            v->set_promotion_region(WHITE, "*9"_bb, PROMOTION_MANDATORY);
            v->set_promotion_region(BLACK, "*1"_bb, PROMOTION_MANDATORY);
            v->doubleStepRegion[WHITE] = "*2"_bb;
            v->doubleStepRegion[BLACK] = "*8"_bb;
            v->castlingKingsideFile = FILE_G;
            v->castlingQueensideFile = FILE_C;
            v->add_piece(ARCHBISHOP, 'm');
            v->startFen = "rnbqkmbnr/ppppppppp/9/9/9/9/9/PPPPPPPPP/RNBMKQBNR w KQkq - 0 1";
            v->promotionPieceTypes[WHITE] = piece_set(ARCHBISHOP) | QUEEN | ROOK | BISHOP | KNIGHT;
            v->promotionPieceTypes[BLACK] = piece_set(ARCHBISHOP) | QUEEN | ROOK | BISHOP | KNIGHT;
        }
        return v;
    }
    // Chancellor chess
    // 9x9 variant with chancellors
    // https://en.wikipedia.org/wiki/Chancellor_chess
    template<int VariantFiles = 9, int VariantRanks = 9>
    Variant* chancellor_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "PNBRQ...........CKpnbrq...........ck";
            v->maxRank = RANK_9;
            v->maxFile = FILE_I;
            v->set_promotion_region(WHITE, "*9"_bb, PROMOTION_MANDATORY);
            v->set_promotion_region(BLACK, "*1"_bb, PROMOTION_MANDATORY);
            v->doubleStepRegion[WHITE] = "*2"_bb;
            v->doubleStepRegion[BLACK] = "*8"_bb;
            v->castlingKingsideFile = FILE_G;
            v->castlingQueensideFile = FILE_C;
            v->add_piece(CHANCELLOR, 'c');
            v->startFen = "rnbqkcnbr/ppppppppp/9/9/9/9/9/PPPPPPPPP/RNBQKCNBR w KQkq - 0 1";
            v->promotionPieceTypes[WHITE] = piece_set(CHANCELLOR) | QUEEN | ROOK | BISHOP | KNIGHT;
            v->promotionPieceTypes[BLACK] = piece_set(CHANCELLOR) | QUEEN | ROOK | BISHOP | KNIGHT;
        }
        return v;
    }
    // Embassy chess
    // Capablanca chess with different starting position
    // https://en.wikipedia.org/wiki/Embassy_chess
    template<int VariantFiles = 10, int VariantRanks = 8>
    Variant* embassy_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = capablanca_variant<VariantFiles, VariantRanks>()->init();
            v->castlingKingsideFile = FILE_H;
            v->castlingQueensideFile = FILE_B;
            v->startFen = "rnbqkcabnr/pppppppppp/10/10/10/10/PPPPPPPPPP/RNBQKCABNR w KQkq - 0 1";
            v->nnueAlias = "capablanca";
        }
        return v;
    }
    // Centaur chess (aka Royal Court)
    // 10x8 variant with a knight+commoner compound
    // https://www.chessvariants.com/large.dir/contest/royalcourt.html
    template<int VariantFiles = 10, int VariantRanks = 8>
    Variant* centaur_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "PNBRQ...............CKpnbrq...............ck";
            v->maxRank = RANK_8;
            v->maxFile = FILE_J;
            v->castlingKingsideFile = FILE_I;
            v->castlingQueensideFile = FILE_C;
            v->add_piece(CENTAUR, 'c');
            v->startFen = "rcnbqkbncr/pppppppppp/10/10/10/10/PPPPPPPPPP/RCNBQKBNCR w KQkq - 0 1";
            v->promotionPieceTypes[WHITE] = piece_set(CENTAUR) | QUEEN | ROOK | BISHOP | KNIGHT;
            v->promotionPieceTypes[BLACK] = piece_set(CENTAUR) | QUEEN | ROOK | BISHOP | KNIGHT;
        }
        return v;
    }
    // Gustav III chess
    // 10x8 variant with an amazon piece and wall squares
    // https://www.chessvariants.com/play/gustav-iiis-chess
    template<int VariantFiles = 10, int VariantRanks = 8>
    Variant* gustav3_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "PNBRQ.............AKpnbrq.............ak";
            v->maxRank = RANK_8;
            v->maxFile = FILE_J;
            v->castlingKingsideFile = FILE_H;
            v->castlingQueensideFile = FILE_D;
            v->add_piece(AMAZON, 'a');
            v->startFen = "arnbqkbnra/*pppppppp*/*8*/*8*/*8*/*8*/*PPPPPPPP*/ARNBQKBNRA w KQkq - 0 1";
            v->promotionPieceTypes[WHITE] = piece_set(AMAZON) | QUEEN | ROOK | BISHOP | KNIGHT;
            v->promotionPieceTypes[BLACK] = piece_set(AMAZON) | QUEEN | ROOK | BISHOP | KNIGHT;
        }
        return v;
    }
    // Jeson mor
    // Mongolian chess variant with knights only and a king of the hill like goal
    // https://en.wikipedia.org/wiki/Jeson_Mor
    template<int VariantFiles = 9, int VariantRanks = 9>
    Variant* jesonmor_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->maxRank = RANK_9;
            v->maxFile = FILE_I;
            v->reset_pieces();
            v->add_piece(KNIGHT, 'n');
            v->startFen = "nnnnnnnnn/9/9/9/9/9/9/9/NNNNNNNNN w - - 0 1";
            v->doubleStep = false;
            v->castling = false;
            v->stalemateValue = -VALUE_MATE;
            v->flagPiece[WHITE] = v->flagPiece[BLACK] = KNIGHT;
            v->flagRegion[WHITE] = "e5"_bb;
            v->flagRegion[BLACK] = "e5"_bb;
            v->flagMove = true;
            // we could remove the useless extra move when the flag piece can not be captured
            // v->flagPieceSafe = true;
        }
        return v;
    }
    // Courier chess
    // Medieval variant of Shatranj on a 12x8 board
    // https://en.wikipedia.org/wiki/Courier_chess
    template<int VariantFiles = 12, int VariantRanks = 8>
    Variant* courier_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->maxRank = RANK_8;
            v->maxFile = FILE_L;
            v->remove_piece(QUEEN);
            v->add_piece(ALFIL, 'e');
            v->add_piece(FERS, 'f');
            v->add_piece(COMMONER, 'm');
            v->add_piece(WAZIR, 'w');
            v->startFen = "rnebmk1wbenr/1ppppp1pppp1/6f5/p5p4p/P5P4P/6F5/1PPPPP1PPPP1/RNEBMK1WBENR w - - 0 1";
            v->promotionPieceTypes[WHITE] = piece_set(FERS);
            v->promotionPieceTypes[BLACK] = piece_set(FERS);
            v->doubleStep = false;
            v->castling = false;
            v->baringRule = true;
            v->stalemateValue = -VALUE_MATE;
        }
        return v;
    }
    // Grand chess
    // 10x10 variant with chancellors and archbishops
    // https://en.wikipedia.org/wiki/Grand_chess
    template<int VariantFiles = 10, int VariantRanks = 10>
    Variant* grand_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->variantTemplate = "grand";
            v->pieceToCharTable = "PNBRQ..AC............Kpnbrq..ac............k";
            v->maxRank = RANK_10;
            v->maxFile = FILE_J;
            v->add_piece(ARCHBISHOP, 'a');
            v->add_piece(CHANCELLOR, 'c');
            v->startFen = "r8r/1nbqkcabn1/pppppppppp/10/10/10/10/PPPPPPPPPP/1NBQKCABN1/R8R w - - 0 1";
            v->promotionPieceTypes[WHITE] = piece_set(ARCHBISHOP) | CHANCELLOR | QUEEN | ROOK | BISHOP | KNIGHT;
            v->promotionPieceTypes[BLACK] = piece_set(ARCHBISHOP) | CHANCELLOR | QUEEN | ROOK | BISHOP | KNIGHT;
            v->set_promotion_region(WHITE, "*8 *9 *10"_bb, PROMOTION_OPTIONAL);
            v->set_promotion_region(BLACK, "*3 *2 *1"_bb, PROMOTION_OPTIONAL);
            v->promotionLimit[ARCHBISHOP] = 1;
            v->promotionLimit[CHANCELLOR] = 1;
            v->promotionLimit[QUEEN] = 1;
            v->promotionLimit[ROOK] = 2;
            v->promotionLimit[BISHOP] = 2;
            v->promotionLimit[KNIGHT] = 2;
            v->mandatoryPawnPromotion = false;
            v->immobilityIllegal = true;
            v->doubleStepRegion[WHITE] = "*3"_bb;
            v->doubleStepRegion[BLACK] = "*8"_bb;
            v->castling = false;
        }
        return v;
    }
    // Opulent chess
    // Variant of Grand chess with two extra pieces
    // https://www.chessvariants.com/rules/opulent-chess
    template<int VariantFiles = 10, int VariantRanks = 10>
    Variant* opulent_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = grand_variant<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "PNBRQ..AC....W.......LKpnbrq..ac....w.......lk";
            v->remove_piece(KNIGHT);
            v->add_piece(CUSTOM_PIECE_1, 'n', "NW");
            v->add_piece(CUSTOM_PIECE_2, 'w', "CF");
            v->add_piece(CUSTOM_PIECE_3, 'l', "FDH");
            v->startFen = "rw6wr/clbnqknbla/pppppppppp/10/10/10/10/PPPPPPPPPP/CLBNQKNBLA/RW6WR w - - 0 1";
            v->promotionPieceTypes[WHITE] &= ~piece_set(KNIGHT);
            v->promotionPieceTypes[WHITE] |= CUSTOM_PIECE_1;
            v->promotionPieceTypes[WHITE] |= CUSTOM_PIECE_2;
            v->promotionPieceTypes[WHITE] |= CUSTOM_PIECE_3;
            v->promotionPieceTypes[BLACK] = v->promotionPieceTypes[WHITE];
            v->promotionLimit[CUSTOM_PIECE_1] = 2;
            v->promotionLimit[CUSTOM_PIECE_2] = 2;
            v->promotionLimit[CUSTOM_PIECE_3] = 2;
        }
        return v;
    }
    // Tencubed
    // https://www.chessvariants.com/contests/10/tencubedchess.html
    template<int VariantFiles = 10, int VariantRanks = 10>
    Variant* tencubed_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "PNBRQ.CAM...........WKpnbrq.cam...........wk";
            v->maxRank = RANK_10;
            v->maxFile = FILE_J;
            v->startFen = "2cwamwc2/1rnbqkbnr1/pppppppppp/10/10/10/10/PPPPPPPPPP/1RNBQKBNR1/2CWAMWC2 w - - 0 1";
            v->add_piece(ARCHBISHOP, 'a');
            v->add_piece(CHANCELLOR, 'm');
            v->add_piece(CUSTOM_PIECE_1, 'c', "DAW"); // Champion
            v->add_piece(CUSTOM_PIECE_2, 'w', "CF"); // Wizard
            v->promotionPieceTypes[WHITE] = piece_set(ARCHBISHOP) | CHANCELLOR | QUEEN;
            v->promotionPieceTypes[BLACK] = piece_set(ARCHBISHOP) | CHANCELLOR | QUEEN;
            v->set_promotion_region(WHITE, "*10"_bb, PROMOTION_MANDATORY);
            v->set_promotion_region(BLACK, "*1"_bb, PROMOTION_MANDATORY);
            v->doubleStepRegion[WHITE] = "*3"_bb;
            v->doubleStepRegion[BLACK] = "*8"_bb;
            v->castling = false;
        }
        return v;
    }
    // Omicron chess
    // Omega chess on a 12x10 board
    // http://www.eglebbk.dds.nl/program/chess-omicron.html
    template<int VariantFiles = 12, int VariantRanks = 10>
    Variant* omicron_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "PNBRQ..C.W...........Kpnbrq..c.w...........k";
            v->maxRank = RANK_10;
            v->maxFile = FILE_L;
            v->startFen = "w**********w/*crnbqkbnrc*/*pppppppppp*/*10*/*10*/*10*/*10*/*PPPPPPPPPP*/*CRNBQKBNRC*/W**********W w KQkq - 0 1";
            v->add_piece(CUSTOM_PIECE_1, 'c', "DAW"); // Champion
            v->add_piece(CUSTOM_PIECE_2, 'w', "CF"); // Wizard
            v->castlingKingsideFile = FILE_I;
            v->castlingQueensideFile = FILE_E;
            v->castlingRank = RANK_2;
            v->set_promotion_region(WHITE, "*9 *10"_bb, PROMOTION_MANDATORY);
            v->set_promotion_region(BLACK, "*2 *1"_bb, PROMOTION_MANDATORY);
            v->promotionPieceTypes[WHITE] = piece_set(CUSTOM_PIECE_2) | CUSTOM_PIECE_1 | QUEEN | ROOK | BISHOP | KNIGHT;
            v->promotionPieceTypes[BLACK] = piece_set(CUSTOM_PIECE_2) | CUSTOM_PIECE_1 | QUEEN | ROOK | BISHOP | KNIGHT;
            v->doubleStepRegion[WHITE] = "*3"_bb;
            v->doubleStepRegion[BLACK] = "*8"_bb;
        }
        return v;
    }
    // Troitzky Chess
    // https://www.chessvariants.com/play/troitzky-chess
    template<int VariantFiles = 10, int VariantRanks = 10>
    Variant* troitzky_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v =  chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->maxRank = RANK_10;
            v->maxFile = FILE_J;
            v->startFen = "****qk****/**rnbbnr**/*pppppppp*/*8*/10/10/*8*/*PPPPPPPP*/**RNBBNR**/****QK**** w - - 0 1";
            v->set_promotion_region(WHITE, "a6 b8 c9 d9 e10 f10 g9 h9 i8 j6"_bb, PROMOTION_MANDATORY);
            v->set_promotion_region(BLACK, "a5 b3 c2 d2 e1 f1 g2 h2 i3 j5"_bb, PROMOTION_MANDATORY);
            v->doubleStepRegion[WHITE] = "*3"_bb;
            v->doubleStepRegion[BLACK] = "*8"_bb;
            v->castling = false;
        }
        return v;
    }
    // Wolf chess
    // https://en.wikipedia.org/wiki/Wolf_chess
    template<int VariantFiles = 8, int VariantRanks = 10>
    Variant* wolf_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->maxRank = RANK_10;
            v->remove_piece(KNIGHT);
            v->add_piece(CHANCELLOR, 'w'); // wolf
            v->add_piece(ARCHBISHOP, 'f'); // fox
            v->add_piece(CUSTOM_PIECE_1, 's', "fKifmnD"); // sergeant
            v->add_piece(CUSTOM_PIECE_2, 'n', "NN"); // nightrider
            v->add_piece(CUSTOM_PIECE_3, 'e', "NNQ"); // elephant
            v->startFen = "qwfrbbnk/pssppssp/1pp2pp1/8/8/8/8/1PP2PP1/PSSPPSSP/KNBBRFWQ w - - 0 1";
            v->mainPromotionPawnType[WHITE] = v->mainPromotionPawnType[BLACK] = PAWN;
            v->promotionPawnTypes[WHITE] = v->promotionPawnTypes[BLACK] = piece_set(PAWN) | piece_set(CUSTOM_PIECE_1);
            v->promotionPieceTypes[WHITE] = piece_set(QUEEN) | CHANCELLOR | ARCHBISHOP | ROOK | BISHOP;
            v->promotionPieceTypes[BLACK] = piece_set(QUEEN) | CHANCELLOR | ARCHBISHOP | ROOK | BISHOP;
            v->promotedPieceType[PAWN] = CUSTOM_PIECE_3;
            v->set_promotion_region(WHITE, "*10"_bb, PROMOTION_MANDATORY);
            v->set_promotion_region(BLACK, "*1"_bb, PROMOTION_MANDATORY);
            v->doubleStepRegion[WHITE] = "*2 b3 c3 f3 g3"_bb;
            v->doubleStepRegion[BLACK] = "*9 b8 c8 f8 g8"_bb;
            v->enPassantTypes[WHITE] = v->enPassantTypes[BLACK] = piece_set(PAWN);
            v->nMoveRuleTypes[WHITE] = v->nMoveRuleTypes[BLACK] = piece_set(PAWN) | piece_set(CUSTOM_PIECE_1);
            v->castling = false;
        }
        return v;
    }
    // Shako
    // 10x10 variant with cannons by Jean-Louis Cazaux
    // https://www.chessvariants.com/large.dir/shako.html
    template<int VariantFiles = 10, int VariantRanks = 10>
    Variant* shako_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "PNBRQ.E....C.........Kpnbrq.e....c.........k";
            v->maxRank = RANK_10;
            v->maxFile = FILE_J;
            v->add_piece(FERS_ALFIL, 'e');
            v->add_piece(CANNON, 'c');
            v->startFen = "c8c/ernbqkbnre/pppppppppp/10/10/10/10/PPPPPPPPPP/ERNBQKBNRE/C8C w KQkq - 0 1";
            v->promotionPieceTypes[WHITE] = piece_set(QUEEN) | ROOK | BISHOP | KNIGHT | CANNON | FERS_ALFIL ;
            v->promotionPieceTypes[BLACK] = piece_set(QUEEN) | ROOK | BISHOP | KNIGHT | CANNON | FERS_ALFIL ;
            v->set_promotion_region(WHITE, "*10"_bb, PROMOTION_MANDATORY);
            v->set_promotion_region(BLACK, "*1"_bb, PROMOTION_MANDATORY);
            v->castlingKingsideFile = FILE_H;
            v->castlingQueensideFile = FILE_D;
            v->castlingRookKingsideFile = FILE_I;
            v->castlingRookQueensideFile = FILE_B;
            v->castlingRank = RANK_2;
            v->doubleStepRegion[WHITE] = "*3"_bb;
            v->doubleStepRegion[BLACK] = "*8"_bb;
        }
        return v;
    }
    // Clobber 10x10
    // Clobber on a 10x10 board, mainly played by computers
    // https://en.wikipedia.org/wiki/Clobber
    template<int VariantFiles = 10, int VariantRanks = 10>
    Variant* clobber10_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = clobber_variant<VariantFiles, VariantRanks>()->init();
            v->maxRank = RANK_10;
            v->maxFile = FILE_J;
            v->startFen = "PpPpPpPpPp/pPpPpPpPpP/PpPpPpPpPp/pPpPpPpPpP/PpPpPpPpPp/"
                          "pPpPpPpPpP/PpPpPpPpPp/pPpPpPpPpP/PpPpPpPpPp/pPpPpPpPpP w 0 1";
        }
        return v;
    }
    // Flipello 10x10
    // Othello on a 10x10 board, mainly played by computers
    // https://en.wikipedia.org/wiki/Reversi
    template<int VariantFiles = 10, int VariantRanks = 10>
    Variant* flipello10_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = flipello_variant<VariantFiles, VariantRanks>()->init();
            v->maxRank = RANK_10;
            v->maxFile = FILE_J;
            v->startFen = "10/10/10/10/4pP4/4Pp4/10/10/10/10[PPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPPpppppppppppppppppppppppppppppppppppppppppppppppppppppppppppppppppppppppppppppppppppppppppppppppp] w - - 0 1";
            v->enclosingDropStart = "e5 f5 e6 f6"_bb;
        }
        return v;
    }
    // Game of the Amazons
    // https://en.wikipedia.org/wiki/Game_of_the_Amazons
    template<int VariantFiles = 10, int VariantRanks = 10>
    Variant* amazons_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks && IsAllVars)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = chess_variant_base<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "....Q.....................q.................";
            v->maxRank = RANK_10;
            v->maxFile = FILE_J;
            v->reset_pieces();
            v->add_piece(CUSTOM_PIECE_1, 'q', "mQ");
            v->startFen = "3q2q3/10/10/q8q/10/10/Q8Q/10/10/3Q2Q3 w - - 0 1";
            v->stalemateValue = -VALUE_MATE;
            v->wallingRule = ARROW;
        }
        return v;
    }
    // Xiangqi (Chinese chess)
    // https://en.wikipedia.org/wiki/Xiangqi
    // Xiangqi base variant for inheriting rules without chasing rules
    template<int VariantFiles = 9, int VariantRanks = 10>
    Variant* xiangqi_variant_base() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = minixiangqi_variant<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "PN.R.AB..K.C..........pn.r.ab..k.c..........";
            v->maxRank = RANK_10;
            v->maxFile = FILE_I;
            v->add_piece(ELEPHANT, 'b', 'e');
            v->add_piece(FERS, 'a');
            v->startFen = "rnbakabnr/9/1c5c1/p1p1p1p1p/9/9/P1P1P1P1P/1C5C1/9/RNBAKABNR w - - 0 1";
            v->mobilityRegion[WHITE][KING] = ("*1 *2 *3"_bb) & ("d* e* f*"_bb);
            v->mobilityRegion[BLACK][KING] = ("*8 *9 *10"_bb) & ("d* e* f*"_bb);
            v->mobilityRegion[WHITE][FERS] = v->mobilityRegion[WHITE][KING];
            v->mobilityRegion[BLACK][FERS] = v->mobilityRegion[BLACK][KING];
            v->mobilityRegion[WHITE][ELEPHANT] = "*1 *2 *3 *4 *5"_bb;
            v->mobilityRegion[BLACK][ELEPHANT] = "*6 *7 *8 *9 *10"_bb;
            v->soldierPromotionRank = RANK_6;
        }
        return v;
    }
    template<int VariantFiles = 9, int VariantRanks = 10>
    Variant* xiangqi_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = xiangqi_variant_base<VariantFiles, VariantRanks>()->init();
            v->chasingRule = AXF_CHASING;
        }
        return v;
    }
    // Manchu/Yitong chess
    // Asymmetric Xiangqi variant with a super-piece
    // https://en.wikipedia.org/wiki/Manchu_chess
    template<int VariantFiles = 9, int VariantRanks = 10>
    Variant* manchu_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = xiangqi_variant_base<VariantFiles, VariantRanks>()->init();
            v->pieceToCharTable = "PN.R.AB..K.C....M.....pn.r.ab..k.c..........";
            v->add_piece(BANNER, 'm');
            v->startFen = "rnbakabnr/9/1c5c1/p1p1p1p1p/9/9/P1P1P1P1P/9/9/M1BAKAB2 w - - 0 1";
        }
        return v;
    }
    // Supply chess
    // https://en.wikipedia.org/wiki/Xiangqi#Variations
    template<int VariantFiles = 9, int VariantRanks = 10>
    Variant* supply_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = xiangqi_variant_base<VariantFiles, VariantRanks>()->init();
            v->variantTemplate = "bughouse";
            v->startFen = "rnbakabnr/9/1c5c1/p1p1p1p1p/9/9/P1P1P1P1P/1C5C1/9/RNBAKABNR[] w - - 0 1";
            v->twoBoards = true;
            v->pieceDrops = true;
            v->dropChecks = false;
            v->set_drop_region(WHITE, v->mobilityRegion[WHITE][ELEPHANT]);
            v->set_drop_region(BLACK, v->mobilityRegion[BLACK][ELEPHANT]);
            v->mobilityRegion[WHITE][FERS] = "d1 f1 e2 d3 f3"_bb;
            v->mobilityRegion[BLACK][FERS] = "d8 f8 e9 d10 f10"_bb;
            v->mobilityRegion[WHITE][ELEPHANT] = "c1 g1 a3 e3 i3 c5 g5"_bb;
            v->mobilityRegion[BLACK][ELEPHANT] = "c6 g6 a8 e8 i8 c10 g10"_bb;
            v->mobilityRegion[WHITE][SOLDIER] = "*6 *7 *8 *9 *10 a4 a5 c4 c5 e4 e5 g4 g5 i4 i5"_bb;
            v->mobilityRegion[BLACK][SOLDIER] = "*1 *2 *3 *4 *5 a6 a7 c6 c7 e6 e7 g6 g7 i6 i7"_bb;
        }
        return v;
    }
    // Janggi (Korean chess)
    // https://en.wikipedia.org/wiki/Janggi
    // Official tournament rules with bikjang and material counting.
    template<int VariantFiles = 9, int VariantRanks = 10>
    Variant* janggi_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = xiangqi_variant_base<VariantFiles, VariantRanks>()->init();
            v->variantTemplate = "janggi";
            v->pieceToCharTable = ".N.R.AB.P..C.........K.n.r.ab.p..c.........k";
            v->remove_piece(FERS);
            v->remove_piece(CANNON);
            v->remove_piece(ELEPHANT);
            v->add_piece(WAZIR, 'a');
            v->add_piece(JANGGI_CANNON, 'c');
            v->add_piece(JANGGI_ELEPHANT, 'b', 'e');
            v->startFen = "rnba1abnr/4k4/1c5c1/p1p1p1p1p/9/9/P1P1P1P1P/1C5C1/4K4/RNBA1ABNR w - - 0 1";
            v->mobilityRegion[WHITE][WAZIR] = v->mobilityRegion[WHITE][KING];
            v->mobilityRegion[BLACK][WAZIR] = v->mobilityRegion[BLACK][KING];
            v->soldierPromotionRank = 1_rank;
            v->flyingGeneral = false;
            v->bikjangRule = true;
            v->materialCounting = JANGGI_MATERIAL;
            v->diagonalLines = "d1 f1 e2 d3 f3 d8 f8 e9 d10 f10"_bb;
            v->pass[WHITE] = true;
            v->pass[BLACK] = true;
            v->nFoldValue = VALUE_DRAW;
            v->perpetualCheckIllegal = true;
        }
        return v;
    }
    // Traditional rules of Janggi, where bikjang is a draw
    template<int VariantFiles = 9, int VariantRanks = 10>
    Variant* janggi_traditional_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = janggi_variant<VariantFiles, VariantRanks>()->init();
            v->bikjangRule = true;
            v->materialCounting = NO_MATERIAL_COUNTING;
            v->nnueAlias = "janggi";
        }
        return v;
    }
    // Modern rules of Janggi, where bikjang is not considered, but material counting is.
    // The repetition rules are also adjusted for better compatibility with Kakao Janggi.
    template<int VariantFiles = 9, int VariantRanks = 10>
    Variant* janggi_modern_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = janggi_variant<VariantFiles, VariantRanks>()->init();
            v->bikjangRule = false;
            v->materialCounting = JANGGI_MATERIAL;
            v->moveRepetitionIllegal = true;
            v->nFoldRule = 4; // avoid nFold being triggered before move repetition
            v->nMoveRule = 100; // avoid adjudication before reaching 200 half-moves
            v->nMoveRuleMandatory = 100;
            v->nnueAlias = "janggi";
        }
        return v;
    }
    // Casual rules of Janggi, where bikjang and material counting are not considered
    template<int VariantFiles = 9, int VariantRanks = 10>
    Variant* janggi_casual_variant() {
        Variant* v = nullptr;
        if constexpr (BOARD_FILES >= VariantFiles && BOARD_RANKS >= VariantRanks)
        if (FILE_NB >= VariantFiles && RANK_NB >= VariantRanks)
        {
            v = janggi_variant<VariantFiles, VariantRanks>()->init();
            v->bikjangRule = false;
            v->materialCounting = NO_MATERIAL_COUNTING;
            v->nnueAlias = "janggi";
        }
        return v;
    }

} // namespace

namespace {

auto lion_directions_for_variant() {
  return std::array<Direction, 8>{NORTH, NORTH_EAST, EAST, SOUTH_EAST, SOUTH, SOUTH_WEST, WEST, NORTH_WEST};
}

constexpr int abs_int(int x) { return x < 0 ? -x : x; }

constexpr int square_distance_by_coords(int f1, int r1, int f2, int r2) {
  return std::max(abs_int(f1 - f2), abs_int(r1 - r2));
}

uint64_t flip_lion_path_mask(uint64_t mask) {
  uint64_t flipped = 0;
  for (int path = 0; path < 64; ++path)
      if (mask & (1ULL << path))
      {
          int first = path / 8;
          int second = path % 8;
          flipped |= 1ULL << ((((first + 4) & 7) * 8) + ((second + 4) & 7));
      }
  return flipped;
}

bool variant_lion_path_is_ok(Square from, int path, File maxFile, Rank maxRank) {
  int fromFile = file_of(from);
  int fromRank = rank_of(from);

  if (fromFile > maxFile || fromRank > maxRank)
      return false;

  int first = path / 8;
  int second = path % 8;
  int via = int(from) + int(lion_directions_for_variant()[first]);
  if (!is_ok(Square(via)))
      return false;

  int viaFile = via % FILE_NB;
  int viaRank = via / FILE_NB;
  if (   viaFile > maxFile
      || viaRank > maxRank
      || square_distance_by_coords(fromFile, fromRank, viaFile, viaRank) != 1)
      return false;

  int to = via + int(lion_directions_for_variant()[second]);
  if (!is_ok(Square(to)))
      return false;

  int toFile = to % FILE_NB;
  int toRank = to / FILE_NB;
  return    toFile <= maxFile
         && toRank <= maxRank
         && square_distance_by_coords(viaFile, viaRank, toFile, toRank) == 1
         && square_distance_by_coords(fromFile, fromRank, toFile, toRank) <= 2;
}

} // namespace


/// VariantMap::init() is called at startup to initialize all predefined variants

void VariantMap::init() {
    // Add to UCI_Variant option
    add("chess", chess_variant(true));
    add("normal", chess_variant(true));
    add("fischerandom", chess960_variant());
    add("nocastle", nocastle_variant());
    add("armageddon", armageddon_variant());
    add("torpedo", torpedo_variant());
    add("berolina", berolina_variant());
    add("pawnsideways", pawnsideways_variant());
    add("pawnback", pawnback_variant());
    add("legan", legan_variant());
    add("fairy", fairy_variant()); // fairy variant used for endgame code initialization
    add("makruk", makruk_variant());
    add("makpong", makpong_variant());
    add("cambodian", cambodian_variant());
    add("karouk", karouk_variant());
    add("asean", asean_variant());
    add("ai-wok", aiwok_variant());
    add("shatranj", shatranj_variant());
    add("chaturanga", chaturanga_variant());
    add("amazon", amazon_variant());
    add("georgian", georgian_variant());
    add("nightrider", nightrider_variant());
    add("grasshopper", grasshopper_variant());
    add("hoppelpoppel", hoppelpoppel_variant());
    add("newzealand", newzealand_variant());
    add("kingofthehill", kingofthehill_variant());
    add("racingkings", racingkings_variant());
    add("knightmate", knightmate_variant());
    add("misere", misere_variant());
    add("losers", losers_variant());
    add("giveaway", giveaway_variant());
    add("antichess", antichess_variant());
    add("suicide", suicide_variant());
    add("codrus", codrus_variant());
    add("extinction", extinction_variant());
    add("kinglet", kinglet_variant());
    add("threekings", threekings_variant());
    add("horde", horde_variant());
    add("petrified", petrified_variant());
    add("nocheckatomic", nocheckatomic_variant());
    add("atomic", atomic_variant());
    add("atomar", atomar_variant());
    add("isolation", isolation_variant());
    add("isolation7x7", isolation7x7_variant());
    add("snailtrail", snailtrail_variant());
    add("fox-and-hounds", fox_and_hounds_variant());
    add("duck", duck_variant());
    add("joust", joust_variant());
    add("3check", threecheck_variant());
    add("5check", fivecheck_variant());
    add("crazyhouse", crazyhouse_variant());
    add("loop", loop_variant());
    add("chessgi", chessgi_variant());
    add("bughouse", bughouse_variant());
    add("koedem", koedem_variant());
    add("pocketknight", pocketknight_variant());
    add("placement", placement_variant());
    add("sittuyin", sittuyin_variant());
    add("seirawan", seirawan_variant());
    add("shouse", shouse_variant());
    add("dragon", dragon_variant());
    add("paradigm", paradigm_variant());
    add("minishogi", minishogi_variant());
    add("mini", minishogi_variant());
    add("kyotoshogi", kyotoshogi_variant());
    add("micro", microshogi_variant());
    add("dobutsu", dobutsu_variant());
    add("gorogoro", gorogoroshogi_variant());
    add("judkins", judkinsshogi_variant());
    add("torishogi", torishogi_variant());
    add("euroshogi", euroshogi_variant());
    add("losalamos", losalamos_variant());
    add("gardner", gardner_variant());
    add("almost", almost_variant());
    add("sortofalmost", sortofalmost_variant());
    add("chigorin", chigorin_variant());
    add("perfect", perfect_variant());
    add("spartan", spartan_variant());
    add("shatar", shatar_variant());
    add("coregal", coregal_variant());
    add("clobber", clobber_variant());
    add("breakthrough", breakthrough_variant());
    add("ataxx", ataxx_variant());
    add("flipersi", flipersi_variant());
    add("flipello", flipello_variant());
    add("minixiangqi", minixiangqi_variant());
    add("raazuvaa", raazuvaa_variant());
    add("shogi", shogi_variant());
    add("checkshogi", checkshogi_variant());
    add("shoshogi", shoshogi_variant());
    add("yarishogi", yarishogi_variant());
    add("okisakishogi", okisakishogi_variant());
    add("capablanca", capablanca_variant());
    add("capahouse", capahouse_variant());
    add("caparandom", caparandom_variant());
    add("gothic", gothic_variant());
    add("janus", janus_variant());
    add("modern", modern_variant());
    add("chancellor", chancellor_variant());
    add("embassy", embassy_variant());
    add("centaur", centaur_variant());
    add("gustav3", gustav3_variant());
    add("jesonmor", jesonmor_variant());
    add("courier", courier_variant());
    add("grand", grand_variant());
    add("opulent", opulent_variant());
    add("tencubed", tencubed_variant());
    add("omicron", omicron_variant());
    add("troitzky", troitzky_variant());
    add("wolf", wolf_variant());
    add("shako", shako_variant());
    add("clobber10", clobber10_variant());
    add("flipello10", flipello10_variant());
    add("amazons", amazons_variant());
    add("xiangqi", xiangqi_variant());
    add("manchu", manchu_variant());
    add("supply", supply_variant());
    add("janggi", janggi_variant());
    add("janggitraditional", janggi_traditional_variant());
    add("janggimodern", janggi_modern_variant());
    add("janggicasual", janggi_casual_variant());
}


// Pre-calculate derived properties
void Variant::init_promotion_masks() const {
    for (Color c : {WHITE, BLACK})
        for (PieceSet ps = lastPromotionTypes[c]; ps;)
        {
            PieceType pt = pop_lsb(ps);
            promotionImmobility[c][pt] = promotion_immobility_mask(c, pt, Bitboard(0));
        }
}

Bitboard RangeJumpGeometry::attacks(Color c, Square from, Bitboard blockers) const {
    Bitboard result = 0;
    for (RiderType r = riders; r;) result |= rider_attacks_bb(pop_rider(&r), from, blockers);
    return result & rays[c][from];
}

void Variant::resolve_range_jumps() {
    rangeJumpTypes = NO_PIECE_SET;
    rangeJumpTypeList.clear();
    rangeJumpGeometries.clear();
    rangeJumpGroups.clear();
    constexpr int df[] = {0,1,1,1,0,-1,-1,-1}, dr[] = {1,1,0,-1,-1,-1,0,1};
    for (PieceSet ps = pieceTypes; ps;)
    {
        PieceType pt = pop_lsb(ps);
        auto& spec = rangeJump[pt];
        if (!spec.directions) { spec.group = spec.geometry = 0; continue; }
        rangeJumpTypes |= pt;
        rangeJumpTypeList.push_back(pt);
        size_t g = 0;
        while (g < rangeJumpGeometries.size() && rangeJumpGeometries[g].directions != spec.directions) ++g;
        if (g == rangeJumpGeometries.size())
        {
            RangeJumpGeometry geometry;
            geometry.directions = spec.directions;
            if (spec.directions & 0xAA) geometry.riders |= RIDER_BISHOP;
            if (spec.directions & 0x11) geometry.riders |= RIDER_ROOK_V;
            if (spec.directions & 0x44) geometry.riders |= RIDER_ROOK_H;
            for (Color c : {WHITE, BLACK})
                for (Square from = SQ_MIN; from <= SQ_MAX; ++from)
                {
                    Bitboard mask = 0;
                    for (int d = 0; d < 8; ++d)
                        if (spec.directions & (1 << d))
                        {
                            int actual = (d + (c == BLACK ? 4 : 0)) % 8;
                            for (int f = file_of(from) + df[actual], r = rank_of(from) + dr[actual];
                                 f >= 0 && f <= maxFile && r >= 0 && r <= maxRank; f += df[actual], r += dr[actual])
                                mask |= Bitboard(1) << int(make_square(File(f), Rank(r)));
                        }
                    geometry.rays[c][from] = mask;
                }
            rangeJumpGeometries.push_back(geometry);
        }
        spec.geometry = uint16_t(g + 1);
        PieceSet friends = spec.friendBlockers & ALL_PIECES ? pieceTypes : spec.friendBlockers;
        PieceSet enemies = spec.enemyBlockers & ALL_PIECES ? pieceTypes : spec.enemyBlockers;
        g = 0;
        while (g < rangeJumpGroups.size() && (rangeJumpGroups[g].friendBlockers != friends
                                         || rangeJumpGroups[g].enemyBlockers != enemies)) ++g;
        if (g == rangeJumpGroups.size())
        {
            RangeJumpGroup group;
            group.friendBlockers = friends; group.enemyBlockers = enemies;
            for (PieceSet remaining = friends & enemies; remaining;) group.blockerTypes.push_back(pop_lsb(remaining));
            for (PieceSet remaining = friends & ~enemies; remaining;) group.friendBlockerTypes.push_back(pop_lsb(remaining));
            for (PieceSet remaining = enemies & ~friends; remaining;) group.enemyBlockerTypes.push_back(pop_lsb(remaining));
            group.colourSpecific = friends != enemies;
            rangeJumpGroups.push_back(group);
        }
        rangeJumpGroups[g].sources |= pt;
        rangeJumpGroups[g].sourceTypes.push_back(pt);
        spec.group = uint16_t(g + 1);
    }
    hasRangeJump = bool(rangeJumpTypes);
    rangeJumpCaptureTypes = NO_PIECE_SET;
    hasRangeJumpProhibitions = false;
    if (!rangeJumpCaptureRules.empty())
        for (PieceSet ps = pieceTypes; ps;)
        {
            PieceType pt = pop_lsb(ps);
            const auto& rule = rangeJumpCaptureRules[pt];
            if (rule.policy == RANGE_CAPTURE_NONE && !rule.prohibitedLanding) continue;
            if (!rangeJump[pt].geometry)
            {
                rangeJumpConfigurationValid = false;
                std::cerr << "Range-jump capture rules - Piece requires rangeJumpPieces: "
                          << pieceToSymbol[make_piece(WHITE, pt)] << std::endl;
            }
            if (rule.policy != RANGE_CAPTURE_NONE) rangeJumpCaptureTypes |= pt;
            hasRangeJumpProhibitions |= bool(rule.prohibitedLanding);
        }
    hasRangeJumpCaptures = bool(rangeJumpCaptureTypes);
}

Bitboard Variant::range_jump_potential(Color c, PieceType pt, Square from, Bitboard walls) const {
    const auto& spec = rangeJump[pt];
    if (!spec.geometry) return 0;
    if (hasRangeJumpProhibitions && !spec.quiet)
    {
        PieceSet forbidden = rangeJumpCaptureRules[pt].prohibitedLanding;
        if ((forbidden & ALL_PIECES) || !(pieceTypes & ~forbidden)) return 0;
    }
    const auto& group = rangeJumpGroups[spec.group - 1];
    if (!(pieceTypes & ~(group.friendBlockers & group.enemyBlockers))) return 0;
    const auto& geometry = rangeJumpGeometries[spec.geometry - 1];
    // Ignore temporary pieces, but leave room for a future screen and landing.
    return geometry.attacks(c, from, walls)
         & ~geometry.attacks(c, from, board_size_bb(maxFile, maxRank));
}

Bitboard Variant::promotion_immobility_mask(Color c, PieceType pt, Bitboard walls) const {
    Bitboard board = board_size_bb(maxFile, maxRank) & ~walls;
    Bitboard area = mobilityRegion[c][pt] ? board & mobilityRegion[c][pt] : board;
    auto potential = [&](PieceType type, Square from) {
        Bitboard targets = walls ? moves_bb(c, type, from, walls, walls) | attacks_bb(c, type, from, walls, walls)
                                : PseudoMoves[0][c][type][from] | PseudoAttacks[c][type][from];
        // A hopper may acquire a screen on a future turn. Try every possible
        // single screen; current pieces never restrict this geometric test.
        const PieceInfo* info = pieceMap.find(type)->second;
        if (walls && (!info->hopper[0][MODALITY_QUIET].empty() || !info->hopper[0][MODALITY_CAPTURE].empty()))
            for (Bitboard screens = board & ~square_bb(from); screens;)
            {
                Bitboard occupied = walls | pop_lsb(screens);
                targets |= moves_bb(c, type, from, occupied, walls) | attacks_bb(c, type, from, occupied, walls);
            }
        if (hasCountedHoppers) targets |= counted_hopper_potential(c, type, from, walls);
        return targets & board;
    };
    Bitboard immobile = 0;
    for (Bitboard squares = area; squares;)
    {
        Square from = pop_lsb(squares);
        PieceType movePt = pt == KING ? kingType : pt;
        Bitboard targets = potential(movePt, from);
        if (tenjikuTripleStepPieceTypes & pt) targets |= PseudoAttacks[c][KING][from];
        if (taikyokuFreeEagleMultiCapturePieces & pt) targets |= free_eagle_potential(c, pt, from, walls);
        if (rangeJump[pt].geometry) targets |= range_jump_potential(c, pt, from, walls);
        if (doubleStepRegion[c] & from)
        {
            targets |= walls ? moves_bb<true>(c, movePt, from, walls, walls)
                             : PseudoMoves[1][c][movePt][from];
            if (hasCountedHoppers) targets |= counted_hopper_potential(c, movePt, from, walls, true);
        }
        if (pt == SOLDIER && relative_rank(c, from, maxRank) < soldierPromotionRank)
            targets &= file_bb(file_of(from));
        if (diagonalLines & from)
        {
            PieceType diagonal = movePt == WAZIR ? FERS : movePt == SOLDIER ? PAWN : movePt == ROOK ? BISHOP : NO_PIECE_TYPE;
            if (diagonal)
                targets |= potential(diagonal, from) & diagonalLines;
        }
        // Multi-leg movement also counts as potential future movement.
        for (const DoubleMoveSpec& spec : doubleMoveSpecs[pt])
            for (Bitboard first = potential(spec.firstType, from) & area; first;)
            {
                Square via = pop_lsb(first);
                Bitboard second = potential(spec.secondType, via) & area;
                if (spec.outwardOnly)
                    for (Bitboard b = second; b;)
                    {
                        Square to = pop_lsb(b);
                        if ((file_of(via) - file_of(from)) * (file_of(to) - file_of(via))
                            + (rank_of(via) - rank_of(from)) * (rank_of(to) - rank_of(via)) <= 0)
                            second &= ~square_bb(to);
                    }
                targets |= second & ~square_bb(from);
            }
#if BOARD_SQUARES > 384
        uint64_t lion = lion_effective_path_mask(c, pt, from);
#else
        uint64_t lion = lionEffectivePathMask[c][pt][from];
#endif
        while (lion)
        {
            int path = __builtin_ctzll(lion);
            lion &= lion - 1;
            if ((area & LionVia[from][path]) && (area & LionTo[from][path]))
                targets |= LionTo[from][path];
        }
        uint64_t dog = lionDogPathMask[c][pt] & LionDogValidPathMask[from];
        while (dog)
        {
            int p = __builtin_ctzll(dog); dog &= dog - 1;
            Bitboard visited = 0;
            int n = lion_dog_legs(p);
            for (int i = 0; i < n; ++i) visited |= LionDogSquares[from][p][i];
            if (!(visited & ~area)) targets |= LionDogSquares[from][p][n-1];
        }
        for (const HookMoveSpec& spec : hookMoveSpecs[pt])
        {
            uint64_t pairs = spec.directionPairMask;
            constexpr int df[] = {0,1,1,1,0,-1,-1,-1};
            constexpr int dr[] = {1,1,0,-1,-1,-1,0,1};
            while (pairs)
            {
                int path = __builtin_ctzll(pairs);
                pairs &= pairs - 1;
                int d1 = (path / 8 + (c == BLACK ? 4 : 0)) % 8;
                int d2 = (path % 8 + (c == BLACK ? 4 : 0)) % 8;
                for (int n = 1; n <= (spec.firstRange ? spec.firstRange : SQUARE_NB); ++n)
                {
                    int f = file_of(from) + n * df[d1], r = rank_of(from) + n * dr[d1];
                    if (f < 0 || f > maxFile || r < 0 || r > maxRank)
                        break;
                    Square via = make_square(File(f), Rank(r));
                    if (!(area & via))
                        break;
                    for (int m = 1; m <= (spec.secondRange ? spec.secondRange : SQUARE_NB); ++m)
                    {
                        int tf = f + m * df[d2], tr = r + m * dr[d2];
                        if (tf < 0 || tf > maxFile || tr < 0 || tr > maxRank)
                            break;
                        Square to = make_square(File(tf), Rank(tr));
                        if (!(area & to))
                            break;
                        targets |= to;
                    }
                }
            }
        }
        if (!(targets & area))
            immobile |= from;
    }
    return immobile;
}

Bitboard Variant::free_eagle_potential(Color c, PieceType pt, Square from, Bitboard walls) const {
    constexpr int df[] = {0,1,1,1,0,-1,-1,-1}, dr[] = {1,1,0,-1,-1,-1,0,1};
    Bitboard area = board_size_bb(maxFile, maxRank) & ~walls;
    if (mobilityRegion[c][pt]) area &= mobilityRegion[c][pt];
    Bitboard result = 0;
    for (int d = 0; d < 8; ++d)
    {
        int prefix = df[d] && dr[d] == (c == WHITE ? 1 : -1) ? 4 : 3;
        int f = file_of(from), r = rank_of(from), i = 0;
        for (; i < prefix; ++i)
        {
            f += df[d]; r += dr[d];
            if (f < 0 || f > maxFile || r < 0 || r > maxRank || !(area & make_square(File(f), Rank(r)))) break;
        }
        if (i == prefix) result |= make_square(File(f), Rank(r));
    }
    return result;
}

void Variant::resolve_promotion_rules() {
    promotionVictimState = hasContagiousCaptures;
    for (Color c : {WHITE, BLACK})
    {
        lastPromotionTypes[c] = NO_PIECE_SET;
        for (int index = PAWN; index < PIECE_TYPE_NB; ++index)
        {
            PieceType pt = PieceType(index);
            promotionAreas[c][pt] = 0;
            promotionCandidates[c][pt] = 0;
            for (int route : {0, 1})
            {
                PromotionRule rule;
                if (legacyPromotionDefaults)
                {
                    bool pawn = route == 0 || pt == PAWN;
                    bool mandatory = pawn ? mandatoryPawnPromotion : mandatoryPiecePromotion;
                    if (nativePromotionRequirement[c] >= 0)
                        mandatory = nativePromotionRequirement[c] == PROMOTION_MANDATORY;
                    uint16_t cases = pawn ? PROMO_OI | PROMO_II : PROMO_ALL;
                    if (route == 1 && piecePromotionOnCapture)
                        cases &= PROMO_OIC | PROMO_IIC | PROMO_IOC;
                    if (mandatory)
                    {
                        rule.mandatoryRegion = promotionRegion[c];
                        rule.mandatoryCases = cases;
                    }
                    else
                    {
                        rule.optionalRegion = promotionRegion[c];
                        rule.optionalCases = cases;
                    }
                }
                for (int section : {0, 1})
                {
                    auto& settings = section ? mandatoryPromotionRegions : optionalPromotionRegions;
                    Bitboard& region = section ? rule.mandatoryRegion : rule.optionalRegion;
                    uint16_t& cases = section ? rule.mandatoryCases : rule.optionalCases;
                    if (settings[c][NO_PIECE_TYPE].specified)
                        region = settings[c][NO_PIECE_TYPE].region;
                    if (settings[c][pt].specified)
                        region = settings[c][pt].region;
                    const PromotionPolicySetting* levels[] = {
                        &promotionPolicies[COLOR_NB][NO_PIECE_TYPE][section],
                        &promotionPolicies[c][NO_PIECE_TYPE][section],
                        &promotionPolicies[c][pt][section]
                    };
                    for (int level = 0; level < 3; ++level)
                    {
                        const auto& setting = *levels[level];
                        if (setting.specified)
                            cases = setting.cases | (setting.inherit && level ? cases : 0);
                    }
                }
                promotionRules[route][c][pt] = rule;
                for (uint16_t cases : {rule.optionalCases, rule.mandatoryCases})
                    for (auto pair : {std::make_pair(PROMO_OICU, PROMO_OICP),
                                      std::make_pair(PROMO_IICU, PROMO_IICP),
                                      std::make_pair(PROMO_IOCU, PROMO_IOCP),
                                      std::make_pair(PROMO_LASTCU, PROMO_LASTCP)})
                        promotionVictimState |= bool(cases & pair.first) != bool(cases & pair.second);
                bool eligible = route == 0 ? (pt == PAWN || (promotionPawnTypes[c] & pt))
                                           : promotedPieceType[pt] != NO_PIECE_TYPE;
                if (eligible)
                {
                    promotionCandidates[c][pt] |= (rule.optionalCases | rule.mandatoryCases) & PROMO_IO
                                               ? AllSquares
                                               : (rule.optionalCases ? rule.optionalRegion : Bitboard(0))
                                                 | (rule.mandatoryCases ? rule.mandatoryRegion : Bitboard(0));
                    if (rule.optionalCases)
                        promotionAreas[c][pt] |= rule.optionalRegion;
                    if (rule.mandatoryCases)
                        promotionAreas[c][pt] |= rule.mandatoryRegion;
                    if (rule.optionalCases & PROMO_LAST)
                        lastPromotionTypes[c] |= pt;
                }
            }
        }
        const auto& rule = promotionRules[0][c][PAWN];
        conventionalPawnPromotion[c] = !rule.optionalCases
                                   && rule.mandatoryRegion == (c == WHITE ? Rank8BB : Rank1BB)
                                   && (rule.mandatoryCases & PROMO_OI) == PROMO_OI
                                   && (promotionPieceTypes[c] & QUEEN)
                                   && promotedPieceType[PAWN] == NO_PIECE_TYPE
                                   && !sittuyinPromotion;
    }
}

void Variant::resolve_drop_regions() {
    Bitboard board = board_size_bb(maxFile, maxRank);
    for (Color c : {WHITE, BLACK})
        for (PieceType pt = PAWN; pt < PIECE_TYPE_NB; ++pt)
            dropRegions[c][pt] = dropRegionOverrides[c][pt].specified
                              ? dropRegionOverrides[c][pt].region : dropRegion[c];

    xboardDropRegionsCompatible = true;
    std::fill(std::begin(xboardDropRanks), std::end(xboardDropRanks), maxRank + 1);
    if ((!pieceDrops && !seirawanGating) || enclosingDrop == ANYSIDE)
        return;

    PieceSet dropTypes = pieceTypes;
    if (dropPromoted)
        for (PieceSet ps = pieceTypes; ps;)
            if (PieceType promoted = promotedPieceType[pop_lsb(ps)])
                dropTypes |= promoted;
    for (PieceSet ps = dropTypes; ps;)
    {
        PieceType pt = pop_lsb(ps);
        // The existing XBoard gating description has no per-type gate mask.
        if (seirawanGating && ((dropRegions[WHITE][pt] & board) != board
                           || (dropRegions[BLACK][pt] & board) != board))
            xboardDropRegionsCompatible = false;

        auto restricted = [&](Color c, Bitboard region) {
            region &= board;
            if (mobilityRegion[c][pt])
                region &= mobilityRegion[c][pt];
            if (pt == PAWN)
            {
                if (!promotionZonePawnDrops)
                    region &= ~promotionAreas[c][pt];
                if (!firstRankPawnDrops)
                    region &= ~rank_bb(relative_rank(c, RANK_1, maxRank));
            }
            if (pt == ROOK && sittuyinRookDrop)
                region &= rank_bb(relative_rank(c, RANK_1, maxRank));
            return region;
        };
        Bitboard regions[COLOR_NB] = {restricted(WHITE, dropRegions[WHITE][pt]),
                                     restricted(BLACK, dropRegions[BLACK][pt])};
        // XBoard's @n describes n home-side ranks, mirrored for Black. Keep
        // representable overrides, but omit asymmetric and irregular regions.
        xboardDropRanks[pt] = -1;
        Bitboard ranks[COLOR_NB] = {};
        for (int n = 1; n <= maxRank + 1; ++n)
        {
            for (Color c : {WHITE, BLACK})
                ranks[c] |= rank_bb(relative_rank(c, Rank(n - 1), maxRank));
            if (restricted(WHITE, ranks[WHITE]) == regions[WHITE]
                && restricted(BLACK, ranks[BLACK]) == regions[BLACK])
            {
                xboardDropRanks[pt] = n;
                break;
            }
        }
        if (xboardDropRanks[pt] < 0)
            xboardDropRegionsCompatible = false;
    }
}

uint64_t Variant::combined_lion_mask(PieceType pt, MoveModality modality) const {
    uint64_t mask = lionMoveMask[modality][pt];
    for (int d = 0; d < 8; ++d)
        for (int kind = 0; kind < 2; ++kind)
            if (lionDogMoveMask[pt] & (1ULL << (d * 6 + kind)))
                mask |= 1ULL << lion_dog_shared_path(d, kind);
    return mask;
}

void Variant::resolve_lion_dog_masks() {
    hasLionDog = false;
    lionDogMasksCompatible = true;
    for (int pt = 0; pt < PIECE_TYPE_NB; ++pt)
    {
        lionDogPathMask[WHITE][pt] = lionDogPathMask[BLACK][pt] = 0;
        if (!lionDogMoveSpecified[pt]) continue;
        hasLionDog |= lionDogMoveMask[pt] != 0 || combined_lion_mask(PieceType(pt)) != 0;
        for (int d = 0; d < 8; ++d)
        {
            for (MoveModality modality : {MODALITY_QUIET, MODALITY_CAPTURE})
              for (int kind = 0; kind < 2; ++kind)
                if ((lionMoveSpecified[pt] || lionMoveMask[modality][pt])
                    && bool(lionMoveMask[modality][pt] & (1ULL << lion_dog_shared_path(d, kind)))
                    != bool(lionDogMoveMask[pt] & (1ULL << (d * 6 + kind))))
                {
                    lionDogMasksCompatible = false;
                    std::cerr << "lionDogMovePieces - Conflicting shared path for " << piece_name(PieceType(pt))
                              << ", direction " << d << ", path " << kind << std::endl;
                }
            for (int kind = 0; kind < 4; ++kind)
                if (lionDogMoveMask[pt] & (1ULL << (d * 6 + 2 + kind)))
                {
                    lionDogPathMask[WHITE][pt] |= uint32_t(1) << (d * 4 + kind);
                    lionDogPathMask[BLACK][pt] |= uint32_t(1) << (((d + 4) % 8) * 4 + kind);
                }
        }
    }
}

void Variant::resolve_baring_royal_types() {
    baringRoyalTypes = baringRuleRoyalTypes;
    if (!baringRuleRoyalTypesAuto)
        return;

    // A checkmate king is unambiguous; other extinction targets may be treasure
    // or material objectives rather than royals. Mixed variants can override.
    baringRoyalTypes = pieceTypes & KING;
    if (baringRoyalTypes || (extinctionValue != -VALUE_MATE && extinctionValue != VALUE_MATE))
        return;

    if (extinctionCondition.type == EXTINCTION_CONDITION_NONE)
    {
        if (extinctionPieceCount == 0 && !(extinctionPieceTypes & ALL_PIECES))
            baringRoyalTypes = extinctionPieceTypes & pieceTypes;
        return;
    }

    // Only a conjunction of zero-count leaves describes one surviving group.
    // Referenced types alone cannot identify royalty in an arbitrary expression.
    std::function<bool(const ExtinctionCondition&)> collect = [&](const ExtinctionCondition& condition) {
        if (condition.type == EXTINCTION_CONDITION_PIECE_COUNT)
        {
            if (condition.count != 0 || condition.pieceType == ALL_PIECES)
                return false;
            baringRoyalTypes |= condition.pieceType;
            return true;
        }
        return condition.type == EXTINCTION_CONDITION_AND
            && std::all_of(condition.children.begin(), condition.children.end(), collect);
    };
    if (!collect(extinctionCondition))
        baringRoyalTypes = NO_PIECE_SET;
    baringRoyalTypes &= pieceTypes;
}

Variant* Variant::conclude() {
    usesPawnType = bool(pieceTypes & PAWN);
    ordinaryMoveTypes.clear();
    for (PieceSet types = pieceTypes & ~(piece_set(PAWN) | kingMask); types;)
        ordinaryMoveTypes.push_back(pop_lsb(types));

    const PieceSet extinctionTargets = extinctionCondition.type != EXTINCTION_CONDITION_NONE
                                     ? extinctionConditionPieceTypes : extinctionPieceTypes;
    const bool extinctionTargetsAllTypes = bool(extinctionTargets & ALL_PIECES);
    const bool extinctionIsLoss = extinctionValue == -VALUE_MATE;
    // An empty destination has type NO_PIECE_TYPE and never prevents pruning.
    for (int pt = NO_PIECE_TYPE + 1; pt < PIECE_TYPE_NB; ++pt)
        extinctionTargetForPruning[pt] =
            extinctionIsLoss && (extinctionTargetsAllTypes || bool(extinctionTargets & PieceType(pt)));

    hasContagiousCaptures = false;
    for (int victim = PAWN; victim < PIECE_TYPE_NB; ++victim)
        if (contagiousCaptureType[victim])
        {
            if (!(pieceTypes & PieceType(victim)) || !(pieceTypes & contagiousCaptureType[victim]))
            {
                contagiousConfigurationValid = false;
                std::cerr << "transformOnCapturePieces - Inherited mapping refers to an undefined piece" << std::endl;
            }
            hasContagiousCaptures = true;
        }
    hasCountedHoppers = false;
    countedHopperTypes = NO_PIECE_SET;
    hasSkippedRays = false;
    skipRayConfigurationValid = true;
    skippedRayTypes = NO_PIECE_SET;
    for (PieceSet types = pieceTypes; types;)
    {
        PieceType pt = pop_lsb(types), movement = pt == KING ? kingType : pt;
        if (!is_custom(movement)) continue;
        std::string error;
        if (skip_ray_syntax(customPiece[movement - CUSTOM_PIECES], error))
        { hasSkippedRays = true; skippedRayTypes |= pt; }
        std::string countedError;
        if (counted_hopper_syntax(customPiece[movement - CUSTOM_PIECES], countedError))
        { hasCountedHoppers = true; countedHopperTypes |= pt; }
        if (!countedError.empty()) error = countedError;
        std::string coordinateError;
        coordinate_atom_syntax(customPiece[movement - CUSTOM_PIECES], coordinateError);
        if (!coordinateError.empty()) error = coordinateError;
        if (!error.empty())
        {
            skipRayConfigurationValid = false;
            std::cerr << "piece - " << error << ": " << pieceToSymbol[make_piece(WHITE, pt)] << std::endl;
        }
    }
    resolve_baring_royal_types();
    resolve_lion_dog_masks();
    resolve_promotion_rules();
    resolve_drop_regions();
    // Enforce consistency to allow runtime optimizations
    if (!doubleStep)
        doubleStepRegion[WHITE] = doubleStepRegion[BLACK] = 0;
    if (!doubleStepRegion[WHITE] && !doubleStepRegion[BLACK])
        doubleStep = false;

#if BOARD_SQUARES > 384
    for (Square from = SQ_MIN; from <= SQ_MAX; ++from)
    {
        lionGeometryPathMask[from] = 0;
        for (int path = 0; path < 64; ++path)
            if (variant_lion_path_is_ok(from, path, maxFile, maxRank))
                lionGeometryPathMask[from] |= 1ULL << path;
    }
#else
    for (Color c : { WHITE, BLACK })
        for (PieceType pt = NO_PIECE_TYPE; pt < PIECE_TYPE_NB; ++pt)
            for (Square from = SQ_MIN; from <= SQ_MAX; ++from)
                lionEffectivePathMask[c][pt][from] = 0;
#endif

    hasLionMoves = false;
    for (PieceType pt = NO_PIECE_TYPE; pt < PIECE_TYPE_NB; ++pt)
    {
        hasLionMoves |= combined_lion_mask(pt) != 0;
        for (MoveModality modality : {MODALITY_QUIET, MODALITY_CAPTURE})
        {
            lionModalityMask[WHITE][modality][pt] = combined_lion_mask(pt, modality);
            lionModalityMask[BLACK][modality][pt] = flip_lion_path_mask(combined_lion_mask(pt, modality));
        }
#if BOARD_SQUARES <= 384
        uint64_t lionMaskByColor[COLOR_NB] = {
          combined_lion_mask(pt),
          flip_lion_path_mask(combined_lion_mask(pt))
        };

        for (Color c : { WHITE, BLACK })
            for (Square from = SQ_MIN; from <= SQ_MAX; ++from)
                for (int path = 0; path < 64; ++path)
                    if (   (lionMaskByColor[c] & (1ULL << path))
                        && variant_lion_path_is_ok(from, path, maxFile, maxRank))
                        lionEffectivePathMask[c][pt][from] |= 1ULL << path;
#endif
    }

    resolve_range_jumps();
    burnConfigurationValid = true;
    for (PieceSet ps = burnOnPromotePieces & pieceTypes; ps;)
    {
        PieceType pt = pop_lsb(ps);
        PieceSet targets = piece_set(promotedPieceType[pt]) & ~piece_set(NO_PIECE_TYPE);
        for (Color c : {WHITE, BLACK})
            if (promotionPawnTypes[c] & pt) targets |= promotionPieceTypes[c];
        if (hasContagiousCaptures && !(contagiousImmunePieces & pt))
            for (PieceSet victims = pieceTypes; victims;)
                targets |= contagiousCaptureType[pop_lsb(victims)];
        if (!(targets & burnActivePieceTypes))
        {
            burnConfigurationValid = false;
            std::cerr << "burnOnPromotePieces - Piece has no active-burning promotion target: " << piece_name(pt) << std::endl;
        }
    }
    hasBurn = bool(burnActivePieceTypes || burnPassivePieceTypes || burnOnPromotePieces);
    hasMissile = bool(missileEffectPieces & pieceTypes);
    taikyokuFreeEagleMultiCapturePieces &= pieceTypes;
    hasFreeEagle = bool(taikyokuFreeEagleMultiCapturePieces);
    hasArrivalEffects = hasBurn || hasMissile || hasRangeJumpCaptures || hasFreeEagle;
    for (PieceSet ps = missileEffectPieces & pieceTypes; ps;)
    {
        PieceType pt = pop_lsb(ps);
        if (!rangeJump[pt].geometry)
        {
            rangeJumpConfigurationValid = false;
            std::cerr << "missileEffectPieces - Piece requires a rangeJumpPieces definition: "
                      << pieceToSymbol[make_piece(WHITE, pt)] << std::endl;
        }
    }
    hasFreeze = bool(freezeEffectPieces & pieceTypes);
    hasTypedAttacks = hasRangeJump || hasFreeze || hasSkippedRays || hasCountedHoppers || hasLionMoves || bool(burnOnPromotePieces) || hasContagiousCaptures || hasFreeEagle;
    freezeEmitterTypes.clear(); freezeImmuneTypes.clear();
    for (PieceSet ps = freezeEffectPieces & pieceTypes; ps;) freezeEmitterTypes.push_back(pop_lsb(ps));
    for (PieceSet ps = freezeImmunePieces & pieceTypes; ps;) freezeImmuneTypes.push_back(pop_lsb(ps));

    // Determine optimizations
    bool restrictedMobility = false;
    for (PieceSet ps = pieceTypes; !restrictedMobility && ps;)
    {
        PieceType pt = pop_lsb(ps);
        if (mobilityRegion[WHITE][pt] || mobilityRegion[BLACK][pt])
          restrictedMobility = true;
    }
    fastAttacks =  !(pieceTypes & ~(chess_pieces() | COMMON_FAIRY_PIECES))
                  && kingType == KING
                  && !restrictedMobility
                  && !cambodianMoves
                  && !diagonalLines && !hasLionDog && !tenjikuTripleStepPieceTypes && !hasBurn && !hasTypedAttacks;
    fastAttacks2 =  !(pieceTypes & ~(shogi_pieces() | COMMON_STEP_PIECES))
                  && kingType == KING
                  && !restrictedMobility
                  && !cambodianMoves
                  && !diagonalLines && !hasLionDog && !tenjikuTripleStepPieceTypes && !hasBurn && !hasTypedAttacks;

#if BOARD_SQUARES > 640
    // Giant profiles use classical evaluation; avoid constructing unsupported
    // feature metadata even when a variant has a unique king.
    nnueKing = NO_PIECE_TYPE;
    nnueUsePockets = false;
    nnueDimensions = nnueMaxPieces = 0;
#else
    // Initialize calculated NNUE properties
    nnueKing =  pieceTypes & KING ? KING
              : extinctionCondition.type == EXTINCTION_CONDITION_NONE
                && extinctionPieceCount == 0 && (extinctionPieceTypes & COMMONER) ? COMMONER
              : NO_PIECE_TYPE;
    // The nnueKing has to present exactly once and must not change in count
    if (nnueKing != NO_PIECE_TYPE)
    {
        // If the nnueKing is involved in promotion, count might change
        if (   ((promotionPawnTypes[WHITE] | promotionPawnTypes[BLACK]) & nnueKing)
            || ((promotionPieceTypes[WHITE] | promotionPieceTypes[BLACK]) & nnueKing)
            || std::find(std::begin(promotedPieceType), std::end(promotedPieceType), nnueKing) != std::end(promotedPieceType))
            nnueKing = NO_PIECE_TYPE;
    }
    if (nnueKing != NO_PIECE_TYPE)
    {
        std::string fenBoard = startFen.substr(0, startFen.find(' '));
        // Switch NNUE from KA to A if there is no unique piece
        if (   std::count(fenBoard.begin(), fenBoard.end(), pieceToChar[make_piece(WHITE, nnueKing)]) != 1
            || std::count(fenBoard.begin(), fenBoard.end(), pieceToChar[make_piece(BLACK, nnueKing)]) != 1)
            nnueKing = NO_PIECE_TYPE;
    }
    // We can not use popcount here yet, as the lookup tables are initialized after the variants
    int nnueSquares = (maxRank + 1) * (maxFile + 1);
    nnueUsePockets = (pieceDrops && (capturesToHand || (!mustDrop && pieceTypes.count() != 1))) || seirawanGating;
    int nnuePockets = nnueUsePockets ? 2 * int(maxFile + 1) : 0;
    int nnueNonDropPieceIndices = (2 * pieceTypes.count() - (nnueKing != NO_PIECE_TYPE)) * nnueSquares;
    int nnuePieceIndices = nnueNonDropPieceIndices + 2 * (pieceTypes.count() - (nnueKing != NO_PIECE_TYPE)) * nnuePockets;
    int i = 0;
    for (PieceSet ps = pieceTypes; ps;)
    {
        // Make sure that the nnueKing type gets the last index, since the NNUE architecture relies on that
        PieceType pt = lsb(ps != piece_set(nnueKing) ? ps & ~piece_set(nnueKing) : ps);
        ps ^= pt;
        assert(pt != nnueKing || !ps);

        for (Color c : { WHITE, BLACK})
        {
            pieceSquareIndex[c][make_piece(c, pt)] = 2 * i * nnueSquares;
            pieceSquareIndex[c][make_piece(~c, pt)] = (2 * i + (pt != nnueKing)) * nnueSquares;
            pieceHandIndex[c][make_piece(c, pt)] = 2 * i * nnuePockets + nnueNonDropPieceIndices;
            pieceHandIndex[c][make_piece(~c, pt)] = (2 * i + 1) * nnuePockets + nnueNonDropPieceIndices;
        }
        i++;
    }

    // Map king squares to enumeration of actually available squares.
    // E.g., for xiangqi map from 0-89 to 0-8.
    // Variants might be initialized before bitboards, so do not rely on precomputed bitboards (like SquareBB).
    // Furthermore conclude() might be called on invalid configuration during validation,
    // therefore skip proper initialization in case of invalid board size.
    nnueKingSquare = 0;
    if (nnueKing && nnueSquares <= SQUARE_NB)
        for (Square s = SQ_MIN; s < nnueSquares; ++s)
        {
            Square bitboardSquare = Square(s + s / (maxFile + 1) * (FILE_MAX - maxFile));
            if (   !mobilityRegion[WHITE][nnueKing] || !mobilityRegion[BLACK][nnueKing]
                || (mobilityRegion[WHITE][nnueKing] & make_bitboard(bitboardSquare))
                || (mobilityRegion[BLACK][nnueKing] & make_bitboard(relative_square(BLACK, bitboardSquare, maxRank))))
            {
                kingSquareIndex[s] = nnueKingSquare++ * nnuePieceIndices;
            }
        }
    else
        kingSquareIndex[SQ(FILE_A, RANK_1)] = nnueKingSquare++ * nnuePieceIndices;
    nnueDimensions = nnueKingSquare * nnuePieceIndices;

    nnueMaxPieces = count_starting_pieces() * (twoBoards ? 2 : 1);

#endif

    // For endgame evaluation to be applicable, no special win rules must apply.
    // Furthermore, rules significantly changing game mechanics also invalidate it.
    endgameEval =  endgameEval != EG_EVAL_CHESS
                 ||
                   (   endgameEval == EG_EVAL_CHESS
                    && extinctionValue == VALUE_NONE
                    && checkmateValue == -VALUE_MATE
                    && stalemateValue == VALUE_DRAW
                    && !materialCounting
                    && !(flagRegion[WHITE] || flagRegion[BLACK])
                    && !mustCapture
                    && !checkCounting
                    && !makpongRule
                    && !connectN
                    && !blastOnCapture
                    && !petrifyOnCaptureTypes
                    && !capturesToHand
                    && !twoBoards
                    && !restrictedMobility
                    && kingType == KING
                    && !hasLionDog
                   )
                 ? endgameEval : NO_EG_EVAL;
    if (baringRule || hasBurn || tenjikuTripleStepPieceTypes || hasTypedAttacks)
        endgameEval = NO_EG_EVAL;

    shogiStylePromotions = false;
    for (PieceType current: promotedPieceType)
        if (current != NO_PIECE_TYPE)
        {
            shogiStylePromotions = true;
            break;
        }

    connectDirections.clear();
    if (connectHorizontal)
    {
        connectDirections.push_back(EAST);
    }
    if (connectVertical)
    {
        connectDirections.push_back(NORTH);
    }
    if (connectDiagonal)
    {
        connectDirections.push_back(NORTH_EAST);
        connectDirections.push_back(SOUTH_EAST);
    }

    // If not a connect variant, set connectPieceTypesTrimmed to no pieces.
    // connectPieceTypesTrimmed is separated so that connectPieceTypes is left unchanged for inheritance.
    if ( !(connectRegion1[WHITE] || connectRegion1[BLACK] || connectN || connectNxN || collinearN) )
    {
          connectPieceTypesTrimmed = NO_PIECE_SET;
    }
    //Otherwise optimize to pieces actually in the game.
    else
    {
        connectPieceTypesTrimmed = connectPieceTypes & pieceTypes;
    };

    return this;
}


/// VariantMap::parse_istream reads variants from an INI-style configuration input stream.

template <bool DoCheck>
void VariantMap::parse_istream(std::istream& file, bool allowMissingTemplates) {
    std::string variant, variant_template, key, value, input;
    while (file.peek() != '[' && std::getline(file, input)) {}

    std::vector<std::string> varsToErase = {};
    while (file.get() && std::getline(std::getline(file, variant, ']'), input))
    {
        // Extract variant template, if specified
        if (!std::getline(std::getline(std::stringstream(variant), variant, ':'), variant_template))
            variant_template = "";

        // Read variant rules
        Config attribs = {};
        while (file.peek() != '[' && std::getline(file, input))
        {
            if (!input.empty() && input.back() == '\r')
                input.pop_back();
            std::stringstream ss(input);
            if (ss.peek() != ';' && ss.peek() != '#')
            {
                if (DoCheck && !input.empty() && input.find('=') == std::string::npos)
                    std::cerr << "Invalid syntax: '" << input << "'." << std::endl;
                if (std::getline(std::getline(ss, key, '=') >> std::ws, value) && !key.empty())
                {
                    key.erase(key.find_last_not_of(" ") + 1);
                    if (key == "piece")
                        attribs.pieceDefinitions.push_back(value.substr(0, value.find('#')));
                    else
                        attribs[key] = value;
                }
            }
        }

        // Create variant
        const auto base = variants.find(variant_template);
        const Variant* parent = base != variants.end() ? base->second : nullptr;
#ifdef FSF_GENERIC_BB64
        // Chess rules can be inherited on a compact board that cannot itself
        // host the orthodox starting position. Require the child to supply it.
        std::unique_ptr<const Variant> compactParent;
        if (!parent && attribs.find("startFen") != attribs.end())
        {
            if (variant_template == "chess" || variant_template == "normal")
                compactParent.reset(chess_variant<0, 0>(true));
            else if (variant_template == "fairy")
                compactParent.reset(fairy_variant<0, 0>());
            parent = compactParent.get();
        }
#endif
        if (variants.find(variant) != variants.end())
            std::cerr << "Variant '" << variant << "' already exists." << std::endl;
        else if (!variant_template.empty() && !parent)
        {
            if (!allowMissingTemplates)
                std::cerr << "Variant template '" << variant_template << "' does not exist." << std::endl;
        }
        else
        {
            if (DoCheck)
                std::cerr << "Parsing variant: " << variant << std::endl;
            Variant* v = parent ? VariantParser<DoCheck>(attribs).parse((new Variant(*parent))->init())
                                : VariantParser<DoCheck>(attribs).parse();
            if (!v)
                continue;
            if (v->maxFile <= FILE_MAX && v->maxRank <= RANK_MAX)
            {
                add(variant, v, true);
                // In order to allow inheritance, we need to temporarily add configured variants
                // even when only checking them, but we remove them later after parsing is finished.
                if (DoCheck && find(variant) != end())
                    varsToErase.push_back(variant);
            }
            else
                delete v;
        }
    }
    // Clean up temporary variants
    for (std::string tempVar : varsToErase)
    {
        delete variants[tempVar];
        variants.erase(tempVar);
    }
}

/// VariantMap::parse reads variants from an INI-style configuration file.

template <bool DoCheck>
void VariantMap::parse(std::string path) {
    if (path.empty() || path == "<empty>")
        return;
    std::ifstream file(path);
    if (!file.is_open())
    {
        std::cerr << "Unable to open file " << path << std::endl;
        return;
    }
    parse_istream<DoCheck>(file);
    file.close();
}

template void VariantMap::parse<true>(std::string path);
template void VariantMap::parse<false>(std::string path);

void VariantMap::add(std::string s, Variant* v, bool configured) {
  if (!v)
      return;

  if (v->gamePlyLimitRule < 0
      || (v->gamePlyLimitValue != VALUE_DRAW && v->gamePlyLimitValue != VALUE_MATE
          && v->gamePlyLimitValue != -VALUE_MATE))
  {
      std::cerr << "Variant '" << s << "': gamePlyLimitRule must be a nonnegative integer and "
                << "gamePlyLimitValue must be win, loss or draw." << std::endl;
      delete v;
      return;
  }

  if (v->nMoveRule < 0 || v->mandatory_n_move_rule() < v->nMoveRule)
  {
      std::cerr << "Variant '" << s << "': nMoveRuleMandatory must be >= nMoveRule >= 0." << std::endl;
      delete v;
      return;
  }
  if (v->nFoldRule < 0 || v->mandatory_n_fold_rule() < v->nFoldRule || v->mandatory_n_fold_rule() > 255)
  {
      std::cerr << "Variant '" << s << "': nFoldRuleMandatory must be >= nFoldRule >= 0 and at most 255." << std::endl;
      delete v;
      return;
  }

  if (!ENABLE_GATING && v->seirawanGating)
  {
      if (configured)
          std::cerr << "Variant '" << s << "' requires Seirawan gating; rebuild with gating=yes." << std::endl;
      delete v;
      return;
  }

  if (v->maxFile <= FILE_MAX && v->maxRank <= RANK_MAX)
  {
      v->conclude();
      if (!v->rangeJumpConfigurationValid || !v->skipRayConfigurationValid || !v->lionConfigurationValid || !v->burnConfigurationValid
          || !v->contagiousConfigurationValid) { delete v; return; }
      if (v->hasContagiousCaptures && (v->gating || v->seirawanGating || v->wallingRule || v->flipEnclosedPieces))
      {
          std::cerr << "transformOnCapturePieces - Unsupported combination with gating, wall placement or enclosure rules: " << s << std::endl;
          delete v;
          return;
      }
      if (!v->freeEagleConfigurationValid)
      {
          delete v;
          return;
      }
      if (!WIDE_MOVES && v->tenjikuTripleStepPieceTypes)
      {
          std::cerr << "tenjikuTripleStepPieceTypes - Requires a 64-bit move build (e.g. board_files=16 board_ranks=16): " << s << std::endl;
          delete v;
          return;
      }
      if ((v->hasArrivalEffects || v->tenjikuTripleStepPieceTypes)
          && (v->gating || v->seirawanGating || v->wallingRule || v->blastOnCapture || v->petrifyOnCaptureTypes || v->flipEnclosedPieces))
      {
          std::cerr << "Burn/missile/ray-clearing/area moves - Unsupported combination with gating, walling, blast, petrification or enclosure rules: " << s << std::endl;
          delete v;
          return;
      }
      if (!v->lionDogConfigurationValid || !v->lionDogMasksCompatible
          || (v->hasLionDog && (v->gating || v->wallingRule || v->blastOnCapture || v->petrifyOnCaptureTypes || v->flipEnclosedPieces)))
      {
          if (v->lionDogConfigurationValid && v->lionDogMasksCompatible)
              std::cerr << "lionDogMovePieces - Unsupported combination with gating, walling, blast, petrification or enclosure rules: " << s << std::endl;
          delete v;
      }
      else
          insert(std::pair<std::string, const Variant*>(s, v));
  }
  else
      delete v;
}

void VariantMap::clear_all() {
  for (auto const& element : *this)
      delete element.second;
  clear();
}

std::vector<std::string> VariantMap::get_keys() {
  std::vector<std::string> keys;
  for (auto const& element : *this)
      keys.push_back(element.first);
  return keys;
}

} // namespace Stockfish
