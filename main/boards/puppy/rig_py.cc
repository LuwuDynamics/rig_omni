#include "rig_py.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#if defined(ESP_PLATFORM)
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif

namespace {

enum class Ek {
    None,
    Num,
    Flt,
    Str,
    Name,
    Bool,
    Nil,
    Bin,
    Una,
    Call,
    Attr,
    Sub,
    List,
    Dict,
    Slice,
    Gen
};

enum class Sk {
    Pass,
    Break,
    Cont,
    Ret,
    Expr,
    Assign,
    If,
    While,
    For,
    Def,
    Try,
    Import,
    From,
    Del,
    Global
};

enum class Vk {
    Nil,
    Bool,
    Int,
    Flt,
    Str,
    Bytes,
    List,
    Dict,
    Func,
    Native,
    Bound,
    Mod,
    Type,
    Builtin
};

enum class Flow { Ok, Brk, Cont, Ret, Err };

enum class Bi {
    Print,
    IntFn,
    StrFn,
    Len,
    Abs,
    Min,
    Max,
    Sorted,
    Dir,
    Globals,
    Range,
    Exec
};

struct Expr {
    Ek kind;
    int line;
    std::string text;
    int64_t i;
    double f;
    bool flag;
    int aux;
    std::vector<Expr> xs;
    std::vector<std::string> keys;
    Expr() : kind(Ek::None), line(1), i(0), f(0), flag(false), aux(0) {}
};

struct Stmt {
    Sk kind;
    int line;
    std::string name;
    std::vector<std::string> names;
    Expr expr;
    Expr expr2;
    bool has_expr;
    std::vector<Stmt> body;
    std::vector<Stmt> orelse;
    std::vector<Expr> tests;
    std::vector<std::vector<Stmt>> bodies;
    std::vector<char> handler_bare;
    std::vector<std::string> handler_as;
    std::vector<Expr> handler_types;
    std::vector<std::vector<Stmt>> handler_body;
    Stmt() : kind(Sk::Pass), line(1), has_expr(false) {}
};

struct Val {
    Vk kind;
    bool b;
    int64_t i;
    double f;
    std::string text;
    int idx;
    Val() : kind(Vk::Nil), b(false), i(0), f(0), idx(0) {}
};

struct ListObj {
    std::vector<Val> items;
};

struct DictObj {
    std::vector<std::pair<std::string, Val>> items;
};

struct FuncObj {
    std::string name;
    std::vector<std::string> params;
    std::set<std::string> locals;
    std::set<std::string> globs;
    std::vector<Stmt> body;
};

struct ObjObj {
    void* ptr;
    std::string type_name;
};

struct BoundObj {
    Val recv;
    std::string method;
    bool is_native;
    int native_id;
    BoundObj() : is_native(false), native_id(0) {}
};

struct Nat {
    std::string mod;
    std::string name;
    RigPyFn fn;
    void* user;
};

struct Meth {
    std::string type_name;
    std::string name;
    RigPyFn fn;
    void* user;
};

struct Attr {
    std::string type_name;
    std::string name;
    RigPyFn fn;
    void* user;
};

struct Mod {
    std::string name;
    std::vector<int> natives;
    std::vector<std::pair<std::string, Val>> consts;
};

enum class Fk { Func, Gen };

struct Frame {
    Fk kind;
    int func_id;
    std::string gen_var;
    std::map<std::string, Val> locals;
    Frame() : kind(Fk::Func), func_id(0) {}
};

struct CallFrame {
    std::string name;
    int line;
};

enum class Tk { End, Nl, Indent, Dedent, Name, Num, Str, Op };

struct Tok {
    Tk kind;
    std::string text;
    int64_t i;
    double f;
    bool is_float;
    int line;
    Tok() : kind(Tk::End), i(0), f(0), is_float(false), line(1) {}
};

size_t g_used = 0;
bool g_exc = false;
std::string g_exc_type;
std::string g_exc_msg;
std::vector<CallFrame> g_calls;
std::vector<Frame> g_frames;
std::map<std::string, Val> g_globals;
std::map<std::string, Val> g_builtins;
std::vector<ListObj> g_lists;
std::vector<DictObj> g_dicts;
std::vector<FuncObj> g_funcs;
std::vector<ObjObj> g_objs;
std::vector<BoundObj> g_bounds;
std::vector<Nat> g_natives;
std::vector<Meth> g_methods;
std::vector<Attr> g_attrs;
std::vector<Mod> g_mods;
std::vector<Val> g_argvals;
std::vector<std::string> g_argkeys;
Val g_ret;
bool g_has_ret = false;
void* g_self = nullptr;
int g_depth = 0;
uint32_t g_rng = 1;

void (*g_out)(const char*, size_t, void*) = nullptr;
void* g_out_user = nullptr;
void (*g_log)(const char*, void*) = nullptr;
void* g_log_user = nullptr;
void (*g_done)(void*) = nullptr;
void* g_done_user = nullptr;
void (*g_script_begin)(void*) = nullptr;
void (*g_script_end)(void*) = nullptr;
void* g_script_user = nullptr;
void (*g_discard)(void*) = nullptr;
void* g_discard_user = nullptr;
void (*g_exec_file)(const char*, size_t, void*) = nullptr;
void* g_exec_user = nullptr;
void (*g_delay)(int64_t, void*) = nullptr;
int64_t (*g_now)(void*) = nullptr;
void* g_clock_user = nullptr;

std::atomic<int> g_busy{0};
std::atomic<int> g_flag{0};
bool g_inited = false;

#if defined(ESP_PLATFORM)
TaskHandle_t g_task = nullptr;
std::string g_job;
#endif

void Raise(const std::string& type, const std::string& msg) {
    if (g_exc) {
        return;
    }
    g_exc = true;
    g_exc_type = type;
    g_exc_msg = msg;
}

bool Charge(size_t n) {
    if (g_exc) {
        return false;
    }
    if (n > static_cast<size_t>(kRigPyHeapCap) || g_used > static_cast<size_t>(kRigPyHeapCap) - n) {
        Raise("MemoryError", "memory allocation failed");
        return false;
    }
    g_used += n;
    return true;
}

void WriteOut(const std::string& s) {
    if (g_out != nullptr && !s.empty()) {
        g_out(s.data(), s.size(), g_out_user);
    }
}

Val VNil() {
    return Val();
}

Val VBool(bool b) {
    Val v;
    v.kind = Vk::Bool;
    v.b = b;
    return v;
}

Val VInt(int64_t i) {
    if (!Charge(8)) {
        return VNil();
    }
    Val v;
    v.kind = Vk::Int;
    v.i = i;
    return v;
}

Val VFlt(double f) {
    if (!Charge(8)) {
        return VNil();
    }
    Val v;
    v.kind = Vk::Flt;
    v.f = f;
    return v;
}

Val VStr(const std::string& s) {
    if (!Charge(s.size())) {
        return VNil();
    }
    Val v;
    v.kind = Vk::Str;
    v.text = s;
    return v;
}

Val VBytes(const std::string& s) {
    if (!Charge(s.size())) {
        return VNil();
    }
    Val v;
    v.kind = Vk::Bytes;
    v.text = s;
    return v;
}

Val VType(const std::string& name) {
    Val v;
    v.kind = Vk::Type;
    v.text = name;
    return v;
}

Val VBuiltin(Bi id) {
    Val v;
    v.kind = Vk::Builtin;
    v.i = static_cast<int64_t>(id);
    return v;
}

int NewList() {
    if (!Charge(16)) {
        return -1;
    }
    g_lists.push_back(ListObj());
    return static_cast<int>(g_lists.size() - 1);
}

Val VList(int idx) {
    Val v;
    v.kind = Vk::List;
    v.idx = idx;
    return v;
}

int NewDict() {
    if (!Charge(16)) {
        return -1;
    }
    g_dicts.push_back(DictObj());
    return static_cast<int>(g_dicts.size() - 1);
}

Val VDict(int idx) {
    Val v;
    v.kind = Vk::Dict;
    v.idx = idx;
    return v;
}

bool IsNum(const Val& v) {
    return v.kind == Vk::Int || v.kind == Vk::Flt || v.kind == Vk::Bool;
}

double AsDbl(const Val& v) {
    if (v.kind == Vk::Flt) {
        return v.f;
    }
    if (v.kind == Vk::Bool) {
        return v.b ? 1 : 0;
    }
    return static_cast<double>(v.i);
}

int64_t AsInt(const Val& v) {
    if (v.kind == Vk::Bool) {
        return v.b ? 1 : 0;
    }
    if (v.kind == Vk::Flt) {
        return static_cast<int64_t>(v.f);
    }
    if (v.kind == Vk::Int) {
        return v.i;
    }
    return 0;
}

bool Truthy(const Val& v) {
    if (v.kind == Vk::Nil) {
        return false;
    }
    if (v.kind == Vk::Bool) {
        return v.b;
    }
    if (v.kind == Vk::Int) {
        return v.i != 0;
    }
    if (v.kind == Vk::Flt) {
        return v.f != 0;
    }
    if (v.kind == Vk::Str || v.kind == Vk::Bytes) {
        return !v.text.empty();
    }
    if (v.kind == Vk::List) {
        return v.idx >= 0 && !g_lists[v.idx].items.empty();
    }
    if (v.kind == Vk::Dict) {
        return v.idx >= 0 && !g_dicts[v.idx].items.empty();
    }
    return true;
}

std::string NumText(const Val& v) {
    if (v.kind == Vk::Bool) {
        return v.b ? "True" : "False";
    }
    if (v.kind == Vk::Int) {
        return std::to_string(v.i);
    }
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.15g", v.f);
    return buf;
}

std::string Escape(const std::string& s, char quote) {
    std::string o;
    for (unsigned char c : s) {
        if (c == '\\' || c == static_cast<unsigned char>(quote)) {
            o.push_back('\\');
            o.push_back(static_cast<char>(c));
        } else if (c == '\n') {
            o += "\\n";
        } else if (c == '\r') {
            o += "\\r";
        } else if (c == '\t') {
            o += "\\t";
        } else if (c < 32) {
            char buf[8];
            std::snprintf(buf, sizeof(buf), "\\x%02x", c);
            o += buf;
        } else {
            o.push_back(static_cast<char>(c));
        }
    }
    return o;
}

std::string Repr(const Val& v, int depth);

std::string Repr(const Val& v, int depth) {
    if (depth > 8) {
        return "...";
    }
    if (v.kind == Vk::Nil) {
        return "None";
    }
    if (v.kind == Vk::Bool) {
        return v.b ? "True" : "False";
    }
    if (v.kind == Vk::Int || v.kind == Vk::Flt) {
        return NumText(v);
    }
    if (v.kind == Vk::Str) {
        return std::string("'") + Escape(v.text, '\'') + "'";
    }
    if (v.kind == Vk::Bytes) {
        return std::string("b'") + Escape(v.text, '\'') + "'";
    }
    if (v.kind == Vk::List) {
        std::string o = "[";
        if (v.idx >= 0 && v.idx < static_cast<int>(g_lists.size())) {
            const std::vector<Val>& items = g_lists[v.idx].items;
            for (size_t n = 0; n < items.size(); ++n) {
                if (n != 0) {
                    o += ", ";
                }
                o += Repr(items[n], depth + 1);
            }
        }
        o += "]";
        return o;
    }
    if (v.kind == Vk::Dict) {
        std::string o = "{";
        if (v.idx >= 0 && v.idx < static_cast<int>(g_dicts.size())) {
            const std::vector<std::pair<std::string, Val>>& items = g_dicts[v.idx].items;
            for (size_t n = 0; n < items.size(); ++n) {
                if (n != 0) {
                    o += ", ";
                }
                o += "'";
                o += Escape(items[n].first, '\'');
                o += "': ";
                o += Repr(items[n].second, depth + 1);
            }
        }
        o += "}";
        return o;
    }
    if (v.kind == Vk::Type) {
        return v.text;
    }
    if (v.kind == Vk::Func) {
        return "<function " + v.text + ">";
    }
    if (v.kind == Vk::Mod) {
        return "<module '" + v.text + "'>";
    }
    return "<object>";
}

std::string Shown(const Val& v) {
    if (v.kind == Vk::Str) {
        return v.text;
    }
    return Repr(v, 0);
}

void EmitError() {
    std::string o = "Traceback (most recent call last):\r\n";
    if (g_calls.empty()) {
        o += "  File \"<stdin>\", line 1, in <module>\r\n";
    } else {
        for (size_t n = 0; n < g_calls.size(); ++n) {
            o += "  File \"<stdin>\", line ";
            o += std::to_string(g_calls[n].line);
            o += ", in ";
            o += g_calls[n].name;
            o += "\r\n";
        }
    }
    o += g_exc_type;
    if (!g_exc_msg.empty()) {
        o += ": ";
        o += g_exc_msg;
    }
    o += "\r\n";
    WriteOut(o);
    if (g_log != nullptr) {
        std::string line = "error=" + g_exc_type;
        g_log(line.c_str(), g_log_user);
    }
}

void ClearScript() {
    g_globals.clear();
    g_lists.clear();
    g_dicts.clear();
    g_funcs.clear();
    g_objs.clear();
    g_bounds.clear();
    g_frames.clear();
    g_calls.clear();
    g_used = 0;
    g_exc = false;
    g_exc_type.clear();
    g_exc_msg.clear();
    g_depth = 0;
    g_self = nullptr;
}

bool Checkpoint(int line) {
    if (!g_calls.empty()) {
        g_calls.back().line = line;
    }
    if (g_delay != nullptr) {
        g_delay(0, g_clock_user);
    }
    if (g_flag.load() != 0) {
        Raise("KeyboardInterrupt", "");
        return true;
    }
    return g_exc;
}

Val Lookup(const std::string& name);

void AssignName(const std::string& name, const Val& val) {
    if (!g_frames.empty() && g_frames.back().kind == Fk::Func) {
        FuncObj& fn = g_funcs[g_frames.back().func_id];
        if (fn.globs.count(name) != 0) {
            g_globals[name] = val;
            return;
        }
        g_frames.back().locals[name] = val;
        return;
    }
    if (!g_frames.empty() && g_frames.back().kind == Fk::Gen) {
        if (name == g_frames.back().gen_var) {
            g_frames.back().locals[name] = val;
            return;
        }
    }
    g_globals[name] = val;
}

Val Lookup(const std::string& name) {
    if (!g_frames.empty() && g_frames.back().kind == Fk::Func) {
        Frame& fr = g_frames.back();
        FuncObj& fn = g_funcs[fr.func_id];
        if (fn.globs.count(name) != 0) {
            std::map<std::string, Val>::iterator it = g_globals.find(name);
            if (it == g_globals.end()) {
                Raise("NameError", "name '" + name + "' isn't defined");
                return VNil();
            }
            return it->second;
        }
        if (fn.locals.count(name) != 0) {
            std::map<std::string, Val>::iterator it = fr.locals.find(name);
            if (it == fr.locals.end()) {
                Raise("UnboundLocalError", "local variable '" + name + "' referenced before assignment");
                return VNil();
            }
            return it->second;
        }
    } else if (!g_frames.empty() && g_frames.back().kind == Fk::Gen) {
        std::map<std::string, Val>::iterator it = g_frames.back().locals.find(name);
        if (it != g_frames.back().locals.end()) {
            return it->second;
        }
    }
    std::map<std::string, Val>::iterator git = g_globals.find(name);
    if (git != g_globals.end()) {
        return git->second;
    }
    std::map<std::string, Val>::iterator bit = g_builtins.find(name);
    if (bit != g_builtins.end()) {
        return bit->second;
    }
    Raise("NameError", "name '" + name + "' isn't defined");
    return VNil();
}

bool Equals(const Val& a, const Val& b);

bool Equals(const Val& a, const Val& b) {
    if (IsNum(a) && IsNum(b)) {
        if (a.kind == Vk::Flt || b.kind == Vk::Flt) {
            return AsDbl(a) == AsDbl(b);
        }
        return AsInt(a) == AsInt(b);
    }
    if (a.kind != b.kind) {
        return false;
    }
    if (a.kind == Vk::Str || a.kind == Vk::Bytes) {
        return a.text == b.text;
    }
    if (a.kind == Vk::Nil) {
        return true;
    }
    if (a.kind == Vk::List) {
        if (a.idx < 0 || b.idx < 0) {
            return false;
        }
        const std::vector<Val>& x = g_lists[a.idx].items;
        const std::vector<Val>& y = g_lists[b.idx].items;
        if (x.size() != y.size()) {
            return false;
        }
        for (size_t n = 0; n < x.size(); ++n) {
            if (!Equals(x[n], y[n])) {
                return false;
            }
        }
        return true;
    }
    return false;
}

bool Less(const Val& a, const Val& b) {
    if (IsNum(a) && IsNum(b)) {
        if (a.kind == Vk::Flt || b.kind == Vk::Flt) {
            return AsDbl(a) < AsDbl(b);
        }
        return AsInt(a) < AsInt(b);
    }
    if (a.kind == Vk::Str && b.kind == Vk::Str) {
        return a.text < b.text;
    }
    Raise("TypeError", "unorderable types");
    return false;
}

Val Eval(const Expr& e);
Val EvalDict(const Expr& e);
Flow ExecBlock(const std::vector<Stmt>& body);

std::vector<Val> ItemsOf(const Val& v) {
    std::vector<Val> out;
    if (v.kind == Vk::List && v.idx >= 0) {
        out = g_lists[v.idx].items;
        return out;
    }
    if (v.kind == Vk::Str || v.kind == Vk::Bytes) {
        for (size_t n = 0; n < v.text.size(); ++n) {
            out.push_back(VStr(std::string(1, v.text[n])));
            if (g_exc) {
                return out;
            }
        }
        return out;
    }
    if (v.kind == Vk::Dict && v.idx >= 0) {
        for (size_t n = 0; n < g_dicts[v.idx].items.size(); ++n) {
            out.push_back(VStr(g_dicts[v.idx].items[n].first));
            if (g_exc) {
                return out;
            }
        }
        return out;
    }
    Raise("TypeError", "object is not iterable");
    return out;
}

Val CallNativeId(int id, const std::vector<Val>& args, const std::vector<std::string>& keys, void* self) {
    if (id < 0 || id >= static_cast<int>(g_natives.size())) {
        Raise("TypeError", "bad native");
        return VNil();
    }
    g_argvals = args;
    g_argkeys = keys;
    g_has_ret = false;
    g_ret = VNil();
    g_self = self;
    bool before = g_exc;
    g_natives[id].fn(g_natives[id].user);
    g_self = nullptr;
    g_argvals.clear();
    g_argkeys.clear();
    if (g_exc && !before) {
        return VNil();
    }
    if (g_exc) {
        return VNil();
    }
    if (!g_has_ret) {
        return VNil();
    }
    return g_ret;
}

Val CallBuiltin(Bi id, const std::vector<Val>& args);

Val CallBound(int bound_id, const std::vector<Val>& args, const std::vector<std::string>& keys) {
    if (bound_id < 0 || bound_id >= static_cast<int>(g_bounds.size())) {
        Raise("TypeError", "bad method");
        return VNil();
    }
    BoundObj b = g_bounds[bound_id];
    if (b.is_native) {
        void* self = nullptr;
        if (b.recv.text == "obj" && b.recv.idx >= 0 && b.recv.idx < static_cast<int>(g_objs.size())) {
            self = g_objs[b.recv.idx].ptr;
        }
        if (b.native_id < 0 || b.native_id >= static_cast<int>(g_methods.size())) {
            Raise("TypeError", "bad method");
            return VNil();
        }
        g_argvals = args;
        g_argkeys = keys;
        g_has_ret = false;
        g_ret = VNil();
        g_self = self;
        g_methods[b.native_id].fn(g_methods[b.native_id].user);
        g_self = nullptr;
        g_argvals.clear();
        g_argkeys.clear();
        if (g_exc) {
            return VNil();
        }
        if (!g_has_ret) {
            return VNil();
        }
        return g_ret;
    }
    if (b.method == "append") {
        if (args.size() != 1) {
            Raise("TypeError", "append takes 1 argument");
            return VNil();
        }
        if (!Charge(8 + args[0].text.size())) {
            return VNil();
        }
        g_lists[b.recv.idx].items.push_back(args[0]);
        return VNil();
    }
    if (b.method == "index") {
        if (args.size() != 1) {
            Raise("TypeError", "index takes 1 argument");
            return VNil();
        }
        const std::vector<Val>& items = g_lists[b.recv.idx].items;
        for (size_t n = 0; n < items.size(); ++n) {
            if (Equals(items[n], args[0])) {
                return VInt(static_cast<int64_t>(n));
            }
        }
        Raise("ValueError", "value is not in list");
        return VNil();
    }
    if (b.method == "join") {
        if (args.size() != 1 || args[0].kind != Vk::List) {
            Raise("TypeError", "join expects a list");
            return VNil();
        }
        std::string o;
        const std::vector<Val>& items = g_lists[args[0].idx].items;
        for (size_t n = 0; n < items.size(); ++n) {
            if (items[n].kind != Vk::Str) {
                Raise("TypeError", "sequence item is not a str");
                return VNil();
            }
            if (n != 0) {
                o += b.recv.text;
            }
            o += items[n].text;
        }
        return VStr(o);
    }
    if (b.method == "split") {
        std::vector<std::string> parts;
        const std::string& s = b.recv.text;
        if (args.empty()) {
            size_t i = 0;
            while (i < s.size()) {
                while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) {
                    i++;
                }
                if (i >= s.size()) {
                    break;
                }
                size_t j = i;
                while (j < s.size() && s[j] != ' ' && s[j] != '\t' && s[j] != '\n' && s[j] != '\r') {
                    j++;
                }
                parts.push_back(s.substr(i, j - i));
                i = j;
            }
        } else if (args.size() == 1 && args[0].kind == Vk::Str) {
            const std::string& sep = args[0].text;
            if (sep.empty()) {
                Raise("ValueError", "empty separator");
                return VNil();
            }
            size_t i = 0;
            while (i <= s.size()) {
                size_t j = s.find(sep, i);
                if (j == std::string::npos) {
                    parts.push_back(s.substr(i));
                    break;
                }
                parts.push_back(s.substr(i, j - i));
                i = j + sep.size();
                if (i == s.size()) {
                    parts.push_back("");
                    break;
                }
            }
        } else {
            Raise("TypeError", "split expects a separator");
            return VNil();
        }
        int id = NewList();
        if (id < 0) {
            return VNil();
        }
        for (size_t n = 0; n < parts.size(); ++n) {
            Val piece = VStr(parts[n]);
            if (g_exc) {
                return VNil();
            }
            g_lists[id].items.push_back(piece);
        }
        return VList(id);
    }
    if (b.method == "strip") {
        const std::string& s = b.recv.text;
        size_t a = 0;
        size_t c = s.size();
        while (a < c && (s[a] == ' ' || s[a] == '\t' || s[a] == '\n' || s[a] == '\r')) {
            a++;
        }
        while (c > a && (s[c - 1] == ' ' || s[c - 1] == '\t' || s[c - 1] == '\n' || s[c - 1] == '\r')) {
            c--;
        }
        return VStr(s.substr(a, c - a));
    }
    if (b.method == "decode") {
        return VStr(b.recv.text);
    }
    Raise("AttributeError", "unknown method");
    return VNil();
}

