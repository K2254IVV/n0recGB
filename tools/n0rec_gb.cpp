// N0Rec / GB: static Game Boy (SM83) ROM-to-C project recompiler (CMake, SDL3 frontend).
//
//   n0rec-build game.gb -o out --target gb|gbc [--seeds seeds.txt] [--disasm game.asm] [--embed-rom] [--no-recomp]
//
// Output in out/: game_gen.c (recompiled code), gb_interp.c (interpreter fallback for code that
// was not found statically), runtime/ (runtime copy), and CMakeLists.txt. Build as an ELF/executable:
//   cmake -S out -B out/build && cmake --build out/build
#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>
#include "n0rec/ir.h"

namespace fs = std::filesystem;
using std::string;

#ifndef N0REC_RUNTIME_DIR
#define N0REC_RUNTIME_DIR ""
#endif

static string F(const char *f, ...) {
    char buf[2048];
    va_list a;
    va_start(a, f);
    vsnprintf(buf, sizeof buf, f, a);
    va_end(a);
    return buf;
}

static const char *R8[8] = {"RB", "RC", "RD", "RE", "RH", "RL", "(HL)", "RA"};
static const char *R8N[8] = {"b", "c", "d", "e", "h", "l", "[hl]", "a"};
static const char *R16[4] = {"BC", "DE", "HL", "SP"};
static const char *R16N[4] = {"bc", "de", "hl", "sp"};
static const char *R16S[4] = {"BC", "DE", "HL", "AF"};
static const char *R16SN[4] = {"bc", "de", "hl", "af"};
static const char *CC[4] = {"!FZ", "FZ", "!FC", "FC"};
static const char *CCN[4] = {"nz", "z", "nc", "c"};
static const char *ALU[8] = {"ADD", "ADC", "SUB", "SBC", "AND", "XOR", "OR", "CP"};
static const char *ALUN[8] = {"add a,", "adc a,", "sub a,", "sbc a,", "and a,", "xor a,", "or a,", "cp a,"};
static const char *ROT[8] = {"RLC", "RRC", "RL", "RR", "SLA", "SRA", "SWAP", "SRL"};
static const char *ROTN[8] = {"rlc", "rrc", "rl", "rr", "sla", "sra", "swap", "srl"};

static string rget(int i) { return i == 6 ? "rd(HL)" : R8[i]; }
static string rset(int i, const string &v) { return i == 6 ? F("wr(HL,%s);", v.c_str()) : F("%s=%s;", R8[i], v.c_str()); }
static string r16set(int i, const string &v) {
    static const char *fmt[4] = {"SETBC(%s);", "SETDE(%s);", "SETHL(%s);", "SP=%s;"};
    return F(fmt[i], v.c_str());
}

// Decode context: static uses literals; dynamic mode uses C expressions for the interpreter.
struct X {
    bool st;
    int pc = 0, n8i = 0, n16i = 0, e8i = 0, jri = -1;
    string n8, n16, e8, jr, nxt1, nxt3;
    X(int pc_, int b1, int b2, bool st_) : st(st_), pc(pc_) {
        if (st) {
            n8i = b1;
            n16i = b1 | (b2 << 8);
            n8 = F("0x%02X", b1);
            n16 = F("0x%04X", n16i);
            e8i = b1 >= 128 ? b1 - 256 : b1;
            e8 = F("(%d)", e8i);
            jri = (pc + 2 + e8i) & 0xFFFF;
            jr = F("0x%04X", jri);
            nxt1 = F("0x%04X", (pc + 1) & 0xFFFF);
            nxt3 = F("0x%04X", (pc + 3) & 0xFFFF);
        } else {
            n8 = "n8";
            n16 = "n16";
            e8 = "((int8_t)n8)";
            jr = "(uint16_t)(pc0+2+(int8_t)n8)";
            nxt1 = "(uint16_t)(pc0+1)";
            nxt3 = "(uint16_t)(pc0+3)";
        }
    }
    string h8() const { return st ? F("$%02x", n8i) : "?"; }
    string h16() const { return st ? F("$%04x", n16i) : "?"; }
    string hjr() const { return st ? F("$%04x", jri) : "?"; }
    string se8() const { return st ? F("%d", e8i) : "?"; }
};

struct Flow {
    bool has = false;
    string cond;  // Empty means unconditional.
    int tgt = -1; // -1 means a dynamic target.
    string expr, pre, kind;
    int extra = 0;
    bool term = false;
};

struct Dec {
    bool valid = false, halt = false;
    int len = 0, cyc = 0;
    string asm_, body;
    Flow fl;
};

static Flow mkflow(const string &cond, int tgt, const string &expr, int extra, const string &pre, bool term, const char *kind) {
    Flow f;
    f.has = true; f.cond = cond; f.tgt = tgt; f.expr = expr; f.extra = extra; f.pre = pre; f.term = term; f.kind = kind;
    return f;
}

