// LolWall (Local Oneliner Wall) by Craig Hendricks / CodeFenix, ConstructiveChaos BBS.
// Native C++ adaptation of LolWall-sbbs v0.260502. See LICENSE and CREDITS.txt.
#include "wall.hpp"
#include <algorithm>
#include <charconv>
#include <iostream>
#include <sstream>
#include <thread>

namespace wall {
namespace {
using std::string;
using View = std::string_view;
const string reset="\033[0m", hide="\033[?25l", show="\033[?25h", clear="\033[2J\033[H";
const char credit[] = "X-Wall 1.0.1 - LolWall by Craig Hendricks (CodeFenix)\n"
    "ConstructiveChaos BBS  https://github.com/codefenix-dev/LolWall-sbbs\n";

string at(unsigned x,unsigned y) {
    return "\033["+std::to_string(y)+";"+std::to_string(x)+"H";
}
string upper(string s) {
    for (auto& c:s) if (c>='a' && c<='z') c-=32;
    return s;
}
string trim(View value) {
    const auto i=value.find_first_not_of(" \t\r\n");
    return i==View::npos ? string{} : string(value.substr(i,value.find_last_not_of(" \t\r\n")-i+1));
}
bool digit(char c) { return c>='0' && c<='9'; }
int pipe(View s) {
    if (s.size()<3 || s[0]!='|' || !digit(s[1]) || !digit(s[2])) return -1;
    int n=(s[1]-'0')*10+s[2]-'0';
    return n<24?n:-1;
}
int dim(int n) {
    if (n==3 || n==7) return 8;
    if (n==5) return 4;
    if (n>=9 && n<=15) return n-8;
    if (n==17) return 16;
    return n>17?17:n;
}
string ink(int n) {
    static constexpr int dos[]={0,4,2,6,1,5,3,7};
    if (n>=16) return "\033["+std::to_string(40+dos[n-16])+"m";
    return string(n>=8?"\033[1;":"\033[22;")+std::to_string(30+dos[n%8])+"m";
}
struct Render {
    string text;
    unsigned width=0;
};
Render paint(View raw,bool ansi,unsigned limit,unsigned fade=0) {
    Render out;
    while (!raw.empty()) {
        int code=pipe(raw);
        if (code>=0) {
            for (unsigned i=0;i<fade;++i) code=dim(code);
            if (ansi && out.width<limit) out.text+=ink(code);
            raw.remove_prefix(3);
        } else {
            unsigned char b=raw.front();
            raw.remove_prefix(1);
            if (b>=32 && b!=127 && out.width++<limit) out.text+=static_cast<char>(b);
        }
    }
    if (ansi) out.text+=reset;
    return out;
}

// Frame files are CP437 ANSI or Synchronet MSG. Never interpret @-codes, files
// or commands. Only art can position the cursor. Caller text goes through paint.
string artwork(View raw, unsigned first=1, unsigned last=22) {
    unsigned row=first;
    string out;
    bool bright=false;
    int fg=7;
    while (!raw.empty()) {
        auto c=static_cast<unsigned char>(raw.front());
        raw.remove_prefix(1);
        if (c==26) break;
        if (c=='\r' || c=='\n') {
            if (c=='\r' && !raw.empty() && raw.front()=='\n') raw.remove_prefix(1);
            if (++row>last) break;
            out+=at(1,row);
            continue;
        }
        if (c==1 && !raw.empty()) {
            auto a=static_cast<unsigned char>(raw.front());
            raw.remove_prefix(1);
            if (a>127) { out+="\033["+std::to_string(a-127)+"C"; continue; }
            if (a>='a' && a<='z') a-=32;
            if (a=='Z') break;
            auto color=View("KBGCRMYW").find(static_cast<char>(a));
            if (a=='N') { out+=reset; bright=false; fg=7; }
            else if (a=='H') { bright=true; out+=ink(fg+8); }
            else if (color!=View::npos) { fg=static_cast<int>(color); out+=ink(fg+(bright?8:0)); }
            else if (a>='0' && a<='7') out+=ink(16+a-'0');
        } else if (c==27 && !raw.empty() && raw.front()=='[') {
            size_t end=1;
            while (end<raw.size() && (digit(raw[end]) || raw[end]==';')) ++end;
            if (end<raw.size() && end<64 && View("mHfABCDJKsu").find(raw[end])!=View::npos) {
                out+='\033';
                out.append(raw.substr(0,end+1));
            }
            raw.remove_prefix(std::min(end+1,raw.size()));
        } else if (c>=32 || c==30 || c=='\r' || c=='\n') out+=static_cast<char>(c);
    }
    return out+reset;
}
fs::path local_file(const fs::path& root,const string& name) {
    auto file=root/name;
#ifndef _WIN32
    if (!path_exists(file)) {
        for (const auto& item:fs::directory_iterator(root)) {
            if (upper(item.path().filename().string())!=upper(name)) continue;
            if (file!=root/name) throw std::runtime_error("Duplicate wall filenames.");
            file=item.path();
        }
    }
#endif
    return file;
}
string load_art(const fs::path& directory) {
    auto choose=[&](const string& base) {
        auto path=local_file(directory,base+".ans");
        return path_exists(path) ? path : local_file(directory,base+".msg");
    };
    auto full=choose("x-wall"), top=choose("header"), box=choose("box");
    string screen;
    if (path_exists(full)) screen=artwork(read_file(full,262144));
    else if (!path_exists(top) && !path_exists(box)) throw std::runtime_error("No wall artwork.");
    auto replace=[&](const fs::path& path,unsigned first,unsigned last) {
        if (!path_exists(path)) return;
        for (unsigned y=first;y<=last;++y) screen+=at(1,y)+"\033[2K";
        screen+=at(1,first)+artwork(read_file(path,262144),first,last);
    };
    replace(top,1,6);
    replace(box,7,22);
    return screen;
}
struct Config {
    unsigned minimum=20, count=14, row=8, length=60;
    string caller="|03",sysop="|11",empty="The wall is empty! Add something!";
    std::vector<string> twits;
    explicit Config(const fs::path& path) {
        if (!path_exists(path)) return;
        std::istringstream input(read_file(path,65536));
        string line;
        while (std::getline(input,line)) {
            auto eq=line.find('=');
            if (eq==string::npos) continue;
            string k=upper(trim(line.substr(0,eq))), v=trim(line.substr(eq+1));
            auto value=[&](unsigned lo,unsigned hi) {
                unsigned n=0;
                auto end=v.data()+v.size();
                auto got=std::from_chars(v.data(),end,n);
                if (got.ec!=std::errc{} || got.ptr!=end || n<lo || n>hi)
                    throw std::runtime_error("Invalid x-wall.ini value for "+k);
                return n;
            };
            if (k=="TWITS") {
                twits.clear();
                std::istringstream names(v);
                while (std::getline(names,v,';')) twits.push_back(upper(trim(v)));
            } else if (k=="MINSECURITYLEVEL") minimum=value(0,2147483647);
            else if (k=="NUMBERTODISPLAY") count=value(1,22);
            else if (k=="ROWSTART") row=value(1,22);
            else if (k=="MAXPOSTLENGTH") length=value(1,61);
            else if (k=="BLANKWALLSTRING") empty=v;
            else if (k=="ALIASCOLOR" || k=="SYSOPCOLOR") {
                if (v.size()>48) throw std::runtime_error("Too many alias colors.");
                for (size_t i=0;i<v.size();i+=3) if (pipe(View(v).substr(i))<0)
                    throw std::runtime_error("Invalid pipe color in "+k);
                (k=="ALIASCOLOR"?caller:sysop)=v;
            }
        }
        if (row+count>23) throw std::runtime_error("Keep posts above row 23 in x-wall.ini.");
    }
};

struct Door {
    Session& session;
    Terminal& io;
    const Config& cfg;
    fs::path data;
    string frame,name;
    bool ansi,fade;
    void send(const string& screen) {
        if (session.limit && Clock::now()>=*session.limit) throw Disconnected{};
        auto text=to_utf8(screen,Encoding::cp437);
        if (session.terminal_encoding!=Encoding::cp437)
            for (size_t i=0;(i=text.find('\036',i))!=string::npos;i+=3) text.replace(i,1,"▲");
        io.write(text);
    }
    int read(Clock::duration timeout) {
        auto until=Clock::now()+timeout;
        if (session.limit) until=std::min(until,*session.limit);
        return io.key_until(until);
    }
    enum { arrow=256, del, ignore };
    int key() {
        int c=read(5min);
        if (c<0 || c==3 || c==4) throw Disconnected{};
        if (c==27) {
            int k=read(100ms);
            if (k!='[' && k!='O') return 27;
            int first=-1;
            for (int i=0;i<16;++i) {
                k=read(120ms);
                if (k<0) break;
                if (!i) first=k;
                if (k>='@' && k<='~') {
                    if (k>='A' && k<='D') return arrow;
                    if (k=='~' && first=='3') return del;
                    break;
                }
            }
            return ignore;
        }
        if (c>=128 && session.terminal_encoding==Encoding::utf8) {
            string bytes(1,static_cast<char>(c));
            if (c<194 || c>244) return ignore;
            int extra=c<224?1:c<240?2:3;
            while (extra--) {
                int b=read(1s);
                if (b<128 || b>191) return ignore;
                bytes+=static_cast<char>(b);
            }
            return static_cast<unsigned char>(for_terminal(bytes,Encoding::cp437).at(0));
        }
        return c;
    }
    void display() {
        auto lines=recent(data,cfg.count);
        if (lines.empty()) lines.push_back(cfg.empty);
        send(ansi ? reset+hide+clear+frame : "\r\n--- X-Wall ---\r\n");
        unsigned y=cfg.row;
        for (const auto& line:lines) {
            if (!ansi) send(paint(line,false,78).text+"\r\n");
            else for (int f=fade?3:0; f>=0;--f) {
                send(at(2,y)+paint(line,true,78,f).text);
                if (f) std::this_thread::sleep_for(15ms);
            }
            ++y;
        }
    }
    bool prompt(bool add) {
        bool yes=!add;
        const string q=add?"Add something? ":"OK? ";
        // Keep the default answer on the left, as in noyesbar and yesnobar.
        const auto choice=[](const string& label,bool selected) {
            return selected ? ink(17)+ink(15)+"["+label+"]"+reset : ink(9)+" "+label+" ";
        };
        if (ansi) {
            const char* mark=session.terminal_encoding==Encoding::ascii?"x":"\xfb";
            send((add?at(25,23):string("\r"))+hide+reset+ink(9)+"["+ink(11)+mark+ink(9)+"] "+ink(14)+q);
        }
        bool redraw=false;
        for (;;) {
            if (ansi) {
                const string options=add ? choice("No",!yes)+choice("Yes",yes)
                                         : choice("Yes",yes)+choice("No",!yes);
                // Both arrangements occupy nine columns. Only redraw the choices.
                send((redraw?"\033[9D":"")+options+reset);
                redraw=true;
            } else send("\r"+q+(yes?"[Y/n] ":"[y/N] "));
            int c=key();
            if (c==13) return yes;
            if (c=='Y' || c=='y') return true;
            if (c=='N' || c=='n' || c==27 || c=='Q' || c=='q') return false;
            if (c==arrow || c==' ' || c=='\t') yes=!yes;
        }
    }
    void editor_frame() {
        auto border=[](unsigned n,int color) {
            string s=ink(color);
            for (unsigned i=0;i<n;++i) s+="-=\xf0="[i%4];
            return s+ink(15)+"|"+reset+"\r\n";
        };
        auto limit=std::to_string(cfg.length);
        if (!ansi) { send("\r\nLet's have it ("+limit+" chars)...\r\n"); return; }
        string screen=reset+hide+clear+"  "+ink(9)+"Let's have it "+ink(8)+"("+ink(1)+limit+" chars"+ink(8)+")"+reset+"...\r\n";
        screen+=border(78,8)+string(78,' ')+ink(15)+"|\r\n"+border(78,8);
        screen+="\r\n  "+ink(1)+"Preview:\r\n"+border(cfg.length,9)+string(cfg.length,' ')+ink(15)+"|\r\n"+border(cfg.length,9);
        screen+="\r\nPipe colors:\r\n "+ink(8)+"Foreground:";
        for (int i=1;i<24;++i) {
            if (i==16) screen+="\r\n "+ink(8)+"Background:";
            screen+=" "+reset+"|"+(i>=16?ink(8):"")+ink(i)+(i<10?"0":"")+std::to_string(i)+reset;
        }
        send(screen);
    }
    string editor() {
        editor_frame();
        string raw;
        unsigned oldWidth=0;
        for (;;) {
            auto preview=paint(raw,ansi,cfg.length);
            if (ansi) {
                auto from=raw.size()>77 ? raw.size()-77 : 0;
                string part=raw.substr(from);
                string s=at(1,3)+reset+part+"\033[5;37m\xdb"+reset+(part.size()<77?" ":"");
                s+=at(15,6)+"("+ink(preview.width>cfg.length?4:3)+std::to_string(preview.width)
                    +" of "+std::to_string(cfg.length)+reset+")   ";
                s+=at(1,8)+preview.text;
                unsigned width=std::min(preview.width,cfg.length);
                if (width<oldWidth) s+=string(oldWidth-width,' ');
                oldWidth=width;
                send(s);
            }
            int c=key();
            if (c==27) return {};
            if (c==13) {
                if (preview.width>cfg.length) {
                    send(ansi?"\a":"\r\nToo long. Use Backspace.\r\n"+raw);
                    continue;
                }
                auto post=trim(raw);
                if (trim(paint(post,false,cfg.length).text).empty()) return {};
                return post;
            }
            if (c==8 || c==127 || c==del) {
                if (!raw.empty()) {
                    raw.pop_back();
                    if (!ansi) send("\b \b");
                }
            } else if (c>=32 && c<=255 && raw.size()<1024) {
                raw+=static_cast<char>(c);
                if (!ansi) send(string(1,static_cast<char>(c)));
            }
        }
    }
    void pause_at(unsigned x) {
        send((ansi ? at(x,23)+show : "\r\n")+string("Press any key to continue..."));
        key();
    }
    void run() {
        display();
        if (session.level<cfg.minimum ||
                std::find(cfg.twits.begin(),cfg.twits.end(),name)!=cfg.twits.end()) {
            pause_at(25);
        } else if (prompt(true)) {
            auto post=editor();
            send(ansi ? reset+show+clear+ink(8) : "\r\n");
            if (post.empty()) send("chickened out...\r\n");
            else {
                send("You entered:\r\n   "+(ansi?reset:"")+paint(post,ansi,cfg.length).text+"\r\n\r\n");
                if (prompt(false)) {
                    string alias=name.substr(0,15);
                    std::replace(alias.begin(),alias.end(),'|','!');
                    if (session.limit && Clock::now()>=*session.limit) throw Disconnected{};
                    append(data,(session.sysop?cfg.sysop:cfg.caller)+string(15-alias.size(),' ')+alias+
                        "|08: |07"+post+"|07|16");
                    send((ansi?"\033[3B"+ink(15):"\r\n")+"Added!\r\n");
                } else send((ansi?"\033[3B"+ink(8):"\r\n")+"aborted...\r\n");
            }
            std::this_thread::sleep_for(750ms);
            display();
            pause_at(30);
        }
        send(ansi ? reset+show+clear : "\r\n");
    }
};
int launch(int argc,char** argv) {
    fs::path directory=executable_directory(),drop;
    bool local=false,plain=false,fade=true;
    string nickname="SYSOP";
    for (int i=1;i<argc;++i) {
        string option=argv[i];
        auto next=[&]() -> string {
            if (++i>=argc) throw std::runtime_error("Option needs an argument.");
            return argv[i];
        };
        if (option=="--help" || option=="-h" || option=="/?") {
            std::cout<<credit<<"x-wall --drop FILE [--dir WALL-DIRECTORY] [--plain] [--no-fade]\n"
                "x-wall /L [--name ALIAS] [--dir WALL-DIRECTORY]\n"
                "See SYSOP.txt for BBS setup and drop files.\n";
            return 0;
        } else if (option=="--version") { std::cout<<credit; return 0; }
        else if (option=="--drop" && drop.empty()) drop=next();
        else if (option=="--dir") directory=next();
        else if (option=="--local" || option=="/L" || option=="/l") local=true;
        else if (option=="--name") nickname=next();
        else if (option=="--plain") plain=true;
        else if (option=="--no-fade") fade=false;
        else if (drop.empty() && !option.empty() && option.front()!='-') drop=option;
        else throw std::runtime_error("Unknown argument. Use --help.");
    }
    Session s;
    if (local) {
        if (!drop.empty()) throw std::runtime_error("Local mode cannot use a drop file.");
        s.local=true;
        s.ansi=true;
        s.sysop=true;
        s.level=65535;
        s.alias=safe_alias(nickname);
        if (s.alias.empty()) throw std::runtime_error("Missing local name.");
        s.terminal_encoding=Encoding::utf8;
    } else s=load_session(drop);
    if (plain) s.ansi=false;
    const Config cfg(local_file(directory,"x-wall.ini"));
    string frame=s.ansi ? load_art(directory) : "";
    auto data=local_file(directory,"x-wall.dat");
    Terminal io(s);
    Door door{s,io,cfg,data,frame,upper(for_terminal(s.alias,Encoding::cp437)),s.ansi,fade};
    try { door.run(); }
    catch (...) {
        if (s.ansi) { try { io.write(reset+show); } catch (...) {} }
        throw;
    }
    return 0;
}
} // namespace
} // namespace wall
int main(int argc,char** argv) {
    try { return wall::launch(argc,argv); }
    catch (const wall::Disconnected&) { return 0; }
    catch (const std::exception& error) {
        std::cerr<<"X-Wall: "<<error.what()<<"\n";
        return 1;
    }
}