Mod* FindMod(const std::string& name) {
    for (size_t n = 0; n < g_mods.size(); ++n) {
        if (g_mods[n].name == name) {
            return &g_mods[n];
        }
    }
    return nullptr;
}

Val AttrOf(const Val& obj, const std::string& name) {
    if (obj.kind == Vk::Mod) {
        Mod* m = FindMod(obj.text);
        if (m == nullptr) {
            Raise("ImportError", "no module named '" + obj.text + "'");
            return VNil();
        }
        for (size_t n = 0; n < m->consts.size(); ++n) {
            if (m->consts[n].first == name) {
                return m->consts[n].second;
            }
        }
        for (size_t n = 0; n < m->natives.size(); ++n) {
            int id = m->natives[n];
            if (g_natives[id].name == name) {
                Val v;
                v.kind = Vk::Native;
                v.idx = id;
                v.text = name;
                return v;
            }
        }
        Raise("AttributeError", "module '" + obj.text + "' has no attribute '" + name + "'");
        return VNil();
    }
    if (obj.kind == Vk::List && (name == "append" || name == "index")) {
        BoundObj b;
        b.recv = obj;
        b.method = name;
        g_bounds.push_back(b);
        Val v;
        v.kind = Vk::Bound;
        v.idx = static_cast<int>(g_bounds.size() - 1);
        return v;
    }
    if (obj.kind == Vk::Str && (name == "join" || name == "split" || name == "strip")) {
        BoundObj b;
        b.recv = obj;
        b.method = name;
        g_bounds.push_back(b);
        Val v;
        v.kind = Vk::Bound;
        v.idx = static_cast<int>(g_bounds.size() - 1);
        return v;
    }
    if (obj.kind == Vk::Bytes && name == "decode") {
        BoundObj b;
        b.recv = obj;
        b.method = name;
        g_bounds.push_back(b);
        Val v;
        v.kind = Vk::Bound;
        v.idx = static_cast<int>(g_bounds.size() - 1);
        return v;
    }
    if (obj.kind == Vk::Int && obj.text == "obj") {
        if (obj.idx < 0 || obj.idx >= static_cast<int>(g_objs.size())) {
            Raise("AttributeError", "bad object");
            return VNil();
        }
        const std::string& type_name = g_objs[obj.idx].type_name;
        void* ptr = g_objs[obj.idx].ptr;
        for (size_t n = 0; n < g_attrs.size(); ++n) {
            if (g_attrs[n].type_name == type_name && g_attrs[n].name == name) {
                g_argvals.clear();
                g_argkeys.clear();
                g_has_ret = false;
                g_ret = VNil();
                g_self = ptr;
                g_attrs[n].fn(g_attrs[n].user);
                g_self = nullptr;
                g_argvals.clear();
                g_argkeys.clear();
                if (g_exc) {
                    return VNil();
                }
                if (!g_has_ret) {
                    return VNil();
                }
                return g_ret;
            }
        }
        for (size_t n = 0; n < g_methods.size(); ++n) {
            if (g_methods[n].type_name == type_name && g_methods[n].name == name) {
                BoundObj b;
                b.recv = obj;
                b.method = name;
                b.is_native = true;
                b.native_id = static_cast<int>(n);
                g_bounds.push_back(b);
                Val v;
                v.kind = Vk::Bound;
                v.idx = static_cast<int>(g_bounds.size() - 1);
                return v;
            }
        }
        Raise("AttributeError", "'" + type_name + "' object has no attribute '" + name + "'");
        return VNil();
    }
    Raise("AttributeError", "object has no attribute '" + name + "'");
    return VNil();
}

int64_t NormalizeIndex(int64_t i, int64_t n, bool* ok) {
    if (i < 0) {
        i += n;
    }
    if (i < 0 || i >= n) {
        *ok = false;
        return 0;
    }
    *ok = true;
    return i;
}

Val SliceOf(const Val& obj, bool has_start, bool has_end, const Val& start, const Val& end) {
    int64_t n = 0;
    if (obj.kind == Vk::List) {
        n = static_cast<int64_t>(g_lists[obj.idx].items.size());
    } else if (obj.kind == Vk::Str || obj.kind == Vk::Bytes) {
        n = static_cast<int64_t>(obj.text.size());
    } else {
        Raise("TypeError", "object is not subscriptable");
        return VNil();
    }
    int64_t a = 0;
    int64_t b = n;
    if (has_start) {
        if (!IsNum(start)) {
            Raise("TypeError", "slice indices must be integers");
            return VNil();
        }
        a = AsInt(start);
        if (a < 0) {
            a += n;
        }
        if (a < 0) {
            a = 0;
        }
        if (a > n) {
            a = n;
        }
    }
    if (has_end) {
        if (!IsNum(end)) {
            Raise("TypeError", "slice indices must be integers");
            return VNil();
        }
        b = AsInt(end);
        if (b < 0) {
            b += n;
        }
        if (b < 0) {
            b = 0;
        }
        if (b > n) {
            b = n;
        }
    }
    if (b < a) {
        b = a;
    }
    if (obj.kind == Vk::Str) {
        return VStr(obj.text.substr(static_cast<size_t>(a), static_cast<size_t>(b - a)));
    }
    if (obj.kind == Vk::Bytes) {
        return VBytes(obj.text.substr(static_cast<size_t>(a), static_cast<size_t>(b - a)));
    }
    int id = NewList();
    if (id < 0) {
        return VNil();
    }
    for (int64_t k = a; k < b; ++k) {
        g_lists[id].items.push_back(g_lists[obj.idx].items[static_cast<size_t>(k)]);
    }
    return VList(id);
}

