#ifndef BM_CACHE_SYSTEM_LRU_K_CACHE_H
#define BM_CACHE_SYSTEM_LRU_K_CACHE_H

#include "../CachePolicy.h"
#include "LruCache.h"
#include <unordered_map>
#include <memory>
#include <mutex>

namespace BMCacheSystem
{
    /**
     * @brief LRU-K 实现 (基本功版)
     */
    template <typename Key, typename Value>
    class LruKCache : public CachePolicy<Key, Value>
    {
    private:
        struct HistoryNode
        {
            Key key;
            int count;
            std::shared_ptr<HistoryNode> next;

            HistoryNode(Key k) : key(k), count(1) {}
        };
        using HistoryPtr = std::shared_ptr<HistoryNode>;

    private:
        int k_;
        size_t history_capacity_;

        std::shared_ptr<LruCache<Key, Value>> hot_cache_;

        HistoryPtr history_head_;
        HistoryPtr history_tail_;
        std::unordered_map<Key, HistoryPtr> history_map_;

        std::mutex mutex_;

    private:
        // 加入历史 FIFO 队列（尾插法）
        void addToHistory(Key key)
        {
            HistoryPtr node = std::make_shared<HistoryNode>(key);

            if (!history_head_)
            {
                history_head_ = node;
                history_tail_ = node;
            }
            else
            {
                history_tail_->next = node;
                history_tail_ = node;
            }
            history_map_[key] = node;
        }

        // 淘汰最早的历史记录（头删法）
        void evictHistory()
        {
            if (!history_head_)
                return;

            // 检查 Map 中是否存在该 Key (可能已经被懒删除/晋升移除了)
            auto it = history_map_.find(history_head_->key);
            if (it != history_map_.end())
            {
                // 只有当 Map 指向的确实是当前头节点时才删除 (双重确认)
                if (it->second == history_head_)
                {
                    history_map_.erase(it);
                }
            }

            // 链表头指针后移
            history_head_ = history_head_->next;
            if (!history_head_)
            {
                history_tail_.reset();
            }
        }

    public:
        LruKCache(size_t capacity, int k, size_t history_capacity)
            : k_(k), history_capacity_(history_capacity)
        {
            hot_cache_ = std::make_shared<LruCache<Key, Value>>(capacity);
            history_map_.reserve(history_capacity);
        }

        ~LruKCache() override
        {
            // 防止递归析构爆栈
            while (history_head_)
            {
                history_head_ = history_head_->next;
            }
        }

        void put(Key key, Value value) override
        {
            // 1. 尝试更新热缓存 (无锁优化)
            Value temp_val;
            if (hot_cache_->get(key, temp_val))
            {
                hot_cache_->put(key, value);
                return;
            }

            std::unique_lock<std::mutex> lock(mutex_);

            // 2. 检查历史队列
            auto it = history_map_.find(key);

            // --- 修正点开始 ---

            // Case A: 已经在历史队列中 (Found)
            if (it != history_map_.end())
            {
                // 增加计数
                it->second->count++;

                // 检查是否可以晋升
                if (it->second->count >= k_)
                {
                    // 晋升逻辑：
                    // A. 从历史 Map 中移除索引 (Lazy Delete)
                    history_map_.erase(it);

                    // B. 解锁，调用热缓存的 put
                    lock.unlock();
                    hot_cache_->put(key, value);
                }
            }
            // Case B: 第一次访问 (Not Found)
            else
            {
                // 如果满了，先淘汰最早进来的
                if (history_map_.size() >= history_capacity_)
                {
                    evictHistory();
                }
                // 加入新的记录
                addToHistory(key);
            }
            // --- 修正点结束 ---
        }

        bool get(Key key, Value &value) override
        {
            // 查热缓存
            if (hot_cache_->get(key, value))
            {
                return true;
            }

            // 查历史记录
            std::lock_guard<std::mutex> lock(mutex_);
            auto it = history_map_.find(key);

            if (it != history_map_.end())
            {
                it->second->count++;
                // get 不触发晋升，只增加热度
            }

            return false;
        }

        Value get(Key key) override
        {
            Value v{};
            get(key, v);
            return v;
        }

        void purge() override
        {
            hot_cache_->purge();
            std::lock_guard<std::mutex> lock(mutex_);
            history_map_.clear();
            history_head_.reset();
            history_tail_.reset();
        }
    };
} // namespace BMCacheSystem

#endif

// #ifndef BM_CACHE_SYSTEM_LRU_K_CACHE_STL_H
// #define BM_CACHE_SYSTEM_LRU_K_CACHE_STL_H

// #include "../CachePolicy.h"
// #include "LruCache.h"
// #include <unordered_map>
// #include <deque>
// #include <memory>
// #include <mutex>

// namespace BMCacheSystem
// {
//     template <typename Key, typename Value>
//     class LruKCache : public CachePolicy<Key, Value>
//     {
//     private:
//         int k_;
//         size_t history_capacity_;