static Dec decode(int op, const X &x, int cb = 0) {
    int xx = op >> 6, y = (op >> 3) & 7, z = op & 7, p = y >> 1, q = y & 1;
    bool hl = (z == 6);
    Dec d;
    auto R = [&](int l, int c, const string &a, const string &b = "", Flow fl = Flow(), bool halt = false) {
        d.valid = true; d.len = l; d.cyc = c; d.asm_ = a; d.body = b; d.fl = fl; d.halt = halt;
        return d;
    };
    if (xx == 0) {
        if (z == 0) {
            if (y == 0) return R(1, 4, "nop");
            if (y == 1) return R(3, 20, F("ld [%s],sp", x.h16().c_str()), F("wr16(%s,SP);", x.n16.c_str()));
            if (y == 2) return R(2, 4, "stop", "gb_stop();");
            if (y == 3) return R(2, 12, "jr " + x.hjr(), "", mkflow("", x.jri, x.jr, 0, "", true, "jmp"));
            return R(2, 8, F("jr %s,%s", CCN[y - 4], x.hjr().c_str()), "", mkflow(CC[y - 4], x.jri, x.jr, 4, "", false, "jmp"));
        }
        if (z == 1) {
            if (q == 0) return R(3, 12, F("ld %s,%s", R16N[p], x.h16().c_str()), r16set(p, x.n16));
            return R(1, 8, F("add hl,%s", R16N[p]), F("ADD_HL(%s);", R16[p]));
        }
        if (z == 2) {
            static const char *wa[4] = {"wr(BC,RA);", "wr(DE,RA);", "wr(HL,RA);SETHL(HL+1);", "wr(HL,RA);SETHL(HL-1);"};
            static const char *wn[4] = {"ld [bc],a", "ld [de],a", "ld [hl+],a", "ld [hl-],a"};
            static const char *ra[4] = {"RA=rd(BC);", "RA=rd(DE);", "RA=rd(HL);SETHL(HL+1);", "RA=rd(HL);SETHL(HL-1);"};
            static const char *rn[4] = {"ld a,[bc]", "ld a,[de]", "ld a,[hl+]", "ld a,[hl-]"};
            return q == 0 ? R(1, 8, wn[p], wa[p]) : R(1, 8, rn[p], ra[p]);
        }
        if (z == 3) {
            const char *dd = q == 0 ? "+1" : "-1";
            return R(1, 8, F("%s %s", q == 0 ? "inc" : "dec", R16N[p]), r16set(p, F("(uint16_t)(%s%s)", R16[p], dd)));
        }
        if (z == 4) return R(1, hl ? 12 : 4, F("inc %s", R8N[y]), rset(y, F("INC8(%s)", rget(y).c_str())));
        if (z == 5) return R(1, hl ? 12 : 4, F("dec %s", R8N[y]), rset(y, F("DEC8(%s)", rget(y).c_str())));
        if (z == 6) return R(2, hl ? 12 : 8, F("ld %s,%s", R8N[y], x.h8().c_str()), rset(y, x.n8));
        static const char *names[8] = {"rlca", "rrca", "rla", "rra", "daa", "cpl", "scf", "ccf"};
        static const char *code[8] = {"OP_RLCA();", "OP_RRCA();", "OP_RLA();", "OP_RRA();", "OP_DAA();",
                                      "RA=~RA;FN=1;FH=1;", "FN=0;FH=0;FC=1;", "FC=!FC;FN=0;FH=0;"};
        return R(1, 4, names[y], code[y]);
    }
    if (xx == 1) {
        if (op == 0x76) return R(1, 4, "halt", "gb_halt();", Flow(), true);
        return R(1, (y == 6 || z == 6) ? 8 : 4, F("ld %s,%s", R8N[y], R8N[z]), rset(y, rget(z)));
    }
    if (xx == 2) return R(1, hl ? 8 : 4, F("%s%s", ALUN[y], R8N[z]), F("ALU_%s(%s);", ALU[y], rget(z).c_str()));
    // xx == 3
    if (z == 0) {
        if (y < 4) return R(1, 8, F("ret %s", CCN[y]), "", mkflow(CC[y], -1, "POP16()", 12, "", false, "ret"));
        if (y == 4) return R(2, 12, F("ldh [%s],a", x.h8().c_str()), F("wr(0xFF00+%s,RA);", x.n8.c_str()));
        if (y == 5) return R(2, 16, F("add sp,%s", x.se8().c_str()), F("OP_ADDSP(%s);", x.e8.c_str()));
        if (y == 6) return R(2, 12, F("ldh a,[%s]", x.h8().c_str()), F("RA=rd(0xFF00+%s);", x.n8.c_str()));
        return R(2, 12, F("ld hl,sp+%s", x.se8().c_str()), F("OP_LDHLSP(%s);", x.e8.c_str()));
    }
    if (z == 1) {
        if (q == 0) {
            if (p == 3) return R(1, 12, "pop af", "SETAF(POP16());");
            return R(1, 12, F("pop %s", R16SN[p]), F("{uint16_t v=POP16();SET%s(v);}", R16S[p]));
        }
        if (p == 0) return R(1, 16, "ret", "", mkflow("", -1, "POP16()", 0, "", true, "ret"));
        if (p == 1) return R(1, 16, "reti", "IME=1;", mkflow("", -1, "POP16()", 0, "", true, "ret"));
        if (p == 2) return R(1, 4, "jp hl", "", mkflow("", -1, "HL", 0, "", true, "dyn"));
        return R(1, 8, "ld sp,hl", "SP=HL;");
    }
    if (z == 2) {
        if (y < 4) return R(3, 12, F("jp %s,%s", CCN[y], x.h16().c_str()), "", mkflow(CC[y], x.st ? x.n16i : -1, x.n16, 4, "", false, "jmp"));
        if (y == 4) return R(1, 8, "ld [c],a", "wr(0xFF00+RC,RA);");
        if (y == 5) return R(3, 16, F("ld [%s],a", x.h16().c_str()), F("wr(%s,RA);", x.n16.c_str()));
        if (y == 6) return R(1, 8, "ld a,[c]", "RA=rd(0xFF00+RC);");
        return R(3, 16, F("ld a,[%s]", x.h16().c_str()), F("RA=rd(%s);", x.n16.c_str()));
    }
    if (z == 3) {
        if (y == 0) return R(3, 16, "jp " + x.h16(), "", mkflow("", x.st ? x.n16i : -1, x.n16, 0, "", true, "jmp"));
        if (y == 1) {
            int xc = cb >> 6, yc = (cb >> 3) & 7, zc = cb & 7;
            bool hlc = (zc == 6);
            if (xc == 0) return R(2, hlc ? 16 : 8, F("%s %s", ROTN[yc], R8N[zc]), rset(zc, F("X_%s(%s)", ROT[yc], rget(zc).c_str())));
            if (xc == 1) return R(2, hlc ? 12 : 8, F("bit %d,%s", yc, R8N[zc]), F("BIT(%d,%s);", yc, rget(zc).c_str()));
            if (xc == 2) return R(2, hlc ? 16 : 8, F("res %d,%s", yc, R8N[zc]), rset(zc, F("(uint8_t)(%s&~(1<<%d))", rget(zc).c_str(), yc)));
            return R(2, hlc ? 16 : 8, F("set %d,%s", yc, R8N[zc]), rset(zc, F("(uint8_t)(%s|(1<<%d))", rget(zc).c_str(), yc)));
        }
        if (y == 6) return R(1, 4, "di", "IME=0;ei_pend=0;");
        if (y == 7) return R(1, 4, "ei", "ei_pend=1;");
        return d; // invalid
    }
    if (z == 4) {
        if (y < 4)
            return R(3, 12, F("call %s,%s", CCN[y], x.h16().c_str()), "",
                     mkflow(CC[y], x.st ? x.n16i : -1, x.n16, 12, F("PUSH16(%s);", x.nxt3.c_str()), false, "call"));
        return d;
    }
    if (z == 5) {
        if (q == 0) return R(1, 16, F("push %s", R16SN[p]), F("PUSH16(%s);", R16S[p]));
        if (p == 0)
            return R(3, 24, "call " + x.h16(), "", mkflow("", x.st ? x.n16i : -1, x.n16, 0, F("PUSH16(%s);", x.nxt3.c_str()), false, "call"));
        return d;
    }
    if (z == 6) return R(2, 8, F("%s%s", ALUN[y], x.h8().c_str()), F("ALU_%s(%s);", ALU[y], x.n8.c_str()));
    return R(1, 16, F("rst $%02x", y * 8), "", mkflow("", y * 8, F("0x%04X", y * 8), 0, F("PUSH16(%s);", x.nxt1.c_str()), false, "call"));
}

// ---------------------------------------------------------------- ROM
static uint32_t crc32_of(const std::vector<uint8_t> &d) {
    uint32_t t[256];
    for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1; t[i] = c; }
    uint32_t c = 0xFFFFFFFFu;
    for (uint8_t b : d) c = t[(c ^ b) & 255] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

struct Rom {
    std::vector<uint8_t> data;
    int nbanks = 2, cart = 0;
    string title;
    uint32_t crc = 0;
    explicit Rom(std::vector<uint8_t> d) : data(std::move(d)) {
        nbanks = std::max<int>(2, (int)(data.size() / 0x4000));
        cart = data[0x147];
        for (int i = 0x134; i < 0x143 && data[i]; i++) {
            char c = (char)data[i];
            title += (c >= 32 && c < 127 && c != '"' && c != '\\') ? c : '_';
        }
        crc = crc32_of(data);
    }
    int byte(int bank, int addr) const {
        size_t off;
        if (addr < 0x4000) off = addr;
        else if (addr < 0x8000) off = (size_t)bank * 0x4000 + (addr - 0x4000);
        else return -1;
        return off < data.size() ? data[off] : -1;
    }
    int ctx_bank(int tgt, int cur) const {
        if (tgt >= 0x8000) return -1;
        if (tgt < 0x4000) return 0;
        if (cur >= 1) return cur;
        return nbanks == 2 ? 1 : -1;
    }
};

struct Ins {
    int bank, addr;
    Dec d;
    std::vector<uint8_t> raw;
};
static uint32_t KEY(int b, int a) { return ((uint32_t)b << 16) | (uint32_t)a; }

static void discover(const Rom &rom, const std::vector<std::pair<int, int>> &seeds, std::map<uint32_t, Ins> &ins, std::set<uint32_t> &heads) {
    std::vector<std::pair<int, int>> work;
    std::vector<int> entries = {0x100, 0, 8, 0x10, 0x18, 0x20, 0x28, 0x30, 0x38, 0x40, 0x48, 0x50, 0x58, 0x60};
    for (int a : entries) { work.push_back({0, a}); heads.insert(KEY(0, a)); }
    for (auto &s : seeds) { work.push_back(s); heads.insert(KEY(s.first, s.second)); }
    while (!work.empty()) {
        auto [bank, addr] = work.back();
        work.pop_back();
        for (;;) {
            if (ins.count(KEY(bank, addr))) break;
            int op = rom.byte(bank, addr);
            if (op < 0) break;
            int b1 = std::max(0, rom.byte(bank, addr + 1)), b2 = std::max(0, rom.byte(bank, addr + 2));
            Dec d = decode(op, X(addr, b1, b2, true), op == 0xCB ? b1 : 0);
            if (!d.valid) break;
            Ins i;
            i.bank = bank; i.addr = addr; i.d = d;
            for (int k = 0; k < d.len; k++) i.raw.push_back((uint8_t)std::max(0, rom.byte(bank, addr + k)));
            ins[KEY(bank, addr)] = i;
            int nxt = addr + d.len;
            if (d.fl.has) {
                int t = d.fl.tgt;
                if (t >= 0) {
                    int tb = rom.ctx_bank(t, bank);
                    if (tb >= 0) { heads.insert(KEY(tb, t)); work.push_back({tb, t}); }
                }
                if (!d.fl.cond.empty() || d.fl.kind == "call") heads.insert(KEY(bank, nxt));
                if (d.fl.term) break;
            }
            if (d.halt) heads.insert(KEY(bank, nxt));
            addr = nxt;
        }
    }
}


static int g_target_cgb = 0;

// ---------------------------------------------------------------- shared IR
static uint8_t ir_condition_code(const string &condition) {
    if (condition == "!FZ") return N0REC_CONDITION_NOT_ZERO;
    if (condition == "FZ") return N0REC_CONDITION_ZERO;
    if (condition == "!FC") return N0REC_CONDITION_NOT_CARRY;
    if (condition == "FC") return N0REC_CONDITION_CARRY;
    return N0REC_CONDITION_ALWAYS;
}

