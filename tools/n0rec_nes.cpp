// MASTER844: conservative 6502/NES ROM analyzer and hardware-aware routine humanizer.
// This is analysis/disassembly/CFG output, not yet a native NES static recompiler.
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
#include <vector>
#include <utility>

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
    string value = line.substr(0, line.find_first_of(" #;\\t"));
    if (value.empty()) return false;
    const size_t colon = value.rfind(':');
    if (colon != string::npos) value = value.substr(colon + 1);
    if (!value.empty() && value[0] == ' { const char *name="???"; int len=1; const char *mode="imp"; const char *flow=""; };
struct Ins { uint16_t pc=0; uint8_t op=0; Op d; uint16_t target=0; bool has_target=false; };
static Op ops[256];
static void put(int code,const char*n,const char*m="imp",const char*f=""){
    int len=1;
    if(!strcmp(m,"imm")||!strcmp(m,"zp")||!strcmp(m,"zpx")||!strcmp(m,"zpy")||!strcmp(m,"indx")||!strcmp(m,"indy")||!strcmp(m,"rel"))len=2;
    if(!strcmp(m,"abs")||!strcmp(m,"absx")||!strcmp(m,"absy")||!strcmp(m,"ind"))len=3;
    ops[code]={n,len,m,f};
}
static void init_ops(){
#define O(...) put(__VA_ARGS__)
#define F(c,n,m,f) put(c,n,m,f)
O(0x00,"BRK");O(0x01,"ORA","indx");O(0x05,"ORA","zp");O(0x06,"ASL","zp");O(0x08,"PHP");O(0x09,"ORA","imm");O(0x0a,"ASL","acc");O(0x0d,"ORA","abs");O(0x0e,"ASL","abs");
F(0x10,"BPL","rel","branch");O(0x11,"ORA","indy");O(0x15,"ORA","zpx");O(0x16,"ASL","zpx");O(0x18,"CLC");O(0x19,"ORA","absy");O(0x1d,"ORA","absx");O(0x1e,"ASL","absx");
F(0x20,"JSR","abs","call");O(0x21,"AND","indx");O(0x24,"BIT","zp");O(0x25,"AND","zp");O(0x26,"ROL","zp");O(0x28,"PLP");O(0x29,"AND","imm");O(0x2a,"ROL","acc");O(0x2c,"BIT","abs");O(0x2d,"AND","abs");O(0x2e,"ROL","abs");
F(0x30,"BMI","rel","branch");O(0x31,"AND","indy");O(0x35,"AND","zpx");O(0x36,"ROL","zpx");O(0x38,"SEC");O(0x39,"AND","absy");O(0x3d,"AND","absx");O(0x3e,"ROL","absx");
F(0x40,"RTI","imp","ret");O(0x41,"EOR","indx");O(0x45,"EOR","zp");O(0x46,"LSR","zp");O(0x48,"PHA");O(0x49,"EOR","imm");O(0x4a,"LSR","acc");F(0x4c,"JMP","abs","jmp");O(0x4d,"EOR","abs");O(0x4e,"LSR","abs");
F(0x50,"BVC","rel","branch");O(0x51,"EOR","indy");O(0x55,"EOR","zpx");O(0x56,"LSR","zpx");O(0x58,"CLI");O(0x59,"EOR","absy");O(0x5d,"EOR","absx");O(0x5e,"LSR","absx");
F(0x60,"RTS","imp","ret");O(0x61,"ADC","indx");O(0x65,"ADC","zp");O(0x66,"ROR","zp");O(0x68,"PLA");O(0x69,"ADC","imm");O(0x6a,"ROR","acc");F(0x6c,"JMP","ind","jmp-indirect");O(0x6d,"ADC","abs");O(0x6e,"ROR","abs");
F(0x70,"BVS","rel","branch");O(0x71,"ADC","indy");O(0x75,"ADC","zpx");O(0x76,"ROR","zpx");O(0x78,"SEI");O(0x79,"ADC","absy");O(0x7d,"ADC","absx");O(0x7e,"ROR","absx");
O(0x81,"STA","indx");O(0x84,"STY","zp");O(0x85,"STA","zp");O(0x86,"STX","zp");O(0x88,"DEY");O(0x8a,"TXA");O(0x8c,"STY","abs");O(0x8d,"STA","abs");O(0x8e,"STX","abs");
F(0x90,"BCC","rel","branch");O(0x91,"STA","indy");O(0x94,"STY","zpx");O(0x95,"STA","zpx");O(0x96,"STX","zpy");O(0x98,"TYA");O(0x99,"STA","absy");O(0x9a,"TXS");O(0x9d,"STA","absx");
O(0xa0,"LDY","imm");O(0xa1,"LDA","indx");O(0xa2,"LDX","imm");O(0xa4,"LDY","zp");O(0xa5,"LDA","zp");O(0xa6,"LDX","zp");O(0xa8,"TAY");O(0xa9,"LDA","imm");O(0xaa,"TAX");O(0xac,"LDY","abs");O(0xad,"LDA","abs");O(0xae,"LDX","abs");
F(0xb0,"BCS","rel","branch");O(0xb1,"LDA","indy");O(0xb4,"LDY","zpx");O(0xb5,"LDA","zpx");O(0xb6,"LDX","zpy");O(0xb8,"CLV");O(0xb9,"LDA","absy");O(0xba,"TSX");O(0xbc,"LDY","absx");O(0xbd,"LDA","absx");O(0xbe,"LDX","absy");
O(0xc0,"CPY","imm");O(0xc1,"CMP","indx");O(0xc4,"CPY","zp");O(0xc5,"CMP","zp");O(0xc6,"DEC","zp");O(0xc8,"INY");O(0xc9,"CMP","imm");O(0xca,"DEX");O(0xcc,"CPY","abs");O(0xcd,"CMP","abs");O(0xce,"DEC","abs");
F(0xd0,"BNE","rel","branch");O(0xd1,"CMP","indy");O(0xd5,"CMP","zpx");O(0xd6,"DEC","zpx");O(0xd8,"CLD");O(0xd9,"CMP","absy");O(0xdd,"CMP","absx");O(0xde,"DEC","absx");
O(0xe0,"CPX","imm");O(0xe1,"SBC","indx");O(0xe4,"CPX","zp");O(0xe5,"SBC","zp");O(0xe6,"INC","zp");O(0xe8,"INX");O(0xe9,"SBC","imm");O(0xea,"NOP");O(0xec,"CPX","abs");O(0xed,"SBC","abs");O(0xee,"INC","abs");
F(0xf0,"BEQ","rel","branch");O(0xf1,"SBC","indy");O(0xf5,"SBC","zpx");O(0xf6,"INC","zpx");O(0xf8,"SED");O(0xf9,"SBC","absy");O(0xfd,"SBC","absx");O(0xfe,"INC","absx");
#undef O
#undef F
}
static uint8_t byte(const std::vector<uint8_t>&p,uint16_t a){return p[(a-0x8000)%p.size()];}
static uint16_t word(const std::vector<uint8_t>&p,uint16_t a){return byte(p,a)|(uint16_t(byte(p,a+1))<<8);}
static string operand(const std::vector<uint8_t>&p,uint16_t pc,const Op&o){
    uint8_t b=byte(p,pc+1);uint16_t w=word(p,pc+1);char s[32];
    if(!strcmp(o.mode,"imp"))return "";
    if(!strcmp(o.mode,"acc"))return "A";
    if(!strcmp(o.mode,"imm")){snprintf(s,sizeof s,"#$%02X",b);return s;}
    if(!strcmp(o.mode,"rel")){snprintf(s,sizeof s,"$%04X",(uint16_t)(pc+2+(int8_t)b));return s;}
    if(!strcmp(o.mode,"zp")){snprintf(s,sizeof s,"$%02X",b);return s;}
    if(!strcmp(o.mode,"zpx")){snprintf(s,sizeof s,"$%02X,X",b);return s;}
    if(!strcmp(o.mode,"zpy")){snprintf(s,sizeof s,"$%02X,Y",b);return s;}
    if(!strcmp(o.mode,"abs")){snprintf(s,sizeof s,"$%04X",w);return s;}
    if(!strcmp(o.mode,"absx")){snprintf(s,sizeof s,"$%04X,X",w);return s;}
    if(!strcmp(o.mode,"absy")){snprintf(s,sizeof s,"$%04X,Y",w);return s;}
    if(!strcmp(o.mode,"ind")){snprintf(s,sizeof s,"($%04X)",w);return s;}
    if(!strcmp(o.mode,"indx")){snprintf(s,sizeof s,"($%02X,X)",b);return s;}
    if(!strcmp(o.mode,"indy")){snprintf(s,sizeof s,"($%02X),Y",b);return s;}
    return "";
}
int main(int argc,char**argv){
    if(argc<2){fprintf(stderr,"MASTER844: n0rec-nes ROM.nes [--asm out.asm] [--cfg out.dot]\n");return 2;}
    string rom=argv[1],asmPath,cfgPath;
    for(int i=2;i<argc;i++){if(!strcmp(argv[i],"--asm")&&i+1<argc)asmPath=argv[++i];else if(!strcmp(argv[i],"--cfg")&&i+1<argc)cfgPath=argv[++i];}
    std::ifstream f(rom,std::ios::binary);std::vector<uint8_t>d((std::istreambuf_iterator<char>(f)),{});
    if(d.size()<16||d[0]!='N'||d[1]!='E'||d[2]!='S'||d[3]!=0x1a){fprintf(stderr,"not an iNES image\n");return 1;}
    int mapper=(d[6]>>4)|(d[7]&0xf0);size_t off=16+((d[6]&4)?512:0),ps=(size_t)d[4]*16384;
    if(mapper!=0||(d[4]!=1&&d[4]!=2)||off+ps>d.size()){fprintf(stderr,"MASTER844 initial pass supports NROM mapper 0 only\n");return 1;}
    std::vector<uint8_t>prg(d.begin()+off,d.begin()+off+ps);init_ops();
    uint16_t reset=word(prg,0xfffc),nmi=word(prg,0xfffa),irq=word(prg,0xfffe);
    std::set<uint16_t> manual_seeds;
    if(!seedsPath.empty()){
        std::ifstream sf(seedsPath);
        if(!sf){fprintf(stderr,"MASTER844: cannot open seed file %s\\n",seedsPath.c_str());return 1;}
        string line;
        while(std::getline(sf,line)){uint16_t address=0;if(parse_seed(line,address)&&address>=0x8000)manual_seeds.insert(address);}
    }
    TraceState trace;
    int incompleteTraceRuns=0;
    if(autotrace)collect_runtime_trace(rom,traceFrames,trace,incompleteTraceRuns);
    std::map<uint16_t,Ins> ins;
    std::set<uint16_t> roots={reset,nmi,irq};
    std::set<uint16_t> routine_roots=roots;
    roots.insert(manual_seeds.begin(),manual_seeds.end());
    routine_roots.insert(manual_seeds.begin(),manual_seeds.end());
    for(uint16_t pc:trace.pcs)roots.insert(pc);
    std::queue<uint16_t> q;
    for(auto x:roots)if(x>=0x8000)q.push(x);
    while(!q.empty()){
        uint16_t pc=q.front();q.pop();
        while(pc>=0x8000&&!ins.count(pc)){
            uint8_t op=byte(prg,pc);Op dec=ops[op];if(!strcmp(dec.name,"???"))break;
            Ins in;in.pc=pc;in.op=op;in.d=dec;
            if(!strcmp(dec.flow,"branch")){in.target=(uint16_t)(pc+2+(int8_t)byte(prg,pc+1));in.has_target=true;q.push(in.target);}
            else if(!strcmp(dec.flow,"call")||!strcmp(dec.flow,"jmp")){in.target=word(prg,pc+1);in.has_target=true;q.push(in.target);if(!strcmp(dec.flow,"call"))routine_roots.insert(in.target);}
            ins[pc]=in;
            if(!strcmp(dec.flow,"ret")||!strcmp(dec.flow,"jmp")||!strcmp(dec.flow,"jmp-indirect"))break;
            pc=(uint16_t)(pc+dec.len);
        }
    }
    std::map<uint16_t,string> names;
    names[reset]="reset";names[nmi]="nmi_handler";names[irq]="irq_handler";
    // MASTER844's conservative routine-level classifier. Calls are separate routine roots;
    // a routine is traversed through its own branches until RET / tail-jump boundaries.
    for(uint16_t root:routine_roots){
        if(names.count(root))continue;
        std::set<uint16_t> seen;std::queue<uint16_t> work;work.push(root);
        int ppu=0,apu=0,input=0,dma=0;
        while(!work.empty()){
            uint16_t pc=work.front();work.pop();
            if(pc<0x8000||seen.count(pc)||!ins.count(pc))continue;
            if(pc!=root&&routine_roots.count(pc))continue;
            seen.insert(pc);const Ins&i=ins.at(pc);uint16_t a=0;
            if(!strcmp(i.d.mode,"abs")||!strcmp(i.d.mode,"absx")||!strcmp(i.d.mode,"absy"))a=word(prg,i.pc+1);
            if(a>=0x2000&&a<=0x2007)ppu++;
            if(a>=0x4000&&a<=0x4013)apu++;
            if(a==0x4016||a==0x4017)input++;
            if(a==0x4014)dma++;
            const uint16_t next=(uint16_t)(pc+i.d.len);
            if(!strcmp(i.d.flow,"ret"))continue;
            if(!strcmp(i.d.flow,"jmp")){ if(i.has_target)work.push(i.target); continue; }
            if(!strcmp(i.d.flow,"jmp-indirect"))continue;
            if(!strcmp(i.d.flow,"branch")&&i.has_target)work.push(i.target);
            // JSR is a call edge, not part of the caller's own routine body.
            if(ins.count(next))work.push(next);
        }
        if(dma>=1)names[root]="oam_dma_"+std::to_string(root);
        else if(input>=1)names[root]="controller_poll_"+std::to_string(root);
        else if(ppu>=2)names[root]="ppu_update_"+std::to_string(root);
        else if(ppu==1)names[root]="ppu_register_access_"+std::to_string(root);
        else if(apu>=2)names[root]="apu_update_"+std::to_string(root);
    }
    std::ostringstream as;as<<"; MASTER844 conservative 6502 disassembly; mapper=0; reset=$"<<std::hex<<reset<<"\n";
    for(auto &kv:ins){const Ins&i=kv.second;auto it=names.find(i.pc);as<<"\n"<<(it==names.end()?"":it->second+": ")<<"$"<<std::hex<<i.pc<<"  "<<i.d.name<<" "<<operand(prg,i.pc,i.d)<<"\n";}
    std::ostringstream dot;dot<<"digraph MASTER844 {\n  graph [rankdir=TB];\n  node [shape=box,fontname=monospace];\n";
    for(auto &kv:ins){const Ins&i=kv.second;dot<<"  n"<<std::hex<<i.pc<<" [label=\""<<i.d.name<<" $"<<i.pc<<"\"];\n";
        if(i.has_target&&ins.count(i.target))dot<<"  n"<<i.pc<<" -> n"<<i.target<<" [label=\""<<i.d.flow<<"\"];\n";
        if(strcmp(i.d.flow,"ret")&&strcmp(i.d.flow,"jmp")&&strcmp(i.d.flow,"jmp-indirect")&&ins.count((uint16_t)(i.pc+i.d.len)))dot<<"  n"<<i.pc<<" -> n"<<(uint16_t)(i.pc+i.d.len)<<";\n";
    }dot<<"}\n";
    if(!asmPath.empty()){std::ofstream o(asmPath);o<<as.str();}
    if(!cfgPath.empty()){std::ofstream o(cfgPath);o<<dot.str();}
    printf("MASTER844: mapper=0 PRG=%zu KiB reachable_instructions=%zu reset=$%04X\n",ps/1024,ins.size(),reset);
    printf("Hardware names are heuristics, not semantic proof. Outputs: %s %s\n",asmPath.empty()?"(no asm)":asmPath.c_str(),cfgPath.empty()?"(no cfg)":cfgPath.c_str());
    return 0;
}
) value.erase(0, 1);
    char *end = nullptr;
    unsigned long parsed = std::strtoul(value.c_str(), &end, 16);
    if (!end || *end || parsed > 0xffff) return false;
    address = static_cast<uint16_t>(parsed);
    return true;
}

