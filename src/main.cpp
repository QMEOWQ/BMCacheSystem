#include <iostream>
#include <string>
#include <vector>
#include <thread>
#include <cassert>
#include <mutex>
#include <atomic>

#include "../include/policy/LruCache.h"
#include "../include/policy/LruKCache.h"
#include "../include/container/ShardedCache.h"
#include "../include/policy/LfuCache.h"
#include "../include/policy/ArcCache.h"

// 辅助打印函数
void print_pass(const std::string &test_name)
{
    std::cout << "[PASS] " << test_name << std::endl;
}

// ---------------------------------------------------------
// 测试 1: 标准 LRU Cache
// ---------------------------------------------------------
void test_lru_basic()
{
    std::cout << "\n=== Testing Standard LRU Cache ===" << std::endl;

    // 容量为 2
    BMCacheSystem::LruCache<std::string, int> cache(2);

    // 1. 基础 Put/Get
    cache.put("A", 1);
    cache.put("B", 2);
    assert(cache.get("A") == 1);
    assert(cache.get("B") == 2);
    print_pass("Basic Put/Get");

    // 2. 淘汰逻辑 (Eviction)
    // 状态: A(最新) -> B(最旧) -> 插入 C -> 淘汰 B
    cache.get("A");    // 访问 A，使其变为最新
    cache.put("C", 3); // 此时 B 是最旧的

    int temp;
    assert(cache.get("B", temp) == false); // B 应该没了
    assert(cache.get("C") == 3);
    assert(cache.get("A") == 1);
    print_pass("Eviction Logic");
}

// ---------------------------------------------------------
// 测试 2: LRU-K Cache (解决缓存污染)
// ---------------------------------------------------------
void test_lru_k()
{
    std::cout << "\n=== Testing LRU-K Cache ===" << std::endl;

    // 参数调整为: Capacity=2, K=2, HistoryCapacity=5
    // 注意：这里假设你已经修改了 LruKCache 的构造函数顺序
    BMCacheSystem::LruKCache<std::string, int> lru_k(2, 2, 5);

    // 1. 第一次访问 "A" -> 进入历史队列 (不算热数据)
    lru_k.put("A", 100);
    assert(lru_k.get("A") == 0); // Miss, 因为还在考察期
    print_pass("History Queue Entry (First Access)");

    // 2. 第二次访问 "A" -> 晋升到热缓存
    lru_k.put("A", 100);
    assert(lru_k.get("A") == 100); // Hit
    print_pass("Promotion to Hot Cache (K-th Access)");
}

// ---------------------------------------------------------
// 测试 3: Sharded LRU (HashLRU)
// ---------------------------------------------------------
void test_sharded_lru()
{
    std::cout << "\n=== Testing Sharded LRU (HashLRU) ===" << std::endl;

    // 总容量 10，分 2 个片。
    // 内部每个片容量为 5。
    BMCacheSystem::ShardedCache<std::string, int, BMCacheSystem::LruCache> sharded_cache(10, 2);

    sharded_cache.put("A", 1);
    sharded_cache.put("B", 2);
    sharded_cache.put("C", 3);

    assert(sharded_cache.get("A") == 1);
    assert(sharded_cache.get("B") == 2);
    print_pass("Sharded Put/Get");

    // 并发测试
    std::vector<std::thread> threads;
    std::atomic<int> success_count{0};

    for (int i = 0; i < 20; ++i)
    {
        threads.emplace_back([&sharded_cache, i, &success_count]()
                             {
                                 std::string key = "Key" + std::to_string(i);
                                 sharded_cache.put(key, i);
                                 int val = sharded_cache.get(key);
                                 if (val == i) success_count++; });
    }

    for (auto &t : threads)
    {
        t.join();
    }

    // 由于容量只有 10，但我们写入了 20 个数据，肯定有数据被淘汰
    // 只要程序没崩，且有数据能读出来，说明并发基本正常
    assert(success_count > 0);
    print_pass("Sharded Concurrency");
}