Val SubOf(const Val& obj, const Val& index) {
    if (obj.kind == Vk::Dict) {
        if (index.kind != Vk::Str) {
            Raise("TypeError", "dict keys must be strings");
            return VNil();
        }
        std::vector<std::pair<std::string, Val>>& items = g_dicts[obj.idx].items;
        for (size_t n = 0; n < items.size(); ++n) {
            if (items[n].first == index.text) {
                return items[n].second;
            }
        }
        Raise("KeyError", "'" + index.text + "'");
        return VNil();
    }
    if (!IsNum(index)) {
        Raise("TypeError", "indices must be integers");
        return VNil();
    }
    int64_t n = 0;
    if (obj.kind == Vk::List) {
        n = static_cast<int64_t>(g_lists[obj.idx].items.size());
    } else if (obj.kind == Vk::Str || obj.kind == Vk::Bytes) {
        n = static_cast<int64_t>(obj.text.size());
    } else {
        Raise("TypeError", "object is not subscriptable");
        return VNil();
    }
    bool ok = false;
    int64_t i = NormalizeIndex(AsInt(index), n, &ok);
    if (!ok) {
        Raise("IndexError", "index out of range");
        return VNil();
    }
    if (obj.kind == Vk::List) {
        return g_lists[obj.idx].items[static_cast<size_t>(i)];
    }
    return VStr(std::string(1, obj.text[static_cast<size_t>(i)]));
}

void DelSub(const Val& obj, const Val& index) {
    if (obj.kind != Vk::List || !IsNum(index)) {
        Raise("TypeError", "cannot delete that");
        return;
    }
    int64_t n = static_cast<int64_t>(g_lists[obj.idx].items.size());
    bool ok = false;
    int64_t i = NormalizeIndex(AsInt(index), n, &ok);
    if (!ok) {
        Raise("IndexError", "index out of range");
        return;
    }
    g_lists[obj.idx].items.erase(g_lists[obj.idx].items.begin() + static_cast<std::ptrdiff_t>(i));
}

void AssignSub(const Val& obj, const Val& index, const Val& value) {
    if (obj.kind == Vk::Dict) {
        if (index.kind != Vk::Str) {
            Raise("TypeError", "dict keys must be strings");
            return;
        }
        if (!Charge(index.text.size() + 8)) {
            return;
        }
        std::vector<std::pair<std::string, Val>>& items = g_dicts[obj.idx].items;
        for (size_t n = 0; n < items.size(); ++n) {
            if (items[n].first == index.text) {
                items[n].second = value;
                return;
            }
        }
        items.push_back(std::make_pair(index.text, value));
        return;
    }
    if (obj.kind != Vk::List || !IsNum(index)) {
        Raise("TypeError", "cannot assign there");
        return;
    }
    int64_t n = static_cast<int64_t>(g_lists[obj.idx].items.size());
    bool ok = false;
    int64_t i = NormalizeIndex(AsInt(index), n, &ok);
    if (!ok) {
        Raise("IndexError", "index out of range");
        return;
    }
    g_lists[obj.idx].items[static_cast<size_t>(i)] = value;
}

Val BinOp(const std::string& op, const Val& a, const Val& b) {
    if (op == "**") {
        if (!IsNum(a) || !IsNum(b)) {
            Raise("TypeError", "unsupported operand type for **");
            return VNil();
        }
        return VFlt(std::pow(AsDbl(a), AsDbl(b)));
    }
    if (op == "+") {
        if (a.kind == Vk::Str && b.kind == Vk::Str) {
            return VStr(a.text + b.text);
        }
        if (a.kind == Vk::List && b.kind == Vk::List) {
            int id = NewList();
            if (id < 0) {
                return VNil();
            }
            g_lists[id].items = g_lists[a.idx].items;
            g_lists[id].items.insert(g_lists[id].items.end(), g_lists[b.idx].items.begin(), g_lists[b.idx].items.end());
            return VList(id);
        }
        if (IsNum(a) && IsNum(b)) {
            if (a.kind == Vk::Flt || b.kind == Vk::Flt) {
                return VFlt(AsDbl(a) + AsDbl(b));
            }
            return VInt(AsInt(a) + AsInt(b));
        }
        Raise("TypeError", "unsupported operand type for +");
        return VNil();
    }
    if (op == "-") {
        if (IsNum(a) && IsNum(b)) {
            if (a.kind == Vk::Flt || b.kind == Vk::Flt) {
                return VFlt(AsDbl(a) - AsDbl(b));
            }
            return VInt(AsInt(a) - AsInt(b));
        }
        Raise("TypeError", "unsupported operand type for -");
        return VNil();
    }
    if (op == "*") {
        if (IsNum(a) && IsNum(b)) {
            if (a.kind == Vk::Flt || b.kind == Vk::Flt) {
                return VFlt(AsDbl(a) * AsDbl(b));
            }
            return VInt(AsInt(a) * AsInt(b));
        }
        Raise("TypeError", "unsupported operand type for *");
        return VNil();
    }
    if (op == "/") {
        if (!IsNum(a) || !IsNum(b)) {
            Raise("TypeError", "unsupported operand type for /");
            return VNil();
        }
        if (AsDbl(b) == 0) {
            Raise("ZeroDivisionError", "divide by zero");
            return VNil();
        }
        return VFlt(AsDbl(a) / AsDbl(b));
    }
    if (op == "//" || op == "%") {
        if (!IsNum(a) || !IsNum(b) || a.kind == Vk::Flt || b.kind == Vk::Flt) {
            if (IsNum(a) && IsNum(b)) {
                if (AsDbl(b) == 0) {
                    Raise("ZeroDivisionError", "divide by zero");
                    return VNil();
                }
                if (op == "%") {
                    double r = std::fmod(AsDbl(a), AsDbl(b));
                    return VFlt(r);
                }
                return VFlt(std::floor(AsDbl(a) / AsDbl(b)));
            }
            Raise("TypeError", "unsupported operand");
            return VNil();
        }
        int64_t av = AsInt(a);
        int64_t bv = AsInt(b);
        if (bv == 0) {
            Raise("ZeroDivisionError", "divide by zero");
            return VNil();
        }
        int64_t q = av / bv;
        int64_t r = av % bv;
        if (r != 0 && ((av < 0) != (bv < 0))) {
            q -= 1;
            r += bv;
        }
        if (op == "//") {
            return VInt(q);
        }
        return VInt(r);
    }
    if (op == "==") {
        return VBool(Equals(a, b));
    }
    if (op == "!=") {
        return VBool(!Equals(a, b));
    }
    if (op == "<") {
        if (g_exc) {
            return VNil();
        }
        bool less = Less(a, b);
        if (g_exc) {
            return VNil();
        }
        return VBool(less);
    }
    if (op == ">") {
        bool less = Less(b, a);
        if (g_exc) {
            return VNil();
        }
        return VBool(less);
    }
    if (op == "<=") {
        bool less = Less(b, a);
        if (g_exc) {
            return VNil();
        }
        return VBool(!less);
    }
    if (op == ">=") {
        bool less = Less(a, b);
        if (g_exc) {
            return VNil();
        }
        return VBool(!less);
    }
    if (op == "in" || op == "notin") {
        bool found = false;
        if (b.kind == Vk::Str && a.kind == Vk::Str) {
            found = b.text.find(a.text) != std::string::npos;
        } else if (b.kind == Vk::List) {
            const std::vector<Val>& items = g_lists[b.idx].items;
            for (size_t n = 0; n < items.size(); ++n) {
                if (Equals(items[n], a)) {
                    found = true;
                    break;
                }
            }
        } else if (b.kind == Vk::Dict && a.kind == Vk::Str) {
            const std::vector<std::pair<std::string, Val>>& items = g_dicts[b.idx].items;
            for (size_t n = 0; n < items.size(); ++n) {
                if (items[n].first == a.text) {
                    found = true;
                    break;
                }
            }
        } else {
            Raise("TypeError", "argument is not iterable");
            return VNil();
        }
        if (op == "notin") {
            found = !found;
        }
        return VBool(found);
    }
    Raise("TypeError", "unknown operator");
    return VNil();
}

std::string JsonDump(const Val& v) {
    if (v.kind == Vk::Nil) {
        return "null";
    }
    if (v.kind == Vk::Bool) {
        return v.b ? "true" : "false";
    }
    if (v.kind == Vk::Int || v.kind == Vk::Flt) {
        return NumText(v);
    }
    if (v.kind == Vk::Str) {
        return std::string("\"") + Escape(v.text, '"') + "\"";
    }
    if (v.kind == Vk::List) {
        std::string o = "[";
        const std::vector<Val>& items = g_lists[v.idx].items;
        for (size_t n = 0; n < items.size(); ++n) {
            if (n != 0) {
                o += ", ";
            }
            o += JsonDump(items[n]);
            if (g_exc) {
                return "";
            }
        }
        o += "]";
        return o;
    }
    if (v.kind == Vk::Dict) {
        std::string o = "{";
        const std::vector<std::pair<std::string, Val>>& items = g_dicts[v.idx].items;
        for (size_t n = 0; n < items.size(); ++n) {
            if (n != 0) {
                o += ", ";
            }
            o += "\"";
            o += Escape(items[n].first, '"');
            o += "\": ";
            o += JsonDump(items[n].second);
            if (g_exc) {
                return "";
            }
        }
        o += "}";
        return o;
    }
    Raise("TypeError", "object is not JSON serializable");
    return "";
}

Val CallFunc(int func_id, const std::vector<Val>& args, int line) {
    if (func_id < 0 || func_id >= static_cast<int>(g_funcs.size())) {
        Raise("TypeError", "bad function");
        return VNil();
    }
    FuncObj& fn = g_funcs[func_id];
    if (args.size() != fn.params.size()) {
        Raise("TypeError", fn.name + " takes " + std::to_string(fn.params.size()) + " arguments");
        return VNil();
    }
    if (g_depth > 32) {
        Raise("RecursionError", "maximum recursion depth exceeded");
        return VNil();
    }
    Frame fr;
    fr.kind = Fk::Func;
    fr.func_id = func_id;
    for (size_t n = 0; n < fn.params.size(); ++n) {
        fr.locals[fn.params[n]] = args[n];
    }
    if (!g_calls.empty()) {
        g_calls.back().line = line;
    }
    g_frames.push_back(fr);
    g_calls.push_back(CallFrame{fn.name, line});
    g_depth++;
    std::vector<Stmt> body = g_funcs[func_id].body;
    Flow flow = ExecBlock(body);
    g_depth--;
    g_calls.pop_back();
    g_frames.pop_back();
    if (g_exc || flow == Flow::Err) {
        return VNil();
    }
    if (flow == Flow::Ret) {
        Val out = g_ret;
        return out;
    }
    if (flow == Flow::Brk || flow == Flow::Cont) {
        Raise("SyntaxError", "'break' or 'continue' outside loop");
        return VNil();
    }
    return VNil();
}

