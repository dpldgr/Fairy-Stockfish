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

#include <algorithm>
#include <cctype>
#include <limits>
#include <string>
#include <sstream>

#include "apiutil.h"
#include "parser.h"
#include "piece.h"
#include "types.h"

namespace Stockfish {

namespace {

    template <typename T> bool set(const std::string& value, T& target)
    {
        std::stringstream ss(value);
        ss >> target;
        return !ss.fail();
    }

    template <> bool set(const std::string& value, Rank& target) {
        std::stringstream ss(value);
        int i;
        ss >> i;
        target = Rank(i - 1);
        return !ss.fail() && target >= RANK_1 && target <= RANK_MAX;
    }

    template <> bool set(const std::string& value, File& target) {
        std::stringstream ss(value);
        if (isdigit(ss.peek()))
        {
            int i;
            ss >> i;
            target = File(i - 1);
        }
        else
        {
            char c;
            ss >> c;
            target = File(c - 'a');
        }
        return !ss.fail() && target >= FILE_A && target <= FILE_MAX;
    }

    template <> bool set(const std::string& value, std::string& target) {
        target = value;
        return true;
    }

    template <> bool set(const std::string& value, bool& target) {
        target = value == "true";
        return value == "true" || value == "false";
    }

    template <> bool set(const std::string& value, Value& target) {
        target =  value == "win"  ? VALUE_MATE
                : value == "loss" ? -VALUE_MATE
                : value == "draw" ? VALUE_DRAW
                : VALUE_NONE;
        return value == "win" || value == "loss" || value == "draw" || value == "none";
    }

    template <> bool set(const std::string& value, MaterialCounting& target) {
        target =  value == "janggi"  ? JANGGI_MATERIAL
                : value == "unweighted" ? UNWEIGHTED_MATERIAL
                : value == "whitedrawodds" ? WHITE_DRAW_ODDS
                : value == "blackdrawodds" ? BLACK_DRAW_ODDS
                : NO_MATERIAL_COUNTING;
        return   value == "janggi" || value == "unweighted"
              || value == "whitedrawodds" || value == "blackdrawodds" || value == "none";
    }

    template <> bool set(const std::string& value, CountingRule& target) {
        target =  value == "makruk"  ? MAKRUK_COUNTING
                : value == "cambodian" ? CAMBODIAN_COUNTING
                : value == "asean" ? ASEAN_COUNTING
                : NO_COUNTING;
        return value == "makruk" || value == "asean" || value == "none";
    }

    template <> bool set(const std::string& value, ChasingRule& target) {
        target =  value == "axf"  ? AXF_CHASING
                : NO_CHASING;
        return value == "axf" || value == "none";
    }

    template <> bool set(const std::string& value, EnclosingRule& target) {
        target =  value == "reversi"  ? REVERSI
                : value == "ataxx" ? ATAXX
                : value == "quadwrangle" ? QUADWRANGLE
                : value == "snort" ? SNORT
                : value == "anyside" ? ANYSIDE
                : value == "top" ? TOP
                : NO_ENCLOSING;
        return value == "reversi" || value == "ataxx" || value == "quadwrangle" || value =="snort" || value =="anyside" || value =="top" || value == "none";
    }

    template <> bool set(const std::string& value, WallingRule& target) {
        target =  value == "arrow"  ? ARROW
                : value == "duck" ? DUCK
                : value == "edge" ? EDGE
                : value == "past" ? PAST
                : value == "static" ? STATIC
                : NO_WALLING;
        return value == "arrow" || value == "duck" || value == "edge" || value =="past" || value == "static" || value == "none";
    }

    bool bitboard_token(const std::string& symbol, Bitboard& mask) {
        std::string_view token(symbol.data(), symbol.size());

        if (token.empty())
            return false;

        if (token == "*")
        {
            mask = AllSquares;
            return true;
        }

        if (token.back() == '*')
        {
            int file = file_index_from_string(token.substr(0, token.size() - 1));

            if (file < FILE_A || file > FILE_MAX)
                return false;

            mask = file_bb(File(file));
            return true;
        }

        if (token.front() == '*')
        {
            int rank = rank_index_from_string(token.substr(1));

            if (rank < RANK_1 || rank > RANK_MAX)
                return false;

            mask = rank_bb(Rank(rank));
            return true;
        }

        size_t split = 0;
        while (split < token.size() && is_square_literal_file_char(token[split]))
            ++split;

        int file = file_index_from_string(token.substr(0, split));
        int rank = rank_index_from_string(token.substr(split));

        if (file < FILE_A || file > FILE_MAX || rank < RANK_1 || rank > RANK_MAX)
            return false;

        mask = square_bb(SQ(File(file), Rank(rank)));
        return true;
    }

    template <> bool set(const std::string& value, Bitboard& target) {
        std::string symbol;
        std::stringstream ss(value);
        target = 0;
        while (!ss.eof() && ss >> symbol && symbol != "-")
        {
            std::transform(symbol.begin(), symbol.end(), symbol.begin(), [](unsigned char c) { return std::tolower(c); });

            bool remove = symbol[0] == '-';
            if (remove)
                symbol.erase(0, 1);

            Bitboard mask;
            if (!bitboard_token(symbol, mask))
                return false;

            target = remove ? target & ~mask : target | mask;
        }
        return !ss.fail();
    }


    template <> bool set(const std::string& value, CastlingRights& target) {
        char c;
        CastlingRights castlingRight;
        std::stringstream ss(value);
        target = NO_CASTLING;
        bool valid = true;
        while (ss >> c && c != '-')
        {
            castlingRight =  c == 'K' ? WHITE_OO
                           : c == 'Q' ? WHITE_OOO
                           : c == 'k' ? BLACK_OO
                           : c == 'q' ? BLACK_OOO
                           : NO_CASTLING;
            if (castlingRight)
                target = CastlingRights(target | castlingRight);
            else
                valid = false;
        }
        return valid;
    }

    template <typename T> void set(PieceType pt, T& target) {
        target.insert(pt);
    }

    template <> void set(PieceType pt, PieceType& target) {
        target = pt;
    }

    template <> void set(PieceType pt, PieceSet& target) {
        target |= pt;
    }

    bool valid_piece_symbol(const std::string& symbol) {
        return !symbol.empty() && std::all_of(symbol.begin(), symbol.end(), [](unsigned char c) { return isalpha(c); });
    }

    bool split_piece_definition(const std::string& token, std::string& symbol, std::string& betza) {
        size_t separator = token.find(':');
        symbol = separator == std::string::npos ? token : token.substr(0, separator);
        betza = separator == std::string::npos ? "" : token.substr(separator + 1);
        return separator == std::string::npos || separator + 1 < token.size();
    }

    bool piece_reference(const std::string& value, std::string& name) {
        if (value.size() >= 3 && value.front() == '<' && value.back() == '>')
        {
            name = value.substr(1, value.size() - 2);
            return true;
        }
        return false;
    }

    PieceType piece_type_by_name(const std::string& name) {
        for (PieceType pt = PAWN; pt <= KING; ++pt)
            if (piece_name(pt) == name)
                return pt;
        return NO_PIECE_TYPE;
    }

    void set_custom_piece_betza(Variant* v, PieceType pt, const std::string& betza) {
        v->customPiece[pt - CUSTOM_PIECES] = betza;
        // Is there an en passant flag in the Betza notation?
        if (betza.find('e') != std::string::npos)
        {
            v->enPassantTypes[WHITE] |= piece_set(pt);
            v->enPassantTypes[BLACK] |= piece_set(pt);
        }
    }

    PieceType piece_type_by_symbol(const Variant* v, const std::string& symbol, bool* ambiguous = nullptr) {
        std::string whiteSymbol = Variant::white_symbol(symbol);
        PieceType found = NO_PIECE_TYPE;
        if (ambiguous)
            *ambiguous = false;
        for (PieceSet ps = v->pieceTypes; ps;)
        {
            PieceType pt = pop_lsb(ps);
            if (   v->pieceToSymbol[make_piece(WHITE, pt)] == whiteSymbol
                || v->pieceToSymbolSynonyms[make_piece(WHITE, pt)] == whiteSymbol)
            {
                if (!ambiguous)
                    return pt;
                if (found != NO_PIECE_TYPE)
                {
                    *ambiguous = true;
                    return NO_PIECE_TYPE;
                }
                found = pt;
            }
        }
        return found;
    }

    bool parse_lion_move_mask(const std::string& value, uint64_t& mask) {
        if (value.size() != 16 || !std::all_of(value.begin(), value.end(), [](unsigned char c) { return std::isxdigit(c); }))
            return false;

        mask = std::stoull(value, nullptr, 16);
        return true;
    }

    bool parse_hook_leg(const std::string& value, uint8_t& dirs, int& range, bool& sideways) {
        dirs = 0;
        range = 0;
        sideways = false;
        if (value.empty())
            return false;

        size_t i = 0;
        bool forward = false, backward = false, side = false;
        while (i < value.size() && value[i] != 'R' && value[i] != 'B')
        {
            if (value[i] == 'f') forward = true;
            else if (value[i] == 'b') backward = true;
            else if (value[i] == 's') { side = true; sideways = true; }
            else return false;
            ++i;
        }
        if (i >= value.size())
            return false;

        char atom = value[i++];
        if (atom == 'R')
        {
            if (!forward && !backward && !side)
                dirs = (1 << 0) | (1 << 2) | (1 << 4) | (1 << 6);
            else
            {
                if (forward) dirs |= 1 << 0;
                if (backward) dirs |= 1 << 4;
                if (side) dirs |= (1 << 2) | (1 << 6);
            }
        }
        else if (atom == 'B')
        {
            if (!forward && !backward && !side)
                dirs = (1 << 1) | (1 << 3) | (1 << 5) | (1 << 7);
            else
            {
                if (forward) dirs |= (1 << 1) | (1 << 7);
                if (backward) dirs |= (1 << 3) | (1 << 5);
                if (side) dirs |= (1 << 1) | (1 << 3) | (1 << 5) | (1 << 7);
            }
        }
        else
            return false;

        while (i < value.size())
        {
            if (!std::isdigit(static_cast<unsigned char>(value[i])))
                return false;
            range = 10 * range + value[i++] - '0';
        }

        return dirs != 0;
    }

    bool parse_hook_move_spec(const std::string& value, HookMoveSpec& spec) {
        std::string body = value;
        spec = HookMoveSpec();

        size_t modeSep = body.rfind(':');
        if (modeSep != std::string::npos)
        {
            std::string mode = body.substr(modeSep + 1);
            if (mode == "1!")
                spec.stopOnCapture = true;
            else if (mode == "1")
                spec.captureLimit = 1;
            else if (mode == "2")
                spec.captureLimit = 2;
            else
                return false;
            body = body.substr(0, modeSep);
        }

        size_t sep = body.find('-');
        if (sep == std::string::npos || sep == 0 || sep + 1 >= body.size())
            return false;

        uint8_t firstDirs = 0, secondDirs = 0;
        bool firstSideways = false, secondSideways = false;
        if (   !parse_hook_leg(body.substr(0, sep), firstDirs, spec.firstRange, firstSideways)
            || !parse_hook_leg(body.substr(sep + 1), secondDirs, spec.secondRange, secondSideways))
            return false;
        (void)firstSideways;

        for (int first = 0; first < 8; ++first)
        {
            if (!(firstDirs & (1 << first)))
                continue;
            if (secondSideways)
            {
                spec.directionPairMask |= 1ULL << (first * 8 + ((first + 2) & 7));
                spec.directionPairMask |= 1ULL << (first * 8 + ((first + 6) & 7));
            }
            else
                for (int second = 0; second < 8; ++second)
                    if (secondDirs & (1 << second))
                        spec.directionPairMask |= 1ULL << (first * 8 + second);
        }

        return spec.directionPairMask != 0;
    }

