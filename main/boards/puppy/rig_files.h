#pragma once

#include <stddef.h>

#include <string>

struct RigFsStore {
    bool (*get)(void* user, const char* key, std::string* out);
    bool (*put)(void* user, const char* key, const std::string& value);
    bool (*del)(void* user, const char* key);
    void (*stats)(void* user, size_t* used_entries, size_t* free_entries);
    void (*keys)(void* user, void (*each)(const char* key, void* each_user), void* each_user);
    void* user;
};

void RigFsSetStore(const RigFsStore* store);
void RigFsSetLog(void (*fn)(const char* line, void* user), void* user);
void RigFsSetExecObserver(void (*fn)(void* user), void* user);
void RigFsUseDeviceStore();
void RigFsRegister();
void RigFsBoot();
int RigFsExecCount();
