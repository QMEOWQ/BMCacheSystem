#include <iostream>
#include <string>
#include <vector>
#include <array>
#include <random>
#include <iomanip>
#include <memory>
#include <chrono>
#include <thread>
#include <atomic>

#include "../include/policy/LruCache.h"
#include "../include/policy/LruKCache.h"
#include "../include/policy/LfuCache.h"
#include "../include/policy/ArcCache.h"
#include "../include/container/ShardedCache.h"

using namespace BMCacheSystem;

constexpr int NUM_POLICIES = 4;
const std::vector<std::string> POLICY_NAMES = {"LRU", "LRU-K", "LFU", "ARC"};

struct TestResult
{
    std::vector<int> hits;
    std::vector<int> get_ops;
    double elapsed_ms;
};

void printResults(const std::string &title, int capacity, const TestResult &r)
{
    std::cout << "\n=== " << title << " 结果汇总 ===" << std::endl;
    std::cout << "缓存大小: " << capacity << " | 耗时: " << std::fixed << std::setprecision(2) << r.elapsed_ms << " ms" << std::endl;
    std::cout << std::left << std::setw(10) << "策略"
              << std::setw(12) << "命中率"
              << std::setw(12) << "未命中率"
              << std::setw(25) << "(命中/总请求)" << std::endl;
    std::cout << std::string(60, '-') << std::endl;

    for (size_t i = 0; i < NUM_POLICIES; ++i)
    {
        double hit_rate = (r.get_ops[i] > 0) ? (double)r.hits[i] * 100.0 / r.get_ops[i] : 0.0;
        double miss_rate = 100.0 - hit_rate;
        std::cout << std::left << std::setw(10) << POLICY_NAMES[i]
                  << std::fixed << std::setprecision(2) << hit_rate << "%"
                  << std::setw(5) << " "
                  << std::setprecision(2) << miss_rate << "%"
                  << std::setw(5) << " "
                  << "(" << r.hits[i] << "/" << r.get_ops[i] << ")" << std::endl;
    }
    std::cout << std::string(60, '=') << "\n"
              << std::endl;
}

struct Op
{
    bool isPut;
    int key;
};

// 使用指定种子生成操作序列
std::vector<Op> genHotDataOps(int operations, unsigned seed)
{
    const int HOT_KEYS = 20;
    const int COLD_KEYS = 5000;
    std::vector<Op> ops(operations);
    std::mt19937 gen(seed);
    for (int op = 0; op < operations; op++)
    {
        ops[op].isPut = (gen() % 100 < 30);
        ops[op].key = (gen() % 100 < 70) ? gen() % HOT_KEYS : HOT_KEYS + (gen() % COLD_KEYS);
    }
    return ops;
}

std::vector<Op> genLoopOps(int operations, unsigned seed)
{
    const int LOOP_SIZE = 500;
    std::vector<Op> ops(operations);
    std::mt19937 gen(seed);
    int pos = 0;
    for (int op = 0; op < operations; op++)
    {
        ops[op].isPut = (gen() % 100 < 20);
        int mode = op % 100;
        if (mode < 60)
        {
            ops[op].key = pos;
            pos = (pos + 1) % LOOP_SIZE;
        }
        else if (mode < 90)
            ops[op].key = gen() % LOOP_SIZE;
        else
            ops[op].key = LOOP_SIZE + (gen() % LOOP_SIZE);
    }
    return ops;
}

std::vector<Op> genWorkloadShiftOps(int operations, unsigned seed)
{
    const int PHASE_LENGTH = operations / 5;
    std::vector<Op> ops(operations);
    std::mt19937 gen(seed);
    for (int op = 0; op < operations; op++)
    {
        int phase = op / PHASE_LENGTH;
        int putProb = (phase == 0) ? 15 : (phase == 1) ? 30 : (phase == 2) ? 10 : (phase == 3) ? 25 : 20;
        ops[op].isPut = (static_cast<int>(gen() % 100) < putProb);

        if (op < PHASE_LENGTH)
            ops[op].key = gen() % 5;
        else if (op < PHASE_LENGTH * 2)
            ops[op].key = gen() % 400;
        else if (op < PHASE_LENGTH * 3)
            ops[op].key = (op - PHASE_LENGTH * 2) % 100;
        else if (op < PHASE_LENGTH * 4)
            ops[op].key = (op / 800) % 5 * 15 + (gen() % 15);
        else
        {
            int r = gen() % 100;
            if (r < 40)
                ops[op].key = gen() % 5;
            else if (r < 70)
                ops[op].key = 5 + (gen() % 45);
            else
                ops[op].key = 50 + (gen() % 350);
        }
    }
    return ops;
}

