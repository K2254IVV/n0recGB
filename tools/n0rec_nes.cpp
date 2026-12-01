// MASTER844: conservative 6502/NES analyzer with runtime-guided path discovery.
// This tool currently exports disassembly and CFG data; native NES C code generation is in progress.
#include "nes.h"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <map>
#include <queue>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using std::string;

struct TraceState {
    std::set<uint16_t> pcs;
    std::set<std::pair<uint16_t, uint16_t>> edges;
    uint16_t previous = 0;
    bool has_previous = false;
};

static void trace_instruction(uint16_t pc, uint64_t cycles, void *user_data) {
    (void)cycles;
    auto *trace = static_cast<TraceState *>(user_data);
    if (trace->has_previous) trace->edges.emplace(trace->previous, pc);
    trace->pcs.insert(pc);
    trace->previous = pc;
    trace->has_previous = true;
}

static bool parse_seed(const string &line, uint16_t &address) {
    const size_t end = line.find_first_of(" #;\t");
    string value = line.substr(0, end);
    if (value.empty()) return false;
    const size_t colon = value.rfind(':');
    if (colon != string::npos) value = value.substr(colon + 1);
    if (!value.empty() && value[0] == '$') value.erase(0, 1);
    char *tail = nullptr;
    const unsigned long parsed = std::strtoul(value.c_str(), &tail, 16);
    if (!tail || *tail || parsed > 0xffff) return false;
    address = static_cast<uint16_t>(parsed);
    return true;
}

static void collect_runtime_trace(const string &rom_path, int frames, TraceState &trace, int &incomplete_runs) {
    static const uint8_t input_patterns[] = {
        0x00, 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x0f, 0xf0
    };
    for (uint8_t buttons : input_patterns) {
        Nes *runtime = nes_create();
        if (!runtime) {
            ++incomplete_runs;
            continue;
        }
        char error[256] = {};
        if (!nes_load_ines(runtime, rom_path.c_str(), error, sizeof error)) {
            std::fprintf(stderr, "MASTER844: auto-trace unavailable: %s\n", error);
            nes_destroy(runtime);
            ++incomplete_runs;
            return;
        }
        trace.has_previous = false;
        nes_set_trace_callback(runtime, trace_instruction, &trace);
        nes_set_controller(runtime, buttons);
        bool complete = true;
        for (int frame = 0; frame < frames; ++frame) {
            if (!nes_run_frame(runtime)) {
                complete = false;
                break;
            }
        }
        if (!complete) ++incomplete_runs;
        nes_destroy(runtime);
    }
}

struct Op {
    const char *name = "???";
    int len = 1;
    const char *mode = "imp";
    const char *flow = "";
};
struct Ins {
    uint16_t pc = 0;
    uint8_t op = 0;
    Op d;
    uint16_t target = 0;
    bool has_target = false;
};
static Op ops[256];

static void put(int code, const char *name, const char *mode = "imp", const char *flow = "") {
    int len = 1;
    if (!strcmp(mode, "imm") || !strcmp(mode, "zp") || !strcmp(mode, "zpx") ||
        !strcmp(mode, "zpy") || !strcmp(mode, "indx") || !strcmp(mode, "indy") ||
        !strcmp(mode, "rel")) len = 2;
    if (!strcmp(mode, "abs") || !strcmp(mode, "absx") || !strcmp(mode, "absy") ||
        !strcmp(mode, "ind")) len = 3;
    ops[code] = {name, len, mode, flow};
}

