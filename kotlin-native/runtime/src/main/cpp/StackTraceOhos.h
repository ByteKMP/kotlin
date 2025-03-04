#ifndef HASH_TABLE_H
#define HASH_TABLE_H

#include <cstdint>
#include <cstring>
#include <iostream>

#define TABLE_SIZE 100

// 哈希表项结构，用来做缓存
typedef struct HashTableEntry {
    char* key;
    unsigned long long value;
    struct HashTableEntry* next;
} HashTableEntry;

// 哈希表结构
typedef struct {
    HashTableEntry* entries[100];
} HashTable;

// 创建新的哈希表项
HashTableEntry* create_entry(const char* key, unsigned long long value);

// 哈希函数
unsigned int hash(const char* key);

// 初始化哈希表
HashTable* create_table();

// 判断键是否存在
int ht_exists(HashTable* table, const char* key);

// 插入键值对
void ht_set(HashTable* table, const char* key, unsigned long long value);

// 获取键值对
unsigned long long ht_get(HashTable* table, const char* key);

// 删除哈希表
void ht_delete_table(HashTable* table);


// 从 maps 中获取 so 的地址
char* get_maps_path();
unsigned long long get_pc_backtrace_to_tombstone(const char* maps_path, const char* so_name);


#endif