// 场景1：热点数据访问
TestResult runHotDataAccess(int capacity, int operations, unsigned seed)
{
    const int HOT_KEYS = 20;
    auto ops = genHotDataOps(operations, seed);

    LruCache<int, std::string> lru(capacity);
    LruKCache<int, std::string> lruk(capacity, 2, 200);
    LfuCache<int, std::string> lfu(capacity);
    ArcCache<int, std::string> arc(capacity);

    std::array<CachePolicy<int, std::string> *, NUM_POLICIES> caches = {&lru, &lruk, &lfu, &arc};
    TestResult r;
    r.hits.resize(NUM_POLICIES, 0);
    r.get_ops.resize(NUM_POLICIES, 0);

    auto start = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < NUM_POLICIES; i++)
    {
        for (int key = 0; key < HOT_KEYS; key++)
            caches[i]->put(key, "value");
        for (const auto &op : ops)
        {
            if (op.isPut)
                caches[i]->put(op.key, "data");
            else
            {
                std::string res;
                r.get_ops[i]++;
                if (caches[i]->get(op.key, res))
                    r.hits[i]++;
            }
        }
    }
    auto end = std::chrono::high_resolution_clock::now();
    r.elapsed_ms = std::chrono::duration<double, std::milli>(end - start).count();
    return r;
}

// 场景2：循环扫描
TestResult runLoopPattern(int capacity, int operations, unsigned seed)
{
    const int LOOP_SIZE = 500;
    auto ops = genLoopOps(operations, seed);

    LruCache<int, std::string> lru(capacity);
    LruKCache<int, std::string> lruk(capacity, 2, 300);
    LfuCache<int, std::string> lfu(capacity);
    ArcCache<int, std::string> arc(capacity);

    std::array<CachePolicy<int, std::string> *, NUM_POLICIES> caches = {&lru, &lruk, &lfu, &arc};
    TestResult r;
    r.hits.resize(NUM_POLICIES, 0);
    r.get_ops.resize(NUM_POLICIES, 0);

    auto start = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < NUM_POLICIES; i++)
    {
        for (int key = 0; key < LOOP_SIZE / 5; key++)
            caches[i]->put(key, "val");
        for (const auto &op : ops)
        {
            if (op.isPut)
                caches[i]->put(op.key, "data");
            else
            {
                std::string res;
                r.get_ops[i]++;
                if (caches[i]->get(op.key, res))
                    r.hits[i]++;
            }
        }
    }
    auto end = std::chrono::high_resolution_clock::now();
    r.elapsed_ms = std::chrono::duration<double, std::milli>(end - start).count();
    return r;
}

// 场景3：工作负载剧烈变化
TestResult runWorkloadShift(int capacity, int operations, unsigned seed)
{
    auto ops = genWorkloadShiftOps(operations, seed);

    LruCache<int, std::string> lru(capacity);
    LruKCache<int, std::string> lruk(capacity, 2, 150);
    LfuCache<int, std::string> lfu(capacity);
    ArcCache<int, std::string> arc(capacity);

    std::array<CachePolicy<int, std::string> *, NUM_POLICIES> caches = {&lru, &lruk, &lfu, &arc};
    TestResult r;
    r.hits.resize(NUM_POLICIES, 0);
    r.get_ops.resize(NUM_POLICIES, 0);

    auto start = std::chrono::high_resolution_clock::now();
    for (int i = 0; i < NUM_POLICIES; i++)
    {
        for (int key = 0; key < 30; key++)
            caches[i]->put(key, "val");
        for (const auto &op : ops)
        {
            if (op.isPut)
                caches[i]->put(op.key, "data");
            else
            {
                std::string res;
                r.get_ops[i]++;
                if (caches[i]->get(op.key, res))
                    r.hits[i]++;
            }
        }
    }
    auto end = std::chrono::high_resolution_clock::now();
    r.elapsed_ms = std::chrono::duration<double, std::milli>(end - start).count();
    return r;
}

// 场景4：ShardedCache 并发吞吐测试
TestResult runShardedConcurrency(int capacity, int operations, int num_threads, unsigned seed)
{
    const int HOT_KEYS = 20;
    const int COLD_KEYS = 5000;
    auto ops = genHotDataOps(operations, seed);

    using ShardedLru = ShardedCache<int, std::string, LruCache>;
    using ShardedLruk = ShardedCache<int, std::string, LruKCache>;
    using ShardedLfu = ShardedCache<int, std::string, LfuCache>;
    using ShardedArc = ShardedCache<int, std::string, ArcCache>;

    ShardedLru sharded_lru(capacity, 4);
    ShardedLruk sharded_lruk(capacity, 4, 2, 200);
    ShardedLfu sharded_lfu(capacity, 4, 10);
    ShardedArc sharded_arc(capacity, 4);

    std::vector<std::thread> threads;
    std::array<std::atomic<int>, NUM_POLICIES> hits = {};
    std::array<std::atomic<int>, NUM_POLICIES> get_ops = {};
    for (int i = 0; i < NUM_POLICIES; i++)
        hits[i] = 0, get_ops[i] = 0;

    int ops_per_thread = operations / num_threads;

    auto start = std::chrono::high_resolution_clock::now();
    for (int t = 0; t < num_threads; t++)
    {
        int begin = t * ops_per_thread;
        int end_idx = (t == num_threads - 1) ? operations : (t + 1) * ops_per_thread;

        threads.emplace_back([&, begin, end_idx]()
                             {
            std::string res;
            for (int i = begin; i < end_idx; i++)
            {
                const auto& op = ops[i];
                if (op.isPut)
                {
                    sharded_lru.put(op.key, "data");
                    sharded_lruk.put(op.key, "data");
                    sharded_lfu.put(op.key, "data");
                    sharded_arc.put(op.key, "data");
                }
                else
                {
                    get_ops[0]++;
                    if (sharded_lru.get(op.key, res)) hits[0]++;
                    get_ops[1]++;
                    if (sharded_lruk.get(op.key, res)) hits[1]++;
                    get_ops[2]++;
                    if (sharded_lfu.get(op.key, res)) hits[2]++;
                    get_ops[3]++;
                    if (sharded_arc.get(op.key, res)) hits[3]++;
                }
            } });
    }
    for (auto &th : threads)
        th.join();
    auto end = std::chrono::high_resolution_clock::now();

    TestResult r;
    r.hits.resize(NUM_POLICIES);
    r.get_ops.resize(NUM_POLICIES);
    for (int i = 0; i < NUM_POLICIES; i++)
        r.hits[i] = hits[i].load(), r.get_ops[i] = get_ops[i].load();
    r.elapsed_ms = std::chrono::duration<double, std::milli>(end - start).count();
    return r;
}