static void init_ops() {
#define O(...) put(__VA_ARGS__)
#define F(c,n,m,f) put(c,n,m,f)
    O(0x00,"BRK"); O(0x01,"ORA","indx"); O(0x05,"ORA","zp"); O(0x06,"ASL","zp"); O(0x08,"PHP"); O(0x09,"ORA","imm"); O(0x0a,"ASL","acc"); O(0x0d,"ORA","abs"); O(0x0e,"ASL","abs");
    F(0x10,"BPL","rel","branch"); O(0x11,"ORA","indy"); O(0x15,"ORA","zpx"); O(0x16,"ASL","zpx"); O(0x18,"CLC"); O(0x19,"ORA","absy"); O(0x1d,"ORA","absx"); O(0x1e,"ASL","absx");
    F(0x20,"JSR","abs","call"); O(0x21,"AND","indx"); O(0x24,"BIT","zp"); O(0x25,"AND","zp"); O(0x26,"ROL","zp"); O(0x28,"PLP"); O(0x29,"AND","imm"); O(0x2a,"ROL","acc"); O(0x2c,"BIT","abs"); O(0x2d,"AND","abs"); O(0x2e,"ROL","abs");
    F(0x30,"BMI","rel","branch"); O(0x31,"AND","indy"); O(0x35,"AND","zpx"); O(0x36,"ROL","zpx"); O(0x38,"SEC"); O(0x39,"AND","absy"); O(0x3d,"AND","absx"); O(0x3e,"ROL","absx");
    F(0x40,"RTI","imp","ret"); O(0x41,"EOR","indx"); O(0x45,"EOR","zp"); O(0x46,"LSR","zp"); O(0x48,"PHA"); O(0x49,"EOR","imm"); O(0x4a,"LSR","acc"); F(0x4c,"JMP","abs","jmp"); O(0x4d,"EOR","abs"); O(0x4e,"LSR","abs");
    F(0x50,"BVC","rel","branch"); O(0x51,"EOR","indy"); O(0x55,"EOR","zpx"); O(0x56,"LSR","zpx"); O(0x58,"CLI"); O(0x59,"EOR","absy"); O(0x5d,"EOR","absx"); O(0x5e,"LSR","absx");
    F(0x60,"RTS","imp","ret"); O(0x61,"ADC","indx"); O(0x65,"ADC","zp"); O(0x66,"ROR","zp"); O(0x68,"PLA"); O(0x69,"ADC","imm"); O(0x6a,"ROR","acc"); F(0x6c,"JMP","ind","jmp-indirect"); O(0x6d,"ADC","abs"); O(0x6e,"ROR","abs");
    F(0x70,"BVS","rel","branch"); O(0x71,"ADC","indy"); O(0x75,"ADC","zpx"); O(0x76,"ROR","zpx"); O(0x78,"SEI"); O(0x79,"ADC","absy"); O(0x7d,"ADC","absx"); O(0x7e,"ROR","absx");
    O(0x81,"STA","indx"); O(0x84,"STY","zp"); O(0x85,"STA","zp"); O(0x86,"STX","zp"); O(0x88,"DEY"); O(0x8a,"TXA"); O(0x8c,"STY","abs"); O(0x8d,"STA","abs"); O(0x8e,"STX","abs");
    F(0x90,"BCC","rel","branch"); O(0x91,"STA","indy"); O(0x94,"STY","zpx"); O(0x95,"STA","zpx"); O(0x96,"STX","zpy"); O(0x98,"TYA"); O(0x99,"STA","absy"); O(0x9a,"TXS"); O(0x9d,"STA","absx");
    O(0xa0,"LDY","imm"); O(0xa1,"LDA","indx"); O(0xa2,"LDX","imm"); O(0xa4,"LDY","zp"); O(0xa5,"LDA","zp"); O(0xa6,"LDX","zp"); O(0xa8,"TAY"); O(0xa9,"LDA","imm"); O(0xaa,"TAX"); O(0xac,"LDY","abs"); O(0xad,"LDA","abs"); O(0xae,"LDX","abs");
    F(0xb0,"BCS","rel","branch"); O(0xb1,"LDA","indy"); O(0xb4,"LDY","zpx"); O(0xb5,"LDA","zpx"); O(0xb6,"LDX","zpy"); O(0xb8,"CLV"); O(0xb9,"LDA","absy"); O(0xba,"TSX"); O(0xbc,"LDY","absx"); O(0xbd,"LDA","absx"); O(0xbe,"LDX","absy");
    O(0xc0,"CPY","imm"); O(0xc1,"CMP","indx"); O(0xc4,"CPY","zp"); O(0xc5,"CMP","zp"); O(0xc6,"DEC","zp"); O(0xc8,"INY"); O(0xc9,"CMP","imm"); O(0xca,"DEX"); O(0xcc,"CPY","abs"); O(0xcd,"CMP","abs"); O(0xce,"DEC","abs");
    F(0xd0,"BNE","rel","branch"); O(0xd1,"CMP","indy"); O(0xd5,"CMP","zpx"); O(0xd6,"DEC","zpx"); O(0xd8,"CLD"); O(0xd9,"CMP","absy"); O(0xdd,"CMP","absx"); O(0xde,"DEC","absx");
    O(0xe0,"CPX","imm"); O(0xe1,"SBC","indx"); O(0xe4,"CPX","zp"); O(0xe5,"SBC","zp"); O(0xe6,"INC","zp"); O(0xe8,"INX"); O(0xe9,"SBC","imm"); O(0xea,"NOP"); O(0xec,"CPX","abs"); O(0xed,"SBC","abs"); O(0xee,"INC","abs");
    F(0xf0,"BEQ","rel","branch"); O(0xf1,"SBC","indy"); O(0xf5,"SBC","zpx"); O(0xf6,"INC","zpx"); O(0xf8,"SED"); O(0xf9,"SBC","absy"); O(0xfd,"SBC","absx"); O(0xfe,"INC","absx");
#undef O
#undef F
}