// ---------------------------------------------------------
// 测试 4: Sharded LRU-K (HashLRU-K) [进阶!]
// ---------------------------------------------------------
void test_sharded_lru_k()
{
    std::cout << "\n=== Testing Sharded LRU-K (HashLRU-K) ===" << std::endl;

    // 总容量 10，分 2 个片。
    // 额外参数: K=2, HistoryCapacity=10 (透传给 LruKCache)
    // 实际上每个分片得到: PerShardCapacity=5, K=2, HistoryCapacity=10
    BMCacheSystem::ShardedCache<std::string, int, BMCacheSystem::LruKCache>
        hash_lru_k(10, 2, 2, 10);

    // 1. 基础逻辑测试：第一次 Put 不命中，第二次 Put 命中
    hash_lru_k.put("X", 999);
    assert(hash_lru_k.get("X") == 0); // Miss (进历史)

    hash_lru_k.put("X", 999);
    assert(hash_lru_k.get("X") == 999); // Hit (晋升)

    print_pass("HashLRU-K Promotion Logic");

    // 2. 并发测试 HashLRU-K
    // 模拟多个线程同时访问同一个热点 key，验证不会死锁
    std::vector<std::thread> threads;
    std::string hot_key = "HotKey";

    // 预热：让 HotKey 晋升
    hash_lru_k.put(hot_key, 777);
    hash_lru_k.put(hot_key, 777);
    assert(hash_lru_k.get(hot_key) == 777);

    for (int i = 0; i < 10; ++i)
    {
        threads.emplace_back([&hash_lru_k, hot_key]()
                             {
            // 疯狂读取热点，同时写入一些冷数据
            int val = hash_lru_k.get(hot_key);
            assert(val == 777);
            
            // 写入其他数据
            hash_lru_k.put("Cold" + std::to_string(std::hash<std::thread::id>{}(std::this_thread::get_id())), 1); });
    }

    for (auto &t : threads)
        t.join();
    print_pass("HashLRU-K Concurrency & Thread Safety");
}

// ---------------------------------------------------------
// 测试 5: LFU Cache (Aging & Frequency Logic)
// ---------------------------------------------------------
void test_lfu()
{
    std::cout << "\n=== Testing LFU Cache ===" << std::endl;

    // 容量 3，老化阈值 2 (平均访问次数 > 2 触发频次减半)
    BMCacheSystem::LfuCache<std::string, int> lfu(3, 2);

    // 1. 基础 Put
    lfu.put("A", 1); // A.freq = 1
    lfu.put("B", 2); // B.freq = 1
    lfu.put("C", 3); // C.freq = 1

    // 此时满容量: A(1), B(1), C(1)

    // 2. 增加 A 和 C 的热度
    lfu.get("A"); // A.freq = 2
    lfu.get("C"); // C.freq = 2

    // 3. 触发淘汰 (插入 D)
    // 应该淘汰频次最低的 B(1)
    lfu.put("D", 4);

    int temp;
    assert(lfu.get("B", temp) == false); // B 被淘汰
    assert(lfu.get("A", temp) == true);
    assert(lfu.get("C", temp) == true);
    assert(lfu.get("D", temp) == true);
    print_pass("LFU Frequency Eviction");

    // 4. 测试老化机制 (Aging)
    // 当前: A(2), C(2), D(1). 总次数 5. 数量 3. 平均 1.66 < 2.

    // 疯狂访问 A，拉高平均值
    // A: 2 -> 3 -> 4 -> ... -> 8
    for (int i = 0; i < 6; ++i)
        lfu.get("A");

    // 此时: A(8), C(2), D(1). 总次数 11. 平均 3.66 > 2.
    // 在最后一次 get("A") 时，updateFreq 内部调用 checkAging 应该触发了老化。
    // 预期老化结果 (除以2): A(4), C(1), D(1).

    // 验证老化并没有误删数据
    assert(lfu.get("A") == 1);
    assert(lfu.get("C") == 3);
    assert(lfu.get("D") == 4);

    // 验证 A 的统治力下降
    // 此时插入 E。
    // 如果没有老化，A 是 8，肯定安全。
    // 因为老化了，D 和 C 变成了 1，如果 E 进来，D 或 C (看运气和链表顺序) 应该被淘汰。
    // 这里我们再给 D 加一次油，让 C 成为唯一的 1 (假设老化后 C=1, D=1+1=2)
    lfu.get("D");

    lfu.put("E", 5);

    // C 是 1 (老化后)，应该被淘汰
    assert(lfu.get("C", temp) == false);
    assert(lfu.get("E", temp) == true);

    print_pass("LFU Aging Mechanism");
}

