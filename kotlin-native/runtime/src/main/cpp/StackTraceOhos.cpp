#include "StackTraceOhos.h"
#include "Porting.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <cstdint>
#include <inttypes.h>


#define MAX_LINE 256
#define BASE_ADDRESS_FORMAT "%" SCNx64 "-%*" SCNx64


char *get_maps_path() {
    static char path[64];
    snprintf(path, sizeof(path), "/proc/%d/maps", getpid());
    return path;
}

uint64_t get_pc_backtrace_to_tombstone(const char *maps_path, const char *so_name) {
    char line[MAX_LINE];
    unsigned long long base_address = 0;
    if(maps_path == nullptr && so_name == nullptr){
        return 0;
    }
    FILE *maps_file = fopen(maps_path, "r");
    if (!maps_file) {
        perror("fopen");
        return 0;
    }
    // Read each line of the maps file
    while (fgets(line, sizeof(line), maps_file)) {
        // Check if the line contains the name of the so file
        if (strstr(line, so_name)) {
            // Extract the base address from the current line
            sscanf(line, "%llx-%*llx", &base_address);
            break;
        }
    }

    // Close the maps file
    fclose(maps_file);

    return static_cast<uint64_t>(base_address);
}