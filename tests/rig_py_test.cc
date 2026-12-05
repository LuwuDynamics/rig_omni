#include "rig_py.h"

#include <cstdint>
#include <iostream>
#include <string>

namespace {

int failures = 0;
std::string out;
std::string log_text;
int64_t clock_ms = 0;

void WriteOut(const char* data, size_t len, void*) {
    out.append(data, len);
}

void WriteLog(const char* line, void*) {
    log_text.append(line);
    log_text.push_back('\n');
}

void Expect(bool condition, const char* name) {
    if (condition) {
        std::cout << "ok " << name << "\n";
        return;
    }
    std::cout << "FAIL " << name << "\n";
    failures++;
}

void Quiet(int64_t, void*) {}

void Exec(const std::string& src) {
    RigPySetClock(nullptr, Quiet, nullptr);
    out.clear();
    bool ok = RigPySubmit(src.data(), src.size());
    Expect(ok, "submit");
}

void ExpectOut(const std::string& src, const std::string& expect, const char* name) {
    Exec(src);
    if (out != expect) {
        std::cout << "FAIL " << name << "\n";
        std::cout << out << "\n";
        failures++;
        return;
    }
    std::cout << "ok " << name << "\n";
}

bool Has(const std::string& needle) {
    return out.find(needle) != std::string::npos;
}

void DelayAdd(int64_t ms, void*) {
    clock_ms += ms;
}

void DelayInterrupt(int64_t ms, void*) {
    clock_ms += ms;
    RigPyInterrupt();
}

void DelayInterruptSlice(int64_t ms, void*) {
    clock_ms += ms;
    if (ms > 0) {
        RigPyInterrupt();
    }
}

void Suma(void*) {
    RigPyReturnInt(RigPyArgInt(0) + RigPyArgInt(1));
}

void Dice(void*) {
    size_t n = 0;
    const char* s = RigPyArgStr(0, &n);
    RigPyReturnStr(s, n);
}

static int g_token = 1;

void Abrir(void*) {
    RigPyReturnObject(&g_token, "fake_file");
}

void Leer(void*) {
    (void)RigPyArgInt(0);
    const uint8_t* p = reinterpret_cast<const uint8_t*>("abcd");
    RigPyReturnBytes(p, 4);
}

void Espera(void*) {
    RigPyWaitMs(10000);
    if (!RigPyInterrupted()) {
        RigPyReturnNone();
    }
}

void Falla(void*) {
    RigPyRaise("OSError", "no");
}

void Tipo(void*) {
    RigPyReturnInt(RigPyArgKind(0));
}

}  // namespace