//         // 热数据
//         std::shared_ptr<LruCache<Key, Value>> hot_cache_;

//         // 历史记录部分
//         std::unordered_map<Key, int> history_counts_;
//         std::deque<Key> history_fifo_;
//         std::mutex mutex_;

//     public:
//         // k: 晋升阈值 （默认2，k = 2 时效果最好)
//         // capacity: 热缓存容量
//         // history_capacity: 历史记录容量 (通常比热缓存大)
//         // History List：记录访问次数不足 K 次的数据（通常只存 Key，不存 Value，或者存 Value 但容量很小）
//         // 缓存队列 (Cache List)：记录访问次数达到 K 次及以上的数据（热数据，由标准的 LRU 管理）。

//         LruKCache(int k, size_t capacity, size_t history_capacity)
//             : k_(k), history_capacity_(history_capacity)
//         {
//             hot_cache_ = std::make_shared<LruCache<Key, Value>>(capacity);
//         }

//         void put(Key key, Value value) override
//         {
//             // 1. 先尝试更新热缓存 (无锁操作优化)
//             // 如果已经在热缓存中，说明已经是热点数据，直接更新即可
//             Value temp_val;
//             if (hot_cache_->get(key, temp_val))
//             {
//                 hot_cache_->put(key, value);
//                 return;
//             }

//             // 2. 操作历史记录 (加锁)
//             std::lock_guard<std::mutex> lock(mutex_);

//             // Double Check: 再次检查热缓存，防止在获取锁的瞬间被其他线程晋升了
//             // 虽然在这个简单场景下几率很小，但在高并发下是严谨的写法
//             if (hot_cache_->get(key, temp_val))
//             {
//                 hot_cache_->put(key, value);
//                 return;
//             }

//             auto it = history_counts_.find(key);

//             // Case A: Key 已经在历史队列中 (it != end)
//             if (it != history_counts_.end())
//             {
//                 // 访问次数 +1
//                 int count = ++(it->second);

//                 // 判断是否达到 K 次
//                 if (count >= k_)
//                 {
//                     // --- 晋升逻辑 ---

//                     // 1. 从历史 Map 中移除
//                     history_counts_.erase(it);

//                     // 2. 关于 history_fifo_ 的处理：
//                     // 我们采用“懒删除”策略。不去遍历 deque 删除这个 Key（太慢 O(N)）。
//                     // 让它留在 deque 里，等它自然排到队头时，
//                     // 淘汰逻辑会发现它不在 Map 里，直接丢弃。

//                     // 3. 放入热缓存
//                     hot_cache_->put(key, value);
//                 }
//                 // 如果还没到 K 次，什么都不用做，计数器已经加过了
//             }
//             // Case B: Key 不在历史队列中 (第一次访问)
//             else
//             {
//                 // --- 淘汰逻辑 ---
//                 // 只有在历史队列已满，且需要插入新元素时才执行
//                 // 使用 while 循环处理“懒删除”留下的 Ghost Key (已晋升但还在 FIFO 里的 Key)
//                 while (history_counts_.size() >= history_capacity_)
//                 {
//                     if (history_fifo_.empty())
//                         break; // 防御性保护

//                     Key evict_key = history_fifo_.front();
//                     history_fifo_.pop_front();

//                     // 检查这个 Key 是否真的还在历史 Map 中
//                     auto target = history_counts_.find(evict_key);
//                     if (target != history_counts_.end())
//                     {
//                         // 是真的历史记录 -> 删掉它，腾出了空间，循环结束
//                         history_counts_.erase(target);
//                     }
//                     // 否则：这是一个 Ghost Key (之前已经晋升了)，仅仅把它从 FIFO 丢弃，
//                     // 并没有腾出 Map 的空间，所以循环继续，直到找到一个真正的牺牲品
//                 }

//                 // --- 新增逻辑 ---
//                 history_counts_[key] = 1;
//                 history_fifo_.push_back(key);
//             }
//         }

//         bool get(Key key, Value &value) override
//         {
//             // 先查热缓存
//             if (hot_cache_->get(key, value))
//             {
//                 return true;
//             }

//             // 查历史记录
//             std::lock_guard<std::mutex> lock(mutex_);
//             auto it = history_counts_.find(key);
//             if (it != history_counts_.end())
//             {
//                 it->second++;
//                 // 在 LRU-K 中，未晋升的数据通常视为"Cache Miss"
//                 // 因为历史队列通常不存 Value (为了省内存)
//                 // 用户需要重新 put 才能触发晋升逻辑
//             }
//             return false;
//         }

//         Value get(Key key) override
//         {
//             Value v{};
//             get(key, v);
//             return v;
//         }

//         void purge() override
//         {
//             hot_cache_->purge();
//             std::lock_guard<std::mutex> lock(mutex_);
//             history_counts_.clear();
//             history_fifo_.clear();
//         }
//     };

// } // namespace BMCacheSystem

// #endif
