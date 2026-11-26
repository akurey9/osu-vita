#pragma once
#include "odv/core/Types.h"
#include "odv/platform/IFileSystem.h"

namespace odv::net {

// Progress callback: return false to cancel.
using ProgressFn = bool (*)(int64_t done, int64_t total, void* user);

struct Header { const char* name; const char* value; };

struct HttpResponse {
    int     status = 0;
    Status  result = Status::Ok;
    // Small bodies only (API text/JSON). Large bodies go through downloadToFile.
    char*   body = nullptr;        // malloc'd, NUL-terminated; free with freeBody()
    size_t  bodySize = 0;
};

// One part of a multipart/form-data request. File parts are STREAMED from disk
// (never loaded fully into RAM) - mirrors OkHttp RequestBody.create(File,...)
// used by OnlineManager.sendRecord for the replay file.
struct FormPart {
    const char* name;
    const char* value;        // text part, or nullptr for file part
    const char* filePath;     // file part
    const char* fileName;
    const char* contentType;  // e.g. "application/octet-stream"
};

class IHttpClient {
public:
    virtual ~IHttpClient() = default;

    // caBundlePath: ship a current cacert.pem; do not rely on firmware roots.
    virtual Status init(const char* caBundlePath, const char* userAgent) = 0;
    virtual void   shutdown() = 0;

    virtual HttpResponse get(const char* url, const Header* h = nullptr, size_t nh = 0) = 0;
    virtual HttpResponse postUrlEncoded(const char* url, const char* const* kv, size_t nkv) = 0;
    virtual HttpResponse postMultipart(const char* url, const FormPart* parts, size_t n,
                                       ProgressFn progress = nullptr, void* user = nullptr) = 0;

    // Streams to "<dest>.part", then renames on success. Supports resume via Range
    // when the server allows it.
    virtual Status downloadToFile(const char* url, const char* destPath,
                                  ProgressFn progress = nullptr, void* user = nullptr) = 0;

    static void freeBody(HttpResponse& r);
};

} // namespace odv::net