// 多种子聚合：总命中/总请求，更准确的统计
TestResult aggregateResults(const std::vector<TestResult> &results)
{
    TestResult agg;
    agg.hits.resize(NUM_POLICIES, 0);
    agg.get_ops.resize(NUM_POLICIES, 0);
    agg.elapsed_ms = 0;
    for (const auto &r : results)
    {
        for (int i = 0; i < NUM_POLICIES; i++)
        {
            agg.hits[i] += r.hits[i];
            agg.get_ops[i] += r.get_ops[i];
        }
        agg.elapsed_ms += r.elapsed_ms;
    }
    agg.elapsed_ms /= results.size();
    return agg;
}

void testHotDataAccess(bool multi_seed)
{
    std::cout << ">>> 场景1：热点数据访问测试 (容量20, 操作50万)..." << std::endl;
    const unsigned seeds[] = {12345, 54321, 99999};
    std::vector<TestResult> results;
    for (unsigned s : seeds)
        results.push_back(runHotDataAccess(20, 500000, s));
    TestResult r = multi_seed ? aggregateResults(results) : results[0];
    if (multi_seed)
        std::cout << "    (3种子平均: 12345, 54321, 99999)" << std::endl;
    printResults("热点数据访问测试", 20, r);
}

void testLoopPattern(bool multi_seed)
{
    std::cout << ">>> 场景2：循环扫描测试 (容量50, 操作20万)..." << std::endl;
    const unsigned seeds[] = {12345, 54321, 99999};
    std::vector<TestResult> results;
    for (unsigned s : seeds)
        results.push_back(runLoopPattern(50, 200000, s));
    TestResult r = multi_seed ? aggregateResults(results) : results[0];
    if (multi_seed)
        std::cout << "    (3种子平均)" << std::endl;
    printResults("循环扫描测试", 50, r);
}

void testWorkloadShift(bool multi_seed)
{
    std::cout << ">>> 场景3：工作负载剧烈变化测试 (容量30, 操作8万)..." << std::endl;
    const unsigned seeds[] = {12345, 54321, 99999};
    std::vector<TestResult> results;
    for (unsigned s : seeds)
        results.push_back(runWorkloadShift(30, 80000, s));
    TestResult r = multi_seed ? aggregateResults(results) : results[0];
    if (multi_seed)
        std::cout << "    (3种子平均)" << std::endl;
    printResults("工作负载剧烈变化测试", 30, r);
}

void testShardedConcurrency()
{
    std::cout << ">>> 场景4：ShardedCache 并发吞吐测试 (4分片, 8线程, 20万操作)..." << std::endl;
    TestResult r = runShardedConcurrency(20, 200000, 8, 12345);
    std::cout << "    吞吐: " << std::fixed << std::setprecision(0)
              << (200000.0 * 4 / (r.elapsed_ms / 1000.0)) << " ops/s (4策略合计)" << std::endl;
    printResults("ShardedCache 并发测试", 20, r);
}

int main(int argc, char *argv[])
{
    bool multi_seed = true;
    if (argc > 1 && std::string(argv[1]) == "--quick")
        multi_seed = false;

    std::cout << "===========================================" << std::endl;
    std::cout << "   BMCacheSystem 性能对比测试套件" << std::endl;
    std::cout << "   策略: LRU | LRU-K | LFU | ARC" << std::endl;
    std::cout << "   模式: " << (multi_seed ? "多种子平均" : "单种子快速") << std::endl;
    std::cout << "===========================================\n"
              << std::endl;

    testHotDataAccess(multi_seed);
    testLoopPattern(multi_seed);
    testWorkloadShift(multi_seed);
    testShardedConcurrency();

    std::cout << "全部测试完成。" << std::endl;
    return 0;
}
