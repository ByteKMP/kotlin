#ifndef RUNTIME_STACK_TRACE_OHOS_H
#define RUNTIME_STACK_TRACE_OHOS_H

#include <cstdint>


char *get_maps_path();

uint64_t get_pc_backtrace_to_tombstone(const char *maps_path, const char *so_name);


#endif // RUNTIME_STACK_TRACE_OHOS_H

