#ifndef BM_CACHE_SYSTEM_LRU_CACHE_H
#define BM_CACHE_SYSTEM_LRU_CACHE_H

#include "../CachePolicy.h"
#include <unordered_map>
#include <memory>
#include <mutex>
#include <utility>

namespace BMCacheSystem
{
    /**
     * @brief 较少借助 stl 的 LRU 实现
     * 特点：手动实现双向链表 + 智能指针管理 + 哨兵节点设计
     */
    template <typename Key, typename Value>
    class LruCache : public CachePolicy<Key, Value>
    {
    private:
        // 定义节点结构（内部类，对外隐藏）
        struct Node
        {
            Key key;
            Value value;

            // 使用 shared_ptr 指向下一个节点（强引用）
            std::shared_ptr<Node> next;
            // 使用 weak_ptr 指向上一个节点（弱引用）
            std::weak_ptr<Node> prev;

            Node() = default;
            Node(Key k, Value v) : key(k), value(v) {}
        };

        using NodePtr = std::shared_ptr<Node>;

    private:
        size_t capacity_;
        std::unordered_map<Key, NodePtr> node_map_;

        // 哨兵节点，指向头尾节点
        NodePtr dummy_head_;
        NodePtr dummy_tail_;

        std::mutex mutex_;

    private:
        // 初始化哨兵节点
        void initializeList()
        {
            dummy_head_ = std::make_shared<Node>();
            dummy_tail_ = std::make_shared<Node>();

            dummy_head_->next = dummy_tail_;
            dummy_tail_->prev = dummy_head_;
        }

        // 将现有节点移动到头部
        void moveToHead(NodePtr node)
        {
            detachNode(node);   // 从当前位置断开
            attachToHead(node); // 插入到头部
        }

        // 从链表中摘除一个节点（只断开指针）
        void detachNode(NodePtr node)
        {
            // prev -> node -> next
            // 变成
            // prev -> next
            if (auto prev_ptr = node->prev.lock()) // // 获取 prev 的 shared_ptr
            {
                prev_ptr->next = node->next;
            }

            if (node->next)
            {
                node->next->prev = node->prev;
            }

            // 清理 node 自身的指针，防止残留
            // 这里不需要 reset node，因为外面可能还持有着它
        }

        void attachToHead(NodePtr node)
        {
            // node 插入到 dummy_head 和 dummy_head->next 之间
            node->prev = dummy_head_;
            node->next = dummy_head_->next;

            dummy_head_->next->prev = node;
            dummy_head_->next = node;
        }

        // 淘汰最久未使用的节点 （dummy_tail_ 之前的节点）
        void removeLeastRecent()
        {
            if (node_map_.empty())
                return;

            // 找到最久未使用的节点
            NodePtr tail_node = dummy_tail_->prev.lock();
            if (!tail_node || tail_node == dummy_head_)
                return;

            detachNode(tail_node);
            node_map_.erase(tail_node->key);
        }

    public:
        explicit LruCache(size_t capacity) : capacity_(capacity)
        {
            initializeList();
            node_map_.reserve(capacity);
        }

        ~LruCache() override
        {
            // 析构时断开引用链，虽然智能指针会自动处理，但对于长链表，显式断开更安全
            node_map_.clear();
            dummy_head_->next = nullptr;
            dummy_tail_->prev.reset();
        }

        void put(Key key, Value value) override
        {
            if (capacity_ == 0)
                return;

            std::lock_guard<std::mutex> lock(mutex_);

            auto it = node_map_.find(key);
            // 如果 Key 已经存在
            if (it != node_map_.end())
            {
                // 更新 Value (使用 move 避免拷贝)
                it->second->value = std::move(value);
                // 移动到最新位置（头部）
                moveToHead(it->second);
                return;
            }

            // 如果 Key 不存在
            // 如果已满，先删除尾节点 （最久未使用）
            if (node_map_.size() == capacity_)
            {
                removeLeastRecent();
            }

            // 创建节点并插入到头部 (使用 move)
            NodePtr node = std::make_shared<Node>(key, std::move(value));
            attachToHead(node);
            node_map_[key] = node;
        }

