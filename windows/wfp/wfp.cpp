#include "wfp/wfp.hpp"
#include <windows.h>
#include <initguid.h>
#include <fwpmu.h>
#include <memory>
#include <stdexcept>
#include <string>

#ifdef __MINGW32__  // MinGW's headers lack these; the Windows SDK provides them
DEFINE_GUID(FWPM_LAYER_ALE_AUTH_CONNECT_V4, 0xc38d57d1, 0x05a7, 0x4c33, 0x90, 0x4f, 0x7f, 0xbc, 0xee, 0xe6, 0x0e, 0x82);
DEFINE_GUID(FWPM_LAYER_ALE_AUTH_CONNECT_V6, 0x4a72393b, 0x319f, 0x44bc, 0x84, 0xc3, 0xba, 0x54, 0xdc, 0xb3, 0xb6, 0xb4);
DEFINE_GUID(FWPM_CONDITION_IP_REMOTE_PORT, 0xc35a604d, 0xd22b, 0x4e1a, 0x91, 0xb4, 0x68, 0xf6, 0x74, 0xee, 0x67, 0x4b);
DEFINE_GUID(FWPM_CONDITION_ALE_APP_ID, 0xd78e1e87, 0x8644, 0x4ea5, 0x94, 0x37, 0xd8, 0x09, 0xec, 0xef, 0xc9, 0x71);
DEFINE_GUID(FWPM_CONDITION_FLAGS, 0x632ce23b, 0x5167, 0x435c, 0x86, 0xd7, 0xe9, 0x03, 0x68, 0x4a, 0xa8, 0x0c);
#define FWPM_FILTER_FLAG_PERSISTENT 0x00000001
#endif

namespace pb::wfp {
namespace {
// Fixed keys, so the filters can be found and removed later.
DEFINE_GUID(kFilterV4, 0x6f1c2a10, 0x8d4e, 0x4b7a, 0x9a, 0x51, 0x2e, 0x7c, 0x11, 0x0d, 0x5b, 0x41);
DEFINE_GUID(kFilterV6, 0x6f1c2a11, 0x8d4e, 0x4b7a, 0x9a, 0x51, 0x2e, 0x7c, 0x11, 0x0d, 0x5b, 0x41);

void check(DWORD result, const char* what) {
    if (result != ERROR_SUCCESS) throw std::runtime_error(std::string(what) + " failed, error " + std::to_string(result));
}
struct Engine {
    HANDLE h = nullptr;
    Engine() { check(FwpmEngineOpen0(nullptr, RPC_C_AUTHN_WINNT, nullptr, nullptr, &h), "open filtering engine"); }
    ~Engine() { if (h) FwpmEngineClose0(h); }
    Engine(const Engine&) = delete;
};
void remove(HANDLE engine, const GUID& key) {
    const DWORD result = FwpmFilterDeleteByKey0(engine, &key);
    if (result != static_cast<DWORD>(FWP_E_FILTER_NOT_FOUND)) check(result, "remove filter");
}
}

void enable(const std::filesystem::path& proxy) {
    Engine engine;
    FWP_BYTE_BLOB* app = nullptr;
    check(FwpmGetAppIdFromFileName0(proxy.c_str(), &app), "identify proxy");
    const std::unique_ptr<FWP_BYTE_BLOB, void (*)(FWP_BYTE_BLOB*)> owned(app, [](FWP_BYTE_BLOB* p) { FwpmFreeMemory0(reinterpret_cast<void**>(&p)); });

    // Conditions on the same field are alternatives; different fields must all match.
    FWPM_FILTER_CONDITION0 conditions[4]{};
    for (int i = 0; i < 2; ++i) {
        conditions[i].fieldKey = FWPM_CONDITION_IP_REMOTE_PORT;
        conditions[i].matchType = FWP_MATCH_EQUAL;
        conditions[i].conditionValue.type = FWP_UINT16;
        conditions[i].conditionValue.uint16 = i == 0 ? 53 : 853;
    }
    conditions[2].fieldKey = FWPM_CONDITION_FLAGS;
    conditions[2].matchType = FWP_MATCH_FLAGS_NONE_SET;
    conditions[2].conditionValue.type = FWP_UINT32;
    conditions[2].conditionValue.uint32 = FWP_CONDITION_FLAG_IS_LOOPBACK;
    conditions[3].fieldKey = FWPM_CONDITION_ALE_APP_ID;
    conditions[3].matchType = FWP_MATCH_NOT_EQUAL;
    conditions[3].conditionValue.type = FWP_BYTE_BLOB_TYPE;
    conditions[3].conditionValue.byteBlob = app;

    check(FwpmTransactionBegin0(engine.h, 0), "begin transaction");
    try {
        for (const bool v6 : {false, true}) {
            const GUID& key = v6 ? kFilterV6 : kFilterV4;
            remove(engine.h, key);
            wchar_t name[] = L"PornBlock: block outside DNS";
            FWPM_FILTER0 filter{};
            filter.filterKey = key;
            filter.displayData.name = name;
            filter.flags = FWPM_FILTER_FLAG_PERSISTENT;
            filter.layerKey = v6 ? FWPM_LAYER_ALE_AUTH_CONNECT_V6 : FWPM_LAYER_ALE_AUTH_CONNECT_V4;
            filter.action.type = FWP_ACTION_BLOCK;
            filter.numFilterConditions = 4;
            filter.filterCondition = conditions;
            check(FwpmFilterAdd0(engine.h, &filter, nullptr, nullptr), "add filter");
        }
        check(FwpmTransactionCommit0(engine.h), "commit filters");
    } catch (...) {
        FwpmTransactionAbort0(engine.h);
        throw;
    }
}

void disable() {
    Engine engine;
    remove(engine.h, kFilterV4);
    remove(engine.h, kFilterV6);
}
}