Val CallBuiltin(Bi id, const std::vector<Val>& args) {
    if (id == Bi::Print) {
        std::string o;
        for (size_t n = 0; n < args.size(); ++n) {
            if (n != 0) {
                o += " ";
            }
            o += Shown(args[n]);
        }
        o += "\r\n";
        WriteOut(o);
        return VNil();
    }
    if (id == Bi::Len) {
        if (args.size() != 1) {
            Raise("TypeError", "len takes 1 argument");
            return VNil();
        }
        if (args[0].kind == Vk::Str || args[0].kind == Vk::Bytes) {
            return VInt(static_cast<int64_t>(args[0].text.size()));
        }
        if (args[0].kind == Vk::List) {
            return VInt(static_cast<int64_t>(g_lists[args[0].idx].items.size()));
        }
        if (args[0].kind == Vk::Dict) {
            return VInt(static_cast<int64_t>(g_dicts[args[0].idx].items.size()));
        }
        Raise("TypeError", "object has no len()");
        return VNil();
    }
    if (id == Bi::IntFn) {
        if (args.empty()) {
            return VInt(0);
        }
        if (args.size() != 1) {
            Raise("TypeError", "int takes at most 1 argument");
            return VNil();
        }
        if (args[0].kind == Vk::Int) {
            return args[0];
        }
        if (args[0].kind == Vk::Bool) {
            return VInt(args[0].b ? 1 : 0);
        }
        if (args[0].kind == Vk::Flt) {
            return VInt(static_cast<int64_t>(args[0].f));
        }
        if (args[0].kind == Vk::Str) {
            const std::string& s = args[0].text;
            if (s.empty()) {
                Raise("ValueError", "invalid literal for int()");
                return VNil();
            }
            size_t i = 0;
            int sign = 1;
            if (s[0] == '-' || s[0] == '+') {
                if (s[0] == '-') {
                    sign = -1;
                }
                i = 1;
            }
            if (i >= s.size()) {
                Raise("ValueError", "invalid literal for int()");
                return VNil();
            }
            int64_t acc = 0;
            for (; i < s.size(); ++i) {
                if (s[i] < '0' || s[i] > '9') {
                    Raise("ValueError", "invalid literal for int()");
                    return VNil();
                }
                acc = acc * 10 + (s[i] - '0');
            }
            return VInt(acc * sign);
        }
        Raise("TypeError", "int() argument must be a number or a string");
        return VNil();
    }
    if (id == Bi::StrFn) {
        if (args.empty()) {
            return VStr("");
        }
        if (args.size() != 1) {
            Raise("TypeError", "str takes at most 1 argument");
            return VNil();
        }
        if (args[0].kind == Vk::Str) {
            return args[0];
        }
        return VStr(Shown(args[0]));
    }
    if (id == Bi::Abs) {
        if (args.size() != 1 || !IsNum(args[0])) {
            Raise("TypeError", "abs expects a number");
            return VNil();
        }
        if (args[0].kind == Vk::Flt) {
            return VFlt(std::fabs(args[0].f));
        }
        int64_t n = AsInt(args[0]);
        if (n < 0) {
            n = -n;
        }
        return VInt(n);
    }
    if (id == Bi::Min || id == Bi::Max) {
        std::vector<Val> pool;
        if (args.size() == 1 && args[0].kind == Vk::List) {
            pool = g_lists[args[0].idx].items;
        } else if (!args.empty()) {
            pool = args;
        } else {
            Raise("TypeError", "expected at least 1 argument");
            return VNil();
        }
        if (pool.empty()) {
            Raise("ValueError", "arg is an empty sequence");
            return VNil();
        }
        Val best = pool[0];
        for (size_t n = 1; n < pool.size(); ++n) {
            bool less = Less(pool[n], best);
            if (g_exc) {
                return VNil();
            }
            if (id == Bi::Min && less) {
                best = pool[n];
            }
            if (id == Bi::Max && !less && !Equals(pool[n], best)) {
                best = pool[n];
            }
        }
        return best;
    }
    if (id == Bi::Sorted) {
        if (args.size() != 1) {
            Raise("TypeError", "sorted takes 1 argument");
            return VNil();
        }
        std::vector<Val> items = ItemsOf(args[0]);
        if (g_exc) {
            return VNil();
        }
        for (size_t a = 1; a < items.size(); ++a) {
            Val key = items[a];
            size_t b = a;
            while (b > 0) {
                bool less = Less(key, items[b - 1]);
                if (g_exc) {
                    return VNil();
                }
                if (!less) {
                    break;
                }
                items[b] = items[b - 1];
                b--;
            }
            items[b] = key;
        }
        int id_list = NewList();
        if (id_list < 0) {
            return VNil();
        }
        g_lists[id_list].items = items;
        return VList(id_list);
    }
    if (id == Bi::Range) {
        if (args.empty() || args.size() > 3) {
            Raise("TypeError", "range takes 1 to 3 arguments");
            return VNil();
        }
        for (size_t n = 0; n < args.size(); ++n) {
            if (args[n].kind != Vk::Int && args[n].kind != Vk::Bool) {
                Raise("TypeError", "range arguments must be integers");
                return VNil();
            }
        }
        int64_t start = 0;
        int64_t stop = 0;
        int64_t step = 1;
        if (args.size() == 1) {
            stop = AsInt(args[0]);
        } else {
            start = AsInt(args[0]);
            stop = AsInt(args[1]);
        }
        if (args.size() == 3) {
            step = AsInt(args[2]);
        }
        if (step == 0) {
            Raise("ValueError", "range step must not be zero");
            return VNil();
        }
        int id_list = NewList();
        if (id_list < 0) {
            return VNil();
        }
        if (step > 0) {
            for (int64_t n = start; n < stop; n += step) {
                Val item = VInt(n);
                if (g_exc) {
                    return VNil();
                }
                if (!Charge(8)) {
                    return VNil();
                }
                g_lists[id_list].items.push_back(item);
            }
        } else {
            for (int64_t n = start; n > stop; n += step) {
                Val item = VInt(n);
                if (g_exc) {
                    return VNil();
                }
                if (!Charge(8)) {
                    return VNil();
                }
                g_lists[id_list].items.push_back(item);
            }
        }
        return VList(id_list);
    }
    if (id == Bi::Dir) {
        std::set<std::string> names;
        if (args.empty()) {
            for (std::map<std::string, Val>::iterator it = g_builtins.begin(); it != g_builtins.end(); ++it) {
                names.insert(it->first);
            }
            for (std::map<std::string, Val>::iterator it = g_globals.begin(); it != g_globals.end(); ++it) {
                names.insert(it->first);
            }
        } else if (args[0].kind == Vk::Mod) {
            Mod* m = FindMod(args[0].text);
            if (m != nullptr) {
                for (size_t n = 0; n < m->consts.size(); ++n) {
                    names.insert(m->consts[n].first);
                }
                for (size_t n = 0; n < m->natives.size(); ++n) {
                    names.insert(g_natives[m->natives[n]].name);
                }
            }
        } else if (args[0].kind == Vk::List) {
            names.insert("append");
            names.insert("index");
        } else if (args[0].kind == Vk::Int && args[0].text == "obj") {
            std::string type_name = g_objs[args[0].idx].type_name;
            for (size_t n = 0; n < g_methods.size(); ++n) {
                if (g_methods[n].type_name == type_name) {
                    names.insert(g_methods[n].name);
                }
            }
        }
        int id_list = NewList();
        if (id_list < 0) {
            return VNil();
        }
        for (std::set<std::string>::iterator it = names.begin(); it != names.end(); ++it) {
            Val item = VStr(*it);
            if (g_exc) {
                return VNil();
            }
            g_lists[id_list].items.push_back(item);
        }
        return VList(id_list);
    }
    if (id == Bi::Globals) {
        int id_dict = NewDict();
        if (id_dict < 0) {
            return VNil();
        }
        for (std::map<std::string, Val>::iterator it = g_globals.begin(); it != g_globals.end(); ++it) {
            if (!Charge(it->first.size())) {
                return VNil();
            }
            g_dicts[id_dict].items.push_back(std::make_pair(it->first, it->second));
        }
        return VDict(id_dict);
    }
    if (id == Bi::Exec) {
        Raise("NotImplementedError", "exec");
        return VNil();
    }
    Raise("TypeError", "bad builtin");
    return VNil();
}

bool ExecLiteral(const Expr& e, std::string* name) {
    if (e.xs.size() != 2 || e.xs[0].kind != Ek::Name || e.xs[0].text != "exec") {
        return false;
    }
    if (!e.keys.empty() && !e.keys[0].empty()) {
        return false;
    }
    const Expr& read_call = e.xs[1];
    if (read_call.kind != Ek::Call || read_call.xs.size() != 1) {
        return false;
    }
    const Expr& read_attr = read_call.xs[0];
    if (read_attr.kind != Ek::Attr || read_attr.text != "read" || read_attr.xs.size() != 1) {
        return false;
    }
    const Expr& open_call = read_attr.xs[0];
    if (open_call.kind != Ek::Call || open_call.xs.size() != 2) {
        return false;
    }
    if (!open_call.keys.empty() && !open_call.keys[0].empty()) {
        return false;
    }
    if (open_call.xs[0].kind != Ek::Name || open_call.xs[0].text != "open") {
        return false;
    }
    if (open_call.xs[1].kind != Ek::Str) {
        return false;
    }
    *name = open_call.xs[1].text;
    return true;
}

Val EvalCall(const Expr& e) {
    std::string stored;
    if (ExecLiteral(e, &stored)) {
        if (g_depth > 48) {
            Raise("RecursionError", "maximum recursion depth exceeded");
            return VNil();
        }
        if (g_exec_file == nullptr) {
            Raise("NotImplementedError", "exec");
            return VNil();
        }
        g_depth++;
        g_exec_file(stored.data(), stored.size(), g_exec_user);
        g_depth--;
        return VNil();
    }
    if (!e.xs.empty() && e.xs[0].kind == Ek::Name && e.xs[0].text == "exec") {
        Raise("NotImplementedError", "exec");
        return VNil();
    }
    if (g_depth > 48) {
        Raise("RecursionError", "maximum recursion depth exceeded");
        return VNil();
    }
    g_depth++;
    Val fn = Eval(e.xs[0]);
    g_depth--;
    if (g_exc) {
        return VNil();
    }
    std::vector<Val> args;
    std::vector<std::string> argkeys;
    for (size_t n = 1; n < e.xs.size(); ++n) {
        std::string key;
        if (n - 1 < e.keys.size()) {
            key = e.keys[n - 1];
        }
        if (e.xs[n].kind == Ek::Gen) {
            const Expr& g = e.xs[n];
            Val iter = Eval(g.xs[1]);
            if (g_exc) {
                return VNil();
            }
            std::vector<Val> items = ItemsOf(iter);
            if (g_exc) {
                return VNil();
            }
            int id_list = NewList();
            if (id_list < 0) {
                return VNil();
            }
            for (size_t k = 0; k < items.size(); ++k) {
                if (Checkpoint(g.line)) {
                    return VNil();
                }
                Frame fr;
                fr.kind = Fk::Gen;
                fr.gen_var = g.text;
                fr.locals[g.text] = items[k];
                g_frames.push_back(fr);
                bool keep = true;
                if (g.flag) {
                    Val cond = Eval(g.xs[2]);
                    keep = !g_exc && Truthy(cond);
                }
                Val elt = VNil();
                if (keep && !g_exc) {
                    elt = Eval(g.xs[0]);
                }
                g_frames.pop_back();
                if (g_exc) {
                    return VNil();
                }
                if (!keep) {
                    continue;
                }
                if (!Charge(8)) {
                    return VNil();
                }
                g_lists[id_list].items.push_back(elt);
            }
            args.push_back(VList(id_list));
            argkeys.push_back(key);
            continue;
        }
        Val arg = Eval(e.xs[n]);
        if (g_exc) {
            return VNil();
        }
        args.push_back(arg);
        argkeys.push_back(key);
    }
    if (fn.kind == Vk::Builtin) {
        return CallBuiltin(static_cast<Bi>(fn.i), args);
    }
    if (fn.kind == Vk::Native) {
        return CallNativeId(fn.idx, args, argkeys, nullptr);
    }
    if (fn.kind == Vk::Bound) {
        return CallBound(fn.idx, args, argkeys);
    }
    if (fn.kind == Vk::Func) {
        for (size_t n = 0; n < argkeys.size(); ++n) {
            if (!argkeys[n].empty()) {
                Raise("TypeError", "keyword arguments");
                return VNil();
            }
        }
        return CallFunc(fn.idx, args, e.line);
    }
    Raise("TypeError", "object is not callable");
    return VNil();
}

Val Eval(const Expr& e) {
    if (g_exc) {
        return VNil();
    }
    if (g_depth > 64) {
        Raise("RecursionError", "maximum recursion depth exceeded");
        return VNil();
    }
    if (e.kind == Ek::Num) {
        return VInt(e.i);
    }
    if (e.kind == Ek::Flt) {
        return VFlt(e.f);
    }
    if (e.kind == Ek::Str) {
        return VStr(e.text);
    }
    if (e.kind == Ek::Bool) {
        return VBool(e.flag);
    }
    if (e.kind == Ek::Nil) {
        return VNil();
    }
    if (e.kind == Ek::Name) {
        return Lookup(e.text);
    }
    if (e.kind == Ek::List) {
        int id = NewList();
        if (id < 0) {
            return VNil();
        }
        for (size_t n = 0; n < e.xs.size(); ++n) {
            Val item = Eval(e.xs[n]);
            if (g_exc) {
                return VNil();
            }
            if (!Charge(8)) {
                return VNil();
            }
            g_lists[id].items.push_back(item);
        }
        return VList(id);
    }
    if (e.kind == Ek::Dict) {
        return EvalDict(e);
    }
    if (e.kind == Ek::Una) {
        Val v = Eval(e.xs[0]);
        if (g_exc) {
            return VNil();
        }
        if (e.text == "not") {
            return VBool(!Truthy(v));
        }
        if (e.text == "-") {
            if (!IsNum(v)) {
                Raise("TypeError", "bad unary -");
                return VNil();
            }
            if (v.kind == Vk::Flt) {
                return VFlt(-v.f);
            }
            return VInt(-AsInt(v));
        }
        if (e.text == "+") {
            if (!IsNum(v)) {
                Raise("TypeError", "bad unary +");
                return VNil();
            }
            return v;
        }
    }
    if (e.kind == Ek::Bin) {
        if (e.text == "and") {
            Val left = Eval(e.xs[0]);
            if (g_exc) {
                return VNil();
            }
            if (!Truthy(left)) {
                return left;
            }
            return Eval(e.xs[1]);
        }
        if (e.text == "or") {
            Val left = Eval(e.xs[0]);
            if (g_exc) {
                return VNil();
            }
            if (Truthy(left)) {
                return left;
            }
            return Eval(e.xs[1]);
        }
        Val left = Eval(e.xs[0]);
        if (g_exc) {
            return VNil();
        }
        Val right = Eval(e.xs[1]);
        if (g_exc) {
            return VNil();
        }
        return BinOp(e.text, left, right);
    }
    if (e.kind == Ek::Attr) {
        Val obj = Eval(e.xs[0]);
        if (g_exc) {
            return VNil();
        }
        return AttrOf(obj, e.text);
    }
    if (e.kind == Ek::Call) {
        return EvalCall(e);
    }
    if (e.kind == Ek::Sub) {
        Val obj = Eval(e.xs[0]);
        if (g_exc) {
            return VNil();
        }
        Val index = Eval(e.xs[1]);
        if (g_exc) {
            return VNil();
        }
        return SubOf(obj, index);
    }
    if (e.kind == Ek::Slice) {
        Val obj = Eval(e.xs[0]);
        if (g_exc) {
            return VNil();
        }
        Val start = VNil();
        Val end = VNil();
        bool has_start = (e.aux & 1) != 0;
        bool has_end = (e.aux & 2) != 0;
        size_t k = 1;
        if (has_start) {
            start = Eval(e.xs[k]);
            k++;
            if (g_exc) {
                return VNil();
            }
        }
        if (has_end) {
            end = Eval(e.xs[k]);
            if (g_exc) {
                return VNil();
            }
        }
        return SliceOf(obj, has_start, has_end, start, end);
    }
    Raise("TypeError", "bad expression");
    return VNil();
}

void ScanLocals(const Stmt& s, std::set<std::string>& locals, std::set<std::string>& globs) {
    if (s.kind == Sk::Global) {
        for (size_t n = 0; n < s.names.size(); ++n) {
            globs.insert(s.names[n]);
        }
    }
    if (s.kind == Sk::Assign && s.expr.kind == Ek::Name) {
        locals.insert(s.expr.text);
    }
    if (s.kind == Sk::For) {
        locals.insert(s.name);
    }
    if (s.kind == Sk::Def || s.kind == Sk::Import) {
        locals.insert(s.name);
    }
    if (s.kind == Sk::From) {
        for (size_t n = 0; n < s.names.size(); ++n) {
            locals.insert(s.names[n]);
        }
    }
    if (s.kind == Sk::Try) {
        for (size_t n = 0; n < s.handler_as.size(); ++n) {
            if (!s.handler_as[n].empty()) {
                locals.insert(s.handler_as[n]);
            }
        }
    }
    if (s.kind == Sk::Del && s.expr.kind == Ek::Name) {
        locals.insert(s.expr.text);
    }
    if (s.kind == Sk::Def) {
        return;
    }
    for (size_t n = 0; n < s.body.size(); ++n) {
        ScanLocals(s.body[n], locals, globs);
    }
    for (size_t n = 0; n < s.orelse.size(); ++n) {
        ScanLocals(s.orelse[n], locals, globs);
    }
    for (size_t n = 0; n < s.bodies.size(); ++n) {
        for (size_t k = 0; k < s.bodies[n].size(); ++k) {
            ScanLocals(s.bodies[n][k], locals, globs);
        }
    }
    for (size_t n = 0; n < s.handler_body.size(); ++n) {
        for (size_t k = 0; k < s.handler_body[n].size(); ++k) {
            ScanLocals(s.handler_body[n][k], locals, globs);
        }
    }
}

Flow ExecStmt(const Stmt& s);

