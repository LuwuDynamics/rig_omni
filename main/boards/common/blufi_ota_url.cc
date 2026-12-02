#include "blufi_ota_url.h"

namespace {

const char* kEmpty = "empty";
const char* kNotUtf8 = "not-utf8";
const char* kTooLong = "too-long";
const char* kSpace = "space";
const char* kScheme = "scheme";
const char* kExtra = "extra";
const char* kHost = "host";
const char* kPath = "path";
const char kPrefix[] = "https://";
const size_t kPrefixLen = sizeof(kPrefix) - 1;
const size_t kMaxChars = 200;
const size_t kMaxHost = 253;

bool IsUtf8(const uint8_t* data, size_t len) {
    size_t i = 0;
    while (i < len) {
        const uint8_t c = data[i];
        size_t need = 1;
        if (c <= 0x7F) {
            need = 1;
        } else if (c >= 0xC2 && c <= 0xDF) {
            need = 2;
        } else if (c >= 0xE0 && c <= 0xEF) {
            need = 3;
        } else if (c >= 0xF0 && c <= 0xF4) {
            need = 4;
        } else {
            return false;
        }
        if (i + need > len) return false;
        for (size_t j = 1; j < need; ++j) {
            if ((data[i + j] & 0xC0) != 0x80) return false;
        }
        if (need == 3) {
            const uint8_t c1 = data[i + 1];
            if (c == 0xE0 && c1 < 0xA0) return false;
            if (c == 0xED && c1 >= 0xA0) return false;
        }
        if (need == 4) {
            const uint8_t c1 = data[i + 1];
            if (c == 0xF0 && c1 < 0x90) return false;
            if (c == 0xF4 && c1 >= 0x90) return false;
        }
        i += need;
    }
    return true;
}

size_t CodePoints(const uint8_t* data, size_t len) {
    size_t count = 0;
    for (size_t i = 0; i < len;) {
        const uint8_t c = data[i];
        size_t need = 1;
        if (c >= 0xC2 && c <= 0xDF) need = 2;
        else if (c >= 0xE0 && c <= 0xEF) need = 3;
        else if (c >= 0xF0 && c <= 0xF4) need = 4;
        i += need;
        ++count;
    }
    return count;
}

bool HasSpace(const std::string& url) {
    for (unsigned char c : url) {
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f') return true;
    }
    return false;
}

bool AllDigits(const std::string& label) {
    if (label.empty()) return false;
    for (unsigned char c : label) {
        if (c < '0' || c > '9') return false;
    }
    return true;
}

bool DecimalOctet(const std::string& label) {
    if (!AllDigits(label) || label.size() > 3) return false;
    if (label.size() > 1 && label[0] == '0') return false;
    int value = 0;
    for (char c : label) value = value * 10 + (c - '0');
    return value <= 255;
}

bool HostOk(const std::string& host) {
    std::string labels[4];
    int count = 0;
    std::string current;
    bool too_many = false;
    for (size_t i = 0; i <= host.size(); ++i) {
        if (i == host.size() || host[i] == '.') {
            if (count == 4) {
                too_many = true;
                break;
            }
            labels[count++] = current;
            current.clear();
        } else {
            current.push_back(host[i]);
        }
    }
    if (!too_many && count == 4 && AllDigits(labels[0]) && AllDigits(labels[1]) && AllDigits(labels[2]) &&
        AllDigits(labels[3])) {
        return DecimalOctet(labels[0]) && DecimalOctet(labels[1]) && DecimalOctet(labels[2]) &&
               DecimalOctet(labels[3]);
    }
    if (host.empty() || host.size() > kMaxHost) return false;
    for (unsigned char c : host) {
        const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' ||
                        c == '-';
        if (!ok) return false;
    }
    return true;
}

bool HasExtra(const std::string& host, const std::string& path) {
    if (host.find(':') != std::string::npos || host.find('@') != std::string::npos) return true;
    if (path.find('?') != std::string::npos || path.find('#') != std::string::npos) return true;
    if (path.find('@') != std::string::npos || path.find(':') != std::string::npos) return true;
    return false;
}

const char* Parse(const uint8_t* data, size_t len, std::string* normalized) {
    if (data == nullptr || len == 0) return kEmpty;
    if (!IsUtf8(data, len)) return kNotUtf8;
    if (CodePoints(data, len) > kMaxChars) return kTooLong;
    const std::string url(reinterpret_cast<const char*>(data), len);
    if (HasSpace(url)) return kSpace;
    if (url.size() < kPrefixLen || url.compare(0, kPrefixLen, kPrefix) != 0) return kScheme;
    const std::string rest = url.substr(kPrefixLen);
    const size_t slash = rest.find('/');
    if (slash == std::string::npos) return kPath;
    const std::string host = rest.substr(0, slash);
    const std::string path = rest.substr(slash);
    if (HasExtra(host, path)) return kExtra;
    if (path != "/xiaolu/ota" && path != "/xiaolu/ota/") return kPath;
    if (!HostOk(host)) return kHost;
    *normalized = std::string(kPrefix) + host + "/xiaolu/ota/";
    return nullptr;
}

}  // namespace

bool ApplyBlufiOtaUrl(const uint8_t* data, size_t len, BlufiOtaUrlStore& store, const char** reason) {
    std::string normalized;
    const char* why = Parse(data, len, &normalized);
    if (why != nullptr) {
        if (reason != nullptr) *reason = why;
        return false;
    }
    store.SetString("wifi", "ota_url", normalized);
    if (reason != nullptr) *reason = nullptr;
    return true;
}

const char* BlufiOtaUrlStoredLog() { return "blufi custom data stored"; }

std::string BlufiOtaUrlRejectedLog(const char* reason) {
    std::string line = "blufi custom data rejected: ";
    line += (reason != nullptr && reason[0] != '\0') ? reason : "rejected";
    return line;
}