static uint8_t ir_invert_condition(uint8_t condition) {
    switch (condition) {
    case N0REC_CONDITION_NOT_ZERO: return N0REC_CONDITION_ZERO;
    case N0REC_CONDITION_ZERO: return N0REC_CONDITION_NOT_ZERO;
    case N0REC_CONDITION_NOT_CARRY: return N0REC_CONDITION_CARRY;
    case N0REC_CONDITION_CARRY: return N0REC_CONDITION_NOT_CARRY;
    default: return N0REC_CONDITION_ALWAYS;
    }
}

static N0RecEdgeKind ir_edge_kind(const Flow &flow) {
    if (flow.kind == "call") return N0REC_EDGE_CALL;
    if (flow.kind == "jmp") return N0REC_EDGE_BRANCH;
    return N0REC_EDGE_INDIRECT;
}

static bool build_ir(const Rom &rom,
                     const std::map<uint32_t, Ins> &ins,
                     const std::set<uint32_t> &heads,
                     const std::vector<uint32_t> &entry_keys,
                     const std::set<std::pair<uint32_t, uint32_t>> &observed_edges,
                     N0RecProgram *program,
                     string &error) {
    std::set<uint32_t> leaders = heads;
    std::map<uint32_t, uint32_t> instruction_indices;
    std::map<uint32_t, uint32_t> block_indices;
    std::vector<uint32_t> block_last_keys;

    n0rec_ir_init(program, g_target_cgb ? N0REC_ARCH_GBC : N0REC_ARCH_GB);

    for (const auto &item : ins) {
        const Ins &source = item.second;
        N0RecInstruction instruction{};
        instruction.address = (uint32_t)source.addr;
        instruction.bank = (uint32_t)source.bank;
        instruction.opcode = source.raw.empty() ? 0 : source.raw[0];
        instruction.size = (uint8_t)source.d.len;
        instruction.cycles_min = (uint8_t)source.d.cyc;
        instruction.cycles_max = (uint8_t)source.d.cyc;
        instruction.flags = N0REC_INSN_VALID;
        if (source.d.fl.has && source.d.fl.term)
            instruction.flags |= N0REC_INSN_TERMINATOR;
        if (source.d.fl.has && !source.d.fl.cond.empty())
            instruction.flags |= N0REC_INSN_CONDITIONAL;
        size_t mnemonic_length = source.d.asm_.find(' ');
        string mnemonic = source.d.asm_.substr(0, mnemonic_length);
        std::snprintf(instruction.mnemonic, sizeof(instruction.mnemonic), "%s",
                      mnemonic.c_str());
        uint32_t index = 0;
        if (!n0rec_ir_add_instruction(program, &instruction, &index)) {
            error = "unable to append decoded instruction to shared IR";
            n0rec_ir_free(program);
            return false;
        }
        instruction_indices[item.first] = index;

        const Flow &flow = source.d.fl;
        if (flow.has && flow.tgt >= 0) {
            int target_bank = rom.ctx_bank(flow.tgt, source.bank);
            if (target_bank >= 0 && ins.count(KEY(target_bank, flow.tgt)))
                leaders.insert(KEY(target_bank, flow.tgt));
        }
        if (flow.has && (!flow.cond.empty() || flow.kind == "call") &&
            ins.count(KEY(source.bank, source.addr + source.d.len)))
            leaders.insert(KEY(source.bank, source.addr + source.d.len));
        if (source.d.halt &&
            ins.count(KEY(source.bank, source.addr + source.d.len)))
            leaders.insert(KEY(source.bank, source.addr + source.d.len));
    }

    bool have_previous = false;
    uint32_t previous_key = 0;
    for (const auto &item : ins) {
        const uint32_t key = item.first;
        const Ins &source = item.second;
        bool split = !have_previous;
        if (have_previous) {
            const Ins &previous = ins.at(previous_key);
            split = source.bank != previous.bank ||
                    source.addr != previous.addr + previous.d.len ||
                    leaders.count(key) != 0 ||
                    previous.d.halt ||
                    (previous.d.fl.has &&
                     (previous.d.fl.term || previous.d.fl.kind == "call" ||
                      !previous.d.fl.cond.empty()));
        }
        if (split) {
            N0RecBlock block{};
            block.address = (uint32_t)source.addr;
            block.bank = (uint32_t)source.bank;
            block.first_instruction = instruction_indices.at(key);
            if (heads.count(key)) block.flags |= N0REC_BLOCK_ENTRY;
            uint32_t block_index = 0;
            if (!n0rec_ir_add_block(program, &block, &block_index)) {
                error = "unable to append basic block to shared IR";
                n0rec_ir_free(program);
                return false;
            }
            block_indices[key] = block_index;
            block_last_keys.push_back(key);
        } else {
            block_last_keys.back() = key;
        }
        ++program->blocks[block_indices.at(split ? key : previous_key)].instruction_count;
        if (!split) block_indices[key] = block_indices.at(previous_key);
        previous_key = key;
        have_previous = true;
    }

    for (size_t i = 0; i < block_last_keys.size(); ++i) {
        const uint32_t last_key = block_last_keys[i];
        const Ins &last = ins.at(last_key);
        const uint32_t from = (uint32_t)i;
        const Flow &flow = last.d.fl;

        auto add_target_edge = [&](uint32_t target_key, N0RecEdgeKind kind,
                                   uint8_t condition = N0REC_CONDITION_ALWAYS) {
            auto target = block_indices.find(target_key);
            if (target == block_indices.end()) return true;
            N0RecEdge edge{};
            edge.from_block = from;
            edge.to_block = target->second;
            edge.kind = kind;
            edge.condition = condition;
            return n0rec_ir_add_edge(program, &edge);
        };

        if (flow.has) {
            if (flow.tgt >= 0) {
                int target_bank = rom.ctx_bank(flow.tgt, last.bank);
                if (target_bank >= 0 &&
                    !add_target_edge(KEY(target_bank, flow.tgt), ir_edge_kind(flow),
                                     ir_condition_code(flow.cond))) {
                    error = "unable to append control-flow edge to shared IR";
                    n0rec_ir_free(program);
                    return false;
                }
            }
            if (!flow.term || !flow.cond.empty() || flow.kind == "call") {
                uint32_t next_key = KEY(last.bank, last.addr + last.d.len);
                if (!add_target_edge(next_key, N0REC_EDGE_FALLTHROUGH,
                                     ir_invert_condition(ir_condition_code(flow.cond)))) {
                    error = "unable to append fallthrough edge to shared IR";
                    n0rec_ir_free(program);
                    return false;
                }
            }
        } else if (!last.d.halt) {
            uint32_t next_key = KEY(last.bank, last.addr + last.d.len);
            if (!add_target_edge(next_key, N0REC_EDGE_FALLTHROUGH)) {
                error = "unable to append sequential edge to shared IR";
                n0rec_ir_free(program);
                return false;
            }
        }
    }

    for (const auto &observed : observed_edges) {
        auto from = block_indices.find(observed.first);
        auto to = block_indices.find(observed.second);
        if (from == block_indices.end() || to == block_indices.end()) continue;
        N0RecEdge edge{};
        edge.from_block = from->second;
        edge.to_block = to->second;
        edge.kind = N0REC_EDGE_RUNTIME_OBSERVED;
        if (!n0rec_ir_add_edge(program, &edge)) {
            error = "unable to append runtime-observed edge to shared IR";
            n0rec_ir_free(program);
            return false;
        }
    }

    for (uint32_t entry : entry_keys) {
        auto block = block_indices.find(entry);
        if (block == block_indices.end()) continue;
        N0RecFunction function{};
        function.entry_block = block->second;
        std::snprintf(function.name, sizeof(function.name), "entry_%02X_%04X",
                      entry >> 16, entry & 0xFFFF);
        if (!n0rec_ir_add_function(program, &function)) {
            error = "unable to append function entry to shared IR";
            n0rec_ir_free(program);
            return false;
        }
    }

    char validation_error[192];
    if (!n0rec_ir_validate(program, validation_error, sizeof(validation_error))) {
        error = validation_error;
        n0rec_ir_free(program);
        return false;
    }
    return true;
}

