#import <Foundation/Foundation.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <dlfcn.h>
#include <string>
#include <utility>
#include <vector>

#include "game_module_host.h"
#include "guest_addr.h"
#include "recomp_table.h"
#include "runtime.h"

extern "C" void hle_unimplemented(Cpu*, const char*, const char*);
extern "C" void ppc_host_call(Cpu*, PpcFunc);
extern "C" void ppc_mod_register(unsigned, uint8_t*, const PpcFunc*);

static_assert(sizeof(WWHDGameAddressStepV1) == sizeof(GuestStep));
static_assert(sizeof(WWHDGameChangedRangeV1) == sizeof(GuestChanged));
static_assert(sizeof(WWHDGameImportEntryV1) == sizeof(RecompImport));

const RecompEntry* g_recomp_funcs = nullptr;
unsigned g_recomp_func_count = 0;
const RecompImport* g_recomp_imports = nullptr;
unsigned g_recomp_import_count = 0;
uint32_t g_recomp_entry_point = 0;

namespace {
NSBundle* g_guest_bundle;
void* g_guest_handle;
const WWHDGameModuleV1* g_guest_module;
std::vector<RecompEntry> g_functions;
std::vector<RecompImport> g_imports;
std::atomic_flag g_first_guest_dispatch = ATOMIC_FLAG_INIT;
std::atomic_flag g_first_guest_entry = ATOMIC_FLAG_INIT;

void log_bundle_error(NSError* error, unsigned depth = 0) {
    if (!error || depth > 8) return;
    NSString* description = error.localizedDescription ?: @"(no localized description)";
    NSString* reason = error.localizedFailureReason ?: @"(none)";
    NSString* suggestion = error.localizedRecoverySuggestion ?: @"(none)";
    NSString* info = [error.userInfo description] ?: @"(empty)";
    LOG("[ios-guest:FRAMEWORK_ERROR] depth=%u domain=%s code=%ld description=%s reason=%s recovery=%s userInfo=%s",
        depth, error.domain.UTF8String ?: "(no domain)", (long)error.code,
        description.UTF8String ?: "(not UTF-8)", reason.UTF8String ?: "(not UTF-8)",
        suggestion.UTF8String ?: "(not UTF-8)", info.UTF8String ?: "(not UTF-8)");
    NSError* underlying = error.userInfo[NSUnderlyingErrorKey];
    if ([underlying isKindOfClass:[NSError class]]) log_bundle_error(underlying, depth + 1);
}

[[noreturn]] void module_error(const char* code, const char* detail) {
    fatal("[ios-guest:%s] %s", code, detail);
}

uint64_t host_call(void*, uint64_t selector, uint64_t) {
    char message[128];
    snprintf(message, sizeof(message), "unhandled generic guest host selector 0x%llX",
             (unsigned long long)selector);
    module_error("E_HOST_SELECTOR", message);
}

void host_log(void*, const char* message) {
    if (message) LOG("[ios-guest] %s", message);
}

uint64_t runtime_call(void*, uint32_t op, Cpu* cpu, uint64_t a, uint64_t b) {
    switch (op) {
    case WWHD_GAME_OP_DISPATCH:
        if (!cpu) module_error("E_DISPATCH_CPU", "dispatch callback received no Cpu state");
        if (cpu->pc == g_recomp_entry_point && !g_first_guest_entry.test_and_set(std::memory_order_relaxed))
            LOG("[ios-guest:FIRST_ENTRY] invoked translated entry point %08X", cpu->pc);
        if (!g_first_guest_dispatch.test_and_set(std::memory_order_relaxed))
            LOG("[ios-guest:FIRST_DISPATCH] first module-backed PPC dispatch at %08X", cpu->pc);
        ppc_dispatch(cpu);
        return 0;
    case WWHD_GAME_OP_UNIMPLEMENTED:
        ppc_unimplemented(cpu, (uint32_t)a, (uint32_t)b);
        return 0;
    case WWHD_GAME_OP_TRAP:
        ppc_trap(cpu, (uint32_t)a);
        return 0;
    case WWHD_GAME_OP_TIMEBASE:
        return ppc_timebase();
    case WWHD_GAME_OP_FRES: {
        union { uint64_t u; double d; } x{a};
        x.d = ppc_fres(x.d);
        return x.u;
    }
    case WWHD_GAME_OP_FRSQRTE: {
        union { uint64_t u; double d; } x{a};
        x.d = ppc_frsqrte(x.d);
        return x.u;
    }
    case WWHD_GAME_OP_PREEMPT:
        if (!cpu) module_error("E_PREEMPT_CPU", "preempt callback received no Cpu state");
        ppc_preempt(cpu);
        return 0;
    case WWHD_GAME_OP_TRACE_ENTER:
        ppc_trace_enter((uint32_t)a);
        return 0;
    case WWHD_GAME_OP_MOD_RUN:
        if (!cpu) module_error("E_MOD_CPU", "mod callback received no Cpu state");
        ppc_mod_run(cpu);
        return 0;
    case WWHD_GAME_OP_MOD_REGISTER:
        if (!cpu || !a || !b) module_error("E_MOD_TABLE", "invalid guest mod registration table");
        ppc_mod_register((unsigned)b, (uint8_t*)cpu, (const PpcFunc*)(uintptr_t)a);
        return 0;
    case WWHD_GAME_OP_HLE_UNIMPLEMENTED:
        if (!cpu || !a || !b) module_error("E_HLE_IMPORT", "invalid unresolved HLE import callback");
        hle_unimplemented(cpu, (const char*)(uintptr_t)a, (const char*)(uintptr_t)b);
        return 0;
    case WWHD_GAME_OP_HLE_RESOLVE: {
        if (!a || !b) module_error("E_HLE_RESOLVE", "invalid HLE lookup strings");
        PpcFunc fn = hle_find((const char*)(uintptr_t)a, (const char*)(uintptr_t)b);
        return (uint64_t)(uintptr_t)fn;
    }
    default:
        module_error("E_RUNTIME_OP", "guest requested an unknown host runtime operation");
    }
}

void event_call(void*, uint32_t kind, uint32_t address, Cpu* cpu) {
    unsigned count = 0;
    const WWHDModuleEvent* events = wwhd_game_module_events(&count);
    auto found = std::lower_bound(events, events + count, std::pair<uint32_t, uint32_t>{kind, address},
        [](const WWHDModuleEvent& event, const auto& key) {
            return std::pair<uint32_t, uint32_t>{event.kind, event.address} < key;
        });
    if (found == events + count || found->kind != kind || found->address != address || !found->function)
        module_error("E_EVENT_MISSING", "guest hook/site has no compiled host callback");
    ppc_host_call(cpu, found->function);
}

void validate_map(const WWHDGameAddressMapV1* map) {
    if (!map || !map->code_steps || !map->code_step_count || !map->data_steps || !map->data_step_count ||
        ((map->code_lo || map->code_hi) && map->code_lo >= map->code_hi) ||
        ((map->data_lo || map->data_hi) && map->data_lo >= map->data_hi) ||
        !map->build_name || !map->title_id || !map->rpx_sha256 || strlen(map->rpx_sha256) != 64 ||
        (map->changed_code_count && !map->changed_code) || (map->removed_code_count && !map->removed_code))
        module_error("E_ADDRESS_MAP", "guest address map or build identity is incomplete");
    for (uint32_t i = 1; i < map->code_step_count; ++i)
        if (map->code_steps[i - 1].start >= map->code_steps[i].start)
            module_error("E_ADDRESS_MAP", "guest code address steps are not strictly sorted");
    for (uint32_t i = 1; i < map->data_step_count; ++i)
        if (map->data_steps[i - 1].start >= map->data_steps[i].start)
            module_error("E_ADDRESS_MAP", "guest data address steps are not strictly sorted");
    for (uint32_t i = 1; i < map->changed_code_count; ++i)
        if (map->changed_code[i - 1].start >= map->changed_code[i].start ||
            map->changed_code[i - 1].end > map->changed_code[i].start)
            module_error("E_ADDRESS_MAP", "changed-code ranges are not sorted and disjoint");
    for (uint32_t i = 1; i < map->removed_code_count; ++i)
        if (map->removed_code[i - 1].start >= map->removed_code[i].start ||
            map->removed_code[i - 1].end > map->removed_code[i].start)
            module_error("E_ADDRESS_MAP", "removed-code ranges are not sorted and disjoint");
}

void register_module_tables(const WWHDGameModuleV1* module) {
    if (!module) module_error("E_ABI_INIT", "guest module rejected the host ABI or Cpu layout");
    if (module->size < sizeof(*module) || module->abi_version != WWHD_GAME_MODULE_ABI_VERSION ||
        module->cpu_state_size != sizeof(Cpu) || !module->entry_point || !module->functions ||
        !module->function_count || (module->import_count && !module->imports) ||
        (module->event_count && !module->events))
        module_error("E_DESCRIPTOR", "guest descriptor size, ABI, Cpu layout, or tables are invalid");
    validate_map(module->address_map);
    g_functions.reserve(module->function_count);
    uint32_t previous = 0;
    for (uint32_t i = 0; i < module->function_count; ++i) {
        const auto& item = module->functions[i];
        if (!item.address || (i && item.address <= previous) || !item.function)
            module_error("E_FUNCTION_TABLE", "guest function table has a null or unsorted entry");
        previous = item.address;
        if (item.original_function && !item.function)
            module_error("E_FUNCTION_TABLE", "hook original exists without an entry function");
        g_functions.push_back({item.address, item.function});
    }
    auto entry = std::lower_bound(g_functions.begin(), g_functions.end(), module->entry_point,
            [](const RecompEntry& item, uint32_t address) { return item.addr < address; });
    if (entry == g_functions.end() || entry->addr != module->entry_point)
        module_error("E_ENTRY_POINT", "module entry point is absent from its function table");

    g_imports.reserve(module->import_count);
    uint32_t previous_slot = 0;
    for (uint32_t i = 0; i < module->import_count; ++i) {
        const auto& item = module->imports[i];
        if (!item.slot || (i && item.slot <= previous_slot) || !item.address || !item.library || !item.name ||
            (item.is_function != 0 && item.is_function != 1) ||
            (item.is_function && !item.function) || (!item.is_function && item.function))
            module_error("E_IMPORT_TABLE", "guest import table contains an invalid record");
        previous_slot = item.slot;
        PpcFunc fn = item.function;
        if (item.is_function) {
            if (PpcFunc resolved = hle_find(item.library, item.name)) fn = resolved;
            else LOG("[ios-guest:E_HLE_MISSING] no host HLE for %s.%s; call will use guest's explicit failure handler",
                     item.library, item.name);
        }
        g_imports.push_back({item.slot, item.address, item.library, item.name, item.is_function, fn});
    }
    const auto* map = module->address_map;
    g_guest_code_steps = (const GuestStep*)map->code_steps;
    g_guest_code_step_count = map->code_step_count;
    g_guest_data_steps = (const GuestStep*)map->data_steps;
    g_guest_data_step_count = map->data_step_count;
    g_guest_code_lo = map->code_lo; g_guest_code_hi = map->code_hi;
    g_guest_data_lo = map->data_lo; g_guest_data_hi = map->data_hi;
    g_guest_changed_code = (const GuestChanged*)map->changed_code;
    g_guest_changed_code_count = map->changed_code_count;
    g_guest_removed_code = (const GuestChanged*)map->removed_code;
    g_guest_removed_code_count = map->removed_code_count;
    g_guest_build_name = map->build_name; g_guest_build_title_id = map->title_id;
    g_guest_build_rpx_sha256 = map->rpx_sha256;
    unsigned host_event_count = 0;
    const WWHDModuleEvent* host_events = wwhd_game_module_events(&host_event_count);
    std::pair<uint32_t, uint32_t> previous_event{0, 0};
    for (uint32_t i = 0; i < module->event_count; ++i) {
        const auto& item = module->events[i];
        const std::pair<uint32_t, uint32_t> key{item.kind, item.address};
        if ((item.kind != WWHD_GAME_EVENT_HOOK && item.kind != WWHD_GAME_EVENT_SITE) || !item.address ||
            (i && key <= previous_event))
            module_error("E_EVENT_TABLE", "guest event table has an invalid or unsorted record");
        previous_event = key;
        auto callback = std::lower_bound(host_events, host_events + host_event_count, key,
            [](const WWHDModuleEvent& event, const auto& target) {
                return std::pair<uint32_t, uint32_t>{event.kind, event.address} < target;
            });
        if (callback == host_events + host_event_count || callback->kind != item.kind ||
            callback->address != item.address || !callback->function)
            module_error("E_EVENT_CALLBACK", "module requires a hook/site callback absent from this host build");
        if (item.kind == WWHD_GAME_EVENT_HOOK) {
            const uint32_t actual = guest_code(item.address);
            auto function = std::lower_bound(module->functions, module->functions + module->function_count, actual,
                [](const WWHDGameFunctionEntryV1& entry, uint32_t address) { return entry.address < address; });
            if (function == module->functions + module->function_count || function->address != actual ||
                !function->original_function)
                module_error("E_HOOK_ORIGINAL", "hook event has no matching translated original function");
        }
    }
    g_recomp_funcs = g_functions.data(); g_recomp_func_count = (unsigned)g_functions.size();
    g_recomp_imports = g_imports.data(); g_recomp_import_count = (unsigned)g_imports.size();
    g_recomp_entry_point = module->entry_point;
    g_guest_module = module;
}
} // namespace