static uint8_t byte(const std::vector<uint8_t> &prg, uint16_t address) {
    return prg[(address - 0x8000) % prg.size()];
}
static uint16_t word(const std::vector<uint8_t> &prg, uint16_t address) {
    return byte(prg, address) | (uint16_t(byte(prg, static_cast<uint16_t>(address + 1))) << 8);
}
static string operand(const std::vector<uint8_t> &prg, uint16_t pc, const Op &op) {
    const uint8_t b = byte(prg, static_cast<uint16_t>(pc + 1));
    const uint16_t w = word(prg, static_cast<uint16_t>(pc + 1));
    char out[32];
    if (!strcmp(op.mode, "imp")) return "";
    if (!strcmp(op.mode, "acc")) return "A";
    if (!strcmp(op.mode, "imm")) { std::snprintf(out, sizeof out, "#$%02X", b); return out; }
    if (!strcmp(op.mode, "rel")) { std::snprintf(out, sizeof out, "$%04X", static_cast<uint16_t>(pc + 2 + static_cast<int8_t>(b))); return out; }
    if (!strcmp(op.mode, "zp")) { std::snprintf(out, sizeof out, "$%02X", b); return out; }
    if (!strcmp(op.mode, "zpx")) { std::snprintf(out, sizeof out, "$%02X,X", b); return out; }
    if (!strcmp(op.mode, "zpy")) { std::snprintf(out, sizeof out, "$%02X,Y", b); return out; }
    if (!strcmp(op.mode, "abs")) { std::snprintf(out, sizeof out, "$%04X", w); return out; }
    if (!strcmp(op.mode, "absx")) { std::snprintf(out, sizeof out, "$%04X,X", w); return out; }
    if (!strcmp(op.mode, "absy")) { std::snprintf(out, sizeof out, "$%04X,Y", w); return out; }
    if (!strcmp(op.mode, "ind")) { std::snprintf(out, sizeof out, "($%04X)", w); return out; }
    if (!strcmp(op.mode, "indx")) { std::snprintf(out, sizeof out, "($%02X,X)", b); return out; }
    if (!strcmp(op.mode, "indy")) { std::snprintf(out, sizeof out, "($%02X),Y", b); return out; }
    return "";
}