static string emit_ir_json(const N0RecProgram &program) {
    string output;
    auto w = [&](const string &line) { output += line; output += '\n'; };
    const char *arch = program.arch == N0REC_ARCH_NES ? "nes" :
                       program.arch == N0REC_ARCH_GBC ? "gbc" : "gb";
    N0RecDominators dominators{};
    N0RecDominators postdominators{};
    N0RecLoopSet loops{};
    N0RecIfRegionSet if_regions{};
    const uint32_t entry = program.function_count
        ? program.functions[0].entry_block : 0;
    const bool have_dominators = program.block_count &&
        n0rec_ir_compute_dominators(&program, entry, &dominators);
    if (have_dominators)
        (void)n0rec_ir_find_natural_loops(&program, &dominators, &loops);
    const bool have_postdominators = program.block_count &&
        n0rec_ir_compute_postdominators(&program, &postdominators);
    if (have_postdominators)
        (void)n0rec_ir_find_if_regions(&program, &postdominators, &if_regions);
    w("{");
    w(F("  \"architecture\": \"%s\",", arch));
    w("  \"instructions\": [");
    for (size_t i = 0; i < program.instruction_count; ++i) {
        const N0RecInstruction &v = program.instructions[i];
        w(F("    {\"bank\": %u, \"address\": %u, \"opcode\": %u, \"size\": %u, \"cycles\": [%u, %u], \"mnemonic\": \"%s\", \"flags\": %u}%s",
            v.bank, v.address, v.opcode, v.size, v.cycles_min, v.cycles_max,
            v.mnemonic, v.flags, i + 1 == program.instruction_count ? "" : ","));
    }
    w("  ],");
    w("  \"blocks\": [");
    for (size_t i = 0; i < program.block_count; ++i) {
        const N0RecBlock &v = program.blocks[i];
        w(F("    {\"id\": %zu, \"bank\": %u, \"address\": %u, \"first_instruction\": %u, \"instruction_count\": %u, \"flags\": %u}%s",
            i, v.bank, v.address, v.first_instruction, v.instruction_count,
            v.flags, i + 1 == program.block_count ? "" : ","));
    }
    w("  ],");
    w("  \"edges\": [");
    for (size_t i = 0; i < program.edge_count; ++i) {
        const N0RecEdge &v = program.edges[i];
        w(F("    {\"from\": %u, \"to\": %u, \"kind\": %u, \"condition\": %u}%s",
            v.from_block, v.to_block, (unsigned)v.kind, v.condition,
            i + 1 == program.edge_count ? "" : ","));
    }
    w("  ],");
    w("  \"functions\": [");
    for (size_t i = 0; i < program.function_count; ++i) {
        const N0RecFunction &v = program.functions[i];
        w(F("    {\"name\": \"%s\", \"entry_block\": %u}%s",
            v.name, v.entry_block,
            i + 1 == program.function_count ? "" : ","));
    }
    w("  ],");
    w("  \"natural_loops\": [");
    for (size_t i = 0; i < loops.count; ++i) {
        const N0RecNaturalLoop &loop = loops.items[i];
        string members;
        for (size_t j = 0; j < loop.block_count; ++j) {
            if (j) members += ", ";
            members += std::to_string(loop.blocks[j]);
        }
        w(F("    {\"header\": %u, \"latch\": %u, \"blocks\": [%s]}%s",
            loop.header, loop.latch, members.c_str(),
            i + 1 == loops.count ? "" : ","));
    }
    w("  ],");
    w("  \"if_regions\": [");
    for (size_t i = 0; i < if_regions.count; ++i) {
        const N0RecIfRegion &region = if_regions.items[i];
        w(F("    {\"branch\": %u, \"taken\": %u, \"fallthrough\": %u, \"join\": %u, \"condition\": %u}%s",
            region.branch_block, region.taken_block, region.fallthrough_block,
            region.join_block, region.condition,
            i + 1 == if_regions.count ? "" : ","));
    }
    w("  ]");
    w("}");
    n0rec_ir_free_if_regions(&if_regions);
    n0rec_ir_free_loops(&loops);
    n0rec_ir_free_dominators(&postdominators);
    n0rec_ir_free_dominators(&dominators);
    return output;
}

static string lab(int b, int a) { return F("L%02X_%04X", b, a); }


static string emit_c(const Rom &rom, const std::map<uint32_t, Ins> &legacy_ins,
                     const std::set<uint32_t> &heads,
                     const N0RecProgram *ir = nullptr) {
    std::map<uint32_t, Ins> ordered_ins;
    if (ir) {
        for (size_t i = 0; i < ir->instruction_count; ++i) {
            const N0RecInstruction &instruction = ir->instructions[i];
            uint32_t key = KEY((int)instruction.bank, (int)instruction.address);
            auto found = legacy_ins.find(key);
            if (found != legacy_ins.end()) ordered_ins.emplace(key, found->second);
        }
    } else {
        ordered_ins = legacy_ins;
    }
    string o;
    auto w = [&](const string &s) { o += s; o += '\n'; };
    w("/* Generated by n0rec-build. Do not edit by hand. */");
    w("#include \"gb_rt.h\"");
    w(F("const uint32_t GEN_ROM_CRC32 = 0x%08Xu;", rom.crc));
    w(F("const int GEN_TARGET_CGB = %d;", g_target_cgb));
    w(F("const char *const GEN_ROM_TITLE = \"%s\";", rom.title.c_str()));
    w(F("const int GEN_NUM_INSTR = %d;", (int)ordered_ins.size()));
    w("");
    w("void gb_run(void) {");
    w("    uint32_t pc = PC;");
    w("dispatch:;");
    w("    switch (GB_KEY(pc)) {");
    for (auto &kv : ordered_ins) w(F("    case 0x%02X%04Xu: goto %s;", kv.second.bank, kv.second.addr, lab(kv.second.bank, kv.second.addr).c_str()));
    w("    default: PC = pc; gb_interp_step(); pc = PC; goto dispatch;");
    w("    }");
    std::set<uint32_t> after_ei;
    for (auto it = ordered_ins.begin(); it != ordered_ins.end(); ++it) {
        const Ins &i = it->second;
        int b = i.bank, a = i.addr;
        uint32_t k = it->first;
        w("");
        w(F("%s:; /* %02X:%04X  %s */", lab(b, a).c_str(), b, a, i.d.asm_.c_str()));
        if (heads.count(k)) w(F("    CHK_IRQ(0x%04X);", a));
        w(F("    TRACE(0x%04X); TICK(%d);", a, i.d.cyc));
        if (!i.d.body.empty()) w("    " + i.d.body);
        if (after_ei.count(k)) w("    if (ei_pend) { ei_pend = 0; IME = 1; }");
        if (i.d.asm_ == "ei") after_ei.insert(KEY(b, a + i.d.len));
        const Flow &fl = i.d.fl;
        if (fl.has) {
            int tb = fl.tgt >= 0 ? rom.ctx_bank(fl.tgt, b) : -1;
            string jmp;
            if (fl.tgt >= 0 && tb >= 0 && ordered_ins.count(KEY(tb, fl.tgt))) jmp = "goto " + lab(tb, fl.tgt) + ";";
            else jmp = "pc = " + fl.expr + "; goto dispatch;";
            if (!fl.cond.empty()) w(F("    if (%s) { TICK(%d); %s %s }", fl.cond.c_str(), fl.extra, fl.pre.c_str(), jmp.c_str()));
            else w("    " + fl.pre + " " + jmp);
        }
        bool term = fl.has && fl.term;
        if (!term) {
            auto nx = std::next(it);
            uint32_t want = KEY(b, a + i.d.len);
            if (nx == ordered_ins.end() || nx->first != want) w(F("    pc = 0x%04X; goto dispatch;", a + i.d.len));
        }
    }
    w("}");
    return o;
}


// ---------------------------------------------------------------- function-oriented code emitter
struct Names { std::map<uint32_t, string> m; };

static string sanitize(const string &n) {
    string o;
    for (char c : n) o += (isalnum((unsigned char)c) || c == '_') ? c : '_';
    if (o.empty() || isdigit((unsigned char)o[0])) o = "_" + o;
    return o;
}

// Lines use "[bank:]address name" (RGBDS .sym files are also supported); ';' starts a comment.
static Names default_names() { // Standard SM83 vectors.
    Names nm;
    for (int v = 0; v < 0x40; v += 8) nm.m[KEY(0, v)] = F("rst_%02X", v);
    nm.m[KEY(0, 0x40)] = "irq_vblank"; nm.m[KEY(0, 0x48)] = "irq_lcd_stat"; nm.m[KEY(0, 0x50)] = "irq_timer";
    nm.m[KEY(0, 0x58)] = "irq_serial"; nm.m[KEY(0, 0x60)] = "irq_joypad"; nm.m[KEY(0, 0x100)] = "entry_point";
    return nm;
}
static Names load_names(const string &path) {
    Names nm = default_names();
    std::ifstream f(path);
    string ln;
    while (std::getline(f, ln)) {
        size_t c = ln.find(';');
        if (c != string::npos) ln.resize(c);
        char name[256];
        unsigned b = 0, a = 0;
        if (sscanf(ln.c_str(), "%x:%x %255s", &b, &a, name) == 3) nm.m[KEY((int)b, (int)a)] = sanitize(name);
        else if (sscanf(ln.c_str(), "%x %255s", &a, name) == 2) nm.m[KEY(0, (int)a)] = sanitize(name);
    }
    return nm;
}