    bool parse_double_move_spec(const Variant* v, const std::string& value, DoubleMoveSpec& spec) {
        std::string body = value;
        spec = DoubleMoveSpec();

        size_t modeSep = body.rfind(':');
        if (modeSep != std::string::npos)
        {
            std::string mode = body.substr(modeSep + 1);
            if (mode == "1")
                spec.captureLimit = 1;
            else if (mode == "2")
                spec.captureLimit = 2;
            else
                return false;
            body = body.substr(0, modeSep);
        }

        size_t sep = body.find('>');
        spec.outwardOnly = sep != std::string::npos;
        if (!spec.outwardOnly)
            sep = body.find('-');
        if (sep == std::string::npos || sep == 0 || sep + 1 >= body.size())
            return false;

        spec.firstType = piece_type_by_symbol(v, body.substr(0, sep));
        spec.secondType = piece_type_by_symbol(v, body.substr(sep + 1));
        return spec.firstType != NO_PIECE_TYPE && spec.secondType != NO_PIECE_TYPE;
    }

    bool parse_piece_symbol_list(const Variant* v, const std::string& value, PieceSet& pieces) {
        pieces = NO_PIECE_SET;
        std::stringstream ss(value);
        std::string symbol;
        while (std::getline(ss, symbol, ','))
        {
            size_t first = symbol.find_first_not_of(" \t\r\n");
            size_t last = symbol.find_last_not_of(" \t\r\n");
            if (first == std::string::npos)
                return false;
            symbol = symbol.substr(first, last - first + 1);
            PieceType pt = piece_type_by_symbol(v, symbol);
            if (pt == NO_PIECE_TYPE)
                return false;
            pieces |= pt;
        }
        return !value.empty();
    }

    std::string trim(const std::string& value) {
        size_t first = value.find_first_not_of(" \t\r\n");
        if (first == std::string::npos)
            return "";
        size_t last = value.find_last_not_of(" \t\r\n");
        return value.substr(first, last - first + 1);
    }

    bool parse_promotion_policy(const std::string& value, PromotionPolicySetting (&result)[2]) {
        static const std::map<std::string, uint16_t> cases = {
            {"oiq", PROMO_OIQ}, {"oic", PROMO_OIC}, {"iiq", PROMO_IIQ},
            {"iic", PROMO_IIC}, {"ioq", PROMO_IOQ}, {"ioc", PROMO_IOC},
            {"lastq", PROMO_LASTQ}, {"lastc", PROMO_LASTC},
            {"oicu", PROMO_OICU}, {"oicp", PROMO_OICP},
            {"iicu", PROMO_IICU}, {"iicp", PROMO_IICP},
            {"iocu", PROMO_IOCU}, {"iocp", PROMO_IOCP},
            {"lastcu", PROMO_LASTCU}, {"lastcp", PROMO_LASTCP},
            {"oi", PROMO_OI}, {"ii", PROMO_II}, {"io", PROMO_IO},
            {"all", PROMO_ALL}, {"last", PROMO_LAST}
        };
        size_t cursor = 0;
        bool any = false;
        while (cursor < value.size())
        {
            while (cursor < value.size() && std::isspace(static_cast<unsigned char>(value[cursor])))
                ++cursor;
            if (cursor == value.size())
                break;
            size_t colon = value.find(':', cursor);
            if (colon == std::string::npos)
                return false;
            std::string name = trim(value.substr(cursor, colon - cursor));
            int section = name == "optional" ? 0 : name == "mandatory" ? 1 : -1;
            if (section < 0 || result[section].specified)
                return false;
            cursor = colon + 1;
            while (cursor < value.size() && std::isspace(static_cast<unsigned char>(value[cursor])))
                ++cursor;
            if (cursor == value.size() || value[cursor] != '{')
                return false;
            size_t end = value.find('}', ++cursor);
            if (end == std::string::npos)
                return false;
            auto& setting = result[section];
            setting.specified = true;
            std::string contents = trim(value.substr(cursor, end - cursor));
            if (!contents.empty())
            {
                if (contents.back() == ',')
                    return false;
                std::stringstream tokens(contents);
                std::string token;
                while (std::getline(tokens, token, ','))
                {
                    token = trim(token);
                    if (token == "inherit")
                        setting.inherit = true;
                    else
                    {
                        auto entry = cases.find(token);
                        if (entry == cases.end() || (section && (entry->second & PROMO_LAST)))
                            return false;
                        setting.cases |= entry->second;
                    }
                }
            }
            any = true;
            cursor = end + 1;
        }
        return any;
    }

    bool parse_trading_restriction(const std::string& value, TradingCategory& category, TradingRestriction& restriction) {
        std::string token = trim(value);
        bool conditional = !token.empty() && token.back() == '!';
        if (conditional)
            token.pop_back();

        category = token == "any"     ? TRADING_ANY
                 : token == "adj"     ? TRADING_ADJACENT
                 : token == "dist"    ? TRADING_DISTANT
                 : token == "adj2c"   ? TRADING_ADJACENT_2_CAPTURE
                 : token == "dist2c" ? TRADING_DISTANT_2_CAPTURE
                                       : TRADING_CATEGORY_NB;
        restriction = conditional ? TRADING_IF_RECAPTURABLE : TRADING_ALWAYS;
        return category != TRADING_CATEGORY_NB;
    }

    bool parse_braced_piece_set(const Variant* v, const std::string& value, PieceSet& pieces) {
        std::string token = trim(value);
        return token.size() >= 3 && token.front() == '{' && token.back() == '}'
            && parse_piece_symbol_list(v, token.substr(1, token.size() - 2), pieces);
    }

    bool parse_insufficient_material_combos(Variant* v, const std::string& value) {
        v->insufficientMaterialCombos.clear();
        std::string text = trim(value.substr(0, value.find('#')));
        if (text == "-")
            return true;

        for (size_t start = text.find_first_not_of(" \t"); start != std::string::npos;)
        {
            const size_t end = text.find('}', start);
            if (text[start] != '{' || end == std::string::npos)
                return false;
            const std::string contents = trim(text.substr(start + 1, end - start - 1));
            if (contents.empty() || contents.back() == ',')
                return false;

            auto& combo = v->insufficientMaterialCombos.emplace_back();
            std::map<Piece, int> counts;
            std::stringstream tokens(contents);
            for (std::string token; std::getline(tokens, token, ',');)
            {
                token = trim(token);
                bool ambiguous;
                const PieceType pt = piece_type_by_symbol(v, token, &ambiguous);
                if (token.empty() || ambiguous || pt == NO_PIECE_TYPE)
                    return false;
                const Color color = token == Variant::white_symbol(token) ? WHITE : BLACK;
                const Piece pc = make_piece(color, pt);
                if (token != v->pieceToSymbol[pc] && token != v->pieceToSymbolSynonyms[pc])
                    return false;
                combo.key ^= Position::material_count_key(pc, counts[pc]++);
                ++combo.totalPieces;
            }
            combo.counts.assign(counts.begin(), counts.end());
            start = text.find_first_not_of(" \t", end + 1);
        }
        return !v->insufficientMaterialCombos.empty();
    }

    // Both colours are the legacy default. Qualifiers refer to the source's
    // colour, never to White/Black or the side currently making a query.
    bool parse_range_jump_blockers(const Variant* v, const std::string& value, PieceSet& friends, PieceSet& enemies) {
        std::string body = trim(value);
        if (body.size() < 2 || body.front() != '{' || body.back() != '}') return false;
        body = trim(body.substr(1, body.size() - 2));
        friends = enemies = NO_PIECE_SET;
        if (body.empty() || body == "-") return true;
        if (body.back() == ',') return false;
        std::stringstream input(body);
        std::string token;
        while (std::getline(input, token, ','))
        {
            size_t eq = token.find('=');
            std::string name = trim(token.substr(0, eq));
            std::string qualifier = eq == std::string::npos ? "both" : trim(token.substr(eq + 1));
            PieceType pt = name == "*" ? ALL_PIECES : piece_type_by_symbol(v, name);
            if (name.empty() || (name != "*" && pt == NO_PIECE_TYPE)
                || (qualifier != "both" && qualifier != "friend" && qualifier != "enemy")) return false;
            bool f = qualifier != "enemy", e = qualifier != "friend";
            if (((friends | enemies) & pt) && (bool(friends & pt) != f || bool(enemies & pt) != e)) return false;
            if (f) friends |= pt;
            if (e) enemies |= pt;
        }
        return true;
    }

    bool parse_extinction_piece_set(const Variant* v, const std::string& value, PieceSet& pieces) {
        std::string token = trim(value);
        bool explicitList = token.size() >= 2 && token.front() == '{' && token.back() == '}';
        if (explicitList)
            token = trim(token.substr(1, token.size() - 2));
        if (token.empty() || token == "-")
        {
            pieces = NO_PIECE_SET;
            return true;
        }
        if (token == "*")
        {
            pieces = piece_set(ALL_PIECES);
            return true;
        }
        if (explicitList || token.find(',') != std::string::npos)
            return token.back() != ',' && parse_piece_symbol_list(v, token, pieces);

        // Preserve compact legacy sets such as "kq", including when a full
        // symbol has the same spelling. Braces disambiguate a single symbol.
        pieces = NO_PIECE_SET;
        std::stringstream chars(token);
        char c;
        bool compact = true;
        while (chars >> c)
        {
            size_t index = c == '*' ? size_t(ALL_PIECES)
                                   : v->pieceToChar.find(std::toupper(static_cast<unsigned char>(c)));
            if (index == std::string::npos)
            {
                compact = false;
                break;
            }
            pieces |= PieceType(index);
        }
        if (compact)
            return true;
        PieceType pt = piece_type_by_symbol(v, token);
        pieces = pt == NO_PIECE_TYPE ? NO_PIECE_SET : piece_set(pt);
        return pt != NO_PIECE_TYPE;
    }

    class ExtinctionConditionParser {
    public:
        ExtinctionConditionParser(const Variant* variant, const std::string& value)
            : v(variant), text(value) {}

        bool parse(ExtinctionCondition& condition, PieceSet& pieces) {
            skip_spaces();
            if (cursor == text.size() || text.substr(cursor) == "-")
            {
                condition = {};
                pieces = NO_PIECE_SET;
                return true;
            }
            if (!parse_expression(condition, 0))
                return false;
            skip_spaces();
            if (cursor != text.size())
                return false;
            pieces = referencedPieces;
            return true;
        }

    private:
        const Variant* v;
        const std::string& text;
        size_t cursor = 0;
        int nodes = 0;
        PieceSet referencedPieces = NO_PIECE_SET;

        void skip_spaces() {
            while (cursor < text.size() && std::isspace(static_cast<unsigned char>(text[cursor])))
                ++cursor;
        }

        bool consume(char c) {
            skip_spaces();
            if (cursor >= text.size() || text[cursor] != c)
                return false;
            ++cursor;
            return true;
        }