void wwhd_game_module_call(Cpu* cpu, uint32_t canonical_address, int original) {
    if (!g_guest_module || !cpu) module_error("E_CALL_BEFORE_INIT", "guest function called before module initialization");
    const uint32_t address = guest_code(canonical_address);
    const auto* begin = g_guest_module->functions;
    const auto* end = begin + g_guest_module->function_count;
    auto found = std::lower_bound(begin, end, address,
        [](const WWHDGameFunctionEntryV1& entry, uint32_t key) { return entry.address < key; });
    if (found == end || found->address != address)
        module_error("E_FUNCTION_MISSING", "runtime requested an address absent from Guest.framework");
    WWHDGameFunctionV1 function = original ? found->original_function : found->function;
    if (!function) module_error("E_ORIGINAL_MISSING", "runtime hook requested a missing translated original");
    // Match the static build: the caller owns the existing GuestExit boundary (normally the hook/site
    // ppc_host_call). Adding a nested boundary here would swallow a guest exit inside the original body.
    function(cpu);
}

bool wwhd_game_module_load() {
    LOG("[ios-guest:START] loading bundled Guest.framework");
    NSString* path = [NSBundle.mainBundle.bundlePath stringByAppendingPathComponent:@"Frameworks/Guest.framework"];
    BOOL isDirectory = NO;
    BOOL exists = [NSFileManager.defaultManager fileExistsAtPath:path isDirectory:&isDirectory];
    g_guest_bundle = [NSBundle bundleWithPath:path];
    NSError* error = nil;
    BOOL bundleLoaded = g_guest_bundle && [g_guest_bundle loadAndReturnError:&error];
    NSString* resolvedPath = g_guest_bundle.bundlePath ?: path;
    NSString* executable = g_guest_bundle.executablePath;
    NSDictionary* info = g_guest_bundle.infoDictionary;
    if (!executable.length) {
        NSString* executableName = info[@"CFBundleExecutable"];
        if (executableName.length) executable = [resolvedPath stringByAppendingPathComponent:executableName];
    }
    NSString* plistPath = [resolvedPath stringByAppendingPathComponent:@"Info.plist"];
    NSDictionary* rawInfo = [NSDictionary dictionaryWithContentsOfFile:plistPath];
    NSDictionary* attributes = executable ? [NSFileManager.defaultManager attributesOfItemAtPath:executable error:nil] : nil;
    LOG("[ios-guest:FRAMEWORK_PATH] requested=%s exists=%d directory=%d resolved=%s executable=%s executableExists=%d executableBytes=%llu plist=%s plistExists=%d bundleID=%s CFBundleExecutable=%s packageType=%s supportedPlatforms=%s minimumOS=%s bundleLoad=%d",
        path.UTF8String ?: "(null)", exists, isDirectory, resolvedPath.UTF8String ?: "(null)",
        executable.UTF8String ?: "(missing)", executable ? [NSFileManager.defaultManager fileExistsAtPath:executable] : 0,
        (unsigned long long)[attributes fileSize], plistPath.UTF8String ?: "(null)",
        [NSFileManager.defaultManager fileExistsAtPath:plistPath],
        [rawInfo[@"CFBundleIdentifier"] UTF8String] ?: "(missing)",
        [rawInfo[@"CFBundleExecutable"] UTF8String] ?: "(missing)",
        [rawInfo[@"CFBundlePackageType"] UTF8String] ?: "(missing)",
        [rawInfo[@"CFBundleSupportedPlatforms"] description].UTF8String ?: "(missing)",
        [rawInfo[@"MinimumOSVersion"] UTF8String] ?: "(missing)", bundleLoaded);
    if (!bundleLoaded) {
        LOG("[ios-guest:E_FRAMEWORK_LOAD] NSBundle load failed; preserving full NSError and testing dyld directly");
        if (error) log_bundle_error(error);
        else LOG("[ios-guest:FRAMEWORK_ERROR] NSError=(nil)");
    }
    if (!executable.length) executable = [resolvedPath stringByAppendingPathComponent:@"Guest"];
    // NSBundle and dyld can reject different parts of a malformed bundle. Record both results and
    // accept only a successful dyld load of the expected embedded Mach-O.
    (void)dlerror();
    g_guest_handle = dlopen(executable.fileSystemRepresentation, RTLD_NOW | RTLD_LOCAL);
    if (!g_guest_handle) {
        const char* dyldError = dlerror();
        LOG("[ios-guest:E_DLOPEN] path=%s dlerror=%s", executable.UTF8String ?: "(null)", dyldError ?: "(no dlerror text)");
        return false;
    }
    if (!bundleLoaded) LOG("[ios-guest:FRAMEWORK_DLOPEN_RECOVERY] NSBundle rejected bundle metadata, but direct dyld loading succeeded");
    auto init = (WWHDGameModuleInitV1)dlsym(g_guest_handle, WWHD_GAME_MODULE_INIT_SYMBOL);
    if (!init) {
        const char* dyldError = dlerror();
        LOG("[ios-guest:E_SYMBOL] symbol=%s dlerror=%s", WWHD_GAME_MODULE_INIT_SYMBOL, dyldError ?: "(no dlerror text)");
        return false;
    }
    LOG("[ios-guest:SYMBOL_OK] resolved %s at %p", WWHD_GAME_MODULE_INIT_SYMBOL, (void*)init);
    WWHDGameHostV1 host = {
        sizeof(WWHDGameHostV1), WWHD_GAME_MODULE_ABI_VERSION, sizeof(Cpu), 0,
        nullptr, PPC_MEM_BASE, 0x100000000ull, host_call, host_log, runtime_call, event_call
    };
    LOG("[ios-guest:FRAMEWORK_OK] Guest.framework loaded; binding ABI %u, Cpu %zu, memory %p",
        WWHD_GAME_MODULE_ABI_VERSION, sizeof(Cpu), PPC_MEM_BASE);
    const WWHDGameModuleV1* module = init(&host);
    if (!module) module_error("E_ABI_INIT", "guest module initializer returned no descriptor");
    register_module_tables(module);
    unsigned event_count = 0;
    wwhd_game_module_events(&event_count);
    LOG("[ios-guest:ABI_OK] ABI %u and Cpu layout %zu accepted", module->abi_version, sizeof(Cpu));
    LOG("[ios-guest:TABLES_OK] %u functions, %u imports, %u events",
        g_recomp_func_count, g_recomp_import_count, event_count);
    LOG("[ios-guest:REGIONAL_MAP] region %s title %s; %u code and %u data steps; code %08X-%08X data %08X-%08X",
        g_guest_build_name, g_guest_build_title_id, g_guest_code_step_count, g_guest_data_step_count,
        g_guest_code_lo, g_guest_code_hi, g_guest_data_lo, g_guest_data_hi);
    return true;
}
