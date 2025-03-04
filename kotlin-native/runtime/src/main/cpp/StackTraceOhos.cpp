#include "StackTraceOhos.h"
#include "Porting.h"
#include <unistd.h>
#include "KAssert.h"
#include "Porting.h"
#include "Common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <signal.h>
#include <cstdint>


// 创建新的哈希表项
HashTableEntry* create_entry(const char* key, unsigned long long value) {
    HashTableEntry* entry = new HashTableEntry();
    entry->key = strdup(key);
    entry->value = value;
    entry->next = NULL;
    return entry;
}

// 哈希函数
unsigned int hash(const char * key) {
    unsigned long int value = 0;
    unsigned int i = 0;
    unsigned int key_len = strlen(key);

    // 将每个字符转换为整数并相加
    for (; i < key_len; ++i) {
        value = value * 37 + key[i];
    }

    // 将索引值返回为哈希表大小范围内的值
    return value % TABLE_SIZE;
}

// 初始化哈希表
HashTable* create_table() {
    HashTable* table = (HashTable*)malloc(sizeof(HashTable));

    // 初始化所有条目为 NULL
    for (int i = 0; i < TABLE_SIZE; ++i) {
        table->entries[i] = NULL;
    }

    return table;
}

// 判断键是否存在
int ht_exists(HashTable* table, const char * key) {
    unsigned int slot = hash(key);

    HashTableEntry* entry = table->entries[slot];

    // 遍历桶链表查找键
    while (entry != NULL) {
        if (strcmp(entry->key, key) == 0) {
            return 1; // 键存在
        }
        entry = entry->next;
    }

    return 0; // 键不存在
}

// 插入键值对
void ht_set(HashTable* table, const char * key, unsigned long long  value) {
    unsigned int slot = hash(key);

    HashTableEntry* entry = table->entries[slot];

    // 没有碰撞，直接插入
    if (entry == NULL) {
        table->entries[slot] = create_entry(key, value);
        return;
    }

    HashTableEntry* prev;

    // 处理碰撞
    while (entry != NULL) {
        // 更新现有键的值
        if (strcmp(entry->key, key) == 0) {
            entry->value = value;
            return;
        }

        prev = entry;
        entry = prev->next;
    }

    // 新键值对插入链表尾部
    prev->next = create_entry(key, value);
}

// 获取键值对
unsigned long long ht_get(HashTable* table, const char* key) {
    unsigned int slot = hash(key);

    HashTableEntry* entry = table->entries[slot];

    // 遍历桶链表查找键
    while (entry != NULL) {
        if (strcmp(entry->key, key) == 0) {
            return entry->value;
        }
        entry = entry->next;
    }

    return -1;
}

// 删除哈希表
void ht_delete_table(HashTable* table) {
    for (int i = 0; i < TABLE_SIZE; ++i) {
        HashTableEntry* entry = table->entries[i];

        while (entry != NULL) {
            HashTableEntry* temp = entry;
            entry = entry->next;
            free(temp->key);
            free(temp);
        }
    }

    free(table);
}




#define MAX_LINE 256


//从maps中获取so的地址
char* get_maps_path() {
    static char path[64];
    snprintf(path, sizeof(path), "/proc/%d/maps", getpid());
    return path;
}

unsigned long long  get_pc_backtrace_to_tombstone(const char *maps_path, const char* so_name) {
    char line[MAX_LINE];
    unsigned long base_address = 0;
    FILE* maps_file = fopen(maps_path, "r");
    if (!maps_file) {
        perror("fopen");
        return 0;
    }
    // Read each line of the maps file
    while (fgets(line, sizeof(line), maps_file)) {
        // Check if the line contains the name of the so file
        if (strstr(line, so_name)) {
            // Extract the base address from the current line
            sscanf(line, "%lx-%*lx", &base_address);
            break;
        }
    }

    // Close the maps file
    fclose(maps_file);

    return base_address;
}