        bool parse_name(std::string& name) {
            skip_spaces();
            size_t begin = cursor;
            while (cursor < text.size()
                   && !std::isspace(static_cast<unsigned char>(text[cursor]))
                   && text[cursor] != '(' && text[cursor] != ')'
                   && text[cursor] != ',' && text[cursor] != '=' && text[cursor] != '<')
                ++cursor;
            name = text.substr(begin, cursor - begin);
            return !name.empty();
        }

        bool parse_count(int& count) {
            skip_spaces();
            if (cursor >= text.size() || !std::isdigit(static_cast<unsigned char>(text[cursor])))
                return false;
            count = 0;
            while (cursor < text.size() && std::isdigit(static_cast<unsigned char>(text[cursor])))
            {
                int digit = text[cursor++] - '0';
                if (count > (std::numeric_limits<int>::max() - digit) / 10)
                    return false;
                count = count * 10 + digit;
            }
            return true;
        }

        bool parse_expression(ExtinctionCondition& condition, int depth) {
            if (depth > 32 || ++nodes > 256)
                return false;

            std::string name;
            if (!parse_name(name))
                return false;
            std::string lower = name;
            std::transform(lower.begin(), lower.end(), lower.begin(),
                           [](unsigned char c) { return char(std::tolower(c)); });

            skip_spaces();
            if (cursor < text.size() && text[cursor] == '(')
            {
                if (lower != "and" && lower != "or")
                    return false;
                ++cursor;
                condition = {};
                condition.type = lower == "and" ? EXTINCTION_CONDITION_AND : EXTINCTION_CONDITION_OR;
                do
                {
                    ExtinctionCondition child;
                    if (!parse_expression(child, depth + 1))
                        return false;
                    condition.children.push_back(child);
                    skip_spaces();
                    if (cursor < text.size() && text[cursor] == ')')
                        break;
                } while (consume(','));
                return condition.children.size() >= 2 && consume(')');
            }

            PieceType pt = name == "*" ? ALL_PIECES : piece_type_by_symbol(v, name);
            if (pt == NO_PIECE_TYPE)
                return false;

            ExtinctionCountComparison comparison;
            skip_spaces();
            if (cursor + 1 < text.size() && text[cursor] == '<' && text[cursor + 1] == '=')
            {
                comparison = EXTINCTION_COUNT_AT_MOST;
                cursor += 2;
            }
            else if (cursor < text.size() && text[cursor] == '=')
            {
                comparison = EXTINCTION_COUNT_EQUAL;
                ++cursor;
            }
            else
                return false;

            int count;
            if (!parse_count(count))
                return false;
            condition = {};
            condition.type = EXTINCTION_CONDITION_PIECE_COUNT;
            condition.comparison = comparison;
            condition.pieceType = pt;
            condition.count = count;
            referencedPieces |= pt;
            return true;
        }
    };

    bool parse_extinction_condition(const Variant* v, const std::string& value,
                                    ExtinctionCondition& condition, PieceSet& pieces) {
        return ExtinctionConditionParser(v, trim(value)).parse(condition, pieces);
    }

    bool split_trading_fields(const std::string& value, std::vector<std::string>& fields) {
        size_t start = 0;
        int depth = 0;
        for (size_t i = 0; i < value.size(); ++i)
        {
            if (value[i] == '{')
                ++depth;
            else if (value[i] == '}')
            {
                if (depth == 0)
                    return false;
                --depth;
            }
            else if (value[i] == ',' && depth == 0)
            {
                fields.push_back(trim(value.substr(start, i - start)));
                start = i + 1;
            }
        }
        if (depth)
            return false;
        fields.push_back(trim(value.substr(start)));
        return true;
    }

