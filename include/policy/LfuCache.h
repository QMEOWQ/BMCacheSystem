#ifndef BM_CACHE_SYSTEM_LFU_CACHE_H
#define BM_CACHE_SYSTEM_LFU_CACHE_H

#include "../CachePolicy.h"
#include <unordered_map>
#include <memory>
#include <mutex>
#include <limits>
#include <utility>

namespace BMCacheSystem
{
    /**
     * @brief LFU (Least Frequently Used) 缓存实现 - 硬核手写链表版 (Active)
     * 特性：
     * 1. O(1) 的 put/get 操作
     * 2. 手动管理双向链表和频次桶
     * 3. 包含最大平均访问次数老化机制
     */
    template <typename Key, typename Value>
    class LfuCache : public CachePolicy<Key, Value>
    {
    private:
        // ==========================================
        // 1. 私有类型定义
        // ==========================================
        struct Node
        {
            Key key;
            Value value;
            int freq; // 访问频次

            std::shared_ptr<Node> next;
            std::weak_ptr<Node> prev; // weak_ptr 用于避免循环引用

            Node(Key k, Value v) : key(k), value(v), freq(1) {}
        };
        using NodePtr = std::shared_ptr<Node>;

        // --- 频次链表 (内部类) ---
        class FrequencyList
        {
        private:
            NodePtr head_;
            NodePtr tail_;

        public:
            FrequencyList()
            {
                head_ = std::make_shared<Node>(Key(), Value());
                tail_ = std::make_shared<Node>(Key(), Value());
                head_->next = tail_;
                tail_->prev = head_;
            }

            bool isEmpty() const
            {
                return head_->next == tail_;
            }

            // 添加节点到链表头部
            void addNode(NodePtr node)
            {
                if (!node)
                    return;
                node->prev = head_;
                node->next = head_->next;
                head_->next->prev = node;
                head_->next = node;
            }

            // 从链表中删除节点
            void removeNode(NodePtr node)
            {
                if (!node)
                    return;
                // 获取有效的 shared_ptr
                auto prev_node = node->prev.lock();

                // 鲁棒性检查
                if (prev_node)
                {
                    prev_node->next = node->next;
                }
                if (node->next)
                {
                    node->next->prev = prev_node;
                }
            }

            // 获取要淘汰的节点 (链表尾部)
            NodePtr getLastNode()
            {
                if (isEmpty())
                    return nullptr;
                return tail_->prev.lock();
            }
        };

        // ==========================================
        // 2. 私有成员变量
        // ==========================================
        size_t capacity_;
        int max_average_num_;
        int min_freq_;
        long long cur_total_access_;

        std::mutex mutex_;
        std::unordered_map<Key, NodePtr> key_map_;
        std::unordered_map<int, FrequencyList> freq_map_;

        // ==========================================
        // 3. 私有辅助函数
        // ==========================================

        void updateFreq(NodePtr node)
        {
            int old_freq = node->freq;

            // 1. 从旧频次链表移除
            freq_map_[old_freq].removeNode(node);

            // 2. 维护 min_freq
            if (freq_map_[old_freq].isEmpty())
            {
                freq_map_.erase(old_freq);
                if (min_freq_ == old_freq)
                {
                    min_freq_++;
                }
            }

            // 3. 频次+1，加入新链表
            node->freq++;
            freq_map_[node->freq].addNode(node);

            // 4. 更新统计
            cur_total_access_++;
            checkAging();
        }

        void evictMinFreq()
        {
            // 找到最小频次的链表
            auto &list = freq_map_[min_freq_];
            NodePtr to_remove = list.getLastNode();

            if (to_remove)
            {
                list.removeNode(to_remove);
                key_map_.erase(to_remove->key);
                cur_total_access_ -= to_remove->freq;
            }
        }

        void checkAging()
        {
            if (key_map_.empty())
                return;
            double avg = static_cast<double>(cur_total_access_) / key_map_.size();
            if (avg > max_average_num_)
            {
                handleAging();
            }
        }

        void handleAging()
        {
            cur_total_access_ = 0;
            int new_min_freq = std::numeric_limits<int>::max();

            // 遍历所有节点
            for (auto &pair : key_map_)
            {
                NodePtr node = pair.second;

                // 从旧链表移除
                freq_map_[node->freq].removeNode(node);

                // 频次减半
                node->freq /= 2;
                if (node->freq < 1)
                    node->freq = 1;

                // 加入新链表
                freq_map_[node->freq].addNode(node);

                // 更新统计
                cur_total_access_ += node->freq;
                if (node->freq < new_min_freq)
                {
                    new_min_freq = node->freq;
                }
            }

            min_freq_ = new_min_freq;

            // 清理空的频次链表，防止 Map 无限膨胀
            for (auto it = freq_map_.begin(); it != freq_map_.end();)
            {
                if (it->second.isEmpty())
                {
                    it = freq_map_.erase(it);
                }
                else
                {
                    ++it;
                }
            }
        }

    public:
        // ==========================================
        // 4. 公有接口
        // ==========================================

        LfuCache(size_t capacity, int max_average_num = 10)
            : capacity_(capacity), max_average_num_(max_average_num), min_freq_(1), cur_total_access_(0)
        {
            key_map_.reserve(capacity);
        }

        // 必须显式 override 以避免抽象类错误