int main() {
    RigPyInit();
    RigPySetOutput(WriteOut, nullptr);
    RigPySetLog(WriteLog, nullptr);
    RigPySetSeed(1);
    RigPyRegisterFn("fakemod", "suma", Suma, nullptr);
    RigPyRegisterFn("fakemod", "dice", Dice, nullptr);
    RigPyRegisterFn("fakemod", "abrir", Abrir, nullptr);
    RigPyRegisterFn("fakemod", "espera", Espera, nullptr);
    RigPyRegisterFn("fakemod", "falla", Falla, nullptr);
    RigPyRegisterFn("fakemod", "tipo", Tipo, nullptr);
    RigPyRegisterMethod("fake_file", "leer", Leer, nullptr);

    ExpectOut("x = 0\nwhile x < 3:\n    print(x)\n    x = x + 1\n", "0\r\n1\r\n2\r\n", "while print");
    ExpectOut("def f(a, b):\n    return a * b + 1\nprint(f(3, 4))\n", "13\r\n", "def return");
    ExpectOut("try:\n    print(1 / 0)\nexcept ZeroDivisionError:\n    print(\"cero\")\n", "cero\r\n", "try except");
    ExpectOut("l = []\nfor i in range(3):\n    l.append(i * 2)\nprint(len(l), l)\n", "3 [0, 2, 4]\r\n", "for append");
    ExpectOut("print(min(3, 1, 2), max(3, 1, 2), abs(-5), int(\"7\") + 1, str(5) + \"x\")\n",
              "1 3 5 8 5x\r\n", "builtins");

    clock_ms = 0;
    RigPySetClock(nullptr, DelayAdd, nullptr);
    out.clear();
    {
        std::string src = "import time\ntime.sleep(2)\nprint(\"ok\")\n";
        Expect(RigPySubmit(src.data(), src.size()), "sleep submit");
    }
    Expect(out == "ok\r\n", "sleep prints ok");
    Expect(clock_ms == 2000, "sleep clock advances 2000 ms");

    RigPySetSeed(99);
    Exec("import random\nx = random.randint(1, 6)\nprint(x >= 1 and x <= 6)\n");
    Expect(out == "True\r\n", "randint stays inside 1..6");
    bool in_range = true;
    for (int n = 0; n < 20; ++n) {
        Exec("import random\nprint(random.randint(1, 6))\n");
        int v = 0;
        if (out.size() < 3 || out[out.size() - 2] != '\r') {
            in_range = false;
            break;
        }
        v = out[0] - '0';
        if (v < 1 || v > 6) {
            in_range = false;
        }
    }
    Expect(in_range, "randint loop stays inside 1..6");

    Exec("print(y)\n");
    Expect(Has("Traceback (most recent call last):\r\n"), "name traceback header");
    Expect(Has("  File \"<stdin>\", line 1, in <module>\r\n"), "name traceback line");
    Expect(Has("NameError: name 'y' isn't defined\r\n"), "name error text");

    Exec("x = (\n");
    Expect(Has("SyntaxError"), "open paren is SyntaxError");
    Exec("import os\n");
    Expect(Has("ImportError: no module named 'os'\r\n"), "import os");
    Exec("class A:\n    pass\n");
    Expect(Has("SyntaxError"), "class is SyntaxError");

    clock_ms = 0;
    RigPySetClock(nullptr, DelayInterrupt, nullptr);
    out.clear();
    {
        std::string src = "while True:\n    pass\n";
        Expect(RigPySubmit(src.data(), src.size()), "while submit");
    }
    Expect(Has("KeyboardInterrupt"), "while True interrupts");
    Expect(Has("Traceback (most recent call last):\r\n"), "while traceback");
    Expect(clock_ms <= 50, "while interrupt within 50 ms");

    clock_ms = 0;
    RigPySetClock(nullptr, DelayInterruptSlice, nullptr);
    out.clear();
    {
        std::string src = "import time\ntime.sleep(10)\nprint(\"no\")\n";
        Expect(RigPySubmit(src.data(), src.size()), "sleep interrupt submit");
    }
    Expect(Has("KeyboardInterrupt"), "sleep interrupts");
    Expect(!Has("no\r\n"), "sleep does not continue");
    Expect(clock_ms <= 50, "sleep interrupt within 50 ms");

    clock_ms = 0;
    out.clear();
    {
        std::string src = "import fakemod\nfakemod.espera()\nprint(\"no\")\n";
        Expect(RigPySubmit(src.data(), src.size()), "native wait submit");
    }
    Expect(Has("KeyboardInterrupt"), "native wait interrupts");
    Expect(!Has("no\r\n"), "native wait does not continue");
    Expect(clock_ms <= 50, "native wait within 50 ms");

    Exec("a = []\ni = 0\nwhile i < 4000:\n    a.append(\"0123456789abcdef\")\n    i = i + 1\n");
    Expect(Has("MemoryError"), "heap cap is MemoryError");
    ExpectOut("print(1)\n", "1\r\n", "next script after MemoryError");

    ExpectOut("import fakemod\nprint(fakemod.suma(2, 3))\nprint(fakemod.dice(\"hola\"))\n"
              "o = fakemod.abrir()\nprint(o.leer(4).decode())\nprint(fakemod.tipo(o))\n",
              "5\r\nhola\r\nabcd\r\n8\r\n", "native module and object");
    Exec("import missingmod\n");
    Expect(Has("ImportError: no module named 'missingmod'\r\n"), "unregistered module");

    log_text.clear();
    Exec("print(\"ZEDCODE123\")\nprint(nope)\n");
    Expect(out.find("ZEDCODE123") != std::string::npos, "print reaches output");
    Expect(log_text.find("ZEDCODE123") == std::string::npos, "log hides the source");
    Expect(log_text.find("error=NameError") != std::string::npos, "log keeps the error type");

    ExpectOut("import math\nprint(math.sqrt(9) == 3)\nprint(int(math.floor(1.9)))\nprint(int(math.ceil(1.2)))\n",
              "True\r\n1\r\n2\r\n", "math");
    ExpectOut("import json\nprint(json.dumps({\"a\": \"b\"}))\nprint(json.dumps([\"a\", \"b\"]))\n",
              "{\"a\": \"b\"}\r\n[\"a\", \"b\"]\r\n", "json dumps");
    ExpectOut("print(sorted(x for x in [3, 1, 2]))\n", "[1, 2, 3]\r\n", "sorted generator");
    ExpectOut("l = [0, 1, 2, 3]\nprint(l[1:3])\n", "[1, 2]\r\n", "slice");
    ExpectOut("x = 1\ndef f():\n    global x\n    x = 2\nf()\nprint(x)\n", "2\r\n", "global");
    ExpectOut("l = [1, 2, 3]\ndel l[1]\nprint(l)\n", "[1, 3]\r\n", "del");
    ExpectOut("print(\",\".join([\"a\", \"b\"]))\nprint(\" a \".strip())\nprint(len(\"a,b\".split(\",\")))\n",
              "a,b\r\na\r\n2\r\n", "join split strip");
    ExpectOut("import sys\nprint(sys.maxsize)\n", "2147483647\r\n", "sys.maxsize");
    ExpectOut("import fakemod\ntry:\n    fakemod.falla()\nexcept OSError:\n    print(\"os\")\n", "os\r\n",
              "except OSError");
    ExpectOut("x = 2\nif x == 1:\n    print(\"a\")\nelif x == 2:\n    print(\"b\")\nelse:\n    print(\"c\")\n",
              "b\r\n", "elif");
    ExpectOut("s = 0\nfor i in range(5):\n    if i == 2:\n        continue\n    if i == 4:\n        break\n    s = s + i\nprint(s)\n",
              "4\r\n", "break continue");
    ExpectOut("print(len(dir()) > 0)\n", "True\r\n", "dir");
    Exec("import random\nprint(random.choice([\"a\", \"b\"]))\n");
    Expect(out == "a\r\n" || out == "b\r\n", "random choice");

    if (failures != 0) {
        std::cout << failures << " failed\n";
        return 1;
    }
    std::cout << "all passed\n";
    return 0;
}