    PieceType next_free_custom_piece(const Variant* v, const Config& config) {
        const auto& entries = static_cast<const std::map<std::string, std::string>&>(config);
        for (PieceType pt = CUSTOM_PIECES; pt < CUSTOM_PIECES_END; ++pt)
            if (!(v->pieceTypes & pt) && entries.find(piece_name(pt)) == entries.end())
                return pt;

        return NO_PIECE_TYPE;
    }

} // namespace

template <bool DoCheck>
template <bool Current, class T> bool VariantParser<DoCheck>::parse_attribute(const std::string& key, T& target) {
    const auto& it = config.find(key);
    if (it != config.end())
    {
        bool valid = set(it->second, target);
        if (DoCheck && !Current)
            std::cerr << key << " - Deprecated option might be removed in future version." << std::endl;
        if (DoCheck && !valid)
        {
            std::string typeName =  std::is_same<T, int>() ? "int"
                                  : std::is_same<T, Rank>() ? "Rank"
                                  : std::is_same<T, File>() ? "File"
                                  : std::is_same<T, bool>() ? "bool"
                                  : std::is_same<T, Value>() ? "Value"
                                  : std::is_same<T, MaterialCounting>() ? "MaterialCounting"
                                  : std::is_same<T, CountingRule>() ? "CountingRule"
                                  : std::is_same<T, ChasingRule>() ? "ChasingRule"
                                  : std::is_same<T, EnclosingRule>() ? "EnclosingRule"
                                  : std::is_same<T, Bitboard>() ? "Bitboard"
                                  : std::is_same<T, CastlingRights>() ? "CastlingRights"
                                  : std::is_same<T, WallingRule>() ? "WallingRule"
                                  : typeid(T).name();
            std::cerr << key << " - Invalid value " << it->second << " for type " << typeName << std::endl;
        }
        return valid;
    }
    return false;
}

template <bool DoCheck>
template <bool Current, class T> bool VariantParser<DoCheck>::parse_attribute(const std::string& key, T& target, std::string pieceToChar) {
    const auto& it = config.find(key);
    if (it != config.end())
    {
        target = T();
        char token;
        size_t idx = std::string::npos;
        std::stringstream ss(it->second);
        while (ss >> token && (idx = token == '*' ? size_t(ALL_PIECES) : pieceToChar.find(toupper(token))) != std::string::npos)
            set(PieceType(idx), target);
        if (DoCheck && idx == std::string::npos && token != '-')
            std::cerr << key << " - Invalid piece type: " << token << std::endl;
        return idx != std::string::npos || token == '-';
    }
    return false;
}

template <bool DoCheck>
Variant* VariantParser<DoCheck>::parse() {
    Variant* v = new Variant();
    v->reset_pieces();
    for (const auto& entry : config)
        if (entry.first.find("promotionRegionOptional") == 0
            || entry.first.find("promotionRegionMandatory") == 0
            || entry.first.find("promotionPolicy") == 0)
            v->legacyPromotionDefaults = false;
    return parse(v);
}

template <bool DoCheck>
Variant* VariantParser<DoCheck>::parse(Variant* v) {
    v->nativePromotionRequirement[WHITE] = v->nativePromotionRequirement[BLACK] = -1;
    // A legacy child may change the meaning of a built-in shared region.
    // Discard only built-in defaults; user-specified new overrides survive.
    bool legacyPromotionOverride = false;
    for (const auto& entry : config)
        if (entry.first == "promotionRank" || entry.first == "promotionRegionWhite"
            || entry.first == "promotionRegionBlack" || entry.first == "mandatoryPawnPromotion"
            || entry.first == "mandatoryPiecePromotion" || entry.first == "piecePromotionOnCapture")
            legacyPromotionOverride = true;
    if (legacyPromotionOverride)
    {
        v->legacyPromotionDefaults = true;
        for (Color c : {WHITE, BLACK})
            for (int pt = NO_PIECE_TYPE; pt < PIECE_TYPE_NB; ++pt)
            {
                if (v->optionalPromotionRegions[c][pt].builtIn)
                    v->optionalPromotionRegions[c][pt] = {};
                if (v->mandatoryPromotionRegions[c][pt].builtIn)
                    v->mandatoryPromotionRegions[c][pt] = {};
            }
    }
    bool maxRankOverridden = config.find("maxRank") != config.end();
    parse_attribute("maxRank", v->maxRank);
    parse_attribute("maxFile", v->maxFile);
#ifdef FSF_VARIANT_STRIDE
    if (v->maxFile < FILE_A || v->maxFile > FILE_MAX || v->maxRank < RANK_1 || v->maxRank > RANK_MAX)
    {
        delete v;
        return nullptr;
    }
#endif
    // A child inherits its parent's shuffle ranks unless it explicitly changes
    // the board height. Standalone variants start with the edge ranks.
    if (maxRankOverridden || !v->shuffleSquares[WHITE])
    {
        v->shuffleSquares[WHITE] = 0;
        v->shuffleSquares[BLACK] = 0;
        for (File f = FILE_A; f <= v->maxFile; ++f)
        {
            v->shuffleSquares[WHITE] |= make_square(f, RANK_1);
            v->shuffleSquares[BLACK] |= make_square(f, v->maxRank);
        }
    }
    PieceSet definedBases = NO_PIECE_SET;
    // Standard FSF options define exactly one explicit slot each.
    for (PieceType pt = PAWN; pt <= KING; ++pt)
    {
        if (pt == CUSTOM_PIECES_ROYAL)
            continue;
        std::string name = piece_name(pt);
        const auto& keyValue = config.find(name);
        if (keyValue != config.end() && !keyValue->second.empty())
        {
            std::stringstream definition(keyValue->second.substr(0, keyValue->second.find('#')));
            std::string token, symbol, betza, extra, reference;
            definition >> token;
            bool valid = split_piece_definition(token, symbol, betza) && valid_piece_symbol(symbol);
            if (is_custom(pt) && (piece_reference(betza, reference) || definition >> extra))
            {
                if (DoCheck)
                    std::cerr << name << " - Single-slot definition required; use piece = for references or promotions" << std::endl;
                v->remove_piece(pt);
            }
            else if (valid)
            {
                v->add_piece(pt, symbol, is_custom(pt) ? betza : "");
                definedBases |= pt;
                if (is_custom(pt))
                {
                    set_custom_piece_betza(v, pt, betza);
                    if (DoCheck && betza.empty())
                        std::cerr << name << " - Missing Betza move notation" << std::endl;
                }
                else if (pt == KING)
                {
                    v->kingType = betza.empty() ? KING : CUSTOM_PIECES_ROYAL;
                    if (!betza.empty())
                        v->customPiece[CUSTOM_PIECES_ROYAL - CUSTOM_PIECES] = betza;
                }
            }
            else
            {
                if (DoCheck && keyValue->second.at(0) != '-')
                    std::cerr << name << " - Invalid piece definition: " << keyValue->second << std::endl;
                v->remove_piece(pt);
            }
        }
        // mobility region
        std::string capitalizedPiece = name;
        capitalizedPiece[0] = toupper(capitalizedPiece[0]);
        for (Color c : {WHITE, BLACK})
        {
            std::string color = c == WHITE ? "White" : "Black";
            parse_attribute("mobilityRegion" + color + capitalizedPiece, v->mobilityRegion[c][pt]);
        }
    }
    struct PieceDefinition {
        std::string symbol, betza, promotedSymbol, promotedBetza;
        PieceType base = NO_PIECE_TYPE;
    };
    std::vector<PieceDefinition> pieces;
    for (const std::string& value : config.pieceDefinitions)
    {
        PieceDefinition piece;
        std::stringstream definition(value);
        std::string token, extra;
        bool valid = definition >> token
                  && split_piece_definition(token, piece.symbol, piece.betza)
                  && valid_piece_symbol(piece.symbol) && !piece.betza.empty();
        if (valid && definition >> token)
        {
            valid = split_piece_definition(token, piece.promotedSymbol, piece.promotedBetza)
                 && !piece.promotedSymbol.empty() && !piece.promotedBetza.empty();
            if (valid)
            {
                bool shogiStyle = piece.promotedSymbol.front() == '+';
                std::string symbol = shogiStyle ? piece.promotedSymbol.substr(1) : piece.promotedSymbol;
                valid = valid_piece_symbol(symbol)
                     && (!shogiStyle || Variant::white_symbol(symbol) == Variant::white_symbol(piece.symbol));
            }
        }
        if (valid && !(definition >> extra))
            pieces.push_back(piece);
        else if (DoCheck)
            std::cerr << "piece - Invalid definition: " << value << std::endl;
    }
    auto reference_type = [&](const std::string& reference) {
        bool ambiguous = false;
        PieceType pt = piece_type_by_name(reference);
        if (pt == NO_PIECE_TYPE)
            pt = piece_type_by_symbol(v, reference, &ambiguous);
        if (is_custom(pt) && !(v->pieceTypes & pt))
            pt = NO_PIECE_TYPE;
        if (DoCheck && pt == NO_PIECE_TYPE)
            std::cerr << "piece - " << (ambiguous ? "Ambiguous" : "Unknown")
                      << " piece reference: <" << reference << ">" << std::endl;
        return pt;
    };
    // Register every base before allocating promoted forms. Explicit slots and
    // inherited pieces are already reserved; raw Betza definitions never merge.
    for (auto& piece : pieces)
    {
        bool ambiguous = false;
        PieceType existing = piece_type_by_symbol(v, piece.symbol, &ambiguous);
        if (ambiguous || (existing != NO_PIECE_TYPE && (definedBases & existing)))
        {
            if (DoCheck)
                std::cerr << "piece - Duplicate or ambiguous base symbol: " << piece.symbol << std::endl;
            continue;
        }
        std::string reference;
        bool referenced = piece_reference(piece.betza, reference);
        PieceType base = referenced ? reference_type(reference)
                       : is_custom(existing) ? existing : next_free_custom_piece(v, config);
        if (base == NO_PIECE_TYPE)
        {
            if (DoCheck && !referenced)
                std::cerr << "piece - No free custom piece slot for base: " << piece.symbol << std::endl;
            continue;
        }
        if (definedBases & base)
        {
            if (DoCheck)
                std::cerr << "piece - Duplicate base slot: <" << piece_name(base) << ">" << std::endl;
            continue;
        }
        if (existing != NO_PIECE_TYPE && existing != base)
            v->remove_piece(existing);
        std::string betza = referenced ? (is_custom(base) ? v->customPiece[base - CUSTOM_PIECES] : "") : piece.betza;
        v->add_piece(base, piece.symbol, betza);
        if (!referenced)
            set_custom_piece_betza(v, base, betza);
        piece.base = base;
        definedBases |= base;
    }
    // Define raw promoted forms first so references can also name them.
    std::vector<PieceType> promotedTypes(pieces.size(), NO_PIECE_TYPE);
    for (size_t i = 0; i < pieces.size(); ++i)
    {
        const auto& piece = pieces[i];
        std::string reference;
        if (piece.base == NO_PIECE_TYPE || piece.promotedBetza.empty()
            || piece_reference(piece.promotedBetza, reference))
            continue;
        PieceType existing = piece_type_by_symbol(v, piece.promotedSymbol);
        PieceType target = is_custom(existing) && !(definedBases & existing)
                         ? existing : next_free_custom_piece(v, config);
        if (target == NO_PIECE_TYPE)
        {
            if (DoCheck)
                std::cerr << "piece - No free custom piece slot for promoted piece: " << piece.symbol << std::endl;
            continue;
        }
        if (existing != NO_PIECE_TYPE && existing != target)
        {
            if (DoCheck)
                std::cerr << "piece - Duplicate promoted piece symbol: " << piece.promotedSymbol << std::endl;
            continue;
        }
        v->add_piece(target, piece.promotedSymbol, piece.promotedBetza);
        set_custom_piece_betza(v, target, piece.promotedBetza);
        promotedTypes[i] = target;
        definedBases |= target;
    }
    // Resolve all references before activating implicit native targets, keeping
    // symbol resolution independent of declaration order.
    for (size_t i = 0; i < pieces.size(); ++i)
    {
        const auto& piece = pieces[i];
        std::string reference;
        if (piece.base != NO_PIECE_TYPE && piece_reference(piece.promotedBetza, reference))
            promotedTypes[i] = reference_type(reference);
    }
    for (size_t i = 0; i < pieces.size(); ++i)
        if (promotedTypes[i] != NO_PIECE_TYPE)
        {
            if (!(v->pieceTypes & promotedTypes[i]))
                v->add_piece(promotedTypes[i], pieces[i].promotedSymbol);
            v->promotedPieceType[pieces[i].base] = promotedTypes[i];
        }
    // piece values
    for (Phase phase : {MG, EG})
    {
        const std::string optionName = phase == MG ? "pieceValueMg" : "pieceValueEg";
        const auto& pv = config.find(optionName);
        if (pv != config.end())
        {
            char token;
            size_t idx = 0;
            std::stringstream ss(pv->second);
            while (!ss.eof() && ss >> token && (idx = v->pieceToChar.find(toupper(token))) != std::string::npos
                             && ss >> token && ss >> v->pieceValue[phase][idx]) {}
            if (DoCheck && idx == std::string::npos)
                std::cerr << optionName << " - Invalid piece type: " << token << std::endl;
            else if (DoCheck && !ss.eof())
                std::cerr << optionName << " - Invalid piece value for type: " << v->pieceToChar[idx] << std::endl;
        }
    }

    // Parse deprecate values for backwards compatibility
    Rank promotionRank = RANK_8;
    if (parse_attribute<false>("promotionRank", promotionRank))
    {
        for (Color c : {WHITE, BLACK})
            v->promotionRegion[c] = zone_bb(c, promotionRank, v->maxRank);
    }
    Rank doubleStepRank = RANK_2;
    Rank doubleStepRankMin = RANK_2;
    if (   parse_attribute<false>("doubleStepRank", doubleStepRank)
        || parse_attribute<false>("doubleStepRankMin", doubleStepRankMin))
    {
        for (Color c : {WHITE, BLACK})
            v->doubleStepRegion[c] =   zone_bb(c, doubleStepRankMin, v->maxRank)
                                    & ~forward_ranks_bb(c, relative_rank(c, doubleStepRank, v->maxRank));
    }
    parse_attribute<false>("whiteFlag", v->flagRegion[WHITE]);
    parse_attribute<false>("blackFlag", v->flagRegion[BLACK]);
    parse_attribute<false>("castlingRookPiece", v->castlingRookPieces[WHITE], v->pieceToChar);
    parse_attribute<false>("castlingRookPiece", v->castlingRookPieces[BLACK], v->pieceToChar);
    parse_attribute<false>("whiteDropRegion", v->dropRegion[WHITE]);
    parse_attribute<false>("blackDropRegion", v->dropRegion[BLACK]);

    bool dropOnTop = false;
    parse_attribute<false>("dropOnTop", dropOnTop);
    if (dropOnTop) v->enclosingDrop=TOP;

    // Parse aliases
    parse_attribute("pawnTypes", v->mainPromotionPawnType[WHITE], v->pieceToChar);
    parse_attribute("pawnTypes", v->mainPromotionPawnType[BLACK], v->pieceToChar);
    parse_attribute("pawnTypes", v->promotionPawnTypes[WHITE], v->pieceToChar);
    parse_attribute("pawnTypes", v->promotionPawnTypes[BLACK], v->pieceToChar);
    parse_attribute("pawnTypes", v->enPassantTypes[WHITE], v->pieceToChar);
    parse_attribute("pawnTypes", v->enPassantTypes[BLACK], v->pieceToChar);
    parse_attribute("pawnTypes", v->nMoveRuleTypes[WHITE], v->pieceToChar);
    parse_attribute("pawnTypes", v->nMoveRuleTypes[BLACK], v->pieceToChar);

    // Parse the official config options
    parse_attribute("variantTemplate", v->variantTemplate);
    parse_attribute("pieceToCharTable", v->pieceToCharTable);
    parse_attribute("pocketSize", v->pocketSize);
    parse_attribute("chess960", v->chess960);
    parse_attribute("twoBoards", v->twoBoards);
    parse_attribute("startFen", v->startFen);
    parse_attribute("shuffleSquaresFenTemplate", v->shuffleSquaresFenTemplate);
    parse_attribute("shuffleSquaresWhite", v->shuffleSquares[WHITE]);
    parse_attribute("shuffleSquaresBlack", v->shuffleSquares[BLACK]);
    const auto& shuffleMethods = config.find("shuffleSquaresMethod");
    if (shuffleMethods != config.end())
    {
        std::string white, black, extra;
        std::stringstream ss(shuffleMethods->second);
        ss >> white >> black >> extra;
        auto method = [](const std::string& s) {
            return s == "mirror"  ? SHUFFLE_MIRROR
                 : s == "rotate"  ? SHUFFLE_ROTATE
                 : s == "permute" ? SHUFFLE_PERMUTE
                 : s == "bb*rkr"  ? SHUFFLE_BB_RKR
                 : s == "bb*"     ? SHUFFLE_BB
                                    : SHUFFLE_NONE;
        };
        v->shuffleSquaresMethod[WHITE] = method(white);
        v->shuffleSquaresMethod[BLACK] = method(black);
        if (DoCheck && (white.empty() || black.empty() || !extra.empty()
            || (white != "none" && method(white) == SHUFFLE_NONE)
            || (black != "none" && method(black) == SHUFFLE_NONE)
            || white == "mirror" || white == "rotate"))
            std::cerr << "shuffleSquaresMethod - Invalid methods: " << shuffleMethods->second << std::endl;
    }
    parse_attribute("promotionRegionWhite", v->promotionRegion[WHITE]);
    parse_attribute("promotionRegionBlack", v->promotionRegion[BLACK]);
    // Take the first promotionPawnTypes as the main promotionPawnType
    parse_attribute("promotionPawnTypes", v->mainPromotionPawnType[WHITE], v->pieceToChar);
    parse_attribute("promotionPawnTypes", v->mainPromotionPawnType[BLACK], v->pieceToChar);
    parse_attribute("promotionPawnTypes", v->promotionPawnTypes[WHITE], v->pieceToChar);
    parse_attribute("promotionPawnTypes", v->promotionPawnTypes[BLACK], v->pieceToChar);
    parse_attribute("promotionPawnTypesWhite", v->mainPromotionPawnType[WHITE], v->pieceToChar);
    parse_attribute("promotionPawnTypesBlack", v->mainPromotionPawnType[BLACK], v->pieceToChar);
    parse_attribute("promotionPawnTypesWhite", v->promotionPawnTypes[WHITE], v->pieceToChar);
    parse_attribute("promotionPawnTypesBlack", v->promotionPawnTypes[BLACK], v->pieceToChar);
    parse_attribute("promotionPieceTypes", v->promotionPieceTypes[WHITE], v->pieceToChar);
    parse_attribute("promotionPieceTypes", v->promotionPieceTypes[BLACK], v->pieceToChar);
    parse_attribute("promotionPieceTypesWhite", v->promotionPieceTypes[WHITE], v->pieceToChar);
    parse_attribute("promotionPieceTypesBlack", v->promotionPieceTypes[BLACK], v->pieceToChar);
    parse_attribute("sittuyinPromotion", v->sittuyinPromotion);
    // promotion limit
    const auto& it_prom_limit = config.find("promotionLimit");
    if (it_prom_limit != config.end())
    {
        char token;
        size_t idx = 0;
        std::stringstream ss(it_prom_limit->second);
        while (!ss.eof() && ss >> token && (idx = v->pieceToChar.find(toupper(token))) != std::string::npos
                         && ss >> token && ss >> v->promotionLimit[idx]) {}
        if (DoCheck && idx == std::string::npos)
            std::cerr << "promotionLimit - Invalid piece type: " << token << std::endl;
        else if (DoCheck && !ss.eof())
            std::cerr << "promotionLimit - Invalid piece count for type: " << v->pieceToChar[idx] << std::endl;
    }
    // promoted piece types
    const auto& it_prom_pt = config.find("promotedPieceType");
    if (it_prom_pt != config.end())
    {
        std::string token;
        PieceType pt = NO_PIECE_TYPE, promotedPt = NO_PIECE_TYPE;
        std::stringstream ss(it_prom_pt->second);
        while (ss >> token)
        {
            std::string symbol, promotedSymbol;
            if (   split_piece_definition(token, symbol, promotedSymbol)
                && (pt = piece_type_by_symbol(v, symbol)) != NO_PIECE_TYPE
                && (promotedSymbol == "-" || (promotedPt = piece_type_by_symbol(v, promotedSymbol)) != NO_PIECE_TYPE))
                v->promotedPieceType[pt] = promotedSymbol == "-" ? NO_PIECE_TYPE : promotedPt;
            else if (DoCheck)
                std::cerr << "promotedPieceType - Invalid piece type: " << token << std::endl;
        }
    }
    parse_attribute("piecePromotionOnCapture", v->piecePromotionOnCapture);
    parse_attribute("mandatoryPawnPromotion", v->mandatoryPawnPromotion);
    parse_attribute("mandatoryPiecePromotion", v->mandatoryPiecePromotion);
    parse_attribute("pieceDemotion", v->pieceDemotion);
    // Per-piece settings use explicit references, resolved after registration.
    // Keep colour-wide defaults separate from piece-specific overrides.
    auto promotion_options = [&](const std::string& prefix, auto apply) {
        auto global = config.find(prefix);
        if (global != config.end())
            apply(NO_PIECE_TYPE, global->first, global->second);
        PieceSet specified = NO_PIECE_SET;
        for (const auto& entry : config)
        {
            std::string reference;
            if (entry.first.find(prefix) != 0
                || !piece_reference(entry.first.substr(prefix.size()), reference))
                continue;
            config.find(entry.first); // Mark a recognised option as consumed.
            bool ambiguous = false;
            PieceType pt = piece_type_by_name(reference);
            if (pt == NO_PIECE_TYPE)
                pt = piece_type_by_symbol(v, reference, &ambiguous);
            if (pt == NO_PIECE_TYPE)
            {
                if (DoCheck)
                    std::cerr << entry.first << " - " << (ambiguous ? "Ambiguous" : "Unknown")
                              << " piece reference: <" << reference << ">" << std::endl;
            }
            else if (specified & pt)
            {
                if (DoCheck)
                    std::cerr << entry.first << " - Duplicate piece override: <" << reference << ">" << std::endl;
            }
            else
            {
                specified |= pt;
                apply(pt, entry.first, entry.second);
            }
        }
    };
    auto policy = [&](int colour, PieceType pt, const std::string& key, const std::string& value) {
        PromotionPolicySetting parsed[2] = {};
        if (parse_promotion_policy(value, parsed))
        {
            for (int section : {0, 1})
                if (parsed[section].specified)
                    v->promotionPolicies[colour][pt][section] = parsed[section];
        }
        else
            std::cerr << key << " - Invalid promotion policy: " << value << std::endl;
    };
    const auto globalPolicy = config.find("promotionPolicy");
    if (globalPolicy != config.end())
        policy(COLOR_NB, NO_PIECE_TYPE, globalPolicy->first, globalPolicy->second);
    for (Color colour : {WHITE, BLACK})
    {
        std::string color = colour == WHITE ? "White" : "Black";
        for (int section : {0, 1})
            promotion_options(std::string("promotionRegion") + (section ? "Mandatory" : "Optional") + color,
                [&](PieceType pt, const std::string& key, const std::string& value) {
                    Bitboard region;
                    if (set(value, region))
                    {
                        auto& settings = section ? v->mandatoryPromotionRegions : v->optionalPromotionRegions;
                        settings[colour][pt] = {region, true};
                    }
                    else
                        std::cerr << key << " - Invalid promotion region: " << value << std::endl;
                });
        promotion_options("promotionPolicy" + color,
            [&](PieceType pt, const std::string& key, const std::string& value) {
                policy(colour, pt, key, value);
            });
    }

    auto rangeJumpOption = config.find("rangeJumpPieces");
    if (rangeJumpOption != config.end())
    {
        std::string value = trim(rangeJumpOption->second);
        if (value == "-")
            for (auto& spec : v->rangeJump) spec = {};
        else
        {
            PieceSet specified = NO_PIECE_SET;
            size_t cursor = 0;
            bool valid = !value.empty();
            while (valid && cursor < value.size())
            {
                size_t first = value.find(':', cursor), second = first == std::string::npos ? first : value.find(':', first + 1);
                size_t open = second == std::string::npos ? second : value.find_first_not_of(" \t", second + 1);
                size_t close = open == std::string::npos ? open : value.find('}', open + 1);
                if (first == std::string::npos || second == std::string::npos || open == std::string::npos
                    || value[open] != '{' || close == std::string::npos
                    || (close + 1 < value.size() && !std::isspace(static_cast<unsigned char>(value[close + 1]))))
                { valid = false; break; }
                PieceType pt = piece_type_by_symbol(v, trim(value.substr(cursor, first - cursor)));
                RangeJumpSpec spec;
                std::string movement = trim(value.substr(first + 1, second - first - 1));
                if (!movement.empty() && (movement.front() == 'm' || movement.front() == 'c'))
                {
                    spec.quiet = movement.front() == 'm';
                    spec.capture = movement.front() == 'c';
                    movement.erase(0, 1);
                }
                valid = pt != NO_PIECE_TYPE && !(specified & pt)
                     && range_jump_directions(movement, spec.directions)
                     && parse_range_jump_blockers(v, value.substr(open, close - open + 1), spec.friendBlockers, spec.enemyBlockers);
                if (valid)
                {
                    specified |= pt;
                    v->rangeJump[pt] = spec;
                    cursor = value.find_first_not_of(" \t", close + 1);
                    if (cursor == std::string::npos) break;
                }
            }
            if (!valid)
            {
                v->rangeJumpConfigurationValid = false;
                std::cerr << "rangeJumpPieces - Expected unique piece:[m|c]ray-directions:{blocker-types} entries: " << value << std::endl;
            }
        }
    }

    for (bool landing : {false, true})
    {
        const std::string key = landing ? "rangeJumpProhibitedCaptures" : "rangeJumpCapturePolicy";
        const auto option = config.find(key);
        if (option == config.end()) continue;
        if (v->rangeJumpCaptureRules.empty()) v->rangeJumpCaptureRules.resize(PIECE_TYPE_NB);
        std::string value = trim(option->second);
        if (value == "-")
        {
            for (auto& rule : v->rangeJumpCaptureRules)
                if (landing) rule.prohibitedLanding = NO_PIECE_SET;
                else rule.policy = RANGE_CAPTURE_NONE;
            continue;
        }
        PieceSet specified = NO_PIECE_SET;
        size_t cursor = 0;
        bool valid = !value.empty();
        while (valid && cursor < value.size())
        {
            size_t colon = value.find(':', cursor);
            if (colon == std::string::npos) { valid = false; break; }
            PieceType pt = piece_type_by_symbol(v, trim(value.substr(cursor, colon - cursor)));
            size_t begin = value.find_first_not_of(" \t", colon + 1), end;
            if (begin == std::string::npos) { valid = false; break; }
            if (landing)
            {
                end = value.find('}', begin);
                if (value[begin] != '{' || end == std::string::npos) { valid = false; break; }
                ++end;
            }
            else
            {
                end = value.find_first_of(" \t", begin);
                if (end == std::string::npos) end = value.size();
            }
            valid = pt != NO_PIECE_TYPE && !(specified & pt)
                 && (end == value.size() || std::isspace(static_cast<unsigned char>(value[end])));
            if (!valid) break;
            std::string contents = value.substr(begin, end - begin);
            auto& rule = v->rangeJumpCaptureRules[pt];
            if (landing) valid = parse_extinction_piece_set(v, contents, rule.prohibitedLanding);
            else if (contents == "none") rule.policy = RANGE_CAPTURE_NONE;
            else if (contents == "enemy") rule.policy = RANGE_CAPTURE_ENEMY;
            else if (contents == "friend") rule.policy = RANGE_CAPTURE_FRIEND;
            else if (contents == "all") rule.policy = RANGE_CAPTURE_ALL;
            else valid = false;
            specified |= pt;
            cursor = value.find_first_not_of(" \t", end);
            if (cursor == std::string::npos) break;
        }
        if (!valid)
        {
            v->rangeJumpConfigurationValid = false;
            std::cerr << key << " - Expected unique piece:"
                      << (landing ? "{target-types}" : "none|enemy|friend|all") << " entries: " << value << std::endl;
        }
    }

    const auto transformations = config.find("transformOnCapturePieces");
    if (transformations != config.end())
    {
        std::array<PieceType, PIECE_TYPE_CAPACITY> parsed = {};
        std::string value = trim(transformations->second);
        bool valid = value == "-";
        if (value.size() >= 2 && value.front() == '{' && value.back() == '}')
        {
            value = trim(value.substr(1, value.size() - 2));
            valid = value.empty() || value.back() != ',';
            std::stringstream entries(value);
            std::string entry;
            while (valid && std::getline(entries, entry, ','))
            {
                size_t colon = entry.find(':');
                std::string victimSymbol = trim(entry.substr(0, colon));
                std::string targetSymbol = colon == std::string::npos ? victimSymbol : trim(entry.substr(colon + 1));
                bool ambiguousVictim = false, ambiguousTarget = false;
                PieceType victim = piece_type_by_symbol(v, victimSymbol, &ambiguousVictim);
                PieceType target = piece_type_by_symbol(v, targetSymbol, &ambiguousTarget);
                valid = !victimSymbol.empty() && !targetSymbol.empty() && !ambiguousVictim && !ambiguousTarget
                     && victim != NO_PIECE_TYPE && target != NO_PIECE_TYPE
                     && target != KING && !parsed[victim];
                if (valid) parsed[victim] = target;
            }
        }
        if (valid)
            std::copy(parsed.begin(), parsed.end(), v->contagiousCaptureType);
        else
        {
            v->contagiousConfigurationValid = false;
            std::cerr << "transformOnCapturePieces - Expected unique defined victims in {piece,piece:target}; targets must not be the native checkmate King: "
                      << transformations->second << std::endl;
        }
    }
    const auto selection = config.find("transformOnCapturePolicy");
    if (selection != config.end())
    {
        std::string value = trim(selection->second);
        if (value == "first") v->contagiousCapturePolicy = CONTAGIOUS_FIRST;
        else if (value == "last") v->contagiousCapturePolicy = CONTAGIOUS_LAST;
        else if (value == "choose") v->contagiousCapturePolicy = CONTAGIOUS_CHOOSE;
        else
        {
            v->contagiousConfigurationValid = false;
            std::cerr << "transformOnCapturePolicy - Expected first, last or choose: " << value << std::endl;
        }
    }

    const std::pair<const char*, PieceSet*> arrivalOptions[] = {
        {"transformOnCaptureImmunePieces", &v->contagiousImmunePieces},
        {"burnActivePieceTypes", &v->burnActivePieceTypes},
        {"burnPassivePieceTypes", &v->burnPassivePieceTypes},
        {"freezeEffectPieces", &v->freezeEffectPieces},
        {"freezeImmunePieces", &v->freezeImmunePieces},
        {"burnImmunePieces", &v->burnImmunePieces},
        {"burnOnPromotePieces", &v->burnOnPromotePieces},
        {"missileEffectPieces", &v->missileEffectPieces},
        {"taikyokuFreeEagleMultiCapturePieces", &v->taikyokuFreeEagleMultiCapturePieces},
        {"tenjikuTripleStepPieceTypes", &v->tenjikuTripleStepPieceTypes}
    };
    for (const auto& setting : arrivalOptions)
    {
        auto option = config.find(setting.first);
        if (option != config.end())
        {
            PieceSet parsed;
            if (parse_extinction_piece_set(v, option->second, parsed))
                *setting.second = (parsed & ALL_PIECES) ? v->pieceTypes : parsed;
            else
            {
                if (std::string(setting.first) == "transformOnCaptureImmunePieces") v->contagiousConfigurationValid = false;
                if (std::string(setting.first) == "missileEffectPieces") v->rangeJumpConfigurationValid = false;
                if (std::string(setting.first) == "taikyokuFreeEagleMultiCapturePieces") v->freeEagleConfigurationValid = false;
                std::cerr << setting.first << " - Invalid piece set: " << option->second << std::endl;
            }
        }
    }

    const auto& it_double_pieces = config.find("doubleMovePieces");
    if (it_double_pieces != config.end())
    {
        std::string token;
        std::stringstream ss(it_double_pieces->second);
        while (ss >> token)
        {
            std::string symbol, specString;
            DoubleMoveSpec spec;
            PieceType pt = NO_PIECE_TYPE;
            if (   split_piece_definition(token, symbol, specString)
                && (pt = piece_type_by_symbol(v, symbol)) != NO_PIECE_TYPE
                && parse_double_move_spec(v, specString, spec))
                v->doubleMoveSpecs[pt].push_back(spec);
            else if (DoCheck)
                std::cerr << "doubleMovePieces - Invalid piece/spec: " << token << std::endl;
        }
    }
    const auto& it_hook_pieces = config.find("hookMovePieces");
    if (it_hook_pieces != config.end())
    {
        std::string token;
        std::stringstream ss(it_hook_pieces->second);
        while (ss >> token)
        {
            std::string symbol, specString;
            HookMoveSpec spec;
            PieceType pt = NO_PIECE_TYPE;
            if (   split_piece_definition(token, symbol, specString)
                && (pt = piece_type_by_symbol(v, symbol)) != NO_PIECE_TYPE
                && parse_hook_move_spec(specString, spec))
                v->hookMoveSpecs[pt].push_back(spec);
            else if (DoCheck)
                std::cerr << "hookMovePieces - Invalid piece/spec: " << token << std::endl;
        }
    }
    const auto& it_lion_pieces = config.find("lionMovePieces");
    if (it_lion_pieces != config.end())
    {
        const std::string& value = it_lion_pieces->second;
        PieceSet specified = NO_PIECE_SET;
        size_t cursor = 0;
        bool valid = true;
        while ((cursor = value.find_first_not_of(" \t", cursor)) != std::string::npos)
        {
            size_t open = value.find('(', cursor), close = value.find(')', cursor);
            if (open == std::string::npos || close == std::string::npos || close < open)
            { valid = false; break; }
            PieceType pt = piece_type_by_symbol(v, trim(value.substr(cursor, open - cursor)));
            uint64_t masks[MOVE_MODALITY_NB] = {};
            bool modes[MOVE_MODALITY_NB] = {};
            std::string body = trim(value.substr(open + 1, close - open - 1));
            if (pt == NO_PIECE_TYPE || (specified & pt) || body.empty())
            { valid = false; break; }
            if (body.find(':') == std::string::npos)
            {
                valid = parse_lion_move_mask(body, masks[MODALITY_QUIET]);
                masks[MODALITY_CAPTURE] = masks[MODALITY_QUIET];
            }
            else
            {
                size_t start = 0;
                do
                {
                    size_t comma = body.find(',', start);
                    std::string part = trim(body.substr(start, comma == std::string::npos ? comma : comma - start));
                    size_t colon = part.find(':');
                    std::string name = trim(part.substr(0, colon));
                    if (colon == std::string::npos || (name != "m" && name != "c"))
                    { valid = false; break; }
                    MoveModality mode = name == "m" ? MODALITY_QUIET : MODALITY_CAPTURE;
                    if (modes[mode] || !parse_lion_move_mask(trim(part.substr(colon + 1)), masks[mode]))
                    { valid = false; break; }
                    modes[mode] = true;
                    if (comma == std::string::npos) break;
                    start = comma + 1;
                } while (true);
            }
            if (!valid) break;
            specified |= pt;
            for (MoveModality mode : {MODALITY_QUIET, MODALITY_CAPTURE}) v->lionMoveMask[mode][pt] = masks[mode];
            v->lionMoveSpecified[pt] = true;
            cursor = close + 1;
            if (cursor < value.size() && !std::isspace(static_cast<unsigned char>(value[cursor])))
            { valid = false; break; }
        }
        if (!valid)
        {
            v->lionConfigurationValid = false;
            std::cerr << "lionMovePieces - Expected unique piece(mask) or piece(m:mask,c:mask) entries: " << value << std::endl;
        }
    }
    const auto dog = config.find("lionDogMovePieces");
    if (dog != config.end())
    {
        std::stringstream ss(dog->second);
        std::string token;
        while (ss >> token)
        {
            std::string symbol, bits;
            PieceType pt = NO_PIECE_TYPE;
            if (split_piece_definition(token, symbol, bits)
                && (pt = piece_type_by_symbol(v, symbol)) != NO_PIECE_TYPE
                && bits.size() == 12
                && std::all_of(bits.begin(), bits.end(), [](unsigned char c) { return std::isxdigit(c); }))
            {
                v->lionDogMoveMask[pt] = std::stoull(bits, nullptr, 16);
                v->lionDogMoveSpecified[pt] = true;
            }
            else
            {
                v->lionDogConfigurationValid = false;
                std::cerr << "lionDogMovePieces - Invalid piece/mask: " << token << std::endl;
            }
        }
    }
    auto parse_prohibited_captures = [&](const std::string& key, Color c) {
        const auto& it = config.find(key);
        if (it == config.end())
            return;

        std::string token;
        std::stringstream ss(it->second);
        while (ss >> token)
        {
            std::string attackerSymbol, victimSymbols;
            PieceType attacker = NO_PIECE_TYPE;
            PieceSet victims = NO_PIECE_SET;
            if (   split_piece_definition(token, attackerSymbol, victimSymbols)
                && (attacker = piece_type_by_symbol(v, attackerSymbol)) != NO_PIECE_TYPE
                && parse_piece_symbol_list(v, victimSymbols, victims))
                v->prohibitedCaptures[c][attacker] |= victims;
            else if (DoCheck)
                std::cerr << key << " - Invalid prohibited capture value: " << token << std::endl;
        }
    };
    parse_prohibited_captures("prohibitedCaptures", WHITE);
    parse_prohibited_captures("prohibitedCaptures", BLACK);
    parse_prohibited_captures("prohibitedCapturesWhite", WHITE);
    parse_prohibited_captures("prohibitedCapturesBlack", BLACK);
    const auto& it_trading_rules = config.find("tradingRule");
    if (it_trading_rules != config.end())
    {
        const std::string& value = it_trading_rules->second;
        size_t pos = 0;
        bool valid = true;
        bool found = false;
        while (pos < value.size())
        {
            while (pos < value.size() && std::isspace(static_cast<unsigned char>(value[pos])))
                ++pos;
            if (pos == value.size())
                break;

            size_t colon = value.find(':', pos);
            size_t open = colon == std::string::npos ? std::string::npos : value.find('[', colon + 1);
            if (colon == std::string::npos || open == std::string::npos
                || !trim(value.substr(colon + 1, open - colon - 1)).empty())
            {
                valid = false;
                break;
            }

            int depth = 1;
            size_t close = open + 1;
            for (; close < value.size() && depth; ++close)
            {
                if (value[close] == '[')
                    ++depth;
                else if (value[close] == ']')
                    --depth;
            }
            if (depth)
            {
                valid = false;
                break;
            }
            --close;

            std::string attackerSymbol = trim(value.substr(pos, colon - pos));
            PieceType attacker = piece_type_by_symbol(v, attackerSymbol);
            std::vector<std::string> fields;
            if (   attacker == NO_PIECE_TYPE
                || !split_trading_fields(value.substr(open + 1, close - open - 1), fields)
                || fields.size() < 2 || fields.size() > 3)
            {
                valid = false;
                break;
            }

            TradingRule rule;
            if (   !parse_trading_restriction(fields[0], rule.category, rule.restriction)
                || !parse_braced_piece_set(v, fields[1], rule.targets)
                || (fields.size() == 3 && !parse_braced_piece_set(v, fields[2], rule.restrictors))
                || (rule.restrictors
                    && rule.category != TRADING_ADJACENT_2_CAPTURE
                    && rule.category != TRADING_DISTANT_2_CAPTURE))
            {
                valid = false;
                break;
            }

            uint16_t& rowIndex = v->tradingRuleRowIndex[attacker];
            if (!rowIndex)
            {
                v->tradingRuleRows.emplace_back();
                rowIndex = uint16_t(v->tradingRuleRows.size());
            }
            TradingRuleRow& row = v->tradingRuleRows[rowIndex - 1];

            bool conflict = false;
            for (const TradingRule& existing : row.rules)
            {
                bool categoriesOverlap = existing.category == rule.category
                                      || existing.category == TRADING_ANY
                                      || rule.category == TRADING_ANY;
                bool targetsOverlap = bool(existing.targets & rule.targets);
                bool restrictorsOverlap = !existing.restrictors || !rule.restrictors
                                        || (existing.restrictors & rule.restrictors);
                bool sameScope = existing.category == rule.category
                              && existing.targets == rule.targets
                              && existing.restrictors == rule.restrictors;
                if (sameScope && existing.restriction == rule.restriction)
                {
                    conflict = true;
                    break;
                }

                bool scopeSetsMatch = existing.targets == rule.targets
                                   && existing.restrictors == rule.restrictors;
                if (categoriesOverlap && targetsOverlap && restrictorsOverlap && !scopeSetsMatch)
                {
                    conflict = true;
                    break;
                }

                bool existingSubsumes = existing.targets == rule.targets
                                     && existing.restrictors == rule.restrictors
                                     && (existing.category == TRADING_ANY || existing.category == rule.category)
                                     && (existing.restriction == TRADING_ALWAYS
                                         || existing.restriction == rule.restriction);
                bool ruleSubsumes = existing.targets == rule.targets
                                 && existing.restrictors == rule.restrictors
                                 && (rule.category == TRADING_ANY || rule.category == existing.category)
                                 && (rule.restriction == TRADING_ALWAYS
                                     || rule.restriction == existing.restriction);
                if (DoCheck && (existingSubsumes || ruleSubsumes))
                    std::cerr << "tradingRule - Warning: subsumed clause for attacker: " << attackerSymbol << std::endl;
            }
            if (conflict)
            {
                valid = false;
                break;
            }

            row.rules.push_back(rule);
            if (rule.category == TRADING_ANY && rule.restriction == TRADING_ALWAYS)
            {
                v->prohibitedCaptures[WHITE][attacker] |= rule.targets;
                v->prohibitedCaptures[BLACK][attacker] |= rule.targets;
            }
            v->hasTradingRules = true;
            found = true;
            pos = close + 1;
        }
        if (DoCheck && (!valid || !found))
            std::cerr << "tradingRule - Invalid or conflicting rule: " << value << std::endl;
    }
    const auto& it_trading_exceptions = config.find("tradingRuleMultiCaptureExceptions");
    if (DoCheck && it_trading_exceptions != config.end())
        std::cerr << "tradingRuleMultiCaptureExceptions - Unsupported; use tradingRule restrictors" << std::endl;
    parse_attribute("tradingRuleJcsaConnector", v->tradingRuleJcsaConnector);
    const auto& it_trading_counterstrike = config.find("tradingRuleCounterstrike");
    if (it_trading_counterstrike != config.end())
    {
        PieceSet targets = NO_PIECE_SET;
        if (parse_braced_piece_set(v, it_trading_counterstrike->second, targets))
        {
            v->hasTradingCounterstrike = true;
            v->hasTradingRules = true;
            v->tradingCounterstrikeTargets = targets;
        }
        else if (DoCheck)
            std::cerr << "tradingRuleCounterstrike - Invalid target set: "
                      << it_trading_counterstrike->second << std::endl;
    }
    const auto& it_trading_allow_checkers = config.find("tradingRuleAllowCheckers");
    if (it_trading_allow_checkers != config.end())
    {
        PieceSet targets = NO_PIECE_SET;
        if (parse_braced_piece_set(v, it_trading_allow_checkers->second, targets))
            v->tradingRuleAllowCheckers = targets;
        else if (DoCheck)
            std::cerr << "tradingRuleAllowCheckers - Invalid target set: "
                      << it_trading_allow_checkers->second << std::endl;
    }
    parse_attribute("blastOnCapture", v->blastOnCapture);
    parse_attribute("blastImmuneTypes", v->blastImmuneTypes, v->pieceToChar);
    parse_attribute("mutuallyImmuneTypes", v->mutuallyImmuneTypes, v->pieceToChar);
    parse_attribute("petrifyOnCaptureTypes", v->petrifyOnCaptureTypes, v->pieceToChar);
    parse_attribute("petrifyBlastPieces", v->petrifyBlastPieces);
    parse_attribute("doubleStep", v->doubleStep);
    parse_attribute("doubleStepRegionWhite", v->doubleStepRegion[WHITE]);
    parse_attribute("doubleStepRegionBlack", v->doubleStepRegion[BLACK]);
    parse_attribute("tripleStepRegionWhite", v->tripleStepRegion[WHITE]);
    parse_attribute("tripleStepRegionBlack", v->tripleStepRegion[BLACK]);
    parse_attribute("enPassantRegion", v->enPassantRegion[WHITE]);
    parse_attribute("enPassantRegion", v->enPassantRegion[BLACK]);
    parse_attribute("enPassantRegionWhite", v->enPassantRegion[WHITE]);
    parse_attribute("enPassantRegionBlack", v->enPassantRegion[BLACK]);
    parse_attribute("enPassantTypes", v->enPassantTypes[WHITE], v->pieceToChar);
    parse_attribute("enPassantTypes", v->enPassantTypes[BLACK], v->pieceToChar);
    parse_attribute("enPassantTypesWhite", v->enPassantTypes[WHITE], v->pieceToChar);
    parse_attribute("enPassantTypesBlack", v->enPassantTypes[BLACK], v->pieceToChar);
    parse_attribute("castling", v->castling);
    parse_attribute("castlingDroppedPiece", v->castlingDroppedPiece);
    parse_attribute("castlingKingsideFile", v->castlingKingsideFile);
    parse_attribute("castlingQueensideFile", v->castlingQueensideFile);
    parse_attribute("castlingRank", v->castlingRank);
    parse_attribute("castlingKingFile", v->castlingKingFile);
    parse_attribute("castlingKingPiece", v->castlingKingPiece[WHITE], v->pieceToChar);
    parse_attribute("castlingKingPiece", v->castlingKingPiece[BLACK], v->pieceToChar);
    parse_attribute("castlingKingPieceWhite", v->castlingKingPiece[WHITE], v->pieceToChar);
    parse_attribute("castlingKingPieceBlack", v->castlingKingPiece[BLACK], v->pieceToChar);
    parse_attribute("castlingRookKingsideFile", v->castlingRookKingsideFile);
    parse_attribute("castlingRookQueensideFile", v->castlingRookQueensideFile);
    parse_attribute("castlingRookPieces", v->castlingRookPieces[WHITE], v->pieceToChar);
    parse_attribute("castlingRookPieces", v->castlingRookPieces[BLACK], v->pieceToChar);
    parse_attribute("castlingRookPiecesWhite", v->castlingRookPieces[WHITE], v->pieceToChar);
    parse_attribute("castlingRookPiecesBlack", v->castlingRookPieces[BLACK], v->pieceToChar);
    parse_attribute("oppositeCastling", v->oppositeCastling);
    parse_attribute("checking", v->checking);
    parse_attribute("dropChecks", v->dropChecks);
    parse_attribute("mustCapture", v->mustCapture);
    parse_attribute("mustDrop", v->mustDrop);
    parse_attribute("mustDropType", v->mustDropType, v->pieceToChar);
    parse_attribute("pieceDrops", v->pieceDrops);
    parse_attribute("dropLoop", v->dropLoop);
    parse_attribute("capturesToHand", v->capturesToHand);
    parse_attribute("firstRankPawnDrops", v->firstRankPawnDrops);
    parse_attribute("promotionZonePawnDrops", v->promotionZonePawnDrops);
    parse_attribute("enclosingDrop", v->enclosingDrop);
    parse_attribute("enclosingDropStart", v->enclosingDropStart);
    parse_attribute("dropRegionWhite", v->dropRegion[WHITE]);
    parse_attribute("dropRegionBlack", v->dropRegion[BLACK]);
    for (Color c : {WHITE, BLACK})
        for (PieceType pt = PAWN; pt < PIECE_TYPE_NB; ++pt)
        {
            std::string name = piece_name(pt);
            name[0] = toupper(name[0]);
            Bitboard region;
            if (parse_attribute(std::string("dropRegion") + (c == WHITE ? "White" : "Black") + name, region))
                v->dropRegionOverrides[c][pt] = {region, true};
        }
    parse_attribute("sittuyinRookDrop", v->sittuyinRookDrop);
    parse_attribute("dropOppositeColoredBishop", v->dropOppositeColoredBishop);
    parse_attribute("dropPromoted", v->dropPromoted);
    parse_attribute("dropNoDoubled", v->dropNoDoubled, v->pieceToChar);
    parse_attribute("dropNoDoubledCount", v->dropNoDoubledCount);
    parse_attribute("immobilityIllegal", v->immobilityIllegal);
    parse_attribute("gating", v->gating);
    parse_attribute("wallingRule", v->wallingRule);
    parse_attribute("wallingRegionWhite", v->wallingRegion[WHITE]);
    parse_attribute("wallingRegionBlack", v->wallingRegion[BLACK]);
    parse_attribute("wallingRegion", v->wallingRegion[WHITE]);
    parse_attribute("wallingRegion", v->wallingRegion[BLACK]);
    parse_attribute("wallOrMove", v->wallOrMove);
    parse_attribute("seirawanGating", v->seirawanGating);
    parse_attribute("cambodianMoves", v->cambodianMoves);
    parse_attribute("diagonalLines", v->diagonalLines);
    parse_attribute("pass", v->pass[WHITE]);
    parse_attribute("pass", v->pass[BLACK]);
    parse_attribute("passWhite", v->pass[WHITE]);
    parse_attribute("passBlack", v->pass[BLACK]);
    parse_attribute("passOnStalemate", v->passOnStalemate[WHITE]);
    parse_attribute("passOnStalemate", v->passOnStalemate[BLACK]);
    parse_attribute("passOnStalemateWhite", v->passOnStalemate[WHITE]);
    parse_attribute("passOnStalemateBlack", v->passOnStalemate[BLACK]);
    parse_attribute("makpongRule", v->makpongRule);
    parse_attribute("flyingGeneral", v->flyingGeneral);
    parse_attribute("soldierPromotionRank", v->soldierPromotionRank);
    parse_attribute("flipEnclosedPieces", v->flipEnclosedPieces);
    // game end
    // The orthodox rule is specific to the built-in games, including Chess960.
    v->orthodoxInsufficientMaterial = false;
    if (const auto it = config.find("insufficientMaterialCombos");
        it != config.end() && !parse_insufficient_material_combos(v, it->second))
    {
        std::cerr << "insufficientMaterialCombos - Expected braced, comma-separated coloured piece symbols: "
                  << it->second << std::endl;
        delete v;
        return nullptr;
    }
    if (config.find("gamePlyLimitRule") != config.end()
        && !parse_attribute("gamePlyLimitRule", v->gamePlyLimitRule))
        v->gamePlyLimitRule = -1;
    parse_attribute("gamePlyLimitValue", v->gamePlyLimitValue);
    parse_attribute("nMoveRuleTypes", v->nMoveRuleTypes[WHITE], v->pieceToChar);
    parse_attribute("nMoveRuleTypes", v->nMoveRuleTypes[BLACK], v->pieceToChar);
    parse_attribute("nMoveRuleTypesWhite", v->nMoveRuleTypes[WHITE], v->pieceToChar);
    parse_attribute("nMoveRuleTypesBlack", v->nMoveRuleTypes[BLACK], v->pieceToChar);
    parse_attribute("nMoveRule", v->nMoveRule);
    parse_attribute("nFoldRule", v->nFoldRule);
    if (int threshold; parse_attribute("nMoveRuleMandatory", threshold))
        v->nMoveRuleMandatory = threshold;
    if (int threshold; parse_attribute("nFoldRuleMandatory", threshold))
        v->nFoldRuleMandatory = threshold;
    parse_attribute("nFoldValue", v->nFoldValue);
    parse_attribute("nFoldValueAbsolute", v->nFoldValueAbsolute);
    parse_attribute("perpetualCheckIllegal", v->perpetualCheckIllegal);
    parse_attribute("moveRepetitionIllegal", v->moveRepetitionIllegal);
    parse_attribute("chasingRule", v->chasingRule);
    parse_attribute("stalemateValue", v->stalemateValue);
    parse_attribute("stalematePieceCount", v->stalematePieceCount);
    parse_attribute("checkmateValue", v->checkmateValue);
    parse_attribute("shogiPawnDropMateIllegal", v->shogiPawnDropMateIllegal);
    parse_attribute("shatarMateRule", v->shatarMateRule);
    parse_attribute("bikjangRule", v->bikjangRule);
    parse_attribute("extinctionValue", v->extinctionValue);
    parse_attribute("extinctionClaim", v->extinctionClaim);
    parse_attribute("extinctionPseudoRoyal", v->extinctionPseudoRoyal);
    parse_attribute("dupleCheck", v->dupleCheck);
    // extinction piece types
    const auto extinctionTypes = config.find("extinctionPieceTypes");
    if (extinctionTypes != config.end())
    {
        PieceSet parsed;
        if (parse_extinction_piece_set(v, extinctionTypes->second, parsed))
            v->extinctionPieceTypes = parsed;
        else if (DoCheck)
            std::cerr << "extinctionPieceTypes - Invalid piece set: " << extinctionTypes->second << std::endl;
    }
    const auto extinctionCondition = config.find("extinctionCondition");
    if (extinctionCondition != config.end())
    {
        ExtinctionCondition parsed;
        PieceSet parsedPieces;
        if (parse_extinction_condition(v, extinctionCondition->second, parsed, parsedPieces))
        {
            v->extinctionCondition = parsed;
            v->extinctionConditionPieceTypes = parsedPieces;
        }
        else if (DoCheck)
            std::cerr << "extinctionCondition - Invalid condition: " << extinctionCondition->second << std::endl;
    }
    parse_attribute("extinctionPieceCount", v->extinctionPieceCount);
    parse_attribute("extinctionOpponentPieceCount", v->extinctionOpponentPieceCount);
    parse_attribute("baringRule", v->baringRule);
    const auto baringValue = config.find("baringValue");
    if (baringValue != config.end())
    {
        Value parsed;
        if (set(baringValue->second, parsed) && parsed != VALUE_NONE)
            v->baringValue = parsed;
        else if (DoCheck)
            std::cerr << "baringValue - Expected win, loss, or draw: " << baringValue->second << std::endl;
    }
    const auto baringTypes = config.find("baringRuleRoyalTypes");
    if (baringTypes != config.end())
    {
        PieceSet parsed;
        if (trim(baringTypes->second) == "auto")
            v->baringRuleRoyalTypesAuto = true;
        else if (   parse_extinction_piece_set(v, baringTypes->second, parsed)
                 && parsed && !(parsed & ALL_PIECES))
        {
            v->baringRuleRoyalTypesAuto = false;
            v->baringRuleRoyalTypes = parsed;
        }
        else if (DoCheck)
            std::cerr << "baringRuleRoyalTypes - Expected auto or a nonempty piece set: "
                      << baringTypes->second << std::endl;
    }
    v->resolve_baring_royal_types();
    if (DoCheck && v->baringRule && !v->baringRoyalTypes)
        std::cerr << "baringRuleRoyalTypes - Cannot determine royal types; specify an explicit piece set." << std::endl;
    parse_attribute("flagPiece", v->flagPiece[WHITE], v->pieceToChar);
    parse_attribute("flagPiece", v->flagPiece[BLACK], v->pieceToChar);
    parse_attribute("flagPieceWhite", v->flagPiece[WHITE], v->pieceToChar);
    parse_attribute("flagPieceBlack", v->flagPiece[BLACK], v->pieceToChar);
    parse_attribute("flagRegion", v->flagRegion[WHITE]);
    parse_attribute("flagRegion", v->flagRegion[BLACK]);
    parse_attribute("flagRegionWhite", v->flagRegion[WHITE]);
    parse_attribute("flagRegionBlack", v->flagRegion[BLACK]);
    parse_attribute("flagPieceCount", v->flagPieceCount);
    parse_attribute("flagPieceBlockedWin", v->flagPieceBlockedWin);
    parse_attribute("flagMove", v->flagMove);
    parse_attribute("flagPieceSafe", v->flagPieceSafe);
    parse_attribute("checkCounting", v->checkCounting);
    parse_attribute("connectN", v->connectN);
    parse_attribute("connectPieceTypes", v->connectPieceTypes, v->pieceToChar);
    parse_attribute("connectHorizontal", v->connectHorizontal);
    parse_attribute("connectVertical", v->connectVertical);
    parse_attribute("connectDiagonal", v->connectDiagonal);
    parse_attribute("connectRegion1White", v->connectRegion1[WHITE]);
    parse_attribute("connectRegion2White", v->connectRegion2[WHITE]);
    parse_attribute("connectRegion1Black", v->connectRegion1[BLACK]);
    parse_attribute("connectRegion2Black", v->connectRegion2[BLACK]);
    parse_attribute("connectNxN", v->connectNxN);
    parse_attribute("collinearN", v->collinearN);
    parse_attribute("connectValue", v->connectValue);
    parse_attribute("materialCounting", v->materialCounting);
    parse_attribute("adjudicateFullBoard", v->adjudicateFullBoard);
    parse_attribute("countingRule", v->countingRule);
    parse_attribute("castlingWins", v->castlingWins);
    
    // Report invalid options
    if (DoCheck)
    {
        const std::set<std::string>& parsedKeys = config.get_consumed_keys();
        for (const auto& it : config)
            if (parsedKeys.find(it.first) == parsedKeys.end())
                std::cerr << "Invalid option: " << it.first << std::endl;
    }
    // Check consistency
    if (DoCheck)
    {
        // pieces
        for (PieceSet ps = v->pieceTypes; ps;)
        {
            PieceType pt = pop_lsb(ps);
            for (Color c : {WHITE, BLACK})
            {
                const std::string& symbol = v->pieceToSymbol[make_piece(c, pt)];
                if (symbol.empty())
                    std::cerr << piece_name(pt) << " - Missing piece symbol" << std::endl;
                else
                {
                    int symbolCount = 0;
                    for (PieceSet ps2 = v->pieceTypes; ps2;)
                    {
                        PieceType pt2 = pop_lsb(ps2);
                        if (v->pieceToSymbol[make_piece(c, pt2)] == symbol)
                            ++symbolCount;
                    }
                    if (symbolCount != 1)
                        std::cerr << piece_name(pt) << " - Ambiguous piece symbol: " << symbol << std::endl;
                }
            }
        }

        v->conclude(); // In preparation for the consistency checks below

        // startFen
        if (FEN::validate_fen(v->startFen, v, v->chess960) != FEN::FEN_OK)
            std::cerr << "startFen - Invalid starting position: " << v->startFen << std::endl;

        bool shuffleEnabled = v->shuffleSquaresMethod[WHITE] != SHUFFLE_NONE
                           || v->shuffleSquaresMethod[BLACK] != SHUFFLE_NONE;
        if (shuffleEnabled && v->shuffleSquaresFenTemplate.empty())
            std::cerr << "shuffleSquaresFenTemplate - Missing FEN template for active shuffle method." << std::endl;
        else if (!v->shuffleSquaresFenTemplate.empty()
              && FEN::validate_fen(v->shuffleSquaresFenTemplate, v, v->chess960) != FEN::FEN_OK)
            std::cerr << "shuffleSquaresFenTemplate - Invalid position: " << v->shuffleSquaresFenTemplate << std::endl;
        if ((v->shuffleSquaresMethod[BLACK] == SHUFFLE_MIRROR || v->shuffleSquaresMethod[BLACK] == SHUFFLE_ROTATE)
            && v->shuffleSquaresMethod[WHITE] == SHUFFLE_NONE)
            std::cerr << "shuffleSquaresMethod - Black symmetry requires a white shuffle method." << std::endl;

        // pieceToCharTable
        if (v->pieceToCharTable != "-")
        {
            const std::string fenBoard = v->startFen.substr(0, v->startFen.find(' '));
            std::stringstream ss(v->pieceToCharTable);
            char token;
            while (ss >> token)
                if (isalpha(token) && v->pieceToChar.find(toupper(token)) == std::string::npos)
                    std::cerr << "pieceToCharTable - Invalid piece type: " << token << std::endl;
            for (PieceSet ps = v->pieceTypes; ps;)
            {
                PieceType pt = pop_lsb(ps);
                if (v->pieceToChar[pt] == ' ')
                    continue;
                char ptl = tolower(v->pieceToChar[pt]);
                if (v->pieceToCharTable.find(ptl) == std::string::npos && fenBoard.find(ptl) != std::string::npos)
                    std::cerr << "pieceToCharTable - Missing piece type: " << ptl << std::endl;
                char ptu = toupper(v->pieceToChar[pt]);
                if (v->pieceToCharTable.find(ptu) == std::string::npos && fenBoard.find(ptu) != std::string::npos)
                    std::cerr << "pieceToCharTable - Missing piece type: " << ptu << std::endl;
            }
        }

        // Contradictory options
        if (!v->checking && v->checkCounting)
            std::cerr << "checkCounting=true requires checking=true." << std::endl;
        if (v->castling && v->castlingRank > v->maxRank)
            std::cerr << "Inconsistent settings: castlingRank > maxRank." << std::endl;
        if (v->castling && v->castlingQueensideFile > v->castlingKingsideFile)
            std::cerr << "Inconsistent settings: castlingQueensideFile > castlingKingsideFile." << std::endl;

        // Check for limitations
        if (v->pieceDrops && v->wallingRule)
            std::cerr << "pieceDrops and any walling are incompatible." << std::endl;

        // Options incompatible with royal kings
        if (v->pieceTypes & KING)
        {
            if (v->blastOnCapture)
                std::cerr << "Can not use kings with blastOnCapture." << std::endl;
            if (v->flipEnclosedPieces)
                std::cerr << "Can not use kings with flipEnclosedPieces." << std::endl;
            if (v->wallingRule==DUCK)
                std::cerr << "Can not use kings with wallingRule = duck." << std::endl;
            // We can not fully check support for custom king movements at this point,
            // since custom pieces are only initialized on loading of the variant.
            // We will assume this is valid, but it might cause problems later if it's not.
            if (!is_custom(v->kingType))
            {
                const PieceInfo* pi = pieceMap.find(v->kingType)->second;
                if (   pi->hopper[0][MODALITY_QUIET].size()
                    || pi->hopper[0][MODALITY_CAPTURE].size()
                    || std::any_of(pi->steps[0][MODALITY_CAPTURE].begin(),
                                   pi->steps[0][MODALITY_CAPTURE].end(),
                                   [](const std::pair<const Direction, int>& d) { return d.second; }))
                    std::cerr << piece_name(v->kingType) << " is not supported as kingType." << std::endl;
            }
        }
        // Options incompatible with royal kings OR pseudo-royal kings. Possible in theory though:
        // 1. In blast variants, moving a (pseudo-)royal blastImmuneType into another piece is legal.
        // 2. In blast variants, capturing a piece next to a (pseudo-)royal blastImmuneType is legal.
        // 3. Moving a (pseudo-)royal mutuallyImmuneType into a square threatened by the same type is legal.
        if ((v->extinctionPseudoRoyal) || (v->pieceTypes & KING))
        {
            if (v->blastImmuneTypes)
                std::cerr << "Can not use kings or pseudo-royal with blastImmuneTypes." << std::endl;
            if (v->mutuallyImmuneTypes)
                std::cerr << "Can not use kings or pseudo-royal with mutuallyImmuneTypes." << std::endl;
        }
        if (v->flagPieceSafe && v->blastOnCapture)
            std::cerr << "Can not use flagPieceSafe with blastOnCapture (flagPieceSafe uses simple assessment that does not see blast)." << std::endl;
        if (v->gating)
            for (PieceType pt = PAWN; pt < PIECE_TYPE_NB; ++pt)
                if (v->combined_lion_mask(pt))
                {
                    std::cerr << "Can not use gating with lionMovePieces." << std::endl;
                    break;
                }
    }
    return v;
}

template Variant* VariantParser<true>::parse();
template Variant* VariantParser<false>::parse();
template Variant* VariantParser<true>::parse(Variant* v);
template Variant* VariantParser<false>::parse(Variant* v);

} // namespace Stockfish