        void put(Key key, Value value) override
        {
            if (capacity_ == 0)
                return;

            std::lock_guard<std::mutex> lock(mutex_);

            auto it = key_map_.find(key);
            if (it != key_map_.end())
            {
                // 已存在：更新值，增加频次 (使用 move)
                it->second->value = std::move(value);
                updateFreq(it->second);
                return;
            }

            // 不存在：检查容量
            if (key_map_.size() >= capacity_)
            {
                evictMinFreq();
            }

            // 插入新节点 (使用 move)
            NodePtr node = std::make_shared<Node>(key, std::move(value));
            key_map_[key] = node;

            // 新节点频次为 1
            freq_map_[1].addNode(node);
            min_freq_ = 1;

            cur_total_access_++;
            checkAging();
        }

        bool get(Key key, Value &value) override
        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto it = key_map_.find(key);
            if (it == key_map_.end())
            {
                return false;
            }

            value = it->second->value;
            updateFreq(it->second);
            return true;
        }

        Value get(Key key) override
        {
            Value v{};
            get(key, v);
            return v;
        }

        void purge() override
        {
            std::lock_guard<std::mutex> lock(mutex_);
            key_map_.clear();
            freq_map_.clear();
            cur_total_access_ = 0;
            min_freq_ = 1;
        }
    };
}

// =========================================================
// 版本二：STL 容器版 
// =========================================================
/*
#include <list>

namespace BMCacheSystem
{
    template <typename Key, typename Value>
    class LfuCacheStl : public CachePolicy<Key, Value>
    {
    private:
        struct Node
        {
            Key key;
            Value value;
            int freq;
            Node(Key k, Value v) : key(k), value(v), freq(1) {}
        };
        using NodePtr = std::shared_ptr<Node>;
        using FrequencyList = std::list<NodePtr>;

        struct KeyEntry
        {
            NodePtr node;
            typename FrequencyList::iterator list_iter;
        };

        size_t capacity_;
        int max_average_num_;
        int min_freq_;
        long long cur_total_access_;

        std::mutex mutex_;
        std::unordered_map<Key, KeyEntry> key_map_;
        std::unordered_map<int, FrequencyList> freq_map_;

        void updateFreq(KeyEntry &entry)
        {
            int old_freq = entry.node->freq;
            freq_map_[old_freq].erase(entry.list_iter);
            if (freq_map_[old_freq].empty())
            {
                freq_map_.erase(old_freq);
                if (min_freq_ == old_freq)
                    min_freq_++;
            }

            entry.node->freq++;
            int new_freq = entry.node->freq;

            freq_map_[new_freq].push_front(entry.node);
            entry.list_iter = freq_map_[new_freq].begin();

            cur_total_access_++;
            checkAging();
        }

        void evictMinFreq()
        {
            auto &list = freq_map_[min_freq_];
            if (list.empty()) return;

            NodePtr to_remove = list.back();
            list.pop_back();

            key_map_.erase(to_remove->key);
            cur_total_access_ -= to_remove->freq;

            if (list.empty())
            {
                freq_map_.erase(min_freq_);
            }
        }

        void checkAging()
        {
            if (key_map_.empty()) return;
            if ((double)cur_total_access_ / key_map_.size() > max_average_num_)
            {
                handleAging();
            }
        }

        void handleAging()
        {
            cur_total_access_ = 0;
            min_freq_ = std::numeric_limits<int>::max();
            std::unordered_map<int, FrequencyList> new_freq_map;

            for (auto &pair : key_map_)
            {
                auto &entry = pair.second;
                entry.node->freq /= 2;
                if (entry.node->freq < 1) entry.node->freq = 1;

                new_freq_map[entry.node->freq].push_front(entry.node);
                entry.list_iter = new_freq_map[entry.node->freq].begin();

                cur_total_access_ += entry.node->freq;
                if (entry.node->freq < min_freq_) min_freq_ = entry.node->freq;
            }
            freq_map_ = std::move(new_freq_map);
        }

    public:
        LfuCacheStl(size_t capacity, int max_average_num = 10)
            : capacity_(capacity), max_average_num_(max_average_num), min_freq_(1), cur_total_access_(0) {}

        void put(Key key, Value value) override
        {
            if (capacity_ == 0) return;
            std::lock_guard<std::mutex> lock(mutex_);

            auto it = key_map_.find(key);
            if (it != key_map_.end())
            {
                it->second.node->value = value;
                updateFreq(it->second);
                return;
            }

            if (key_map_.size() >= capacity_) evictMinFreq();

            NodePtr node = std::make_shared<Node>(key, value);
            freq_map_[1].push_front(node);
            key_map_[key] = {node, freq_map_[1].begin()};

            min_freq_ = 1;
            cur_total_access_++;
            checkAging();
        }

        bool get(Key key, Value &value) override
        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto it = key_map_.find(key);
            if (it == key_map_.end()) return false;

            value = it->second.node->value;
            updateFreq(it->second);
            return true;
        }

        Value get(Key key) override
        {
            Value v{}; get(key, v); return v;
        }

        void purge() override
        {
            std::lock_guard<std::mutex> lock(mutex_);
            key_map_.clear();
            freq_map_.clear();
            cur_total_access_ = 0;
            min_freq_ = 1;
        }
    };
}
*/

#endif