static string fn_name(const Names &nm, int b, int a) {
    auto it = nm.m.find(KEY(b, a));
    if (it != nm.m.end()) return it->second;
    return b ? F("fn_%02X_%04X", b, a) : F("fn_%04X", a);
}
static string loc_name(const Names &nm, int b, int a) {
    auto it = nm.m.find(KEY(b, a));
    if (it != nm.m.end()) return it->second;
    return b ? F("loc_%02X_%04X", b, a) : F("loc_%04X", a);
}

static string emit_c_functions(const Rom &rom, const std::map<uint32_t, Ins> &legacy_ins, const std::set<uint32_t> &heads,
                               const std::vector<uint32_t> &entry_keys, const Names &nm,
                               string *names_tpl, const N0RecProgram *ir = nullptr) {
    std::map<uint32_t, Ins> ordered_ins;
    if (ir) {
        for (size_t i = 0; i < ir->instruction_count; ++i) {
            const N0RecInstruction &instruction = ir->instructions[i];
            uint32_t key = KEY((int)instruction.bank, (int)instruction.address);
            auto found = legacy_ins.find(key);
            if (found != legacy_ins.end()) ordered_ins.emplace(key, found->second);
        }
    } else {
        ordered_ins = legacy_ins;
    }

    // 1) Function roots: entry points and CALL/RST targets.
    std::set<uint32_t> roots;
    for (uint32_t k : entry_keys) if (ordered_ins.count(k)) roots.insert(k);
    for (auto &kv : ordered_ins) {
        const Flow &fl = kv.second.d.fl;
        if (fl.has && fl.kind == "call" && fl.tgt >= 0) {
            int tb = rom.ctx_bank(fl.tgt, kv.second.bank);
            if (tb >= 0 && ordered_ins.count(KEY(tb, fl.tgt))) roots.insert(KEY(tb, fl.tgt));
        }
    }
    auto succs = [&](const Ins &i) {
        std::vector<uint32_t> r;
        const Flow &fl = i.d.fl;
        bool term = fl.has && fl.term;
        if (!term) r.push_back(KEY(i.bank, i.addr + i.d.len));
        if (fl.has && fl.kind == "jmp" && fl.tgt >= 0) {
            int tb = rom.ctx_bank(fl.tgt, i.bank);
            if (tb >= 0) r.push_back(KEY(tb, fl.tgt));
        }
        return r;
    };
    // 2) Assign ownership: seed roots, then traverse non-CALL edges.
    std::map<uint32_t, uint32_t> owner;
    for (uint32_t r : roots) owner[r] = r;
    for (uint32_t r : roots) {
        std::vector<uint32_t> st = {r};
        while (!st.empty()) {
            uint32_t n = st.back(); st.pop_back();
            for (uint32_t s : succs(ordered_ins.at(n)))
                if (ordered_ins.count(s) && !owner.count(s)) { owner[s] = r; st.push_back(s); }
        }
    }
    // 3) Region entries and labels.
    std::map<uint32_t, std::set<uint32_t>> entries; // root -> entry addresses.
    std::set<uint32_t> labeled;
    for (uint32_t r : roots) { entries[r].insert(r); labeled.insert(r); }
    for (auto &kv : ordered_ins) {
        auto ow = owner.find(kv.first);
        if (ow == owner.end()) continue;
        const Ins &i = kv.second;
        for (uint32_t s : succs(i)) {
            auto so = owner.find(s);
            if (so == owner.end()) continue;
            if (so->second != ow->second) { entries[so->second].insert(s); labeled.insert(s); }
        }
        const Flow &fl = i.d.fl;
        if (fl.has && fl.kind == "jmp" && fl.tgt >= 0) {
            int tb = rom.ctx_bank(fl.tgt, i.bank);
            if (tb >= 0 && ordered_ins.count(KEY(tb, fl.tgt))) labeled.insert(KEY(tb, fl.tgt));
        }
        if (fl.has && fl.kind == "call") { // Return site.
            uint32_t rs = KEY(i.bank, i.addr + i.d.len);
            if (owner.count(rs)) { entries[owner[rs]].insert(rs); labeled.insert(rs); }
        }
    }
    std::map<uint32_t, std::vector<uint32_t>> nodes; // root -> ordered instruction nodes.
    for (auto &kv : ordered_ins) if (owner.count(kv.first)) nodes[owner[kv.first]].push_back(kv.first);
    // A fallthrough target that is not the next ordered node also needs a label.
    for (auto &rv : nodes)
        for (size_t j = 0; j < rv.second.size(); j++) {
            const Ins &i = ordered_ins.at(rv.second[j]);
            bool term = i.d.fl.has && i.d.fl.term;
            uint32_t want = KEY(i.bank, i.addr + i.d.len);
            if (!term && (j + 1 >= rv.second.size() || rv.second[j + 1] != want) && owner.count(want) && owner[want] == rv.first) labeled.insert(want);
        }

    string o;
    auto w = [&](const string &x) { o += x; o += '\n'; };
    w("/* Generated by n0rec-build (--style functions). Each function is a ROM region between CALL/RET.");
    w(" * fn_XXXX(pc) executes code and returns the address at which execution should continue (CALL/RET/cross-function branch).");
    w(" * Names come from names.txt (--names). ROM data is read through rd(); registers are RA..RL and flags are FZ/FN/FH/FC. */");
    w("#include \"gb_rt.h\"");
    w(F("const uint32_t GEN_ROM_CRC32 = 0x%08Xu;", rom.crc));
    w(F("const int GEN_TARGET_CGB = %d;", g_target_cgb));
    w(F("const char *const GEN_ROM_TITLE = \"%s\";", rom.title.c_str()));
    w(F("const int GEN_NUM_INSTR = %d;", (int)ordered_ins.size()));
    w("");
    for (uint32_t r : roots) w(F("static uint32_t %s(uint32_t pc);", fn_name(nm, ordered_ins.at(r).bank, ordered_ins.at(r).addr).c_str()));
    w("");
    if (names_tpl) {
        *names_tpl = "; N0Rec names.txt: rename functions and labels, then run n0rec-build with --names names.txt\n"
                     "; format: [bank:]address name (RGBDS .sym is also supported)\n";
        for (uint32_t r : roots) {
            const Ins &i = ordered_ins.at(r);
            *names_tpl += F("%02X:%04X %s  ; %d instructions\n", i.bank, i.addr, fn_name(nm, i.bank, i.addr).c_str(), (int)nodes[r].size());
        }
    }
    for (uint32_t r : roots) {
        const Ins &ri = ordered_ins.at(r);
        auto &ns = nodes[r];
        w(F("/* ---- %s  (%02X:%04X, %d instructions) ---- */", fn_name(nm, ri.bank, ri.addr).c_str(), ri.bank, ri.addr, (int)ns.size()));
        w(F("static uint32_t %s(uint32_t pc) {", fn_name(nm, ri.bank, ri.addr).c_str()));
        if (entries[r].size() > 1) {
            w("    switch (pc) {");
            for (uint32_t e : entries[r]) w(F("    case 0x%04X: goto %s;", e & 0xFFFF, loc_name(nm, e >> 16, e & 0xFFFF).c_str()));
            w("    default: return pc;");
            w("    }");
        } else if (ns.front() != r) {
            w(F("    goto %s;", loc_name(nm, ri.bank, ri.addr).c_str()));
        } else {
            w("    (void)pc;");
        }
        bool after_ei = false;
        for (size_t j = 0; j < ns.size(); j++) {
            uint32_t k = ns[j];
            const Ins &i = ordered_ins.at(k);
            int b = i.bank, a = i.addr;
            w("");
            if (labeled.count(k)) w(F("%s:;", loc_name(nm, b, a).c_str()));
            w(F("    /* %04X  %s */", a, i.d.asm_.c_str()));
            if (heads.count(k)) w(F("    CHK_IRQ_RET(0x%04X);", a));
            w(F("    TRACE(0x%04X); TICK(%d);", a, i.d.cyc));
            if (!i.d.body.empty()) w("    " + i.d.body);
            if (after_ei) w("    if (ei_pend) { ei_pend = 0; IME = 1; }");
            after_ei = (i.d.asm_ == "ei");
            const Flow &fl = i.d.fl;
            if (fl.has) {
                int tb = fl.tgt >= 0 ? rom.ctx_bank(fl.tgt, b) : -1;
                string jmp;
                bool is_jmp = fl.kind == "jmp";
                if (is_jmp && fl.tgt >= 0 && tb >= 0 && owner.count(KEY(tb, fl.tgt)) && owner[KEY(tb, fl.tgt)] == r)
                    jmp = "goto " + loc_name(nm, tb, fl.tgt) + ";";
                else jmp = "return " + fl.expr + ";";
                if (!fl.cond.empty()) w(F("    if (%s) { TICK(%d); %s %s }", fl.cond.c_str(), fl.extra, fl.pre.c_str(), jmp.c_str()));
                else w("    " + fl.pre + " " + jmp);
            }
            bool term = fl.has && fl.term;
            if (!term) {
                uint32_t want = KEY(b, a + i.d.len);
                if (j + 1 >= ns.size() || ns[j + 1] != want) {
                    if (owner.count(want) && owner[want] == r) w(F("    goto %s;", loc_name(nm, want >> 16, want & 0xFFFF).c_str()));
                    else w(F("    return 0x%04X;", (a + i.d.len) & 0xFFFF));
                }
            }
        }
        w("}");
        w("");
    }
    w("/* Dispatcher: find a function by (bank, address); unknown code is executed by the interpreter. */");
    w("void gb_run(void) {");
    w("    uint32_t pc = PC;");
    w("    for (;;) {");
    w("        switch (GB_KEY(pc)) {");
    for (uint32_t r : roots)
        for (uint32_t e : entries[r])
            w(F("        case 0x%02X%04Xu: pc = %s(pc); break;", e >> 16, e & 0xFFFF, fn_name(nm, ordered_ins.at(r).bank, ordered_ins.at(r).addr).c_str()));
    w("        default: PC = pc; gb_interp_step(); pc = PC; break;");
    w("        }");
    w("    }");
    w("}");
    return o;
}