Flow ExecBlock(const std::vector<Stmt>& body) {
    for (size_t n = 0; n < body.size(); ++n) {
        Flow f = ExecStmt(body[n]);
        if (f != Flow::Ok) {
            return f;
        }
    }
    return Flow::Ok;
}

Flow ExecStmt(const Stmt& s) {
    if (g_exc) {
        return Flow::Err;
    }
    if (Checkpoint(s.line)) {
        return Flow::Err;
    }
    if (s.kind == Sk::Pass || s.kind == Sk::Global) {
        return Flow::Ok;
    }
    if (s.kind == Sk::Break) {
        return Flow::Brk;
    }
    if (s.kind == Sk::Cont) {
        return Flow::Cont;
    }
    if (s.kind == Sk::Ret) {
        g_ret = VNil();
        if (s.has_expr) {
            g_ret = Eval(s.expr);
            if (g_exc) {
                return Flow::Err;
            }
        }
        return Flow::Ret;
    }
    if (s.kind == Sk::Expr) {
        Eval(s.expr);
        if (g_exc) {
            return Flow::Err;
        }
        return Flow::Ok;
    }
    if (s.kind == Sk::Assign) {
        Val val = Eval(s.expr2);
        if (g_exc) {
            return Flow::Err;
        }
        if (s.expr.kind == Ek::Name) {
            AssignName(s.expr.text, val);
            return Flow::Ok;
        }
        if (s.expr.kind == Ek::Sub) {
            Val obj = Eval(s.expr.xs[0]);
            if (g_exc) {
                return Flow::Err;
            }
            Val index = Eval(s.expr.xs[1]);
            if (g_exc) {
                return Flow::Err;
            }
            AssignSub(obj, index, val);
            if (g_exc) {
                return Flow::Err;
            }
            return Flow::Ok;
        }
        Raise("SyntaxError", "cannot assign to that");
        return Flow::Err;
    }
    if (s.kind == Sk::If) {
        for (size_t n = 0; n < s.tests.size(); ++n) {
            Val cond = Eval(s.tests[n]);
            if (g_exc) {
                return Flow::Err;
            }
            if (Truthy(cond)) {
                return ExecBlock(s.bodies[n]);
            }
        }
        return ExecBlock(s.orelse);
    }
    if (s.kind == Sk::While) {
        while (!g_exc) {
            if (Checkpoint(s.line)) {
                return Flow::Err;
            }
            Val cond = Eval(s.expr);
            if (g_exc) {
                return Flow::Err;
            }
            if (!Truthy(cond)) {
                return Flow::Ok;
            }
            Flow f = ExecBlock(s.body);
            if (f == Flow::Brk) {
                return Flow::Ok;
            }
            if (f == Flow::Cont) {
                continue;
            }
            if (f != Flow::Ok) {
                return f;
            }
        }
        return Flow::Err;
    }
    if (s.kind == Sk::For) {
        Val iter = Eval(s.expr);
        if (g_exc) {
            return Flow::Err;
        }
        std::vector<Val> items = ItemsOf(iter);
        if (g_exc) {
            return Flow::Err;
        }
        for (size_t n = 0; n < items.size(); ++n) {
            if (Checkpoint(s.line)) {
                return Flow::Err;
            }
            AssignName(s.name, items[n]);
            Flow f = ExecBlock(s.body);
            if (f == Flow::Brk) {
                return Flow::Ok;
            }
            if (f == Flow::Cont) {
                continue;
            }
            if (f != Flow::Ok) {
                return f;
            }
        }
        return Flow::Ok;
    }
    if (s.kind == Sk::Def) {
        FuncObj fn;
        fn.name = s.name;
        fn.params = s.names;
        fn.body = s.body;
        for (size_t n = 0; n < s.body.size(); ++n) {
            ScanLocals(s.body[n], fn.locals, fn.globs);
        }
        for (std::set<std::string>::iterator it = fn.globs.begin(); it != fn.globs.end(); ++it) {
            fn.locals.erase(*it);
        }
        for (size_t n = 0; n < fn.params.size(); ++n) {
            fn.locals.insert(fn.params[n]);
        }
        g_funcs.push_back(fn);
        Val v;
        v.kind = Vk::Func;
        v.idx = static_cast<int>(g_funcs.size() - 1);
        v.text = s.name;
        AssignName(s.name, v);
        return Flow::Ok;
    }
    if (s.kind == Sk::Import) {
        if (FindMod(s.name) == nullptr) {
            Raise("ImportError", "no module named '" + s.name + "'");
            return Flow::Err;
        }
        Val v;
        v.kind = Vk::Mod;
        v.text = s.name;
        AssignName(s.name, v);
        return Flow::Ok;
    }
    if (s.kind == Sk::From) {
        Mod* m = FindMod(s.name);
        if (m == nullptr) {
            Raise("ImportError", "no module named '" + s.name + "'");
            return Flow::Err;
        }
        for (size_t n = 0; n < s.names.size(); ++n) {
            bool found = false;
            for (size_t k = 0; k < m->consts.size(); ++k) {
                if (m->consts[k].first == s.names[n]) {
                    AssignName(s.names[n], m->consts[k].second);
                    found = true;
                    break;
                }
            }
            if (found) {
                continue;
            }
            for (size_t k = 0; k < m->natives.size(); ++k) {
                int id = m->natives[k];
                if (g_natives[id].name == s.names[n]) {
                    Val v;
                    v.kind = Vk::Native;
                    v.idx = id;
                    v.text = s.names[n];
                    AssignName(s.names[n], v);
                    found = true;
                    break;
                }
            }
            if (!found) {
                Raise("ImportError", "cannot import name '" + s.names[n] + "'");
                return Flow::Err;
            }
        }
        return Flow::Ok;
    }
    if (s.kind == Sk::Del) {
        if (s.expr.kind == Ek::Name) {
            if (!g_frames.empty() && g_frames.back().kind == Fk::Func) {
                g_frames.back().locals.erase(s.expr.text);
            } else {
                g_globals.erase(s.expr.text);
            }
            return Flow::Ok;
        }
        if (s.expr.kind == Ek::Sub) {
            Val obj = Eval(s.expr.xs[0]);
            if (g_exc) {
                return Flow::Err;
            }
            Val index = Eval(s.expr.xs[1]);
            if (g_exc) {
                return Flow::Err;
            }
            DelSub(obj, index);
            if (g_exc) {
                return Flow::Err;
            }
            return Flow::Ok;
        }
        Raise("SyntaxError", "cannot delete that");
        return Flow::Err;
    }
    if (s.kind == Sk::Try) {
        Flow f = ExecBlock(s.body);
        if (!g_exc) {
            return f;
        }
        if (f == Flow::Ret || f == Flow::Brk || f == Flow::Cont) {
            return f;
        }
        std::string et = g_exc_type;
        std::string em = g_exc_msg;
        for (size_t n = 0; n < s.handler_body.size(); ++n) {
            bool match = false;
            if (s.handler_bare[n]) {
                match = true;
            } else {
                g_exc = false;
                Val t = Eval(s.handler_types[n]);
                if (g_exc) {
                    return Flow::Err;
                }
                if (t.kind == Vk::Type && t.text == et) {
                    match = true;
                }
            }
            if (!match) {
                continue;
            }
            g_exc = false;
            g_exc_type.clear();
            g_exc_msg.clear();
            if (!s.handler_as[n].empty()) {
                AssignName(s.handler_as[n], VStr(em));
            }
            return ExecBlock(s.handler_body[n]);
        }
        g_exc = true;
        g_exc_type = et;
        g_exc_msg = em;
        return Flow::Err;
    }
    Raise("SyntaxError", "invalid syntax");
    return Flow::Err;
}

bool IsKw(const std::string& s) {
    return s == "and" || s == "or" || s == "not" || s == "if" || s == "elif" || s == "else" || s == "while" ||
           s == "for" || s == "in" || s == "def" || s == "return" || s == "global" || s == "try" || s == "except" ||
           s == "as" || s == "del" || s == "pass" || s == "break" || s == "continue" || s == "import" || s == "from" ||
           s == "class" || s == "lambda" || s == "with" || s == "yield" || s == "finally" || s == "True" ||
           s == "False" || s == "None";
}

struct Parser {
    std::vector<Tok> t;
    int i;
    bool bad;
    int line;
    int loop_depth;
    int fn_depth;
    Parser() : i(0), bad(false), line(1), loop_depth(0), fn_depth(0) {}

    Tok& Cur() {
        if (i >= static_cast<int>(t.size())) {
            return t.back();
        }
        return t[i];
    }

    bool Is(Tk k) {
        return Cur().kind == k;
    }

    bool IsOp(const char* op) {
        return Cur().kind == Tk::Op && Cur().text == op;
    }

    bool IsName(const char* name) {
        return Cur().kind == Tk::Name && Cur().text == name;
    }

    void Fail() {
        if (!bad) {
            bad = true;
            line = Cur().line;
        }
    }

    void Eat() {
        if (i < static_cast<int>(t.size())) {
            i++;
        }
    }

    bool Accept(Tk k) {
        if (Is(k)) {
            Eat();
            return true;
        }
        return false;
    }

    bool AcceptOp(const char* op) {
        if (IsOp(op)) {
            Eat();
            return true;
        }
        return false;
    }

    bool AcceptName(const char* name) {
        if (IsName(name)) {
            Eat();
            return true;
        }
        return false;
    }

    void SkipNl() {
        while (Accept(Tk::Nl)) {
        }
    }

    Expr ParseOr();
    Expr ParseAnd();
    Expr ParseNot();
    Expr ParseCmp();
    Expr ParseAdd();
    Expr ParseMul();
    Expr ParseUna();
    Expr ParsePow();
    Expr ParsePost(Expr primary);
    Expr ParsePrimary();
    Expr ParseExpr() {
        return ParseOr();
    }

    std::vector<Stmt> ParseBlock();
    std::vector<Stmt> ParseSuite();
    Stmt ParseStmt();
};

Expr BinExpr(const std::string& op, const Expr& a, const Expr& b, int line) {
    Expr e;
    e.kind = Ek::Bin;
    e.text = op;
    e.line = line;
    e.xs.push_back(a);
    e.xs.push_back(b);
    return e;
}

Expr Parser::ParseOr() {
    Expr left = ParseAnd();
    while (!bad && IsName("or")) {
        int line = Cur().line;
        Eat();
        Expr right = ParseAnd();
        left = BinExpr("or", left, right, line);
    }
    return left;
}

Expr Parser::ParseAnd() {
    Expr left = ParseNot();
    while (!bad && IsName("and")) {
        int line = Cur().line;
        Eat();
        Expr right = ParseNot();
        left = BinExpr("and", left, right, line);
    }
    return left;
}

Expr Parser::ParseNot() {
    if (IsName("not")) {
        Expr e;
        e.kind = Ek::Una;
        e.text = "not";
        e.line = Cur().line;
        Eat();
        e.xs.push_back(ParseNot());
        return e;
    }
    return ParseCmp();
}

Expr Parser::ParseCmp() {
    Expr left = ParseAdd();
    while (!bad) {
        if (IsOp("==") || IsOp("!=") || IsOp("<") || IsOp(">") || IsOp("<=") || IsOp(">=")) {
            std::string op = Cur().text;
            int line = Cur().line;
            Eat();
            Expr right = ParseAdd();
            left = BinExpr(op, left, right, line);
            continue;
        }
        if (IsName("in")) {
            int line = Cur().line;
            Eat();
            Expr right = ParseAdd();
            left = BinExpr("in", left, right, line);
            continue;
        }
        if (IsName("not") && i + 1 < static_cast<int>(t.size()) && t[i + 1].kind == Tk::Name && t[i + 1].text == "in") {
            int line = Cur().line;
            Eat();
            Eat();
            Expr right = ParseAdd();
            left = BinExpr("notin", left, right, line);
            continue;
        }
        break;
    }
    return left;
}

Expr Parser::ParseAdd() {
    Expr left = ParseMul();
    while (!bad && (IsOp("+") || IsOp("-"))) {
        std::string op = Cur().text;
        int line = Cur().line;
        Eat();
        Expr right = ParseMul();
        left = BinExpr(op, left, right, line);
    }
    return left;
}

Expr Parser::ParseMul() {
    Expr left = ParseUna();
    while (!bad && (IsOp("*") || IsOp("/") || IsOp("//") || IsOp("%"))) {
        std::string op = Cur().text;
        int line = Cur().line;
        Eat();
        Expr right = ParseUna();
        left = BinExpr(op, left, right, line);
    }
    return left;
}

Expr Parser::ParseUna() {
    if (IsOp("-") || IsOp("+")) {
        Expr e;
        e.kind = Ek::Una;
        e.text = Cur().text;
        e.line = Cur().line;
        Eat();
        e.xs.push_back(ParseUna());
        return e;
    }
    return ParsePow();
}

Expr Parser::ParsePow() {
    Expr left = ParsePost(ParsePrimary());
    if (!bad && IsOp("**")) {
        int line = Cur().line;
        Eat();
        Expr right = ParseUna();
        left = BinExpr("**", left, right, line);
    }
    return left;
}