static void collect_runtime_trace(const string &rom_path, int frames, TraceState &trace, int &incomplete_runs) {
    static const uint8_t input_patterns[] = {0x00, 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x0f, 0xf0};
    for (uint8_t buttons : input_patterns) {
        Nes *runtime = nes_create();
        if (!runtime) { ++incomplete_runs; continue; }
        char error[256] = {};
        if (!nes_load_ines(runtime, rom_path.c_str(), error, sizeof error)) {
            std::fprintf(stderr, "MASTER844: auto-trace unavailable: %s\\n", error);
            nes_destroy(runtime);
            ++incomplete_runs;
            return;
        }
        trace.has_previous = false;
        nes_set_trace_callback(runtime, trace_instruction, &trace);
        nes_set_controller(runtime, buttons);
        bool complete = true;
        for (int frame = 0; frame < frames; ++frame) {
            if (!nes_run_frame(runtime)) { complete = false; break; }
        }
        if (!complete) ++incomplete_runs;
        nes_destroy(runtime);
    }
}

struct Op { const char *name="???"; int len=1; const char *mode="imp"; const char *flow=""; };
struct Ins { uint16_t pc=0; uint8_t op=0; Op d; uint16_t target=0; bool has_target=false; };
static Op ops[256];
static void put(int code,const char*n,const char*m="imp",const char*f=""){
    int len=1;
    if(!strcmp(m,"imm")||!strcmp(m,"zp")||!strcmp(m,"zpx")||!strcmp(m,"zpy")||!strcmp(m,"indx")||!strcmp(m,"indy")||!strcmp(m,"rel"))len=2;
    if(!strcmp(m,"abs")||!strcmp(m,"absx")||!strcmp(m,"absy")||!strcmp(m,"ind"))len=3;
    ops[code]={n,len,m,f};
}
static void init_ops(){
#define O(...) put(__VA_ARGS__)
#define F(c,n,m,f) put(c,n,m,f)
O(0x00,"BRK");O(0x01,"ORA","indx");O(0x05,"ORA","zp");O(0x06,"ASL","zp");O(0x08,"PHP");O(0x09,"ORA","imm");O(0x0a,"ASL","acc");O(0x0d,"ORA","abs");O(0x0e,"ASL","abs");
F(0x10,"BPL","rel","branch");O(0x11,"ORA","indy");O(0x15,"ORA","zpx");O(0x16,"ASL","zpx");O(0x18,"CLC");O(0x19,"ORA","absy");O(0x1d,"ORA","absx");O(0x1e,"ASL","absx");
F(0x20,"JSR","abs","call");O(0x21,"AND","indx");O(0x24,"BIT","zp");O(0x25,"AND","zp");O(0x26,"ROL","zp");O(0x28,"PLP");O(0x29,"AND","imm");O(0x2a,"ROL","acc");O(0x2c,"BIT","abs");O(0x2d,"AND","abs");O(0x2e,"ROL","abs");
F(0x30,"BMI","rel","branch");O(0x31,"AND","indy");O(0x35,"AND","zpx");O(0x36,"ROL","zpx");O(0x38,"SEC");O(0x39,"AND","absy");O(0x3d,"AND","absx");O(0x3e,"ROL","absx");
F(0x40,"RTI","imp","ret");O(0x41,"EOR","indx");O(0x45,"EOR","zp");O(0x46,"LSR","zp");O(0x48,"PHA");O(0x49,"EOR","imm");O(0x4a,"LSR","acc");F(0x4c,"JMP","abs","jmp");O(0x4d,"EOR","abs");O(0x4e,"LSR","abs");
F(0x50,"BVC","rel","branch");O(0x51,"EOR","indy");O(0x55,"EOR","zpx");O(0x56,"LSR","zpx");O(0x58,"CLI");O(0x59,"EOR","absy");O(0x5d,"EOR","absx");O(0x5e,"LSR","absx");
F(0x60,"RTS","imp","ret");O(0x61,"ADC","indx");O(0x65,"ADC","zp");O(0x66,"ROR","zp");O(0x68,"PLA");O(0x69,"ADC","imm");O(0x6a,"ROR","acc");F(0x6c,"JMP","ind","jmp-indirect");O(0x6d,"ADC","abs");O(0x6e,"ROR","abs");
F(0x70,"BVS","rel","branch");O(0x71,"ADC","indy");O(0x75,"ADC","zpx");O(0x76,"ROR","zpx");O(0x78,"SEI");O(0x79,"ADC","absy");O(0x7d,"ADC","absx");O(0x7e,"ROR","absx");
O(0x81,"STA","indx");O(0x84,"STY","zp");O(0x85,"STA","zp");O(0x86,"STX","zp");O(0x88,"DEY");O(0x8a,"TXA");O(0x8c,"STY","abs");O(0x8d,"STA","abs");O(0x8e,"STX","abs");
F(0x90,"BCC","rel","branch");O(0x91,"STA","indy");O(0x94,"STY","zpx");O(0x95,"STA","zpx");O(0x96,"STX","zpy");O(0x98,"TYA");O(0x99,"STA","absy");O(0x9a,"TXS");O(0x9d,"STA","absx");
O(0xa0,"LDY","imm");O(0xa1,"LDA","indx");O(0xa2,"LDX","imm");O(0xa4,"LDY","zp");O(0xa5,"LDA","zp");O(0xa6,"LDX","zp");O(0xa8,"TAY");O(0xa9,"LDA","imm");O(0xaa,"TAX");O(0xac,"LDY","abs");O(0xad,"LDA","abs");O(0xae,"LDX","abs");
F(0xb0,"BCS","rel","branch");O(0xb1,"LDA","indy");O(0xb4,"LDY","zpx");O(0xb5,"LDA","zpx");O(0xb6,"LDX","zpy");O(0xb8,"CLV");O(0xb9,"LDA","absy");O(0xba,"TSX");O(0xbc,"LDY","absx");O(0xbd,"LDA","absx");O(0xbe,"LDX","absy");
O(0xc0,"CPY","imm");O(0xc1,"CMP","indx");O(0xc4,"CPY","zp");O(0xc5,"CMP","zp");O(0xc6,"DEC","zp");O(0xc8,"INY");O(0xc9,"CMP","imm");O(0xca,"DEX");O(0xcc,"CPY","abs");O(0xcd,"CMP","abs");O(0xce,"DEC","abs");
F(0xd0,"BNE","rel","branch");O(0xd1,"CMP","indy");O(0xd5,"CMP","zpx");O(0xd6,"DEC","zpx");O(0xd8,"CLD");O(0xd9,"CMP","absy");O(0xdd,"CMP","absx");O(0xde,"DEC","absx");
O(0xe0,"CPX","imm");O(0xe1,"SBC","indx");O(0xe4,"CPX","zp");O(0xe5,"SBC","zp");O(0xe6,"INC","zp");O(0xe8,"INX");O(0xe9,"SBC","imm");O(0xea,"NOP");O(0xec,"CPX","abs");O(0xed,"SBC","abs");O(0xee,"INC","abs");
F(0xf0,"BEQ","rel","branch");O(0xf1,"SBC","indy");O(0xf5,"SBC","zpx");O(0xf6,"INC","zpx");O(0xf8,"SED");O(0xf9,"SBC","absy");O(0xfd,"SBC","absx");O(0xfe,"INC","absx");
#undef O
#undef F
}
static uint8_t byte(const std::vector<uint8_t>&p,uint16_t a){return p[(a-0x8000)%p.size()];}
static uint16_t word(const std::vector<uint8_t>&p,uint16_t a){return byte(p,a)|(uint16_t(byte(p,a+1))<<8);}
static string operand(const std::vector<uint8_t>&p,uint16_t pc,const Op&o){
    uint8_t b=byte(p,pc+1);uint16_t w=word(p,pc+1);char s[32];
    if(!strcmp(o.mode,"imp"))return "";
    if(!strcmp(o.mode,"acc"))return "A";
    if(!strcmp(o.mode,"imm")){snprintf(s,sizeof s,"#$%02X",b);return s;}
    if(!strcmp(o.mode,"rel")){snprintf(s,sizeof s,"$%04X",(uint16_t)(pc+2+(int8_t)b));return s;}
    if(!strcmp(o.mode,"zp")){snprintf(s,sizeof s,"$%02X",b);return s;}
    if(!strcmp(o.mode,"zpx")){snprintf(s,sizeof s,"$%02X,X",b);return s;}
    if(!strcmp(o.mode,"zpy")){snprintf(s,sizeof s,"$%02X,Y",b);return s;}
    if(!strcmp(o.mode,"abs")){snprintf(s,sizeof s,"$%04X",w);return s;}
    if(!strcmp(o.mode,"absx")){snprintf(s,sizeof s,"$%04X,X",w);return s;}
    if(!strcmp(o.mode,"absy")){snprintf(s,sizeof s,"$%04X,Y",w);return s;}
    if(!strcmp(o.mode,"ind")){snprintf(s,sizeof s,"($%04X)",w);return s;}
    if(!strcmp(o.mode,"indx")){snprintf(s,sizeof s,"($%02X,X)",b);return s;}
    if(!strcmp(o.mode,"indy")){snprintf(s,sizeof s,"($%02X),Y",b);return s;}
    return "";
}
int main(int argc,char**argv){
    if(argc<2){fprintf(stderr,"MASTER844: n0rec-nes ROM.nes [--asm out.asm] [--cfg out.dot]\n");return 2;}
    string rom=argv[1],asmPath,cfgPath;
    for(int i=2;i<argc;i++){if(!strcmp(argv[i],"--asm")&&i+1<argc)asmPath=argv[++i];else if(!strcmp(argv[i],"--cfg")&&i+1<argc)cfgPath=argv[++i];}
    std::ifstream f(rom,std::ios::binary);std::vector<uint8_t>d((std::istreambuf_iterator<char>(f)),{});
    if(d.size()<16||d[0]!='N'||d[1]!='E'||d[2]!='S'||d[3]!=0x1a){fprintf(stderr,"not an iNES image\n");return 1;}
    int mapper=(d[6]>>4)|(d[7]&0xf0);size_t off=16+((d[6]&4)?512:0),ps=(size_t)d[4]*16384;
    if(mapper!=0||(d[4]!=1&&d[4]!=2)||off+ps>d.size()){fprintf(stderr,"MASTER844 initial pass supports NROM mapper 0 only\n");return 1;}
    std::vector<uint8_t>prg(d.begin()+off,d.begin()+off+ps);init_ops();
    uint16_t reset=word(prg,0xfffc),nmi=word(prg,0xfffa),irq=word(prg,0xfffe);
    std::map<uint16_t,Ins> ins;std::set<uint16_t> roots={reset,nmi,irq};std::set<uint16_t> routine_roots=roots;std::queue<uint16_t> q;
    for(auto x:roots)if(x>=0x8000)q.push(x);
    while(!q.empty()){
        uint16_t pc=q.front();q.pop();
        while(pc>=0x8000&&!ins.count(pc)){
            uint8_t op=byte(prg,pc);Op dec=ops[op];if(!strcmp(dec.name,"???"))break;
            Ins in;in.pc=pc;in.op=op;in.d=dec;
            if(!strcmp(dec.flow,"branch")){in.target=(uint16_t)(pc+2+(int8_t)byte(prg,pc+1));in.has_target=true;q.push(in.target);}
            else if(!strcmp(dec.flow,"call")||!strcmp(dec.flow,"jmp")){in.target=word(prg,pc+1);in.has_target=true;q.push(in.target);if(!strcmp(dec.flow,"call"))routine_roots.insert(in.target);}
            ins[pc]=in;
            if(!strcmp(dec.flow,"ret")||!strcmp(dec.flow,"jmp")||!strcmp(dec.flow,"jmp-indirect"))break;
            pc=(uint16_t)(pc+dec.len);
        }
    }
    std::map<uint16_t,string> names;
    names[reset]="reset";names[nmi]="nmi_handler";names[irq]="irq_handler";
    // MASTER844's conservative routine-level classifier. Calls are separate routine roots;
    // a routine is traversed through its own branches until RET / tail-jump boundaries.
    for(uint16_t root:routine_roots){
        if(names.count(root))continue;
        std::set<uint16_t> seen;std::queue<uint16_t> work;work.push(root);
        int ppu=0,apu=0,input=0,dma=0;
        while(!work.empty()){
            uint16_t pc=work.front();work.pop();
            if(pc<0x8000||seen.count(pc)||!ins.count(pc))continue;
            if(pc!=root&&routine_roots.count(pc))continue;
            seen.insert(pc);const Ins&i=ins.at(pc);uint16_t a=0;
            if(!strcmp(i.d.mode,"abs")||!strcmp(i.d.mode,"absx")||!strcmp(i.d.mode,"absy"))a=word(prg,i.pc+1);
            if(a>=0x2000&&a<=0x2007)ppu++;
            if(a>=0x4000&&a<=0x4013)apu++;
            if(a==0x4016||a==0x4017)input++;
            if(a==0x4014)dma++;
            const uint16_t next=(uint16_t)(pc+i.d.len);
            if(!strcmp(i.d.flow,"ret"))continue;
            if(!strcmp(i.d.flow,"jmp")){ if(i.has_target)work.push(i.target); continue; }
            if(!strcmp(i.d.flow,"jmp-indirect"))continue;
            if(!strcmp(i.d.flow,"branch")&&i.has_target)work.push(i.target);
            // JSR is a call edge, not part of the caller's own routine body.
            if(ins.count(next))work.push(next);
        }
        if(dma>=1)names[root]="oam_dma_"+std::to_string(root);
        else if(input>=1)names[root]="controller_poll_"+std::to_string(root);
        else if(ppu>=2)names[root]="ppu_update_"+std::to_string(root);
        else if(ppu==1)names[root]="ppu_register_access_"+std::to_string(root);
        else if(apu>=2)names[root]="apu_update_"+std::to_string(root);
    }
    std::ostringstream as;as<<"; MASTER844 conservative 6502 disassembly; mapper=0; reset=$"<<std::hex<<reset<<"\n";
    for(auto &kv:ins){const Ins&i=kv.second;auto it=names.find(i.pc);as<<"\n"<<(it==names.end()?"":it->second+": ")<<"$"<<std::hex<<i.pc<<"  "<<i.d.name<<" "<<operand(prg,i.pc,i.d)<<"\n";}
    std::ostringstream dot;dot<<"digraph MASTER844 {\n  graph [rankdir=TB];\n  node [shape=box,fontname=monospace];\n";
    for(auto &kv:ins){const Ins&i=kv.second;dot<<"  n"<<std::hex<<i.pc<<" [label=\""<<i.d.name<<" $"<<i.pc<<"\"];\n";
        if(i.has_target&&ins.count(i.target))dot<<"  n"<<i.pc<<" -> n"<<i.target<<" [label=\""<<i.d.flow<<"\"];\n";
        if(strcmp(i.d.flow,"ret")&&strcmp(i.d.flow,"jmp")&&strcmp(i.d.flow,"jmp-indirect")&&ins.count((uint16_t)(i.pc+i.d.len)))dot<<"  n"<<i.pc<<" -> n"<<(uint16_t)(i.pc+i.d.len)<<";\n";
    }dot<<"}\n";
    if(!asmPath.empty()){std::ofstream o(asmPath);o<<as.str();}
    if(!cfgPath.empty()){std::ofstream o(cfgPath);o<<dot.str();}
    printf("MASTER844: mapper=0 PRG=%zu KiB reachable_instructions=%zu reset=$%04X\n",ps/1024,ins.size(),reset);
    printf("Hardware names are heuristics, not semantic proof. Outputs: %s %s\n",asmPath.empty()?"(no asm)":asmPath.c_str(),cfgPath.empty()?"(no cfg)":cfgPath.c_str());
    return 0;
}