static string emit_c_humanized(const Rom &rom, const N0RecProgram &ir,
                               const std::map<uint32_t, Ins> &legacy_ins,
                               const std::set<uint32_t> &heads) {
    string output;
    auto w = [&](const string &line) { output += line; output += '\n'; };
    w("/* Generated by n0rec-build (--style humanized). */");
    w("#include \"gb_rt.h\"");
    w(F("const uint32_t GEN_ROM_CRC32 = 0x%08Xu;", rom.crc));
    w(F("const int GEN_TARGET_CGB = %d;", g_target_cgb));
    w(F("const char *const GEN_ROM_TITLE = \"%s\";", rom.title.c_str()));
    w(F("const int GEN_NUM_INSTR = %d;", (int)ir.instruction_count));
    w("");
    w("void gb_run(void) {");
    w("    uint32_t pc = PC;");
    w("    for (;;) {");
    w("        switch (GB_KEY(pc)) {");

    std::set<uint32_t> after_ei;
    for (size_t block_index = 0; block_index < ir.block_count; ++block_index) {
        const N0RecBlock &block = ir.blocks[block_index];
        const uint32_t block_key = KEY((int)block.bank, (int)block.address);
        std::vector<const Ins *> instructions;
        instructions.reserve(block.instruction_count);
        for (uint32_t i = 0; i < block.instruction_count; ++i) {
            const N0RecInstruction &meta =
                ir.instructions[block.first_instruction + i];
            const uint32_t key = KEY((int)meta.bank, (int)meta.address);
            auto found = legacy_ins.find(key);
            if (found != legacy_ins.end()) instructions.push_back(&found->second);
        }
        if (instructions.empty()) continue;

        const Ins &last = *instructions.back();
        const Flow &last_flow = last.d.fl;
        const bool self_loop = last_flow.has && last_flow.kind == "jmp" &&
            last_flow.tgt == block.address;
        const uint32_t next_address = (uint32_t)(last.addr + last.d.len) & 0xFFFFu;

        w(F("        case 0x%08Xu: { /* block %u, %02X:%04X */",
            block_key, (unsigned)block_index, block.bank, block.address));
        if (heads.count(block_key) && !self_loop)
            w(F("            CHK_IRQ(0x%04X);", block.address));

        auto emit_instruction_body = [&](const Ins &instruction) {
            const uint32_t key = KEY(instruction.bank, instruction.addr);
            w(F("            TRACE(0x%04X); TICK(%d);",
                instruction.addr, instruction.d.cyc));
            if (!instruction.d.body.empty()) w("            " + instruction.d.body);
            if (after_ei.count(key))
                w("            if (ei_pend) { ei_pend = 0; IME = 1; }");
            if (instruction.d.asm_ == "ei")
                after_ei.insert(KEY(instruction.bank,
                                    instruction.addr + instruction.d.len));
        };

        if (self_loop) {
            w("            while (1) {");
            w(F("                CHK_IRQ(0x%04X);", block.address));
            for (size_t i = 0; i + 1 < instructions.size(); ++i) {
                const Ins &instruction = *instructions[i];
                emit_instruction_body(instruction);
                if (instruction.addr >= 0x4000 && instruction.addr < 0x8000)
                    w(F("                if (rom_bank != %u) { pc = 0x%04X; goto dispatch; }",
                        instruction.bank,
                        (unsigned)((instruction.addr + instruction.d.len) & 0xFFFF)));
            }
            w(F("                TRACE(0x%04X); TICK(%d);",
                last.addr, last.d.cyc));
            if (!last_flow.cond.empty()) {
                w(F("                if (%s) {", last_flow.cond.c_str()));
                w(F("                    TICK(%d);", last_flow.extra));
                if (!last_flow.pre.empty()) w("                    " + last_flow.pre);
                w("                    continue;");
                w("                }");
                w("                break;");
            } else {
                if (last_flow.extra) w(F("                TICK(%d);", last_flow.extra));
                if (!last_flow.pre.empty()) w("                " + last_flow.pre);
                w("                continue;");
            }
            w("            }");
            w(F("            pc = 0x%04X; continue;", (unsigned)next_address));
        } else {
            for (size_t i = 0; i < instructions.size(); ++i) {
                const Ins &instruction = *instructions[i];
                const bool is_last = i + 1 == instructions.size();
                if (!is_last) {
                    emit_instruction_body(instruction);
                    if (instruction.addr >= 0x4000 && instruction.addr < 0x8000)
                        w(F("            if (rom_bank != %u) { pc = 0x%04X; goto dispatch; }",
                            instruction.bank,
                            (unsigned)((instruction.addr + instruction.d.len) & 0xFFFF)));
                    continue;
                }

                const Flow &flow = instruction.d.fl;
                emit_instruction_body(instruction);
                if (!flow.has) {
                    w(F("            pc = 0x%04X; continue;", (unsigned)next_address));
                } else {
                    string target = flow.tgt >= 0
                        ? F("0x%04X", flow.tgt & 0xFFFF)
                        : flow.expr;
                    if (!flow.cond.empty()) {
                        w(F("            if (%s) {", flow.cond.c_str()));
                        w(F("                TICK(%d);", flow.extra));
                        if (!flow.pre.empty()) w("                " + flow.pre);
                        w("                pc = " + target + ";");
                        w("            } else {");
                        w(F("                pc = 0x%04X;", (unsigned)next_address));
                        w("            }");
                        w("            continue;");
                    } else {
                        if (!flow.pre.empty()) w("            " + flow.pre);
                        w("            pc = " + target + ";");
                        w("            continue;");
                    }
                }
            }
        }
        w("        }");
    }

    w("        default: PC = pc; gb_interp_step(); pc = PC; continue;");
    w("        }");
    w("dispatch:;");
    w("    }");
    w("}");
    return output;
}