Expr Parser::ParsePost(Expr primary) {
    while (!bad) {
        if (AcceptOp("(")) {
            Expr call;
            call.kind = Ek::Call;
            call.line = primary.line;
            call.xs.push_back(primary);
            if (!IsOp(")")) {
                while (!bad) {
                    if (Is(Tk::Name)) {
                        int saved = i;
                        std::string kw = Cur().text;
                        Eat();
                        if (AcceptOp("=")) {
                            call.keys.push_back(kw);
                            call.xs.push_back(ParseOr());
                            if (AcceptOp(",")) {
                                if (IsOp(")")) {
                                    break;
                                }
                                continue;
                            }
                            break;
                        }
                        i = saved;
                    }
                    Expr arg = ParseOr();
                    if (IsName("for")) {
                        Expr gen;
                        gen.kind = Ek::Gen;
                        gen.line = Cur().line;
                        gen.xs.push_back(arg);
                        Eat();
                        if (!Is(Tk::Name)) {
                            Fail();
                            return call;
                        }
                        gen.text = Cur().text;
                        Eat();
                        if (!AcceptName("in")) {
                            Fail();
                            return call;
                        }
                        gen.xs.push_back(ParseOr());
                        if (AcceptName("if")) {
                            gen.flag = true;
                            gen.xs.push_back(ParseOr());
                        }
                        call.keys.push_back("");
                        call.xs.push_back(gen);
                    } else {
                        call.keys.push_back("");
                        call.xs.push_back(arg);
                    }
                    if (AcceptOp(",")) {
                        if (IsOp(")")) {
                            break;
                        }
                        continue;
                    }
                    break;
                }
            }
            if (!AcceptOp(")")) {
                Fail();
                return call;
            }
            primary = call;
            continue;
        }
        if (AcceptOp(".")) {
            if (!Is(Tk::Name)) {
                Fail();
                return primary;
            }
            Expr attr;
            attr.kind = Ek::Attr;
            attr.line = Cur().line;
            attr.text = Cur().text;
            Eat();
            attr.xs.push_back(primary);
            primary = attr;
            continue;
        }
        if (AcceptOp("[")) {
            bool slice = false;
            bool has_start = false;
            bool has_end = false;
            Expr start;
            Expr end;
            if (IsOp(":")) {
                slice = true;
            } else {
                start = ParseOr();
                has_start = true;
                if (IsOp(":")) {
                    slice = true;
                }
            }
            if (slice) {
                if (!AcceptOp(":")) {
                    Fail();
                    return primary;
                }
                if (!IsOp("]")) {
                    end = ParseOr();
                    has_end = true;
                }
                if (!AcceptOp("]")) {
                    Fail();
                    return primary;
                }
                Expr sl;
                sl.kind = Ek::Slice;
                sl.line = primary.line;
                sl.xs.push_back(primary);
                int aux = 0;
                if (has_start) {
                    sl.xs.push_back(start);
                    aux |= 1;
                }
                if (has_end) {
                    sl.xs.push_back(end);
                    aux |= 2;
                }
                sl.aux = aux;
                primary = sl;
                continue;
            }
            if (!AcceptOp("]")) {
                Fail();
                return primary;
            }
            Expr sub;
            sub.kind = Ek::Sub;
            sub.line = primary.line;
            sub.xs.push_back(primary);
            sub.xs.push_back(start);
            primary = sub;
            continue;
        }
        break;
    }
    return primary;
}

Expr Parser::ParsePrimary() {
    if (bad) {
        return Expr();
    }
    if (Is(Tk::Num)) {
        Expr e;
        e.line = Cur().line;
        if (Cur().is_float) {
            e.kind = Ek::Flt;
            e.f = Cur().f;
        } else {
            e.kind = Ek::Num;
            e.i = Cur().i;
        }
        Eat();
        return e;
    }
    if (Is(Tk::Str)) {
        Expr e;
        e.kind = Ek::Str;
        e.line = Cur().line;
        e.text = Cur().text;
        Eat();
        return e;
    }
    if (Is(Tk::Name)) {
        if (Cur().text == "True" || Cur().text == "False") {
            Expr e;
            e.kind = Ek::Bool;
            e.flag = Cur().text == "True";
            e.line = Cur().line;
            Eat();
            return e;
        }
        if (Cur().text == "None") {
            Expr e;
            e.kind = Ek::Nil;
            e.line = Cur().line;
            Eat();
            return e;
        }
        if (IsKw(Cur().text)) {
            Fail();
            return Expr();
        }
        Expr e;
        e.kind = Ek::Name;
        e.text = Cur().text;
        e.line = Cur().line;
        Eat();
        return ParsePost(e);
    }
    if (AcceptOp("(")) {
        if (AcceptOp(")")) {
            Expr e;
            e.kind = Ek::List;
            return ParsePost(e);
        }
        Expr inner = ParseOr();
        if (IsName("for")) {
            Expr gen;
            gen.kind = Ek::Gen;
            gen.line = Cur().line;
            gen.xs.push_back(inner);
            Eat();
            if (!Is(Tk::Name)) {
                Fail();
                return gen;
            }
            gen.text = Cur().text;
            Eat();
            if (!AcceptName("in")) {
                Fail();
                return gen;
            }
            gen.xs.push_back(ParseOr());
            if (AcceptName("if")) {
                gen.flag = true;
                gen.xs.push_back(ParseOr());
            }
            if (!AcceptOp(")")) {
                Fail();
            }
            return ParsePost(gen);
        }
        if (!AcceptOp(")")) {
            Fail();
        }
        return ParsePost(inner);
    }
    if (AcceptOp("[")) {
        Expr e;
        e.kind = Ek::List;
        e.line = Cur().line;
        if (!IsOp("]")) {
            while (!bad) {
                e.xs.push_back(ParseOr());
                if (AcceptOp(",")) {
                    if (IsOp("]")) {
                        break;
                    }
                    continue;
                }
                break;
            }
        }
        if (!AcceptOp("]")) {
            Fail();
        }
        return ParsePost(e);
    }
    if (AcceptOp("{")) {
        Expr e;
        e.kind = Ek::Dict;
        e.line = Cur().line;
        if (!IsOp("}")) {
            while (!bad) {
                Expr key = ParseOr();
                if (!AcceptOp(":")) {
                    Fail();
                    break;
                }
                Expr val = ParseOr();
                e.xs.push_back(key);
                e.keys.push_back("");
                e.xs.push_back(val);
                if (AcceptOp(",")) {
                    if (IsOp("}")) {
                        break;
                    }
                    continue;
                }
                break;
            }
        }
        if (!AcceptOp("}")) {
            Fail();
        }
        return ParsePost(e);
    }
    Fail();
    return Expr();
}

std::vector<Stmt> Parser::ParseBlock() {
    std::vector<Stmt> body;
    while (!bad && !Is(Tk::Dedent) && !Is(Tk::End)) {
        SkipNl();
        if (Is(Tk::Dedent) || Is(Tk::End)) {
            break;
        }
        body.push_back(ParseStmt());
    }
    return body;
}

std::vector<Stmt> Parser::ParseSuite() {
    if (!AcceptOp(":")) {
        Fail();
        return {};
    }
    if (Accept(Tk::Nl)) {
        if (!Accept(Tk::Indent)) {
            Fail();
            return {};
        }
        std::vector<Stmt> body = ParseBlock();
        if (!Accept(Tk::Dedent)) {
            Fail();
        }
        return body;
    }
    Stmt one = ParseStmt();
    return {one};
}

Stmt Parser::ParseStmt() {
    Stmt s;
    if (bad) {
        return s;
    }
    s.line = Cur().line;
    if (IsName("pass")) {
        Eat();
        s.kind = Sk::Pass;
        Accept(Tk::Nl);
        return s;
    }
    if (IsName("break") || IsName("continue")) {
        bool is_break = IsName("break");
        if (loop_depth <= 0) {
            Fail();
        }
        Eat();
        s.kind = is_break ? Sk::Break : Sk::Cont;
        Accept(Tk::Nl);
        return s;
    }
    if (IsName("return")) {
        if (fn_depth <= 0) {
            Fail();
        }
        Eat();
        s.kind = Sk::Ret;
        if (!Is(Tk::Nl) && !Is(Tk::End) && !Is(Tk::Dedent)) {
            s.has_expr = true;
            s.expr = ParseExpr();
        }
        Accept(Tk::Nl);
        return s;
    }
    if (IsName("global")) {
        Eat();
        s.kind = Sk::Global;
        while (!bad && Is(Tk::Name)) {
            s.names.push_back(Cur().text);
            Eat();
            if (!AcceptOp(",")) {
                break;
            }
        }
        Accept(Tk::Nl);
        return s;
    }
    if (IsName("del")) {
        Eat();
        s.kind = Sk::Del;
        s.expr = ParsePrimary();
        Accept(Tk::Nl);
        return s;
    }
    if (IsName("import")) {
        Eat();
        s.kind = Sk::Import;
        if (!Is(Tk::Name)) {
            Fail();
            return s;
        }
        s.name = Cur().text;
        Eat();
        Accept(Tk::Nl);
        return s;
    }
    if (IsName("from")) {
        Eat();
        s.kind = Sk::From;
        if (!Is(Tk::Name)) {
            Fail();
            return s;
        }
        s.name = Cur().text;
        Eat();
        if (!AcceptName("import")) {
            Fail();
            return s;
        }
        while (!bad && Is(Tk::Name)) {
            s.names.push_back(Cur().text);
            Eat();
            if (!AcceptOp(",")) {
                break;
            }
        }
        Accept(Tk::Nl);
        return s;
    }
    if (IsName("def")) {
        Eat();
        s.kind = Sk::Def;
        if (!Is(Tk::Name)) {
            Fail();
            return s;
        }
        s.name = Cur().text;
        Eat();
        if (!AcceptOp("(")) {
            Fail();
            return s;
        }
        if (!IsOp(")")) {
            while (!bad && Is(Tk::Name)) {
                s.names.push_back(Cur().text);
                Eat();
                if (!AcceptOp(",")) {
                    break;
                }
            }
        }
        if (!AcceptOp(")")) {
            Fail();
            return s;
        }
        int saved_loop = loop_depth;
        int saved_fn = fn_depth;
        loop_depth = 0;
        fn_depth++;
        s.body = ParseSuite();
        fn_depth = saved_fn;
        loop_depth = saved_loop;
        return s;
    }
    if (IsName("if")) {
        Eat();
        s.kind = Sk::If;
        s.tests.push_back(ParseExpr());
        s.bodies.push_back(ParseSuite());
        while (IsName("elif")) {
            Eat();
            s.tests.push_back(ParseExpr());
            s.bodies.push_back(ParseSuite());
        }
        if (IsName("else")) {
            Eat();
            s.orelse = ParseSuite();
        }
        return s;
    }
    if (IsName("while")) {
        Eat();
        s.kind = Sk::While;
        s.expr = ParseExpr();
        loop_depth++;
        s.body = ParseSuite();
        loop_depth--;
        return s;
    }
    if (IsName("for")) {
        Eat();
        s.kind = Sk::For;
        if (!Is(Tk::Name)) {
            Fail();
            return s;
        }
        s.name = Cur().text;
        Eat();
        if (!AcceptName("in")) {
            Fail();
            return s;
        }
        s.expr = ParseExpr();
        loop_depth++;
        s.body = ParseSuite();
        loop_depth--;
        return s;
    }
    if (IsName("try")) {
        Eat();
        s.kind = Sk::Try;
        s.body = ParseSuite();
        if (!IsName("except")) {
            Fail();
            return s;
        }
        while (IsName("except")) {
            Eat();
            char bare = 0;
            Expr type_expr;
            std::string as_name;
            if (IsOp(":")) {
                bare = 1;
            } else {
                type_expr = ParseExpr();
                if (AcceptName("as")) {
                    if (!Is(Tk::Name)) {
                        Fail();
                        return s;
                    }
                    as_name = Cur().text;
                    Eat();
                }
            }
            std::vector<Stmt> hb = ParseSuite();
            s.handler_bare.push_back(bare);
            s.handler_types.push_back(type_expr);
            s.handler_as.push_back(as_name);
            s.handler_body.push_back(hb);
        }
        return s;
    }
    if (IsName("class") || IsName("lambda") || IsName("with") || IsName("yield") || IsName("finally")) {
        Fail();
        return s;
    }
    Expr e = ParseExpr();
    if (AcceptOp("=")) {
        s.kind = Sk::Assign;
        s.expr = e;
        s.expr2 = ParseExpr();
        Accept(Tk::Nl);
        return s;
    }
    s.kind = Sk::Expr;
    s.expr = e;
    Accept(Tk::Nl);
    return s;
}

bool TwoOp(const std::string& s, size_t p) {
    if (p + 1 >= s.size()) {
        return false;
    }
    std::string pair = s.substr(p, 2);
    return pair == "==" || pair == "!=" || pair == "<=" || pair == ">=" || pair == "//" || pair == "**";
}

std::string Unescape(const std::string& src, size_t& p, char quote, int line, bool* ok) {
    std::string o;
    while (p < src.size()) {
        char c = src[p];
        if (c == quote) {
            p++;
            return o;
        }
        if (c == '\\') {
            p++;
            if (p >= src.size()) {
                *ok = false;
                return o;
            }
            char e = src[p++];
            if (e == 'n') {
                o.push_back('\n');
            } else if (e == 't') {
                o.push_back('\t');
            } else if (e == 'r') {
                o.push_back('\r');
            } else if (e == '\\' || e == '\'' || e == '"') {
                o.push_back(e);
            } else if (e == 'x' && p + 1 < src.size()) {
                auto hex = [](char h) {
                    if (h >= '0' && h <= '9') {
                        return h - '0';
                    }
                    if (h >= 'a' && h <= 'f') {
                        return h - 'a' + 10;
                    }
                    if (h >= 'A' && h <= 'F') {
                        return h - 'A' + 10;
                    }
                    return -1;
                };
                int hi = hex(src[p]);
                int lo = hex(src[p + 1]);
                if (hi < 0 || lo < 0) {
                    *ok = false;
                    return o;
                }
                o.push_back(static_cast<char>((hi << 4) | lo));
                p += 2;
            } else {
                o.push_back(e);
            }
            continue;
        }
        if (c == '\n') {
            *ok = false;
            return o;
        }
        o.push_back(c);
        p++;
    }
    (void)line;
    *ok = false;
    return o;
}

