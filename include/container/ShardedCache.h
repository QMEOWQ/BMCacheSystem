#ifndef BM_CACHE_SYSTEM_SHARDED_CACHE_H
#define BM_CACHE_SYSTEM_SHARDED_CACHE_H

#include "../CachePolicy.h"
#include <vector>
#include <memory>
#include <functional> // std::hash
#include <mutex>
#include <thread>
#include <utility> // std::forward

namespace BMCacheSystem
{
    /**
     * @brief 通用分片缓存容器 (Decorator / Composite Pattern)
     *
     * @tparam Key 键类型
     * @tparam Value 值类型
     * @tparam PolicyType 具体策略类 (如 LruCache, LruKCache)
     */
    template <typename Key, typename Value, template <typename, typename> class PolicyType>
    class ShardedCache
    {
    private:
        int num_shards_;
        // 使用 shared_ptr 管理分片，支持多态和智能指针特性
        std::vector<std::shared_ptr<PolicyType<Key, Value>>> shards_;

    private:
        // 哈希路由算法
        int getShardIndex(const Key &key)
        {
            // 使用标准库哈希函数
            return std::hash<Key>{}(key) % num_shards_;
        }

    public:
        /**
         * @brief 构造函数
         * @param capacity 总容量
         * @param num_shards 分片数量 (-1 则自动检测 CPU 核心数)
         * @param args 透传给具体策略类的其他参数 (如 LRU-K 的 k 值)
         */
        template <typename... Args>
        ShardedCache(size_t capacity, int num_shards, Args &&...args)
        {
            if (num_shards <= 0)
            {
                // 自动获取硬件并发数，默认为 4
                int cores = std::thread::hardware_concurrency();
                num_shards_ = (cores > 0) ? cores : 4;
            }
            else
            {
                num_shards_ = num_shards;
            }

            shards_.reserve(num_shards_);

            // 计算每个分片的容量 (向上取整)
            // 公式: (total + n - 1) / n
            size_t per_shard_capacity = (capacity + num_shards_ - 1) / num_shards_;

            // 初始化分片
            for (int i = 0; i < num_shards_; ++i)
            {
                shards_.emplace_back(std::make_shared<PolicyType<Key, Value>>(
                    per_shard_capacity,
                    args...));
            }
        }

        // 写入：计算 Hash -> 定位分片 -> 调用分片的 put
        void put(Key key, Value value)
        {
            int idx = getShardIndex(key);
            shards_[idx]->put(key, value);
        }

        // 读取：计算 Hash -> 定位分片 -> 调用分片的 get
        bool get(Key key, Value &value)
        {
            int idx = getShardIndex(key);
            return shards_[idx]->get(key, value);
        }

        // 简易读取接口
        Value get(Key key)
        {
            Value v{}; // 使用默认构造初始化，替代危险的 memset
            get(key, v);
            return v;
        }

        // 清理所有分片
        void purge()
        {
            for (auto &shard : shards_)
            {
                shard->purge();
            }
        }
    };
} // namespace BMCacheSystem

#endif