static string emit_interp() {
    string o;
    auto w = [&](const string &s) { o += s; o += '\n'; };
    w("/* Generated by n0rec-build: SM83 interpreter using the same opcode table. */");
    w("#include \"gb_rt.h\"");
    w("");
    w("void gb_interp_step(void) {");
    w("    if (IME && (IFR & IER & 0x1F)) { gb_service_irq(); return; }");
    w("    uint16_t pc0 = PC; uint8_t pend = ei_pend; uint8_t op = rd(pc0);");
    w("    gb_note_interp(pc0); TRACE(pc0);");
    w("    uint8_t n8 = 0; uint16_t n16 = 0; (void)n8; (void)n16;");
    w("    switch (op) {");
    X dyn(0, 0, 0, false);
    for (int op = 0; op < 256; op++) {
        if (op == 0xCB) continue;
        Dec d = decode(op, dyn);
        if (!d.valid) { w(F("    case 0x%02X: gb_invalid(0x%02X, pc0); break;", op, op)); continue; }
        w(F("    case 0x%02X: { /* %s */", op, d.asm_.c_str()));
        if (d.len >= 2) w("        n8 = rd(pc0 + 1);");
        if (d.len == 3) w("        n16 = n8 | (rd(pc0 + 2) << 8);");
        w(F("        PC = pc0 + %d; TICK(%d);", d.len, d.cyc));
        if (!d.body.empty()) w("        " + d.body);
        if (d.fl.has) {
            string jt = "PC = " + d.fl.expr + ";";
            if (!d.fl.cond.empty()) w(F("        if (%s) { TICK(%d); %s %s }", d.fl.cond.c_str(), d.fl.extra, d.fl.pre.c_str(), jt.c_str()));
            else w("        " + d.fl.pre + " " + jt);
        }
        w("        break; }");
    }
    w("    case 0xCB: {");
    w("        uint8_t cb = rd(pc0 + 1); PC = pc0 + 2;");
    w("        switch (cb) {");
    for (int cb = 0; cb < 256; cb++) {
        Dec d = decode(0xCB, dyn, cb);
        w(F("        case 0x%02X: TICK(%d); %s break;", cb, d.cyc, d.body.c_str()));
    }
    w("        }");
    w("        break; }");
    w("    }");
    w("    if (pend) { IME = 1; ei_pend = 0; }");
    w("}");
    return o;
}

static string emit_disasm(const Rom &rom, const std::map<uint32_t, Ins> &ins) {
    string o = F("; N0Rec GB disasm: %s  crc32=%08X  banks=%d\n", rom.title.c_str(), rom.crc, rom.nbanks);
    bool have = false;
    uint32_t prev = 0;
    for (auto &kv : ins) {
        const Ins &i = kv.second;
        if (have && prev != kv.first) o += "\n";
        string hex;
        for (size_t k = 0; k < i.raw.size(); k++) hex += F(k ? " %02x" : "%02x", i.raw[k]);
        o += F("%02X:%04X  %-9s %s\n", i.bank, i.addr, hex.c_str(), i.d.asm_.c_str());
        prev = KEY(i.bank, i.addr + i.d.len);
        have = true;
    }
    return o;
}

static string emit_rom_data(const Rom &rom) {
    string o = "/* User-supplied ROM embedded with --embed-rom. Do not commit this file. */\n#include <stddef.h>\n#include <stdint.h>\n";
    o += F("const size_t GEN_ROM_SIZE = %zu;\nconst uint8_t GEN_ROM_DATA[] = {", rom.data.size());
    for (size_t i = 0; i < rom.data.size(); i++) o += F("%s%u,", i % 32 ? "" : "\n", rom.data[i]);
    o += "\n};\n";
    return o;
}

static string emit_cmake(bool embed) {
    string o =
        "cmake_minimum_required(VERSION 3.16)\n"
        "project(game C CXX)\n"
        "set(CMAKE_C_STANDARD 11)\n"
        "set(CMAKE_CXX_STANDARD 17)\n"
        "if(NOT CMAKE_BUILD_TYPE)\n  set(CMAKE_BUILD_TYPE Release)\nendif()\n"
        "# Frontend: sdl3 (default) | qt6 | headless (windowless test mode)\n"
        "set(N0REC_FRONTEND \"sdl3\" CACHE STRING \"sdl3 | qt6 | headless\")\n"
        "set(SRC game_gen.c gb_interp.c runtime/gb_rt.c runtime/apu.c runtime/config.c";
    if (embed) o += " rom_data.c";
    o += ")\n"
         "if(N0REC_FRONTEND STREQUAL \"qt6\")\n"
         "  find_package(Qt6 REQUIRED COMPONENTS Widgets Multimedia)\n"
         "  add_executable(game ${SRC} runtime/main_qt.cpp)\n"
         "  target_link_libraries(game PRIVATE Qt6::Widgets Qt6::Multimedia)\n"
         "  if(WIN32)\n    set_target_properties(game PROPERTIES WIN32_EXECUTABLE ON)\n  endif()\n"
         "else()\n"
         "  add_executable(game ${SRC} runtime/main.c)\n"
         "  if(N0REC_FRONTEND STREQUAL \"headless\")\n    target_compile_definitions(game PRIVATE N0REC_HEADLESS)\n"
         "  else()\n    find_package(SDL3 REQUIRED CONFIG)\n    target_link_libraries(game PRIVATE SDL3::SDL3)\n  endif()\n"
         "endif()\n"
         "target_include_directories(game PRIVATE runtime)\n"
         "if(NOT MSVC AND NOT WIN32)\n  target_link_libraries(game PRIVATE m)\nendif()\n"
         "if(NOT MSVC)\n  target_compile_options(game PRIVATE $<$<COMPILE_LANGUAGE:C>:-O2 -Wno-unused-label>)\nendif()\n";
    if (embed) o += "target_compile_definitions(game PRIVATE N0REC_EMBED_ROM)\n";
    return o;
}

static void write_file(const fs::path &p, const string &s) {
    std::ofstream f(p, std::ios::binary);
    f << s;
}

static fs::path find_runtime(const char *argv0, const string &user) {
    std::vector<fs::path> c;
    if (!user.empty()) c.push_back(user);
    fs::path exe = fs::absolute(argv0).parent_path();
    c.push_back(exe / "runtime" / "gb");
    c.push_back(exe / ".." / "runtime" / "gb");
    c.push_back(exe / ".." / ".." / "runtime" / "gb");
    c.push_back(N0REC_RUNTIME_DIR);
    for (auto &p : c)
        if (!p.empty() && fs::exists(p / "gb_rt.c")) return p;
    return {};
}


struct RuntimeTrace {
    std::vector<std::pair<int, int>> seeds;
    std::set<std::pair<uint32_t, uint32_t>> edges;
};

static string shell_quote(const string &value) {
#ifdef _WIN32
    string quoted = "\"";
    for (char c : value) {
        if (c == '"') quoted += "\\\"";
        else quoted += c;
    }
    quoted += "\"";
    return quoted;
#else
    string quoted = "'";
    for (char c : value) {
        if (c == '\'') quoted += "'\\''";
        else quoted += c;
    }
    quoted += "'";
    return quoted;
#endif
}

static bool run_command(const string &command) {
    return std::system(command.c_str()) == 0;
}

static bool run_autotrace(const Rom &rom, const fs::path &runtime,
                          const string &rom_path, int frame_count,
                          RuntimeTrace *result, string &error) {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const fs::path temp = fs::temp_directory_path() /
        F("n0rec-autotrace-%lld", (long long)stamp);
    const fs::path project = temp / "project";
    const fs::path build = project / "build";
    const fs::path binary =
#ifdef _WIN32
        build / "game.exe";
#else
        build / "game";
#endif
    const char *runtime_files[] = {
        "gb_rt.h", "gb_rt.c", "apu.c", "config.h", "config.c", "main.c", "main_qt.cpp"
    };
    const std::vector<std::vector<string>> patterns = {
        {}, {"--press", "1:R"}, {"--press", "1:L"}, {"--press", "1:U"},
        {"--press", "1:D"}, {"--press", "1:A"}, {"--press", "1:B"},
        {"--press", "1:AS"}, {"--press", "1:RL"}
    };
    std::set<std::pair<int, int>> unique_seeds;
    std::error_code ec;

    try {
        fs::create_directories(project / "runtime");
        for (const char *name : runtime_files)
            fs::copy_file(runtime / name, project / "runtime" / name,
                          fs::copy_options::overwrite_existing);
        const std::map<uint32_t, Ins> no_instructions;
        const std::set<uint32_t> no_heads;
        write_file(project / "game_gen.c", emit_c(rom, no_instructions, no_heads));
        write_file(project / "gb_interp.c", emit_interp());
        write_file(project / "CMakeLists.txt", emit_cmake(false));

        string configure = "cmake -S " + shell_quote(project.string()) +
            " -B " + shell_quote(build.string()) + " -DN0REC_FRONTEND=headless";
        if (!run_command(configure)) {
            error = "CMake configuration failed for the interpreter-only autotrace project";
            fs::remove_all(temp, ec);
            return false;
        }
        string compile = "cmake --build " + shell_quote(build.string()) + " --parallel 2";
        if (!run_command(compile)) {
            error = "build failed for the interpreter-only autotrace project";
            fs::remove_all(temp, ec);
            return false;
        }

        for (size_t run = 0; run < patterns.size(); ++run) {
            const fs::path seed_file = temp / F("seeds-%zu.txt", run);
            const fs::path edge_file = temp / F("edges-%zu.txt", run);
            string command;
#ifdef _WIN32
            command = "set \"N0REC_SEEDS=" + seed_file.string() +
                "\" && set \"N0REC_TRACE_EDGES=" + edge_file.string() +
                "\" && " + shell_quote(binary.string());
#else
            command = "N0REC_SEEDS=" + shell_quote(seed_file.string()) +
                " N0REC_TRACE_EDGES=" + shell_quote(edge_file.string()) +
                " " + shell_quote(binary.string());
#endif
            command += " --frames " + std::to_string(frame_count);
            for (const string &argument : patterns[run])
                command += " " + shell_quote(argument);
            command += " " + shell_quote(fs::absolute(rom_path).string());
            if (!run_command(command)) {
                error = F("interpreter autotrace run %zu failed", run + 1);
                fs::remove_all(temp, ec);
                return false;
            }

            {
                std::ifstream input(seed_file);
                string line;
                while (std::getline(input, line)) {
                    unsigned int bank = 0, address = 0;
                    if (sscanf(line.c_str(), "%x:%x", &bank, &address) == 2)
                        unique_seeds.insert({(int)bank, (int)address});
                }
            }
            {
                std::ifstream input(edge_file);
                string line;
                while (std::getline(input, line)) {
                    unsigned int from_bank = 0, from_address = 0;
                    unsigned int to_bank = 0, to_address = 0;
                    if (sscanf(line.c_str(), "EDGE %x:%x %x:%x",
                               &from_bank, &from_address,
                               &to_bank, &to_address) == 4) {
                        result->edges.insert({
                            KEY(from_bank, from_address),
                            KEY(to_bank, to_address)
                        });
                    }
                }
            }
        }
    } catch (const std::exception &exception) {
        error = F("autotrace failed: %s", exception.what());
        fs::remove_all(temp, ec);
        return false;
    }

    result->seeds.assign(unique_seeds.begin(), unique_seeds.end());
    fs::remove_all(temp, ec);
    if (result->seeds.empty()) {
        error = "autotrace completed but the interpreter reported no executed ROM addresses";
        return false;
    }
    return true;
}

