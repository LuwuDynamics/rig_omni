#pragma once

#include <stddef.h>
#include <stdint.h>

#include <string>

class BlufiOtaUrlStore {
public:
    virtual ~BlufiOtaUrlStore() = default;
    virtual void SetString(const char* ns, const char* key, const std::string& value) = 0;
};

bool ApplyBlufiOtaUrl(const uint8_t* data, size_t len, BlufiOtaUrlStore& store, const char** reason);

const char* BlufiOtaUrlStoredLog();
std::string BlufiOtaUrlRejectedLog(const char* reason);