bool Lex(const std::string& source, std::vector<Tok>* out, int* err_line) {
    std::string src = source;
    if (src.empty() || src.back() != '\n') {
        src.push_back('\n');
    }
    std::vector<int> indents;
    indents.push_back(0);
    size_t p = 0;
    int line = 1;
    bool bol = true;
    int paren = 0;
    while (p < src.size()) {
        if (bol && paren == 0) {
            int col = 0;
            while (p < src.size() && src[p] == ' ') {
                col++;
                p++;
            }
            if (p < src.size() && src[p] == '\t') {
                *err_line = line;
                return false;
            }
            if (p >= src.size()) {
                break;
            }
            if (src[p] == '#' || src[p] == '\n' || src[p] == '\r') {
                while (p < src.size() && src[p] != '\n') {
                    p++;
                }
                if (p < src.size() && src[p] == '\n') {
                    p++;
                    line++;
                }
                continue;
            }
            if (col > indents.back()) {
                Tok tok;
                tok.kind = Tk::Indent;
                tok.line = line;
                out->push_back(tok);
                indents.push_back(col);
            } else {
                while (col < indents.back()) {
                    indents.pop_back();
                    Tok tok;
                    tok.kind = Tk::Dedent;
                    tok.line = line;
                    out->push_back(tok);
                }
                if (col != indents.back()) {
                    *err_line = line;
                    return false;
                }
            }
            bol = false;
        }
        if (p >= src.size()) {
            break;
        }
        char c = src[p];
        if (c == ' ') {
            p++;
            continue;
        }
        if (c == '\r') {
            p++;
            continue;
        }
        if (c == '#') {
            while (p < src.size() && src[p] != '\n') {
                p++;
            }
            continue;
        }
        if (c == '\n') {
            p++;
            line++;
            if (paren == 0) {
                Tok tok;
                tok.kind = Tk::Nl;
                tok.line = line;
                out->push_back(tok);
                bol = true;
            }
            continue;
        }
        if (c == '"' || c == '\'') {
            char q = c;
            int start = line;
            p++;
            bool ok = true;
            std::string text = Unescape(src, p, q, line, &ok);
            if (!ok) {
                *err_line = start;
                return false;
            }
            Tok tok;
            tok.kind = Tk::Str;
            tok.text = text;
            tok.line = start;
            out->push_back(tok);
            continue;
        }
        if ((c >= '0' && c <= '9') || (c == '.' && p + 1 < src.size() && src[p + 1] >= '0' && src[p + 1] <= '9')) {
            size_t startp = p;
            int start = line;
            bool is_float = false;
            while (p < src.size() && src[p] >= '0' && src[p] <= '9') {
                p++;
            }
            if (p < src.size() && src[p] == '.') {
                is_float = true;
                p++;
                while (p < src.size() && src[p] >= '0' && src[p] <= '9') {
                    p++;
                }
            }
            std::string text = src.substr(startp, p - startp);
            Tok tok;
            tok.kind = Tk::Num;
            tok.line = start;
            tok.text = text;
            if (is_float) {
                tok.is_float = true;
                tok.f = std::strtod(text.c_str(), nullptr);
            } else {
                tok.i = std::strtoll(text.c_str(), nullptr, 10);
            }
            out->push_back(tok);
            continue;
        }
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_') {
            size_t startp = p;
            int start = line;
            p++;
            while (p < src.size() &&
                   ((src[p] >= 'a' && src[p] <= 'z') || (src[p] >= 'A' && src[p] <= 'Z') ||
                    (src[p] >= '0' && src[p] <= '9') || src[p] == '_')) {
                p++;
            }
            Tok tok;
            tok.kind = Tk::Name;
            tok.line = start;
            tok.text = src.substr(startp, p - startp);
            out->push_back(tok);
            continue;
        }
        std::string op(1, c);
        if (TwoOp(src, p)) {
            op = src.substr(p, 2);
            p += 2;
        } else {
            p++;
        }
        if (op == "(" || op == "[" || op == "{") {
            paren++;
        }
        if (op == ")" || op == "]" || op == "}") {
            if (paren > 0) {
                paren--;
            }
        }
        Tok tok;
        tok.kind = Tk::Op;
        tok.text = op;
        tok.line = line;
        out->push_back(tok);
    }
    while (indents.size() > 1) {
        indents.pop_back();
        Tok tok;
        tok.kind = Tk::Dedent;
        tok.line = line;
        out->push_back(tok);
    }
    Tok end;
    end.kind = Tk::End;
    end.line = line;
    out->push_back(end);
    return true;
}

Val EvalDict(const Expr& e) {
    int id = NewDict();
    if (id < 0) {
        return VNil();
    }
    for (size_t n = 0; n + 1 < e.xs.size(); n += 2) {
        Val key = Eval(e.xs[n]);
        if (g_exc) {
            return VNil();
        }
        if (key.kind != Vk::Str) {
            Raise("TypeError", "dict keys must be strings");
            return VNil();
        }
        Val val = Eval(e.xs[n + 1]);
        if (g_exc) {
            return VNil();
        }
        if (!Charge(key.text.size() + 8)) {
            return VNil();
        }
        g_dicts[id].items.push_back(std::make_pair(key.text, val));
    }
    return VDict(id);
}

void EndRun() {
    if (g_discard != nullptr) {
        g_discard(g_discard_user);
    }
    ClearScript();
}

void RunScript(const std::string& source) {
    ClearScript();
    g_calls.push_back(CallFrame{"<module>", 1});
    std::vector<Tok> toks;
    int err_line = 1;
    if (!Lex(source, &toks, &err_line)) {
        g_exc = true;
        g_exc_type = "SyntaxError";
        g_exc_msg = "invalid syntax";
        g_calls.back().line = err_line;
        EmitError();
        EndRun();
        return;
    }
    Parser parser;
    parser.t = toks;
    parser.SkipNl();
    std::vector<Stmt> body;
    while (!parser.bad && !parser.Is(Tk::End)) {
        parser.SkipNl();
        if (parser.Is(Tk::End)) {
            break;
        }
        body.push_back(parser.ParseStmt());
    }
    if (parser.bad) {
        g_exc = true;
        g_exc_type = "SyntaxError";
        g_exc_msg = "invalid syntax";
        g_calls.back().line = parser.line > 0 ? parser.line : 1;
        EmitError();
        EndRun();
        return;
    }
    if (g_script_begin != nullptr) {
        g_script_begin(g_script_user);
    }
    ExecBlock(body);
    if (g_exc) {
        EmitError();
    }
    if (g_script_end != nullptr) {
        g_script_end(g_script_user);
    }
    EndRun();
}

double NeedNum(int index, bool* ok) {
    *ok = false;
    if (index < 0 || index >= static_cast<int>(g_argvals.size()) || !IsNum(g_argvals[index])) {
        Raise("TypeError", "number expected");
        return 0;
    }
    *ok = true;
    return AsDbl(g_argvals[index]);
}

void TimeSleep(void*) {
    if (RigPyArgc() != 1) {
        RigPyRaise("TypeError", "sleep takes 1 argument");
        return;
    }
    double sec = RigPyArgFloat(0);
    if (g_exc) {
        return;
    }
    RigPyWaitMs(static_cast<int64_t>(sec * 1000.0));
}

void TimeSleepMs(void*) {
    if (RigPyArgc() != 1) {
        RigPyRaise("TypeError", "sleep_ms takes 1 argument");
        return;
    }
    RigPyWaitMs(RigPyArgInt(0));
}

void Math1(void* user) {
    const char* name = static_cast<const char*>(user);
    bool ok = false;
    double x = NeedNum(0, &ok);
    if (!ok) {
        return;
    }
    double y = 0;
    if (std::strcmp(name, "sin") == 0) {
        y = std::sin(x);
    } else if (std::strcmp(name, "cos") == 0) {
        y = std::cos(x);
    } else if (std::strcmp(name, "tan") == 0) {
        y = std::tan(x);
    } else if (std::strcmp(name, "asin") == 0) {
        if (x < -1 || x > 1) {
            RigPyRaise("ValueError", "math domain error");
            return;
        }
        y = std::asin(x);
    } else if (std::strcmp(name, "acos") == 0) {
        if (x < -1 || x > 1) {
            RigPyRaise("ValueError", "math domain error");
            return;
        }
        y = std::acos(x);
    } else if (std::strcmp(name, "atan") == 0) {
        y = std::atan(x);
    } else if (std::strcmp(name, "sqrt") == 0) {
        if (x < 0) {
            RigPyRaise("ValueError", "math domain error");
            return;
        }
        y = std::sqrt(x);
    } else if (std::strcmp(name, "exp") == 0) {
        y = std::exp(x);
    } else if (std::strcmp(name, "log") == 0) {
        if (x <= 0) {
            RigPyRaise("ValueError", "math domain error");
            return;
        }
        y = std::log(x);
    } else if (std::strcmp(name, "fabs") == 0) {
        y = std::fabs(x);
    } else if (std::strcmp(name, "floor") == 0) {
        RigPyReturnInt(static_cast<int64_t>(std::floor(x)));
        return;
    } else if (std::strcmp(name, "ceil") == 0) {
        RigPyReturnInt(static_cast<int64_t>(std::ceil(x)));
        return;
    } else {
        RigPyRaise("TypeError", "bad math");
        return;
    }
    RigPyReturnFloat(y);
}

void MathPow(void*) {
    bool ok1 = false;
    bool ok2 = false;
    double a = NeedNum(0, &ok1);
    double b = NeedNum(1, &ok2);
    if (!ok1 || !ok2) {
        return;
    }
    RigPyReturnFloat(std::pow(a, b));
}

void RandInt(void*) {
    if (RigPyArgc() != 2) {
        RigPyRaise("TypeError", "randint takes 2 arguments");
        return;
    }
    int64_t a = RigPyArgInt(0);
    int64_t b = RigPyArgInt(1);
    if (g_exc) {
        return;
    }
    if (b < a) {
        RigPyRaise("ValueError", "empty range");
        return;
    }
    uint64_t span = static_cast<uint64_t>(b - a) + 1;
    g_rng = g_rng * 1664525u + 1013904223u;
    int64_t v = a + static_cast<int64_t>(g_rng % span);
    RigPyReturnInt(v);
}

void RandRandom(void*) {
    g_rng = g_rng * 1664525u + 1013904223u;
    double v = static_cast<double>(g_rng) / 4294967296.0;
    RigPyReturnFloat(v);
}

void RandChoice(void*) {
    if (RigPyArgc() != 1 || RigPyArgKind(0) != kRigPyList) {
        RigPyRaise("TypeError", "choice expects a list");
        return;
    }
    int n = RigPyArgListLen(0);
    if (n <= 0) {
        RigPyRaise("IndexError", "cannot choose from an empty sequence");
        return;
    }
    g_rng = g_rng * 1664525u + 1013904223u;
    int pick = static_cast<int>(g_rng % static_cast<uint32_t>(n));
    int kind = RigPyArgListKind(0, pick);
    if (kind == kRigPyInt) {
        RigPyReturnInt(RigPyArgListInt(0, pick));
    } else if (kind == kRigPyFloat) {
        RigPyReturnFloat(RigPyArgListFloat(0, pick));
    } else if (kind == kRigPyBool) {
        RigPyReturnBool(RigPyArgListBool(0, pick));
    } else if (kind == kRigPyStr) {
        size_t len = 0;
        const char* s = RigPyArgListStr(0, pick, &len);
        RigPyReturnStr(s, len);
    } else if (kind == kRigPyNone) {
        RigPyReturnNone();
    } else {
        RigPyRaise("TypeError", "choice item is not a simple value");
    }
}

void JsonDumps(void*) {
    if (RigPyArgc() != 1) {
        RigPyRaise("TypeError", "dumps takes 1 argument");
        return;
    }
    if (g_argvals.empty()) {
        RigPyRaise("TypeError", "dumps takes 1 argument");
        return;
    }
    std::string dumped = JsonDump(g_argvals[0]);
    if (g_exc) {
        return;
    }
    RigPyReturnStr(dumped.data(), dumped.size());
}

void AddConst(const char* mod, const char* name, Val val) {
    Mod* m = FindMod(mod);
    if (m == nullptr) {
        Mod created;
        created.name = mod;
        g_mods.push_back(created);
        m = &g_mods.back();
    }
    m->consts.push_back(std::make_pair(name, val));
}

void RegisterBuiltins() {
    const char* types[] = {"ZeroDivisionError", "NameError", "SyntaxError", "ImportError", "MemoryError",
                           "KeyboardInterrupt", "TypeError", "ValueError", "IndexError", "KeyError",
                           "OSError", "AttributeError", "UnboundLocalError", "RecursionError",
                           "NotImplementedError", "Exception"};
    for (size_t n = 0; n < sizeof(types) / sizeof(types[0]); ++n) {
        g_builtins[types[n]] = VType(types[n]);
    }
    g_builtins["print"] = VBuiltin(Bi::Print);
    g_builtins["int"] = VBuiltin(Bi::IntFn);
    g_builtins["str"] = VBuiltin(Bi::StrFn);
    g_builtins["len"] = VBuiltin(Bi::Len);
    g_builtins["abs"] = VBuiltin(Bi::Abs);
    g_builtins["min"] = VBuiltin(Bi::Min);
    g_builtins["max"] = VBuiltin(Bi::Max);
    g_builtins["sorted"] = VBuiltin(Bi::Sorted);
    g_builtins["dir"] = VBuiltin(Bi::Dir);
    g_builtins["globals"] = VBuiltin(Bi::Globals);
    g_builtins["range"] = VBuiltin(Bi::Range);
    g_builtins["exec"] = VBuiltin(Bi::Exec);
    RigPyRegisterFn("time", "sleep", TimeSleep, nullptr);
    RigPyRegisterFn("time", "sleep_ms", TimeSleepMs, nullptr);
    const char* math1[] = {"sin", "cos", "tan", "asin", "acos", "atan", "sqrt", "exp", "log", "fabs", "floor", "ceil"};
    for (size_t n = 0; n < sizeof(math1) / sizeof(math1[0]); ++n) {
        RigPyRegisterFn("math", math1[n], Math1, const_cast<char*>(math1[n]));
    }
    RigPyRegisterFn("math", "pow", MathPow, nullptr);
    AddConst("math", "pi", VFlt(3.141592653589793));
    AddConst("math", "e", VFlt(2.718281828459045));
    RigPyRegisterFn("random", "randint", RandInt, nullptr);
    RigPyRegisterFn("random", "random", RandRandom, nullptr);
    RigPyRegisterFn("random", "choice", RandChoice, nullptr);
    AddConst("sys", "maxsize", VInt(2147483647));
    RigPyRegisterFn("json", "dumps", JsonDumps, nullptr);
}

#if defined(ESP_PLATFORM)
void TaskMain(void*) {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        std::string src;
        src.swap(g_job);
        RunScript(src);
        if (g_done != nullptr) {
            g_done(g_done_user);
        }
        g_busy.store(0);
    }
}
#endif

const Val* Arg(int index) {
    if (index < 0 || index >= static_cast<int>(g_argvals.size())) {
        Raise("TypeError", "missing argument");
        return nullptr;
    }
    return &g_argvals[index];
}

int KindOf(const Val& v) {
    if (v.kind == Vk::Nil) {
        return kRigPyNone;
    }
    if (v.kind == Vk::Bool) {
        return kRigPyBool;
    }
    if (v.kind == Vk::Int && v.text == "obj") {
        return kRigPyObject;
    }
    if (v.kind == Vk::Int) {
        return kRigPyInt;
    }
    if (v.kind == Vk::Flt) {
        return kRigPyFloat;
    }
    if (v.kind == Vk::Str) {
        return kRigPyStr;
    }
    if (v.kind == Vk::Bytes) {
        return kRigPyBytes;
    }
    if (v.kind == Vk::List) {
        return kRigPyList;
    }
    if (v.kind == Vk::Dict) {
        return kRigPyDict;
    }
    return kRigPyNone;
}

void EnsureListRet() {
    if (g_ret.kind != Vk::List) {
        int id = NewList();
        g_ret = id < 0 ? VNil() : VList(id);
        g_has_ret = true;
    }
}

}  // namespace