int main(int argc, char **argv) {
    string rompath, out, seeds, disasm, rtdir, style = "functions", namesf, target, dump_cfg;
    bool no_recomp = false, embed = false, autotrace = false;
    int trace_frames = 60;
    for (int i = 1; i < argc; i++) {
        string a = argv[i];
        auto next = [&]() -> string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "-o" || a == "--out") out = next();
        else if (a == "--seeds") seeds = next();
        else if (a == "--disasm") disasm = next();
        else if (a == "--runtime") rtdir = next();
        else if (a == "--style") style = next();
        else if (a == "--names") namesf = next();
        else if (a == "--target") target = next();
        else if (a == "--dump-cfg") dump_cfg = next();
        else if (a == "--autotrace") autotrace = true;
        else if (a == "--trace-frames") trace_frames = std::atoi(next().c_str());
        else if (a == "--no-recomp") no_recomp = true;
        else if (a == "--embed-rom") embed = true;
        else if (a[0] != '-') rompath = a;
        else { fprintf(stderr, "unknown option: %s\n", a.c_str()); return 1; }
    }
    if (style == "macroC" || style == "macroc") style = "flat";
    if (style == "dragon" || style == "master") style = "humanized";
    if (style != "flat" && style != "functions" && style != "humanized") {
        fprintf(stderr, "unsupported style '%s'; available styles: functions, flat (macroC), humanized (dragon/master)\n", style.c_str());
        return 1;
    }
    if (rompath.empty() || out.empty()) {
        fprintf(stderr, "n0rec-gb game.gb -o out_dir --target gb|gbc [--style functions|flat|macroC|humanized|dragon|master] [--names names.txt] [--seeds f] [--disasm f] [--dump-cfg cfg.json] [--autotrace] [--trace-frames N] [--embed-rom] [--no-recomp] [--runtime dir]\n");
        return 1;
    }
    std::ifstream f(rompath, std::ios::binary);
    if (!f) { fprintf(stderr, "cannot open %s\n", rompath.c_str()); return 1; }
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (data.size() < 0x150) { fprintf(stderr, "ROM is too small\n"); return 1; }
    Rom rom(data);
    if (target == "nes") {
        fprintf(stderr, "NES native C generation is not implemented yet; no project was generated.\n");
        return 1;
    }
    if (target != "gb" && target != "gbc") {
        fprintf(stderr, "select a target: --target gb (DMG) or --target gbc (Game Boy Color).\n");
        fprintf(stderr, "ROM header byte 0x143 = 0x%02X (%s)\n", data[0x143],
                data[0x143] == 0xC0 ? "GBC only" : data[0x143] == 0x80 ? "GBC with DMG compatibility" : "standard GB");
        return 1;
    }
    g_target_cgb = target == "gbc";

    std::vector<std::pair<int, int>> sd;
    if (!seeds.empty()) {
        std::ifstream sf(seeds);
        string ln;
        while (std::getline(sf, ln)) {
            if (ln.empty() || ln[0] == '#') continue;
            int b, a;
            if (sscanf(ln.c_str(), "%x:%x", &b, &a) == 2) sd.push_back({b, a});
        }
    }
    if (trace_frames < 1 || trace_frames > 36000) {
        fprintf(stderr, "--trace-frames must be between 1 and 36000\n");
        return 1;
    }
    if (autotrace && no_recomp) {
        fprintf(stderr, "--autotrace cannot be combined with --no-recomp\n");
        return 1;
    }

    fs::path rt = find_runtime(argv[0], rtdir);
    if (rt.empty()) { fprintf(stderr, "runtime/gb was not found (specify --runtime)\n"); return 1; }

    RuntimeTrace runtime_trace;
    if (autotrace) {
        string trace_error;
        if (!run_autotrace(rom, rt, rompath, trace_frames, &runtime_trace, trace_error)) {
            fprintf(stderr, "autotrace failed: %s\n", trace_error.c_str());
            return 1;
        }
        sd.insert(sd.end(), runtime_trace.seeds.begin(), runtime_trace.seeds.end());
        printf("autotrace: runs=%zu executed_addresses=%zu observed_edges=%zu\n",
               (size_t)9, runtime_trace.seeds.size(), runtime_trace.edges.size());
    }

    std::map<uint32_t, Ins> ins;
    std::set<uint32_t> heads;
    if (!no_recomp) discover(rom, sd, ins, heads);
    fs::create_directories(fs::path(out) / "runtime");
    for (const char *n : {"gb_rt.h", "gb_rt.c", "apu.c", "config.h", "config.c", "main.c", "main_qt.cpp"})
        fs::copy_file(rt / n, fs::path(out) / "runtime" / n, fs::copy_options::overwrite_existing);
    std::vector<uint32_t> ek = {KEY(0, 0x100), KEY(0, 0x40), KEY(0, 0x48), KEY(0, 0x50), KEY(0, 0x58), KEY(0, 0x60)};
    for (int v = 0; v < 0x40; v += 8) ek.push_back(KEY(0, v));
    for (auto &sdd : sd) ek.push_back(KEY(sdd.first, sdd.second));

    N0RecProgram shared_ir;
    string ir_error;
    if (!build_ir(rom, ins, heads, ek, runtime_trace.edges, &shared_ir, ir_error)) {
        fprintf(stderr, "IR construction failed: %s\n", ir_error.c_str());
        return 1;
    }
    if (!dump_cfg.empty())
        write_file(dump_cfg, emit_ir_json(shared_ir));

    if (style == "flat") {
        write_file(fs::path(out) / "game_gen.c", emit_c(rom, ins, heads, &shared_ir));
    } else if (style == "humanized") {
        write_file(fs::path(out) / "game_gen.c",
                   emit_c_humanized(rom, shared_ir, ins, heads));
    } else {
        Names nm = default_names();
        fs::path np = namesf.empty() ? fs::path(out) / "names.txt" : fs::path(namesf);
        if (fs::exists(np)) nm = load_names(np.string());
        string tpl;
        write_file(fs::path(out) / "game_gen.c", emit_c_functions(rom, ins, heads, ek, nm, &tpl, &shared_ir));
        if (!fs::exists(np) && !tpl.empty()) write_file(np, tpl);
    }
    n0rec_ir_free(&shared_ir);
    write_file(fs::path(out) / "gb_interp.c", emit_interp());
    write_file(fs::path(out) / "CMakeLists.txt", emit_cmake(embed));
    if (embed) write_file(fs::path(out) / "rom_data.c", emit_rom_data(rom));
    if (!disasm.empty()) write_file(disasm, emit_disasm(rom, ins));
    printf("'%s': cartridge=0x%02X banks=%d instructions=%d crc32=%08X\n", rom.title.c_str(), rom.cart, rom.nbanks, (int)ins.size(), rom.crc);
    printf("project: %s\n  cmake -S %s -B %s/build && cmake --build %s/build\n", out.c_str(), out.c_str(), out.c_str(), out.c_str());
    return 0;
}
