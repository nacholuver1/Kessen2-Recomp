// Kessen II code overlays (Metrowerks "MWo3" files inside LINKDATA.BNS).
//
// 113 overlays share two load addresses (2 at 0x7F1800, 111 at 0x860000), so the same guest
// address means different code at different times. Each overlay is recompiled as its own set
// (tools/py/make_overlay_sets.py) with its own function table. The runtime asks resolve()
// whenever a call targets an address its resident table does not know.
//
// Which overlay is active is read from guest memory on every lookup: the game loads the whole
// file, 0x80-byte header included, so the word at slot + 4 is the index of the overlay that is in
// the slot right now. Nothing has to hook the loader and nothing can get out of step with it.
//
// Why that is safe here: the game reads an overlay with one sceCdRead, which the runtime
// performs as a single copy on the guest executor thread, so guest code never runs between
// "header written" and "code written". The runtime keeps guest ADDRESSES for handlers,
// callbacks and thread entries and looks the function up when it invokes them, so no host
// function pointer outlives a swap (checked 2026-11-25: no RecompiledFunction is stored
// anywhere outside the tables). If a game ever streamed an overlay in pieces while its old
// code could still run, this would need a load hook instead.
#include "overlay_manager.h"

#include "overlay_registry.h"
#include "game_code.h"
#include "ps2_guest_host.h"

#include <atomic>
#include <cstring>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{
    constexpr uint32_t kMagicMWo3 = 0x336F574Du; // "MWo3", little-endian
    constexpr uint32_t kHeaderBytes = 0x80u;

    struct Slot
    {
        uint32_t base;
        uint32_t end;
        std::atomic<uint32_t> lastIndex{0};
    };
    Slot g_slots[] = {{0x007F1800u, 0x00860000u}, {0x00860000u, 0x0095D000u}};

    struct Table
    {
        const K2OverlaySet *set = nullptr;
        std::vector<PS2Runtime::RecompiledFunction> functions;
    };
    std::unordered_map<uint32_t, Table> g_tables; // by MWo3 index; filled once, then read-only

    std::atomic<uint64_t> g_resolved{0};
    std::atomic<uint64_t> g_switches{0};
    std::mutex g_logMutex;

    uint32_t readU32(const uint8_t *rdram, uint32_t address)
    {
        uint32_t v = 0;
        std::memcpy(&v, rdram + (address & (PS2_RAM_SIZE - 1u)), sizeof(v));
        return v;
    }

    PS2Runtime::RecompiledFunction resolve(uint32_t address, const uint8_t *rdram, void *)
    {
        if (!rdram || (address & 3u) != 0u)
        {
            return nullptr;
        }
        for (Slot &slot : g_slots)
        {
            if (address < slot.base || address >= slot.end)
            {
                continue;
            }
            // The header must name this slot as its load address: anything else is not an
            // overlay image the game loaded here (nothing loaded yet, or the slot reused).
            if (readU32(rdram, slot.base) != kMagicMWo3 || readU32(rdram, slot.base + 8u) != slot.base)
            {
                return nullptr;
            }
            const uint32_t index = readU32(rdram, slot.base + 4u);
            const auto it = g_tables.find(index);
            if (slot.lastIndex.exchange(index, std::memory_order_relaxed) != index)
            {
                g_switches.fetch_add(1, std::memory_order_relaxed);
                std::lock_guard<std::mutex> lock(g_logMutex);
                char name[0x21] = {};
                std::memcpy(name, rdram + ((slot.base + 0x20u) & (PS2_RAM_SIZE - 1u)), 0x20);
                std::cout << "[overlay] slot 0x" << std::hex << slot.base << std::dec << " now holds #" << index
                          << " (" << name << ")" << (it == g_tables.end() ? " - NOT RECOMPILED" : "") << std::endl;
            }
            if (it == g_tables.end())
            {
                return nullptr;
            }
            const Table &table = it->second;
            const uint32_t offset = address - table.set->loadAddress;
            if (address < table.set->loadAddress + kHeaderBytes || (offset >> 2) >= table.functions.size())
            {
                return nullptr;
            }
            g_resolved.fetch_add(1, std::memory_order_relaxed);
            return table.functions[offset >> 2];
        }
        return nullptr;
    }
}