void RigPyInit(void) {
    if (g_inited) {
        return;
    }
    g_inited = true;
    g_rng = 1;
    RegisterBuiltins();
#if defined(ESP_PLATFORM)
    xTaskCreatePinnedToCore(TaskMain, "rig_py", kRigPyTaskStackBytes, nullptr, kRigPyTaskPriority, &g_task, 0);
#endif
}

void RigPySetOutput(void (*write)(const char* data, size_t len, void* user), void* user) {
    g_out = write;
    g_out_user = user;
}

void RigPySetLog(void (*fn)(const char* line, void* user), void* user) {
    g_log = fn;
    g_log_user = user;
}

void RigPySetDone(void (*fn)(void* user), void* user) {
    g_done = fn;
    g_done_user = user;
}

void RigPySetClock(int64_t (*now_ms)(void* user), void (*delay_ms)(int64_t ms, void* user), void* user) {
    g_now = now_ms;
    g_delay = delay_ms;
    g_clock_user = user;
}

void RigPySetSeed(uint32_t seed) {
    g_rng = seed == 0 ? 1 : seed;
}

bool RigPyBusy(void) {
    return g_busy.load() != 0;
}

void RigPyInterrupt(void) {
    g_flag.store(1);
}

bool RigPyInterrupted(void) {
    return g_flag.load() != 0;
}

bool RigPySubmit(const char* source, size_t len) {
    int expected = 0;
    if (!g_busy.compare_exchange_strong(expected, 1)) {
        return false;
    }
    g_flag.store(0);
    std::string src = source == nullptr ? std::string() : std::string(source, len);
#if defined(ESP_PLATFORM)
    if (g_task == nullptr) {
        g_busy.store(0);
        return false;
    }
    g_job.swap(src);
    xTaskNotifyGive(g_task);
    return true;
#endif
    RunScript(src);
    if (g_done != nullptr) {
        g_done(g_done_user);
    }
    g_busy.store(0);
    return true;
}

void RigPyWaitMs(int64_t ms) {
    if (ms < 0) {
        ms = 0;
    }
    while (ms > 0) {
        if (g_flag.load() != 0) {
            Raise("KeyboardInterrupt", "");
            return;
        }
        int64_t step = ms > kRigPySliceMs ? static_cast<int64_t>(kRigPySliceMs) : ms;
        if (g_delay != nullptr) {
            g_delay(step, g_clock_user);
        }
#if defined(ESP_PLATFORM)
        else {
            vTaskDelay(pdMS_TO_TICKS(step > 0 ? step : 1));
        }
#endif
        ms -= step;
        if (g_flag.load() != 0) {
            Raise("KeyboardInterrupt", "");
            return;
        }
    }
}

int RigPyArgc(void) {
    return static_cast<int>(g_argvals.size());
}

int RigPyArgKind(int index) {
    const Val* v = Arg(index);
    if (v == nullptr) {
        return kRigPyNone;
    }
    if (v->kind == Vk::Int && v->text == "obj") {
        return kRigPyObject;
    }
    return KindOf(*v);
}

int64_t RigPyArgInt(int index) {
    const Val* v = Arg(index);
    if (v == nullptr || !IsNum(*v)) {
        Raise("TypeError", "int expected");
        return 0;
    }
    return AsInt(*v);
}

double RigPyArgFloat(int index) {
    const Val* v = Arg(index);
    if (v == nullptr || !IsNum(*v)) {
        Raise("TypeError", "float expected");
        return 0;
    }
    return AsDbl(*v);
}

bool RigPyArgBool(int index) {
    const Val* v = Arg(index);
    if (v == nullptr) {
        return false;
    }
    return Truthy(*v);
}

const char* RigPyArgStr(int index, size_t* len) {
    const Val* v = Arg(index);
    if (v == nullptr || v->kind != Vk::Str) {
        Raise("TypeError", "str expected");
        if (len != nullptr) {
            *len = 0;
        }
        return "";
    }
    if (len != nullptr) {
        *len = v->text.size();
    }
    return v->text.c_str();
}

const uint8_t* RigPyArgBytes(int index, size_t* len) {
    const Val* v = Arg(index);
    if (v == nullptr || (v->kind != Vk::Bytes && v->kind != Vk::Str)) {
        Raise("TypeError", "bytes expected");
        if (len != nullptr) {
            *len = 0;
        }
        return reinterpret_cast<const uint8_t*>("");
    }
    if (len != nullptr) {
        *len = v->text.size();
    }
    return reinterpret_cast<const uint8_t*>(v->text.data());
}

int RigPyArgListLen(int index) {
    const Val* v = Arg(index);
    if (v == nullptr || v->kind != Vk::List) {
        Raise("TypeError", "list expected");
        return 0;
    }
    return static_cast<int>(g_lists[v->idx].items.size());
}

int RigPyArgListKind(int index, int item) {
    const Val* v = Arg(index);
    if (v == nullptr || v->kind != Vk::List || item < 0 || item >= static_cast<int>(g_lists[v->idx].items.size())) {
        return kRigPyNone;
    }
    const Val& it = g_lists[v->idx].items[item];
    if (it.kind == Vk::Int && it.text == "obj") {
        return kRigPyObject;
    }
    return KindOf(it);
}

int64_t RigPyArgListInt(int index, int item) {
    const Val* v = Arg(index);
    if (v == nullptr || v->kind != Vk::List) {
        return 0;
    }
    return AsInt(g_lists[v->idx].items[item]);
}

double RigPyArgListFloat(int index, int item) {
    const Val* v = Arg(index);
    if (v == nullptr || v->kind != Vk::List) {
        return 0;
    }
    return AsDbl(g_lists[v->idx].items[item]);
}

bool RigPyArgListBool(int index, int item) {
    const Val* v = Arg(index);
    if (v == nullptr || v->kind != Vk::List) {
        return false;
    }
    return Truthy(g_lists[v->idx].items[item]);
}

const char* RigPyArgListStr(int index, int item, size_t* len) {
    const Val* v = Arg(index);
    if (v == nullptr || v->kind != Vk::List) {
        if (len != nullptr) {
            *len = 0;
        }
        return "";
    }
    const Val& it = g_lists[v->idx].items[item];
    if (len != nullptr) {
        *len = it.text.size();
    }
    return it.text.c_str();
}

int RigPyArgDictLen(int index) {
    const Val* v = Arg(index);
    if (v == nullptr || v->kind != Vk::Dict) {
        Raise("TypeError", "dict expected");
        return 0;
    }
    return static_cast<int>(g_dicts[v->idx].items.size());
}

const char* RigPyArgDictKey(int index, int item, size_t* len) {
    const Val* v = Arg(index);
    if (v == nullptr || v->kind != Vk::Dict) {
        if (len != nullptr) {
            *len = 0;
        }
        return "";
    }
    const std::string& key = g_dicts[v->idx].items[item].first;
    if (len != nullptr) {
        *len = key.size();
    }
    return key.c_str();
}

int RigPyArgDictValKind(int index, int item) {
    const Val* v = Arg(index);
    if (v == nullptr || v->kind != Vk::Dict) {
        return kRigPyNone;
    }
    return KindOf(g_dicts[v->idx].items[item].second);
}

void* RigPyArgObject(int index) {
    const Val* v = Arg(index);
    if (v == nullptr || v->text != "obj") {
        Raise("TypeError", "object expected");
        return nullptr;
    }
    return g_objs[v->idx].ptr;
}

void* RigPySelf(void) {
    return g_self;
}

void RigPyReturnNone(void) {
    g_ret = VNil();
    g_has_ret = true;
}

void RigPyReturnBool(bool value) {
    g_ret = VBool(value);
    g_has_ret = true;
}

void RigPyReturnInt(int64_t value) {
    g_ret = VInt(value);
    g_has_ret = true;
}

void RigPyReturnFloat(double value) {
    g_ret = VFlt(value);
    g_has_ret = true;
}

void RigPyReturnStr(const char* data, size_t len) {
    g_ret = VStr(data == nullptr ? std::string() : std::string(data, len));
    g_has_ret = true;
}

void RigPyReturnBytes(const uint8_t* data, size_t len) {
    g_ret = VBytes(data == nullptr ? std::string() : std::string(reinterpret_cast<const char*>(data), len));
    g_has_ret = true;
}

void RigPyReturnList(void) {
    int id = NewList();
    g_ret = id < 0 ? VNil() : VList(id);
    g_has_ret = true;
}

void RigPyListPushNone(void) {
    EnsureListRet();
    if (g_ret.kind == Vk::List && Charge(8)) {
        g_lists[g_ret.idx].items.push_back(VNil());
    }
}

void RigPyListPushBool(bool value) {
    EnsureListRet();
    if (g_ret.kind == Vk::List && Charge(8)) {
        g_lists[g_ret.idx].items.push_back(VBool(value));
    }
}

void RigPyListPushInt(int64_t value) {
    EnsureListRet();
    if (g_ret.kind == Vk::List) {
        g_lists[g_ret.idx].items.push_back(VInt(value));
    }
}

void RigPyListPushFloat(double value) {
    EnsureListRet();
    if (g_ret.kind == Vk::List) {
        g_lists[g_ret.idx].items.push_back(VFlt(value));
    }
}

void RigPyListPushStr(const char* data, size_t len) {
    EnsureListRet();
    if (g_ret.kind == Vk::List) {
        g_lists[g_ret.idx].items.push_back(VStr(data == nullptr ? std::string() : std::string(data, len)));
    }
}

void RigPyReturnObject(void* ptr, const char* type_name) {
    ObjObj obj;
    obj.ptr = ptr;
    obj.type_name = type_name == nullptr ? "" : type_name;
    g_objs.push_back(obj);
    Val v;
    v.kind = Vk::Int;
    v.text = "obj";
    v.i = 1;
    v.idx = static_cast<int>(g_objs.size() - 1);
    g_ret = v;
    g_has_ret = true;
}

void RigPyRaise(const char* type_name, const char* message) {
    Raise(type_name == nullptr ? "Exception" : type_name, message == nullptr ? "" : message);
}

void RigPyRegisterFn(const char* module, const char* name, RigPyFn fn, void* user) {
    if (module == nullptr || name == nullptr || fn == nullptr) {
        return;
    }
    Nat nat;
    nat.mod = module;
    nat.name = name;
    nat.fn = fn;
    nat.user = user;
    g_natives.push_back(nat);
    int id = static_cast<int>(g_natives.size() - 1);
    Mod* m = FindMod(module);
    if (m == nullptr) {
        Mod created;
        created.name = module;
        g_mods.push_back(created);
        m = &g_mods.back();
    }
    m->natives.push_back(id);
}

void RigPyRegisterMethod(const char* type_name, const char* method, RigPyFn fn, void* user) {
    if (type_name == nullptr || method == nullptr || fn == nullptr) {
        return;
    }
    Meth meth;
    meth.type_name = type_name;
    meth.name = method;
    meth.fn = fn;
    meth.user = user;
    g_methods.push_back(meth);
}

void RigPyRegisterAttr(const char* type_name, const char* name, RigPyFn fn, void* user) {
    if (type_name == nullptr || name == nullptr || fn == nullptr) {
        return;
    }
    Attr attr;
    attr.type_name = type_name;
    attr.name = name;
    attr.fn = fn;
    attr.user = user;
    g_attrs.push_back(attr);
}

const char* RigPyArgKey(int index) {
    if (index < 0 || index >= static_cast<int>(g_argkeys.size())) {
        return "";
    }
    return g_argkeys[static_cast<size_t>(index)].c_str();
}

void RigPySetScriptHooks(void (*begin)(void* user), void (*end)(void* user), void* user) {
    g_script_begin = begin;
    g_script_end = end;
    g_script_user = user;
}

void DictPut(const char* key, const Val& val) {
    if (key == nullptr || g_ret.kind != Vk::Dict || g_ret.idx < 0 || g_ret.idx >= static_cast<int>(g_dicts.size())) {
        return;
    }
    if (!Charge(8 + std::strlen(key))) {
        return;
    }
    g_dicts[g_ret.idx].items.push_back(std::make_pair(std::string(key), val));
}

void RigPyReturnDict(void) {
    int id = NewDict();
    g_ret = id < 0 ? VNil() : VDict(id);
    g_has_ret = true;
}

void RigPyDictSetNone(const char* key) {
    DictPut(key, VNil());
}

void RigPyDictSetBool(const char* key, bool value) {
    DictPut(key, VBool(value));
}

void RigPyDictSetInt(const char* key, int64_t value) {
    DictPut(key, VInt(value));
}

void RigPyDictSetFloat(const char* key, double value) {
    DictPut(key, VFlt(value));
}

void RigPyDictSetStr(const char* key, const char* data, size_t len) {
    DictPut(key, VStr(data == nullptr ? std::string() : std::string(data, len)));
}

void RigPySetDiscard(void (*fn)(void* user), void* user) {
    g_discard = fn;
    g_discard_user = user;
}

void RigPySetExecFile(void (*fn)(const char* name, size_t len, void* user), void* user) {
    g_exec_file = fn;
    g_exec_user = user;
}

void RigPyExecNested(const char* source, size_t len) {
    std::string src = source == nullptr ? std::string() : std::string(source, len);
    std::vector<Tok> toks;
    int err_line = 1;
    if (!Lex(src, &toks, &err_line)) {
        g_exc = true;
        g_exc_type = "SyntaxError";
        g_exc_msg = "invalid syntax";
        return;
    }
    Parser parser;
    parser.t = toks;
    parser.SkipNl();
    std::vector<Stmt> body;
    while (!parser.bad && !parser.Is(Tk::End)) {
        parser.SkipNl();
        if (parser.Is(Tk::End)) {
            break;
        }
        body.push_back(parser.ParseStmt());
    }
    if (parser.bad) {
        g_exc = true;
        g_exc_type = "SyntaxError";
        g_exc_msg = "invalid syntax";
        return;
    }
    g_calls.push_back(CallFrame{"<module>", 1});
    ExecBlock(body);
    if (!g_exc && !g_calls.empty()) {
        g_calls.pop_back();
    }
}

void RigPyRegisterBuiltin(const char* name, RigPyFn fn, void* user) {
    if (name == nullptr || fn == nullptr) {
        return;
    }
    if (!g_inited) {
        RigPyInit();
    }
    if (g_builtins.find(name) != g_builtins.end()) {
        return;
    }
    Nat nat;
    nat.mod = "";
    nat.name = name;
    nat.fn = fn;
    nat.user = user;
    g_natives.push_back(nat);
    Val v;
    v.kind = Vk::Native;
    v.idx = static_cast<int>(g_natives.size() - 1);
    v.text = name;
    g_builtins[name] = v;
}
