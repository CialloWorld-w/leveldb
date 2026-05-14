// Copyright (c) 2011 The LevelDB Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file. See the AUTHORS file for names of contributors.

#include "db/table_cache.h"

#include "db/filename.h"
#include "leveldb/env.h"
#include "leveldb/table.h"
#include "util/coding.h"

namespace leveldb {

struct TableAndFile {
  RandomAccessFile* file;
  Table* table;
};

static void DeleteEntry(const Slice& key, void* value) {
  TableAndFile* tf = reinterpret_cast<TableAndFile*>(value);
  delete tf->table;
  delete tf->file;
  delete tf;
}

static void UnrefEntry(void* arg1, void* arg2) {
  Cache* cache = reinterpret_cast<Cache*>(arg1);
  Cache::Handle* h = reinterpret_cast<Cache::Handle*>(arg2);
  cache->Release(h);
}

TableCache::TableCache(const std::string& dbname, const Options& options,
                       int entries)
    : env_(options.env),
      dbname_(dbname),
      options_(options),
      cache_(NewLRUCache(entries)) {}

TableCache::~TableCache() { delete cache_; }

// 在缓存中找这个SST(.ldb)是否找得到, 找不到则在磁盘中直接打开这个SST
Status TableCache::FindTable(uint64_t file_number, uint64_t file_size,
                             Cache::Handle** handle) {
  Status s;
  char buf[sizeof(file_number)];
  EncodeFixed64(buf, file_number);
  Slice key(buf, sizeof(buf));
  //Lookup()函数内部加了RAII锁, 在cache中查SST是否存在, key是SST数字与长度的拼接编码
  *handle = cache_->Lookup(key);
  // 如果缓存中找到了这个SST(.ldb文件)则跳过整个if, 如果没找到就需要打开文件系统打开这个.ldb文件了
  if (*handle == nullptr) {
    // 拼出真实的.ldb文件路径名
    std::string fname = TableFileName(dbname_, file_number);
    RandomAccessFile* file = nullptr;
    Table* table = nullptr;
    // 获得随机读句柄
    s = env_->NewRandomAccessFile(fname, &file);
    if (!s.ok()) {
      // 尝试旧名名格式
      std::string old_fname = SSTTableFileName(dbname_, file_number);
      if (env_->NewRandomAccessFile(old_fname, &file).ok()) {
        s = Status::OK();
      }
    }
    if (s.ok()) {
      // 磁盘中打开.ldb文件, 解析为Table对象, 解析末尾Footer(IndexBlock的位置) IndexBlock(SST索引) 布隆过滤器 
      s = Table::Open(options_, file, file_size, &table);
    }

    if (!s.ok()) {
      assert(table == nullptr);
      delete file;
      // We do not cache error results so that if the error is transient,
      // or somebody repairs the file, we recover automatically.
    } else {
      // 将 RandomAccessFile* 和 Table*(只保存SST的索引, 并不是加载整个SST进缓存) 组合成 TableAndFile, Insert()内部加锁引用计数+1
      TableAndFile* tf = new TableAndFile;
      tf->file = file;
      tf->table = table;
      *handle = cache_->Insert(key, tf, 1, &DeleteEntry);
    }
  }
  return s;
}

Iterator* TableCache::NewIterator(const ReadOptions& options,
                                  uint64_t file_number, uint64_t file_size,
                                  Table** tableptr) {
  if (tableptr != nullptr) {
    *tableptr = nullptr;
  }

  Cache::Handle* handle = nullptr;
  Status s = FindTable(file_number, file_size, &handle);
  if (!s.ok()) {
    return NewErrorIterator(s);
  }

  Table* table = reinterpret_cast<TableAndFile*>(cache_->Value(handle))->table;
  Iterator* result = table->NewIterator(options);
  result->RegisterCleanup(&UnrefEntry, cache_, handle);
  if (tableptr != nullptr) {
    *tableptr = table;
  }
  return result;
}

/* Status Version::Get()调用, 对每个候选的SST进行查找
...
state->s = state->vset->table_cache_->Get(*state->options, 读取选项（校验和、缓存等策略） 
                                            f->number, 要查询的 SST 文件编号
                                            f->file_size, 文件大小，用于 Table::Open 时做完整性校验, 定位 Footer
                                            state->ikey, user_key + 序列号 + 类型, 真正目标键
                                            &state->saver, 存放查找结果的状态机和输出
                                            SaveValue); 回调函数，当在 SST 中找到一条可能匹配的 key 时调用，由它判断是否真正命中。
                                            
...
*/
Status TableCache::Get(const ReadOptions& options, uint64_t file_number,
                       uint64_t file_size, const Slice& k, void* arg,
                       void (*handle_result)(void*, const Slice&,
                                             const Slice&)) {
  // LRU Cache 暴露给外部的是 Handle指针，指向缓存节点的指针, 只有通过handle才能访问缓存中的实际数据
  Cache::Handle* handle = nullptr;
  // 先在缓存里查找有没有加载好的.ldb文件handle 如果没有则通过f->number打开这个.ldb文件生成Table类对象并插入缓存
  // 多线程使用cache的时候要上锁, 防止同一个文件被同时访问, 使缓存/引用次数错乱 由FindTable()内部实现
  // FindTable()缓存命中或者去磁盘根据SST的id查询, 将SST解析为Table对象获得句柄handle, 指向SST
  Status s = FindTable(file_number, file_size, &handle);
  if (s.ok()) {
    Table* t = reinterpret_cast<TableAndFile*>(cache_->Value(handle))->table;
    // 由table对象执行InternalGet做SST内部查询
    s = t->InternalGet(options, k, arg, handle_result);// 查询的时候 k=ikey, arg=Saver对象, handle_result=SaveValue函数做key的最终对比
    // Release是将引用计数-1, 但跟缓存容量不足的时候淘汰实现LRU缓存, Release内部上锁
    cache_->Release(handle);
  }
  return s;
}

void TableCache::Evict(uint64_t file_number) {
  char buf[sizeof(file_number)];
  EncodeFixed64(buf, file_number);
  cache_->Erase(Slice(buf, sizeof(buf)));
}

}  // namespace leveldb