        bool get(Key key, Value &value) override
        {
            std::lock_guard<std::mutex> lock(mutex_);

            auto it = node_map_.find(key);
            if (it != node_map_.end())
            {
                moveToHead(it->second);
                value = it->second->value;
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

            node_map_.clear();
            dummy_head_->next = dummy_tail_;
            dummy_tail_->prev = dummy_head_;
        }

        size_t size() const
        {
            return node_map_.size();
        }
    };
} // namespace BMCacheSystem

#endif // BM_CACHE_SYSTEM_LRU_CACHE_H

// #ifndef BM_CACHE_SYSTEM_LRU_CACHE_H
// #define BM_CACHE_SYSTEM_LRU_CACHE_H

// #include "../CachePolicy.h"
// #include <list>
// #include <unordered_map>
// #include <mutex>
// #include <stdexcept>

// namespace BMCacheSystem
// {
//     template <typename Key, typename Value>

//     class LruCache : public CachePolicy<Key, Value>
//     {
//     public:
//         // 定义内部存储结构：链表中存 Key-Value 对
//         using Node = std::pair<Key, Value>;
//         using ListIter = typename std::list<std::pair<Key, Value>>::iterator;

//         explicit LruCache(size_t capacity) : capacity_(capacity) {}

//         ~LruCache() override = default;

//         // 添加或更新缓存
//         void put(Key key, Value value) override
//         {
//             if (capacity_ == 0)
//                 return;

//             std::lock_guard<std::mutex> lock(mutex_);

//             auto it = map_.find(key);
//             if (it != map_.end())
//             {
//                 // 如果已经存在，更新值，并移动到最新位置
//                 updateExistingNode(it, value);
//                 return;
//             }

//             // 如果不存在，插入新节点
//             addNewNode(key, value);
//         }

//         // 获取缓存
//         bool get(Key key, Value &value) override
//         {
//             std::lock_guard<std::mutex> lock(mutex_);

//             auto it = map_.find(key);
//             if (it == map_.end())
//             {
//                 return false;
//             }

//             // 缓存命中：将节点移到链表头部（表示最近使用）
//             // list::splice 是 O(1) 操作，且不会使迭代器失效
//             cache_list_.splice(cache_list_.begin(), cache_list_, it->second);

//             value = it->second->second;
//             return true;
//         }

//         Value get(Key key) override
//         {
//             Value v{};
//             get(key, v);
//             return v;
//         }

//         // 删除指定 Key
//         void remove(Key key)
//         {
//             std::lock_guard<std::mutex> lock(mutex_);

//             auto it = map_.find(key);
//             if (it != map_.end())
//             {
//                 cache_list_.erase(it->second);
//                 map_erase(it);
//             }
//         }

//         // 清空缓存
//         void purge() override
//         {
//             std::lock_guard<std::mutex> lock(mutex_);

//             map_.clear();
//             cache_list_.clear();
//         }

//     private:
//         // 更新已存在的节点
//         void updateExistingNode(typename std::unordered_map<Key, ListIter>::iterator it, const Value &value)
//         {
//             // 更新 Value
//             it->second->second = value;
//             // 移动到最新位置（头部）
//             cache_list_.splice(cache_list_.begin(), cache_list_, it->second);
//         }

//         // 添加新节点
//         void addNewNode(const Key &key, const Value &value)
//         {
//             // 如果已满，先删除尾节点 （最久未使用）
//             if (cache_list_.size() == capacity_)
//             {
//                 evictLeastRecent();
//             }

//             // 插入到头部
//             cache_list_.emplace_front(key, value);
//             // 哈希表插入
//             map_[key] = cache_list_.begin();
//         }

//         void evictLeastRecent()
//         {
//             // 尾节点 （最久未使用）
//             auto last_it = cache_list_.end();
//             last_it--;

//             // 从哈希表中删除
//             map_.erase(last_it->first);
//             // 从链表中删除
//             cache_list_.pop_back();
//         }

//     private:
//         size_t capacity_;

//         // std::list 代替了手写的 LruNode 双向链表
//         std::list<std::pair<Key, Value>> cache_list_;

//         // 哈希表：Key -> List迭代器 (代替了 Key -> NodePtr)
//         std::unordered_map<Key, ListIter> map_;

//         mutable std::mutex mutex_;
//     };
// } // namespace BMCacheSystem

// #endif // BM_CACHE_SYSTEM_LRU_CACHE_H