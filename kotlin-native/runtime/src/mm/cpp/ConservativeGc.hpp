#include <algorithm>
#include <iostream>
#include <vector>
#include <cstdint>
#include <cstring>

#include "FinalizerHooks.hpp"
#include "Logging.hpp"
#include "Memory.h"
#include "Natives.h"
#include "Types.h"

namespace kotlin {
namespace mm {

class StackObjectRegistry {
private:
    std::vector<uintptr_t> objects_;
    volatile bool stage_completed_ = false;
    //1k大对象不copy, 同步android策略
    const uint64_t LARGE_OBJECT_SIZE = 1 * 1024;

public:
    // Constructor now takes heap range for filtering
    StackObjectRegistry() {}

    // Stage 1: populate objects.
    NO_INLINE void addStackRange(uintptr_t begin, uintptr_t end) {
        // Ensure begin < end
        if (begin > end) {
            std::swap(begin, end);
        }

        // Align pointers to word boundary (assuming 8-byte alignment)
        uintptr_t aligned_begin = (reinterpret_cast<uintptr_t>(begin) + 7) & ~7;
        uintptr_t aligned_end = reinterpret_cast<uintptr_t>(end) & ~7;
        uintptr_t shift = sizeof(uintptr_t) * 8 - 1;
        uintptr_t mask = (((uintptr_t)1) << shift);

        // Scan the stack and add potential pointers
        for (uintptr_t addr = aligned_begin; addr < aligned_end; addr += 8) {
            uintptr_t potential_ptr;
            memcpy(&potential_ptr, reinterpret_cast<void*>(addr), sizeof(potential_ptr));

            // Basic heuristic: consider it a pointer if it's not null and points to a
            // reasonable memory range This is a simplified check - a real GC would
            // have more sophisticated checks
            if (potential_ptr != 0 && potential_ptr > 0x1000 &&
                potential_ptr < mask) {
                RuntimeAssert(stage_completed_ == false, "addStackRange stage_completed_ == true");
                objects_.push_back(potential_ptr);
                //RuntimeLogInfo({ kotlin::logging::Tag::kGC }, "copyObj  addStackRange stack ptr %p", (void*)potential_ptr);
            }
        }
    }

    NO_INLINE void addPtr(uintptr_t addr) {
        RuntimeAssert(stage_completed_ == false, "addPtr stage_completed_ == true");
        uintptr_t shift = sizeof(uintptr_t) * 8 - 1;
        uintptr_t mask = (((uintptr_t)1) << shift);
        if (addr != 0 && addr > 0x1000 && addr < mask) {
            objects_.push_back(addr);
        }
    }

    // Stage 2: complete stage 1.
    NO_INLINE void completeAdd() {
        // Sort objects for binary search
        std::sort(objects_.begin(), objects_.end());

        // Remove duplicates
        objects_.erase(std::unique(objects_.begin(), objects_.end()), objects_.end());

        RuntimeLogInfo({ kotlin::logging::Tag::kGC }, "ConservativeGC finish add stack object");
        RuntimeAssert(stage_completed_ == false, "completeAdd stage_completed_ == true");

        stage_completed_ = true;
        //printObjects();
    }

    // Stage 3: query.
    NO_INLINE bool contains(uintptr_t addr) {
        RuntimeAssert(stage_completed_ == true, "contains stage_completed_ == false");
        return std::binary_search(objects_.begin(), objects_.end(), addr);
    }

    NO_INLINE bool containsObj(ObjHeader* object) {
        RuntimeAssert(stage_completed_ == true, "contains stage_completed_ == false");
        const TypeInfo* typeInfo = object->type_info();
        //skip finilize
        if (HasFinalizersDataInObject(object)) {
            return true;
        }

        //skip large object
        uint64_t size = computeObjectSize(typeInfo);
        if (size >= LARGE_OBJECT_SIZE) {
            return true;
        }

        uint8_t* data = reinterpret_cast<uint8_t*>(object);
        uint8_t* end = data + size;
        return contains(reinterpret_cast<uintptr_t>(data), reinterpret_cast<uintptr_t>(end));
    }

    NO_INLINE bool containsArray(ObjHeader* object) {
        RuntimeAssert(stage_completed_ == true, "contains stage_completed_ == false");
        ArrayHeader* array = reinterpret_cast<ArrayHeader*>(object);
        const TypeInfo* typeInfo = object->type_info();

        //skip large object
        uint64_t size = computeArraySize(typeInfo, array->count_);
        if (size >= LARGE_OBJECT_SIZE) {
            return true;
        }

        uint8_t* data = reinterpret_cast<uint8_t*>(object);
        uint8_t* end = data + size;
        return contains(reinterpret_cast<uintptr_t>(data), reinterpret_cast<uintptr_t>(end));
    }

    NO_INLINE bool contains(uintptr_t begin_addr, uintptr_t end_addr) {
        RuntimeAssert(stage_completed_ == true, "contains stage_completed_ == false");
        // Ensure begin < end
        if (begin_addr > end_addr) {
            std::swap(begin_addr, end_addr);
        }

        // Find the first element greater than or equal to begin_addr
        auto it = std::lower_bound(objects_.begin(), objects_.end(), begin_addr);

        // If there is at least one element in the range [begin_addr, end_addr)
        return it != objects_.end() && *it <= end_addr;
    }

    // Stage 4: clean
    NO_INLINE void clear() {
        // Remove duplicates
        RuntimeLogInfo({ kotlin::logging::Tag::kGC }, "ConservativeGC clear stack object");
        objects_.clear();
        stage_completed_ = false;
    }

    // Add registers as roots - ARM64 implementation
    NO_INLINE void addRegistersARM64() {
#ifdef KONAN_ARM64
        uintptr_t regs[12];

        asm volatile (
            "mov %0, x19\n"
            "mov %1, x20\n"
            "mov %2, x21\n"
            "mov %3, x22\n"
            "mov %4, x23\n"
            "mov %5, x24\n"
            "mov %6, x25\n"
            "mov %7, x26\n"
            "mov %8, x27\n"
            "mov %9, x28\n"
            "mov %10, x29\n" // frame pointer
            "mov %11, x30\n" // link register
            : "=&r" (regs[0]), "=&r" (regs[1]), "=&r" (regs[2]),
              "=&r" (regs[3]), "=&r" (regs[4]), "=&r" (regs[5]),
              "=&r" (regs[6]), "=&r" (regs[7]), "=&r" (regs[8]),
              "=&r" (regs[9]), "=&r" (regs[10]), "=&r" (regs[11])
            :
            : "x19", "x20", "x21", "x22", "x23", "x24", "x25",
               "x26", "x27", "x28", "x29", "x30", "memory"
        );

        for (auto reg : regs) {
            addPtr(reinterpret_cast<uintptr_t>(reg));
        }
#endif
    }

    // For debugging
    void printObjects() const {
        RuntimeLogInfo({ kotlin::logging::Tag::kGC }, "copyObj  compete Objects in registry %d", (int)objects_.size());
        for (const auto& obj : objects_) {
            RuntimeLogInfo({ kotlin::logging::Tag::kGC }, "copyObj  compete add Object %p", (void*)obj);
        }
    }
};

} // namespace mm
} // namespace kotlin