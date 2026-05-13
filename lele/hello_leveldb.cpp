#include <iostream>
#include <cassert>
#include "../include/leveldb/db.h"

int main() {
    leveldb::DB* db;
    leveldb::Options options;
    options.create_if_missing = true;

    // 1. 打开数据库
    leveldb::Status status = leveldb::DB::Open(options, "../test", &db);
    if (!status.ok()) {
        std::cerr << "无法打开数据库: " << status.ToString() << std::endl;
        return 1;
    }
    std::cout << "✅ 数据库已打开" << std::endl;

    // 2. 写入数据
    std::string key = "name";
    std::string value = "LevelDB_Learner";
    status = db->Put(leveldb::WriteOptions(), key, value);
    if (status.ok()) std::cout << "✅ 写入成功" << std::endl;

    // 3. 读取数据
    std::string get_value;
    status = db->Get(leveldb::ReadOptions(), key, &get_value);
    if (status.ok()) {
        std::cout << "✅ 读取结果: " << get_value << std::endl;
    }

    // 4. 关闭数据库
    delete db; // 必须手动释放，否则会造成内存泄漏
    return 0;
}