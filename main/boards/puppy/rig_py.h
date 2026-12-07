#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum RigPyKind {
    kRigPyNone = 0,
    kRigPyBool = 1,
    kRigPyInt = 2,
    kRigPyFloat = 3,
    kRigPyStr = 4,
    kRigPyBytes = 5,
    kRigPyList = 6,
    kRigPyDict = 7,
    kRigPyObject = 8,
};

enum { kRigPyHeapCap = 32768 };
enum { kRigPyTaskStackBytes = 16384 };
enum { kRigPyTaskPriority = 3 };
enum { kRigPySliceMs = 50 };

void RigPyInit(void);
void RigPySetOutput(void (*write)(const char* data, size_t len, void* user), void* user);
void RigPySetLog(void (*fn)(const char* line, void* user), void* user);
void RigPySetDone(void (*fn)(void* user), void* user);
void RigPySetClock(int64_t (*now_ms)(void* user), void (*delay_ms)(int64_t ms, void* user), void* user);
void RigPySetSeed(uint32_t seed);

bool RigPyBusy(void);
void RigPyInterrupt(void);
bool RigPyInterrupted(void);
bool RigPySubmit(const char* source, size_t len);
void RigPyWaitMs(int64_t ms);

int RigPyArgc(void);
int RigPyArgKind(int index);
int64_t RigPyArgInt(int index);
double RigPyArgFloat(int index);
bool RigPyArgBool(int index);
const char* RigPyArgStr(int index, size_t* len);
const uint8_t* RigPyArgBytes(int index, size_t* len);
int RigPyArgListLen(int index);
int RigPyArgListKind(int index, int item);
int64_t RigPyArgListInt(int index, int item);
double RigPyArgListFloat(int index, int item);
bool RigPyArgListBool(int index, int item);
const char* RigPyArgListStr(int index, int item, size_t* len);
int RigPyArgDictLen(int index);
const char* RigPyArgDictKey(int index, int item, size_t* len);
int RigPyArgDictValKind(int index, int item);
void* RigPyArgObject(int index);
void* RigPySelf(void);

void RigPyReturnNone(void);
void RigPyReturnBool(bool value);
void RigPyReturnInt(int64_t value);
void RigPyReturnFloat(double value);
void RigPyReturnStr(const char* data, size_t len);
void RigPyReturnBytes(const uint8_t* data, size_t len);
void RigPyReturnList(void);
void RigPyListPushNone(void);
void RigPyListPushBool(bool value);
void RigPyListPushInt(int64_t value);
void RigPyListPushFloat(double value);
void RigPyListPushStr(const char* data, size_t len);
void RigPyReturnObject(void* ptr, const char* type_name);
void RigPyReturnDict(void);
void RigPyDictSetNone(const char* key);
void RigPyDictSetBool(const char* key, bool value);
void RigPyDictSetInt(const char* key, int64_t value);
void RigPyDictSetFloat(const char* key, double value);
void RigPyDictSetStr(const char* key, const char* data, size_t len);
const char* RigPyArgKey(int index);
void RigPyRaise(const char* type_name, const char* message);
void RigPySetScriptHooks(void (*begin)(void* user), void (*end)(void* user), void* user);
void RigPySetDiscard(void (*fn)(void* user), void* user);
void RigPySetExecFile(void (*fn)(const char* name, size_t len, void* user), void* user);
void RigPyExecNested(const char* source, size_t len);

typedef void (*RigPyFn)(void* user);
void RigPyRegisterBuiltin(const char* name, RigPyFn fn, void* user);
void RigPyRegisterFn(const char* module, const char* name, RigPyFn fn, void* user);
void RigPyRegisterMethod(const char* type_name, const char* method, RigPyFn fn, void* user);
void RigPyRegisterAttr(const char* type_name, const char* name, RigPyFn fn, void* user);

#ifdef __cplusplus
}
#endif