int main(int argc, char **argv) {
    if (argc < 2) {
        std::fprintf(stderr, "MASTER844: n0rec-nes ROM.nes [--asm out.asm] [--cfg out.dot] [--seeds input.txt] [--autotrace] [--trace-frames N] [--trace output.trace]\n");
        return 2;
    }
    const string rom_path = argv[1];
    string asm_path, cfg_path, seeds_path, trace_path;
    bool auto_trace = false;
    int trace_frames = 30;
    for (int i = 2; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--asm") && i + 1 < argc) asm_path = argv[++i];
        else if (!std::strcmp(argv[i], "--cfg") && i + 1 < argc) cfg_path = argv[++i];
        else if (!std::strcmp(argv[i], "--seeds") && i + 1 < argc) seeds_path = argv[++i];
        else if (!std::strcmp(argv[i], "--trace") && i + 1 < argc) trace_path = argv[++i];
        else if (!std::strcmp(argv[i], "--trace-frames") && i + 1 < argc) trace_frames = std::max(1, std::atoi(argv[++i]));
        else if (!std::strcmp(argv[i], "--autotrace")) auto_trace = true;
        else { std::fprintf(stderr, "MASTER844: unknown or incomplete option: %s\n", argv[i]); return 2; }
    }

    std::ifstream file(rom_path, std::ios::binary);
    if (!file) { std::fprintf(stderr, "cannot open ROM: %s\n", rom_path.c_str()); return 1; }
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(file)), {});
    if (data.size() < 16 || data[0] != 'N' || data[1] != 'E' || data[2] != 'S' || data[3] != 0x1a) {
        std::fprintf(stderr, "not an iNES image\n");
        return 1;
    }
    const int mapper = (data[6] >> 4) | (data[7] & 0xf0);
    const size_t prg_offset = 16 + ((data[6] & 4) ? 512 : 0);
    const size_t prg_size = static_cast<size_t>(data[4]) * 16384;
    if (mapper != 0 || (data[4] != 1 && data[4] != 2) || prg_offset + prg_size > data.size()) {
        std::fprintf(stderr, "MASTER844 initial pass supports NROM mapper 0 only\n");
        return 1;
    }

    std::vector<uint8_t> prg(data.begin() + prg_offset, data.begin() + prg_offset + prg_size);
    init_ops();
    const uint16_t reset = word(prg, 0xfffc);
    const uint16_t nmi = word(prg, 0xfffa);
    const uint16_t irq = word(prg, 0xfffe);

    std::set<uint16_t> manual_seeds;
    if (!seeds_path.empty()) {
        std::ifstream seeds_file(seeds_path);
        if (!seeds_file) { std::fprintf(stderr, "cannot open seed file: %s\n", seeds_path.c_str()); return 1; }
        string line;
        while (std::getline(seeds_file, line)) {
            uint16_t address = 0;
            if (parse_seed(line, address) && address >= 0x8000) manual_seeds.insert(address);
        }
    }

    TraceState trace;
    int incomplete_trace_runs = 0;
    if (auto_trace) collect_runtime_trace(rom_path, trace_frames, trace, incomplete_trace_runs);

    std::map<uint16_t, Ins> instructions;
    std::set<uint16_t> roots = {reset, nmi, irq};
    std::set<uint16_t> routine_roots = roots;
    roots.insert(manual_seeds.begin(), manual_seeds.end());
    routine_roots.insert(manual_seeds.begin(), manual_seeds.end());
    for (uint16_t pc : trace.pcs) roots.insert(pc);

    std::queue<uint16_t> pending;
    for (uint16_t root : roots) if (root >= 0x8000) pending.push(root);
    while (!pending.empty()) {
        uint16_t pc = pending.front();
        pending.pop();
        while (pc >= 0x8000 && !instructions.count(pc)) {
            const uint8_t opcode = byte(prg, pc);
            const Op decoded = ops[opcode];
            if (!std::strcmp(decoded.name, "???")) break;
            Ins instruction;
            instruction.pc = pc;
            instruction.op = opcode;
            instruction.d = decoded;
            if (!std::strcmp(decoded.flow, "branch")) {
                instruction.target = static_cast<uint16_t>(pc + 2 + static_cast<int8_t>(byte(prg, static_cast<uint16_t>(pc + 1))));
                instruction.has_target = true;
                pending.push(instruction.target);
            } else if (!std::strcmp(decoded.flow, "call") || !std::strcmp(decoded.flow, "jmp")) {
                instruction.target = word(prg, static_cast<uint16_t>(pc + 1));
                instruction.has_target = true;
                pending.push(instruction.target);
                if (!std::strcmp(decoded.flow, "call")) routine_roots.insert(instruction.target);
            }
            instructions[pc] = instruction;
            if (!std::strcmp(decoded.flow, "ret") || !std::strcmp(decoded.flow, "jmp") ||
                !std::strcmp(decoded.flow, "jmp-indirect")) break;
            pc = static_cast<uint16_t>(pc + decoded.len);
        }
    }

    std::map<uint16_t, string> names;
    names[reset] = "reset";
    names[nmi] = "nmi_handler";
    names[irq] = "irq_handler";
    for (uint16_t root : routine_roots) {
        if (names.count(root)) continue;
        std::set<uint16_t> seen;
        std::queue<uint16_t> work;
        work.push(root);
        int ppu = 0, apu = 0, input = 0, dma = 0;
        while (!work.empty()) {
            const uint16_t pc = work.front();
            work.pop();
            if (pc < 0x8000 || seen.count(pc) || !instructions.count(pc)) continue;
            if (pc != root && routine_roots.count(pc)) continue;
            seen.insert(pc);
            const Ins &instruction = instructions.at(pc);
            uint16_t address = 0;
            if (!std::strcmp(instruction.d.mode, "abs") || !std::strcmp(instruction.d.mode, "absx") ||
                !std::strcmp(instruction.d.mode, "absy")) address = word(prg, static_cast<uint16_t>(instruction.pc + 1));
            if (address >= 0x2000 && address <= 0x2007) ++ppu;
            if (address >= 0x4000 && address <= 0x4013) ++apu;
            if (address == 0x4016 || address == 0x4017) ++input;
            if (address == 0x4014) ++dma;
            const uint16_t next = static_cast<uint16_t>(pc + instruction.d.len);
            if (!std::strcmp(instruction.d.flow, "ret")) continue;
            if (!std::strcmp(instruction.d.flow, "jmp")) {
                if (instruction.has_target) work.push(instruction.target);
                continue;
            }
            if (!std::strcmp(instruction.d.flow, "jmp-indirect")) continue;
            if (!std::strcmp(instruction.d.flow, "branch") && instruction.has_target) work.push(instruction.target);
            if (instructions.count(next)) work.push(next);
        }
        if (dma >= 1) names[root] = "oam_dma_" + std::to_string(root);
        else if (input >= 1) names[root] = "controller_poll_" + std::to_string(root);
        else if (ppu >= 2) names[root] = "ppu_update_" + std::to_string(root);
        else if (ppu == 1) names[root] = "ppu_register_access_" + std::to_string(root);
        else if (apu >= 2) names[root] = "apu_update_" + std::to_string(root);
    }

    std::ostringstream assembly;
    assembly << "; MASTER844 conservative 6502 disassembly; mapper=0; reset=$" << std::hex << reset << "\n";
    for (const auto &entry : instructions) {
        const Ins &instruction = entry.second;
        const auto name = names.find(instruction.pc);
        assembly << "\n" << (name == names.end() ? "" : name->second + ": ")
                 << "$" << std::hex << instruction.pc << "  "
                 << instruction.d.name << " " << operand(prg, instruction.pc, instruction.d) << "\n";
    }

    struct BasicBlock {
        uint16_t start = 0;
        std::vector<uint16_t> pcs;
    };
    std::set<uint16_t> leaders;
    for (uint16_t root : roots) if (instructions.count(root)) leaders.insert(root);
    for (const auto &entry : instructions) {
        const Ins &instruction = entry.second;
        if (instruction.has_target && instructions.count(instruction.target)) leaders.insert(instruction.target);
        const uint16_t next = static_cast<uint16_t>(instruction.pc + instruction.d.len);
        if ((!std::strcmp(instruction.d.flow, "branch") ||
             !std::strcmp(instruction.d.flow, "call") ||
             !std::strcmp(instruction.d.flow, "ret") ||
             !std::strcmp(instruction.d.flow, "jmp") ||
             !std::strcmp(instruction.d.flow, "jmp-indirect")) && instructions.count(next))
            leaders.insert(next);
    }

    std::vector<BasicBlock> blocks;
    std::map<uint16_t, int> block_of;
    std::set<uint16_t> assigned;
    for (const auto &entry : instructions) {
        const uint16_t start_pc = entry.first;
        if (assigned.count(start_pc)) continue;
        BasicBlock block;
        block.start = start_pc;
        uint16_t pc = start_pc;
        while (instructions.count(pc) && !assigned.count(pc)) {
            if (!block.pcs.empty() && leaders.count(pc)) break;
            block.pcs.push_back(pc);
            assigned.insert(pc);
            const Ins &instruction = instructions.at(pc);
            const bool terminator = !std::strcmp(instruction.d.flow, "branch") ||
                !std::strcmp(instruction.d.flow, "call") ||
                !std::strcmp(instruction.d.flow, "ret") ||
                !std::strcmp(instruction.d.flow, "jmp") ||
                !std::strcmp(instruction.d.flow, "jmp-indirect");
            if (terminator) break;
            const uint16_t next = static_cast<uint16_t>(pc + instruction.d.len);
            if (leaders.count(next)) break;
            pc = next;
        }
        const int id = static_cast<int>(blocks.size());
        for (uint16_t address : block.pcs) block_of[address] = id;
        blocks.push_back(std::move(block));
    }

    std::set<std::pair<int, int>> observed_block_edges;
    for (const auto &edge : trace.edges) {
        const auto from = block_of.find(edge.first);
        const auto to = block_of.find(edge.second);
        if (from != block_of.end() && to != block_of.end() && from->second != to->second)
            observed_block_edges.insert({from->second, to->second});
    }

    std::ostringstream dot;
    dot << "digraph MASTER844 {\\n  graph [rankdir=TB];\\n  node [shape=box,fontname=monospace];\\n";
    for (size_t id = 0; id < blocks.size(); ++id) {
        const BasicBlock &block = blocks[id];
        dot << "  b" << id << " [label=\\\"";
        const auto name = names.find(block.start);
        if (name != names.end()) dot << name->second << "\\\\n";
        dot << "block $" << std::hex << block.start;
        for (uint16_t pc : block.pcs) {
            const Ins &instruction = instructions.at(pc);
            dot << "\\\\n$" << std::hex << pc << "  " << instruction.d.name
                << " " << operand(prg, pc, instruction.d);
        }
        dot << "\\\"];\\n";
    }

    std::set<std::pair<int, int>> emitted_edges;
    auto add_edge = [&](int from, int to, const string &label, const char *style) {
        if (from == to && label.empty()) return;
        const std::pair<int, int> key = {from, to};
        if (!emitted_edges.insert(key).second) return;
        const bool observed = observed_block_edges.count(key) != 0;
        dot << "  b" << from << " -> b" << to << " [style=" << style
            << ",label=\\\"" << label << (observed ? " / observed" : "") << "\\\"];\\n";
    };

    for (size_t id = 0; id < blocks.size(); ++id) {
        const BasicBlock &block = blocks[id];
        if (block.pcs.empty()) continue;
        const Ins &last = instructions.at(block.pcs.back());
        const uint16_t next = static_cast<uint16_t>(last.pc + last.d.len);
        const auto next_block = block_of.find(next);
        if (!std::strcmp(last.d.flow, "branch")) {
            const auto target = block_of.find(last.target);
            if (last.has_target && target != block_of.end())
                add_edge(static_cast<int>(id), target->second, string(last.d.name) + " taken", "solid");
            if (next_block != block_of.end())
                add_edge(static_cast<int>(id), next_block->second, string(last.d.name) + " not taken", "solid");
        } else if (!std::strcmp(last.d.flow, "call")) {
            const auto target = block_of.find(last.target);
            if (last.has_target && target != block_of.end())
                add_edge(static_cast<int>(id), target->second, "call", "dashed");
            if (next_block != block_of.end())
                add_edge(static_cast<int>(id), next_block->second, "return site", "solid");
        } else if (!std::strcmp(last.d.flow, "jmp")) {
            const auto target = block_of.find(last.target);
            if (last.has_target && target != block_of.end())
                add_edge(static_cast<int>(id), target->second, "jump", "solid");
        } else if (std::strcmp(last.d.flow, "ret") && std::strcmp(last.d.flow, "jmp-indirect")) {
            if (next_block != block_of.end())
                add_edge(static_cast<int>(id), next_block->second, "next", "solid");
        }
    }

    for (const auto &edge : observed_block_edges) {
        if (!emitted_edges.count(edge)) add_edge(edge.first, edge.second, "runtime observed", "dotted");
    }
    dot << "}\\n";

    if (!asm_path.empty()) { std::ofstream out(asm_path); out << assembly.str(); }
    if (!cfg_path.empty()) { std::ofstream out(cfg_path); out << dot.str(); }
    if (!trace_path.empty()) {
        std::ofstream out(trace_path);
        for (uint16_t pc : trace.pcs) out << "PC " << std::hex << pc << "\n";
        for (const auto &edge : trace.edges) out << "EDGE " << std::hex << edge.first << " " << edge.second << "\n";
    }

    std::printf("MASTER844: mapper=0 PRG=%zu KiB reachable_instructions=%zu reset=$%04X\n",
                prg_size / 1024, instructions.size(), reset);
    if (auto_trace) {
        std::printf("Runtime-guided trace: %zu PCs, %zu observed edges, %d incomplete input runs (%d frames per input).\n",
                    trace.pcs.size(), trace.edges.size(), incomplete_trace_runs, trace_frames);
    }
    std::printf("Hardware names are heuristics, not semantic proof. Outputs: %s %s %s\n",
                asm_path.empty() ? "(no asm)" : asm_path.c_str(),
                cfg_path.empty() ? "(no cfg)" : cfg_path.c_str(),
                trace_path.empty() ? "(no trace)" : trace_path.c_str());
    return 0;
}
