#ifndef BM_CACHE_SYSTEM_ARC_CACHE_H
#define BM_CACHE_SYSTEM_ARC_CACHE_H

#include "../CachePolicy.h"
#include <list>
#include <unordered_map>
#include <mutex>
#include <memory>
#include <algorithm>
#include <utility>

namespace BMCacheSystem
{
    /**
     * @brief ARC (Adaptive Replacement Cache) 实现
     */
    template <typename Key, typename Value>
    class ArcCache : public CachePolicy<Key, Value>
    {
    private:
        enum class Location
        {
            InT1,
            InT2,
            InB1,
            InB2
        };

        struct Node
        {
            Key key;
            Value value;
            Node(const Key &k, const Value &v) : key(k), value(v) {}
            Node(const Key &k, Value &&v) : key(k), value(std::move(v)) {}
        };

        using ListType = std::list<Node>;
        using ListIter = typename ListType::iterator;

        struct MapEntry
        {
            ListIter iter;
            Location loc;
        };

    private:
        size_t c_;
        double p_;

        ListType t1_, b1_;
        ListType t2_, b2_;

        std::unordered_map<Key, MapEntry> map_;
        std::mutex mutex_;

    public:
        explicit ArcCache(size_t capacity)
            : c_(capacity), p_(0)
        {
            if (c_ == 0)
                c_ = 1;
            map_.reserve(capacity * 2); // T1+T2+B1+B2 可能同时存在
        }

        void put(Key key, Value value) override
        {
            if (c_ == 0)
                return;
            std::lock_guard<std::mutex> lock(mutex_);

            auto it = map_.find(key);

            if (it == map_.end())
            {
                // Case 1: 新增
                handleMiss(key, std::move(value));
            }
            else
            {
                // Case 2: 已存在
                Location loc = it->second.loc;
                ListIter node_iter = it->second.iter;

                if (loc == Location::InT1 || loc == Location::InT2)
                {
                    // 命中真实缓存 -> 更新值 -> 移到 T2 (使用 move)
                    node_iter->value = std::move(value);
                    moveNodeToT2(node_iter, it->second);
                }
                else if (loc == Location::InB1)
                {
                    // 命中 B1 -> 扩大 T1 -> 移到 T2
                    double delta = (b1_.size() >= b2_.size()) ? 1.0 : (double)b2_.size() / b1_.size();
                    p_ = std::min((double)c_, p_ + delta);

                    performReplace(key, false); // in_b2 = false

                    // 复活 (使用 move)
                    node_iter->value = std::move(value);
                    moveNodeToT2(node_iter, it->second);
                }
                else if (loc == Location::InB2)
                {
                    // 命中 B2 -> 扩大 T2 -> 移到 T2
                    double delta = (b2_.size() >= b1_.size()) ? 1.0 : (double)b1_.size() / b2_.size();
                    p_ = std::max(0.0, p_ - delta);

                    performReplace(key, true); // in_b2 = true

                    // 复活 (使用 move)
                    node_iter->value = std::move(value);
                    moveNodeToT2(node_iter, it->second);
                }
            }
        }

        bool get(Key key, Value &value) override
        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto it = map_.find(key);
            if (it == map_.end())
                return false;

            Location loc = it->second.loc;

            if (loc == Location::InT1 || loc == Location::InT2)
            {
                value = it->second.iter->value;
                moveNodeToT2(it->second.iter, it->second);
                return true;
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
            std::lock_guard<std::mutex> lock(mutex_);
            t1_.clear();
            b1_.clear();
            t2_.clear();
            b2_.clear();
            map_.clear();
            p_ = 0;
        }

    private:
        // --- 核心辅助函数 ---

        // [新增] 根据位置获取对应的链表引用
        ListType &getList(Location loc)
        {
            switch (loc)
            {
            case Location::InT1:
                return t1_;
            case Location::InT2:
                return t2_;
            case Location::InB1:
                return b1_;
            case Location::InB2:
                return b2_;
            }
            return t1_; // Should not reach here
        }

        // [修复] 正确使用 splice，指定源链表
        void moveNodeToT2(ListIter iter, MapEntry &entry)
        {
            // 1. 获取节点当前所在的链表
            ListType &sourceList = getList(entry.loc);

            // 2. 从源链表 splice 到 t2_
            // 注意：即使 sourceList 就是 t2_，std::list 也允许 splice 到自身
            t2_.splice(t2_.begin(), sourceList, iter);

            // 3. 更新元数据
            entry.loc = Location::InT2;
            entry.iter = t2_.begin();
        }

        void handleMiss(const Key &key, Value &&value)
        {
            size_t l1_size = t1_.size() + b1_.size();
            size_t l2_size = t2_.size() + b2_.size();

            if (l1_size == c_)
            {
                if (t1_.size() < c_)
                {
                    removeLRU(b1_);
                    performReplace(key, false);
                }
                else
                {
                    removeLRU(t1_);
                }
            }
            else if (l1_size < c_ && (l1_size + l2_size) >= c_)
            {
                if ((l1_size + l2_size) == 2 * c_)
                {
                    removeLRU(b2_);
                }
                performReplace(key, false);
            }

            t1_.emplace_front(key, std::move(value));
            map_[key] = {t1_.begin(), Location::InT1};
        }

        void performReplace(const Key &key, bool in_b2)
        {
            if (!t1_.empty() && (t1_.size() > p_ || (in_b2 && t1_.size() == (size_t)p_)))
            {
                moveT1LRUtoB1();
            }
            else
            {
                moveT2LRUtoB2();
            }
        }

        void moveT1LRUtoB1()
        {
            if (t1_.empty())
                return;
            ListIter lru = std::prev(t1_.end());
            lru->value = Value{};
            b1_.splice(b1_.begin(), t1_, lru);
            map_[lru->key].loc = Location::InB1;
        }

        void moveT2LRUtoB2()
        {
            if (t2_.empty())
                return;
            ListIter lru = std::prev(t2_.end());
            lru->value = Value{};
            b2_.splice(b2_.begin(), t2_, lru);
            map_[lru->key].loc = Location::InB2;
        }

        void removeLRU(ListType &list)
        {
            if (list.empty())
                return;
            ListIter lru = std::prev(list.end());
            map_.erase(lru->key);
            list.pop_back();
        }
    };
}

#endif // BM_CACHE_SYSTEM_ARC_CACHE_H