namespace kessen2
{
    uint32_t overlayIndexInSlot(uint32_t base)
    {
        for (Slot &slot : g_slots)
            if (slot.base == base)
                return slot.lastIndex.load(std::memory_order_relaxed);
        return 0xFFFFFFFFu;
    }

    void installOverlays()
    {
        size_t functions = 0;
        // Static build: the linked-in registry; game DLLs: the one exported by kessen2_overlays.dll (app/game_code.cpp).
        std::string registryError;
        const K2OverlaySet *sets = overlaySets(registryError);
        if (!sets)
        {
            std::cerr << "[overlay] " << registryError << std::endl;
            throw std::runtime_error("the overlay sets could not be loaded: " + registryError);
        }
        for (const K2OverlaySet *set = sets; set->index != 0u; ++set)
        {
            Table table;
            table.set = set;
            // Ask the set for its range, then let it fill a table based at the overlay's load address. The set id makes
            // a set that is not the one this registry entry names refuse (guest ABI v2).
            const Ps2GuestRegisterFn registerFn = set->registerFn;
            const std::string setId = std::string("ovl") + set->tag;
            uint32_t setBegin = 0u, setEnd = 0u;
            int32_t r = registerFn ? ps2GuestQuery(registerFn, setId.c_str(), setBegin, setEnd) : PS2_GUEST_ERR_ABI;
            // Every set has functions, all inside its overlay image (after the header) and inside guest RAM.
            if (r == PS2_GUEST_OK && ((setBegin & 3u) != 0u || (setEnd & 3u) != 0u || setEnd <= setBegin ||
                                      setBegin < set->loadAddress + kHeaderBytes || setEnd > PS2_RAM_SIZE))
                r = PS2_GUEST_ERR_RANGE;
            const uint32_t slotCount = r == PS2_GUEST_OK ? (setEnd - set->loadAddress) >> 2 : 0u;
            table.functions.assign(slotCount, nullptr);
            if (r == PS2_GUEST_OK)
                r = ps2GuestFill(registerFn, setId.c_str(), set->loadAddress, table.functions);
            if (r != PS2_GUEST_OK)
            {
                std::cerr << "[overlay] set " << set->tag << " (" << set->name << "): "
                          << (registerFn ? ps2GuestErrorText(r) : "no register function") << std::endl;
                throw std::runtime_error(std::string("overlay set ") + set->tag + " could not be loaded");
            }
            for (const auto fn : table.functions)
            {
                functions += fn != nullptr;
            }
            g_tables.emplace(set->index, std::move(table));
        }
        PS2Runtime::setOverlayResolver(&resolve, nullptr);
        std::cout << "[overlay] " << g_tables.size() << " overlay set(s), " << functions << " functions" << std::endl;
    }

    PS2Runtime::RecompiledFunction replaceOverlayFunction(uint32_t index, uint32_t address,
                                                          PS2Runtime::RecompiledFunction fn)
    {
        const auto it = g_tables.find(index);
        if (it == g_tables.end())
            return nullptr;
        Table &table = it->second;
        const uint32_t offset = address - table.set->loadAddress;
        if (address < table.set->loadAddress + kHeaderBytes || (offset >> 2) >= table.functions.size())
            return nullptr;
        const PS2Runtime::RecompiledFunction old = table.functions[offset >> 2];
        if (old)
            table.functions[offset >> 2] = fn;
        return old;
    }

    void printOverlayStats()
    {
        std::cout << "[overlay] lookups=" << g_resolved.load() << " switches=" << g_switches.load() << std::endl;
    }
}
