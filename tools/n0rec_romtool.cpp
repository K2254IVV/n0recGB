// N0Rec ROM Workshop - C++17 command-line ROM inspection and IPS patching.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

using Bytes = std::vector<uint8_t>;
static Bytes read_file(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) throw std::runtime_error("cannot open " + p);
    return Bytes(std::istreambuf_iterator<char>(f), {});
}
static void write_file(const std::string& p, const Bytes& b) {
    std::ofstream f(p, std::ios::binary);
    if (!f) throw std::runtime_error("cannot write " + p);
    f.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
    if (!f) throw std::runtime_error("write failed: " + p);
}
static unsigned u8(const Bytes& b, size_t i) { return i < b.size() ? b[i] : 0; }
static std::string hex(unsigned v, int width=2) {
    std::ostringstream s; s << "0x" << std::uppercase << std::hex << std::setw(width) << std::setfill('0') << v; return s.str();
}
static void inspect(const Bytes& b) {
    if (b.size() >= 16 && std::memcmp(b.data(), "NES\x1A", 4) == 0) {
        const bool nes2 = (b[7] & 0x0C) == 0x08;
        unsigned mapper = (b[6] >> 4) | (b[7] & 0xF0);
        unsigned sub = 0, prg=0, chr=0;
        if (nes2) {
            mapper |= (b[8] & 15) << 8; sub = b[8] >> 4;
            const unsigned pm = b[9] & 15, cm = b[9] >> 4;
            prg = pm == 15 ? (1u << (b[4] >> 2)) * ((b[4] & 3) * 2 + 1) : ((pm << 8) | b[4]) * 16384u;
            chr = cm == 15 ? (1u << (b[5] >> 2)) * ((b[5] & 3) * 2 + 1) : ((cm << 8) | b[5]) * 8192u;
        } else { prg = b[4] * 16384u; chr = b[5] * 8192u; }
        const unsigned trainer = (b[6] & 4) ? 512 : 0;
        std::cout << "system: NES\nformat: " << (nes2 ? "NES 2.0" : "iNES 1.0")
                  << "\nmapper: " << mapper << "\nsubmapper: " << (nes2 ? std::to_string(sub) : "n/a")
                  << "\nmirroring: " << ((b[6]&8) ? "four-screen" : ((b[6]&1) ? "vertical" : "horizontal"))
                  << "\ntrainer: " << trainer << "\nPRG: " << prg << " bytes\nCHR: " << chr
                  << " bytes\nactual: " << b.size() << " bytes\n";
        return;
    }
    if (b.size() < 0x150) throw std::runtime_error("unknown or truncated ROM image");
    static const char* mbc[] = {"ROM ONLY","MBC1","MBC1+RAM","MBC1+RAM+BATTERY","unknown","MBC2","MBC2+BATTERY"};
    const unsigned cart=b[0x147], cgb=b[0x143], rc=b[0x148], ram=b[0x149];
    std::string title;
    const size_t end=(cgb&0x80)?0x13F:0x144;
    for(size_t i=0x134;i<end && b[i];++i) if(b[i]>=32 && b[i]<127) title.push_back((char)b[i]);
    std::string mapper=cart<7?mbc[cart]:"unknown";
    if(cart==0xFC) mapper="POCKET CAMERA";
    uint8_t sum=0; for(size_t i=0x134;i<=0x14C;++i) sum=(uint8_t)(sum-b[i]-1);
    const unsigned global=((unsigned)b[0x14E]<<8)|b[0x14F];
    unsigned calc=0; for(size_t i=0;i<b.size();++i) if(i!=0x14E && i!=0x14F) calc=(calc+b[i])&0xFFFF;
    std::cout << "system: Game Boy\n title: " << title << "\nmapper: " << mapper
              << "\ncartridge: " << hex(cart) << "\nCGB: " << ((cgb&0xC0)==0xC0?"CGB-only":(cgb&0x80)?"CGB-compatible":"DMG")
              << "\nROM-size-code: " << hex(rc) << "\nRAM-size-code: " << hex(ram)
              << "\nactual: " << b.size() << " bytes\nheader-checksum: " << (sum==b[0x14D]?"valid":"INVALID")
              << "\nglobal-checksum: " << (calc==global?"valid":"INVALID") << "\n";
}
static void strings(const Bytes& b, size_t minlen) {
    size_t i=0;
    while(i<b.size()) {
        if(b[i]<0x20 || b[i]>0x7E) { ++i; continue; }
        size_t start=i; while(i<b.size() && b[i]>=0x20 && b[i]<=0x7E) ++i;
        if(i-start>=minlen) { std::cout << std::hex << std::uppercase << std::setw(8) << std::setfill('0') << start << "  "; std::cout.write((const char*)b.data()+start, (std::streamsize)(i-start)); std::cout << "\n"; }
    }
}
static void fix_gb_checksums(Bytes& b) {
    if(b.size()<0x150) throw std::runtime_error("not a complete GB header");
    uint8_t x=0; for(size_t i=0x134;i<=0x14C;++i) x=(uint8_t)(x-b[i]-1); b[0x14D]=x;
    unsigned sum=0; for(size_t i=0;i<b.size();++i) if(i!=0x14E && i!=0x14F) sum=(sum+b[i])&0xFFFF;
    b[0x14E]=(uint8_t)(sum>>8); b[0x14F]=(uint8_t)sum;
}
static Bytes ips_create(const Bytes& a,const Bytes& b) {
    Bytes out={'P','A','T','C','H'};
    const size_t lim=std::min<size_t>(b.size(),0x454F46);
    size_t i=0;
    while(i<lim) {
        if(i<a.size() && a[i]==b[i]) { ++i; continue; }
        size_t start=i; Bytes chunk;
        while(i<lim && chunk.size()<0xFFFF && (i>=a.size() || a[i]!=b[i])) chunk.push_back(b[i++]);
        out.push_back((start>>16)&255); out.push_back((start>>8)&255); out.push_back(start&255);
        out.push_back((chunk.size()>>8)&255); out.push_back(chunk.size()&255);
        out.insert(out.end(),chunk.begin(),chunk.end());
    }
    if(b.size()>lim && (a.size()<b.size() || !std::equal(b.begin()+lim,b.end(),a.begin()+lim)))
        throw std::runtime_error("IPS cannot encode changed bytes beyond 0x454F45");
    out.insert(out.end(),{'E','O','F'});
    if(a.size()!=b.size()) {
        if(b.size()>0xFFFFFF) throw std::runtime_error("IPS size field limited to 16 MiB");
        out.push_back((b.size()>>16)&255); out.push_back((b.size()>>8)&255); out.push_back(b.size()&255);
    }
    return out;
}
static Bytes ips_apply(const Bytes& src,const Bytes& p) {
    if(p.size()<8 || std::memcmp(p.data(),"PATCH",5)) throw std::runtime_error("invalid IPS signature");
    Bytes out=src; size_t pos=5;
    for(;;) {
        if(pos+3>p.size()) throw std::runtime_error("truncated IPS");
        if(p[pos]=='E'&&p[pos+1]=='O'&&p[pos+2]=='F') {
            pos+=3; if(pos==p.size()) return out;
            if(pos+3!=p.size()) throw std::runtime_error("invalid IPS trailing data");
            size_t n=((size_t)p[pos]<<16)|((size_t)p[pos+1]<<8)|p[pos+2]; out.resize(n,0); return out;
        }
        size_t off=((size_t)p[pos]<<16)|((size_t)p[pos+1]<<8)|p[pos+2]; pos+=3;
        if(pos+2>p.size()) throw std::runtime_error("truncated IPS record");
        size_t n=((size_t)p[pos]<<8)|p[pos+1]; pos+=2; Bytes data;
        if(!n) {
            if(pos+3>p.size()) throw std::runtime_error("truncated IPS RLE");
            size_t count=((size_t)p[pos]<<8)|p[pos+1]; uint8_t v=p[pos+2]; pos+=3;
            if(!count) throw std::runtime_error("zero IPS RLE length"); data.assign(count,v);
        } else { if(pos+n>p.size()) throw std::runtime_error("truncated IPS payload"); data.assign(p.begin()+pos,p.begin()+pos+n); pos+=n; }
        if(off+data.size()>out.size()) out.resize(off+data.size(),0);
        std::copy(data.begin(),data.end(),out.begin()+off);
    }
}
static size_t number(const char* s) { return std::stoull(s,nullptr,0); }
static void usage() {
    std::cout << "n0rec-romtool (C++17)\n"
      << "  inspect ROM\n  strings ROM [--min-length N]\n"
      << "  replace ROM OFFSET OLD NEW -o OUTPUT [--encoding ascii|latin1]\n"
      << "  ips-create ORIGINAL MODIFIED -o PATCH\n  ips-apply ROM PATCH -o OUTPUT\n";
}
int main(int argc,char**argv) {
    try {
        if(argc == 2 && std::string(argv[1]) == "selftest") {
            Bytes a(1024), b;
            for(size_t i=0;i<a.size();++i) a[i]=(uint8_t)i;
            b=a; b[12]=0xAA; b[900]=0x55;
            if(ips_apply(a, ips_create(a,b)) != b) throw std::runtime_error("IPS round-trip failed");
            Bytes gb(0x8000); gb[0x147]=0; gb[0x148]=0; gb[0x149]=0;
            fix_gb_checksums(gb);
            uint8_t hs=0; for(size_t i=0x134;i<=0x14C;++i) hs=(uint8_t)(hs-gb[i]-1);
            if(hs!=gb[0x14D]) throw std::runtime_error("GB header checksum test failed");
            std::cout << "ROM Workshop selftest: OK\\n"; return 0;
        }
        if(argc<3) { usage(); return 2; }
        std::string cmd=argv[1];
        if(cmd=="inspect") { inspect(read_file(argv[2])); return 0; }
        if(cmd=="strings") { size_t n=4; for(int i=3;i+1<argc;i++) if(std::string(argv[i])=="--min-length") n=number(argv[++i]); strings(read_file(argv[2]),n); return 0; }
        if(cmd=="replace") {
            if(argc<8) throw std::runtime_error("replace requires ROM OFFSET OLD NEW -o OUTPUT");
            Bytes b=read_file(argv[2]); size_t off=number(argv[3]); std::string old=argv[4], neu=argv[5], out;
            for(int i=6;i+1<argc;i++) if(std::string(argv[i])=="-o"||std::string(argv[i])=="--output") out=argv[++i];
            if(out.empty()||old.empty()||neu.size()>old.size()||off+old.size()>b.size()) throw std::runtime_error("invalid output, text length, or offset");
            if(!std::equal(old.begin(),old.end(),b.begin()+off)) throw std::runtime_error("original bytes at offset do not match OLD");
            std::copy(neu.begin(),neu.end(),b.begin()+off); std::fill(b.begin()+off+neu.size(),b.begin()+off+old.size(),0);
            if(std::memcmp(b.data(),"NES\x1A",4)!=0) fix_gb_checksums(b);
            write_file(out,b); std::cout<<"wrote "<<out<<"\n"; return 0;
        }
        if(cmd=="ips-create") { if(argc<6) throw std::runtime_error("ips-create ORIGINAL MODIFIED -o PATCH"); std::string out; for(int i=4;i+1<argc;i++) if(std::string(argv[i])=="-o") out=argv[++i]; if(out.empty()) throw std::runtime_error("missing -o"); write_file(out,ips_create(read_file(argv[2]),read_file(argv[3]))); return 0; }
        if(cmd=="ips-apply") { if(argc<6) throw std::runtime_error("ips-apply ROM PATCH -o OUTPUT"); std::string out; for(int i=4;i+1<argc;i++) if(std::string(argv[i])=="-o") out=argv[++i]; if(out.empty()) throw std::runtime_error("missing -o"); write_file(out,ips_apply(read_file(argv[2]),read_file(argv[3]))); return 0; }
        usage(); return 2;
    } catch(const std::exception& e) { std::cerr<<"n0rec-romtool: "<<e.what()<<"\n"; return 2; }
}