// ---------------------------------------------------------
// 测试 6: HashLFU (Sharded LFU)
// ---------------------------------------------------------
void test_sharded_lfu()
{
    std::cout << "\n=== Testing Sharded LFU (HashLFU) ===" << std::endl;

    // 总容量 10，分 2 片。每片容量 5。
    // 额外参数 10 是 max_average_num
    BMCacheSystem::ShardedCache<std::string, int, BMCacheSystem::LfuCache>
        hash_lfu(10, 2, 10);

    hash_lfu.put("Key1", 100);
    hash_lfu.put("Key2", 200);

    assert(hash_lfu.get("Key1") == 100);
    assert(hash_lfu.get("Key2") == 200);

    print_pass("HashLFU Basic Logic");
}

// ---------------------------------------------------------
// 测试 7: ARC Cache (Adaptive Replacement)
// ---------------------------------------------------------
void test_arc()
{
    std::cout << "\n=== Testing ARC Cache ===" << std::endl;

    // 容量 2。初始 p=0。
    BMCacheSystem::ArcCache<std::string, int> arc(2);

    // 1. 填满 T1
    arc.put("A", 1); // 进 T1
    arc.put("B", 2); // 进 T1. T1: B, A.

    // 2. 访问 A (第二次访问) -> 晋升 T2
    int val;
    assert(arc.get("A", val));
    // 现在: T2: A. T1: B.

    // 3. 插入 C -> 缓存满(2)
    // 此时 T1(B), T2(A). p=0. |T1| > p (1 > 0).
    // 根据 REPLACE 逻辑，淘汰 T1(LRU) -> B.
    // 所以 B 被移入 B1 (Ghost). C 进入 T1.
    arc.put("C", 3);

    // 验证状态:
    // T1: C. T2: A. B1: B.
    assert(arc.get("A", val));  // A 还在 T2
    assert(arc.get("C", val));  // C 还在 T1
    assert(!arc.get("B", val)); // B 不在真实缓存

    // 4. Ghost Hit (访问 B) -> 验证自适应
    // B 在 B1 中。这是一次 Recent Ghost Hit。
    // 预期：系统意识到 T1 太小了，应该增大 p。
    // p_ += 1. p 变为 1。
    // 淘汰谁？当前 |T1|=1, p=1. T1 不大于 p. 淘汰 T2(LRU) -> A 进 B2.
    // B 复活进 T2.
    arc.put("B", 20);

    // 此时: T1: C. T2: B. B1: empty. B2: A.
    // 容量 2: [C, B]
    assert(arc.get("B", val) && val == 20);
    assert(arc.get("C", val));
    assert(!arc.get("A", val)); // A 被挤到了 B2

    std::cout << "[PASS] ARC Adaptation (Ghost Hits)" << std::endl;
}

// ---------------------------------------------------------
// 测试 8: HashARC (Sharded ARC)
// ---------------------------------------------------------
void test_sharded_arc()
{
    std::cout << "\n=== Testing HashARC (Sharded) ===" << std::endl;

    // 组合技：分片 + ARC
    // 总容量 10，分 2 片
    BMCacheSystem::ShardedCache<std::string, int, BMCacheSystem::ArcCache>
        hash_arc(10, 2);

    hash_arc.put("Key1", 100);
    hash_arc.put("Key2", 200);
    hash_arc.put("Key3", 300);

    assert(hash_arc.get("Key1") == 100);
    assert(hash_arc.get("Key2") == 200);

    print_pass("HashARC Integration");
}

int main()
{
    std::cout << "Starting BMCacheSystem Final Test Suite..." << std::endl;

    test_lru_basic();
    test_lru_k();
    test_sharded_lru();
    test_sharded_lru_k();
    test_lfu();
    test_sharded_lfu();
    test_arc();
    test_sharded_arc();

    std::cout << "\nAll BMCacheSystem tests passed successfully!" << std::endl;
    return 0;
}