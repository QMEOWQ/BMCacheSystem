# BMCacheSystem

高性能 **C++11** 缓存组件库（头文件为主 + 少量 `src` 入口）：实现 **LRU**、**LRU-K**、**LFU（含老化）**、**ARC**，以及基于 **`ShardedCache` 模板**的分片封装（HashLRU / HashLRU-K / HashLFU / HashARC）。  
本仓库提供两个**独立可执行文件**：功能/回归测试 `BMCacheSystem`、策略对比压测 `PerformanceTest`。

---

## 目录

| 章节                                           | 内容                                   |
| ---------------------------------------------- | -------------------------------------- |
| [1. 快速开始](#1-快速开始)                     | 构建、默认目标、运行方式               |
| [2. 程序入口与职责](#2-程序入口与职责)         | `main.cpp` / `test_performance.cpp`    |
| [3. 架构与调用关系](#3-架构与调用关系)         | 抽象接口、策略、分片、组件图           |
| [4. 运行时序](#4-运行时序)                     | 功能测试与压测执行顺序                 |
| [5. LRU 实现要点](#5-lru-实现要点)             | 链表、`shared_ptr` / `weak_ptr`        |
| [6. ARC 原理与代码映射](#6-arc-原理与代码映射) | T1/B1/T2/B2、`p`、与 `ArcCache.h` 一致 |
| [7. 其他策略概要](#7-其他策略概要)             | LRU-K、LFU、分片                       |
| [8. 性能测试套件](#8-性能测试套件)             | 场景参数、输出含义、并发说明           |
| [9. 典型结果与结论](#9-典型结果与结论)         | 定性解读（示例，非固定基准）           |
| [10. 仓库结构](#10-仓库结构)                   | 目录与关键文件                         |

---

## 1. 快速开始

```bash
cd BMCacheSystem
mkdir -p build && cd build
cmake ..
cmake --build .

# 功能/单文件回归：8 组用例（LRU / LRU-K / 分片 / LFU / ARC 等）
./BMCacheSystem

# 策略命中率对比（默认：3 个随机种子聚合平均）
./PerformanceTest

# 单种子快速跑（省去多种子聚合，便于开发时迭代）
./PerformanceTest --quick
```

**说明（与 `CMakeLists.txt` 一致）**：

- **C++ 标准**：C++11（`CMAKE_CXX_STANDARD 11`）。
- **默认构建类型**：若未指定，则为 **Debug**（`-g -O0`）；**Release** 使用 `-O3`。
- **可执行文件名**：`BMCacheSystem`、`PerformanceTest`（Windows 下为 `.exe`）。
- **线程**：两目标均 `target_link_libraries(... Threads::Threads)`，因策略与压测中使用了 `std::thread`。

---

## 2. 程序入口与职责

| 入口     | 源文件                     | CMake 目标        | 作用                                                                                                                                                                            |
| -------- | -------------------------- | ----------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| 功能测试 | `src/main.cpp`             | `BMCacheSystem`   | 顺序调用 `test_lru_basic`、`test_lru_k`、`test_sharded_*`、`test_lfu`、`test_arc`、`test_sharded_arc` 等；使用 `assert` 校验行为，成功则打印 `[PASS]` 与汇总行。                |
| 性能对比 | `src/test_performance.cpp` | `PerformanceTest` | 构造 **LRU / LRU-K / LFU / ARC** 四种策略实例，在同一组操作序列上统计 **命中次数与 GET 次数**，打印命中率、未命中率与 wall-clock 耗时；可选 **多种子聚合**或 `--quick` 单种子。 |

**命名空间**：实现均位于 `BMCacheSystem`（性能程序中 `using namespace BMCacheSystem;`）。

**统一对外接口**：各具体缓存继承 `CachePolicy<Key, Value>`（`include/CachePolicy.h`），约定：

- `void put(Key, Value)`
- `bool get(Key, Value &)`（带回返回值的读取）
- `Value get(Key)`（便捷封装，未命中时依赖 `Value` 默认构造语义）
- `void purge()`

---

## 3. 架构与调用关系

### 3.1 逻辑分层

```text
应用 / 测试入口 (main.cpp, test_performance.cpp)
        │
        ▼
CachePolicy<Key, Value>  ──抽象接口──►  LruCache / LruKCache / LfuCache / ArcCache
        │
        ▼
ShardedCache<Key, Value, PolicyType>   （可选装饰：哈希路由 + 多分片策略实例）
```

- **策略层**：每种替换算法一个模板类，各自维护哈希表 + 链表或频次结构，并在实现内部使用 **`std::mutex`** 保护临界区（例如 `LruCache`、`ArcCache`）。
- **分片层**：`ShardedCache`（`include/container/ShardedCache.h`）按 `std::hash<Key>{}(key) % num_shards_` 路由到某个分片；**每个分片一个策略对象**。构造函数将 **总容量** 按片数 **向上取整** 分给各片：`per_shard_capacity = (capacity + num_shards - 1) / num_shards`。额外模板参数透传给策略（如 LRU-K 的 `k`、历史容量；LFU 的老化阈值）。

### 3.2 组件关系图

```mermaid
flowchart TB
    subgraph Entry["可执行入口"]
        M[src/main.cpp\nBMCacheSystem]
        P[src/test_performance.cpp\nPerformanceTest]
    end

    subgraph Abstract["抽象"]
        CP[CachePolicy K,V]
    end

    subgraph Policies["替换策略"]
        LRU[LruCache]
        LRUK[LruKCache]
        LFU[LfuCache]
        ARC[ArcCache]
    end

    subgraph Shard["分片容器"]
        SC[ShardedCache K,V,PolicyType]
    end

    M --> LRU
    M --> LRUK
    M --> LFU
    M --> ARC
    M --> SC
    P --> LRU
    P --> LRUK
    P --> LFU
    P --> ARC
    P --> SC

    LRU --> CP
    LRUK --> CP
    LFU --> CP
    ARC --> CP
    SC --> CP
```

### 3.3 调用链（文字）

**单次 `put` / `get`（无分片）**：调用方 → 具体策略 →（加锁）→ 更新哈希索引与链表/频次结构。

**经 `ShardedCache`**：`put/get` → `getShardIndex(key)` → `shards_[idx]->put/get` → 对应分片策略内部的锁与数据结构。

---

## 4. 运行时序

### 4.1 `BMCacheSystem`（功能测试）

```mermaid
sequenceDiagram
    participant Main as main()
    participant T1 as test_lru_basic
    participant T2 as test_lru_k
    participant T3 as test_sharded_lru
    participant T4 as test_sharded_lru_k
    participant T5 as test_lfu
    participant T6 as test_sharded_lfu
    participant T7 as test_arc
    participant T8 as test_sharded_arc

    Main->>T1: 顺序调用
    T1-->>Main: assert / [PASS]
    Main->>T2: ...
    Main->>T3: ...
    Main->>T4: ...
    Main->>T5: ...
    Main->>T6: ...
    Main->>T7: ...
    Main->>T8: ...
    Main-->>Main: All ... passed
```

任一 `assert` 失败会中止进程并返回非零退出码（由运行环境决定）。

### 4.2 `PerformanceTest`（压测）

```mermaid
sequenceDiagram
    participant Main as main(argc, argv)
    participant S1 as testHotDataAccess
    participant S2 as testLoopPattern
    participant S3 as testWorkloadShift
    participant S4 as testShardedConcurrency

    Main->>Main: 解析 --quick\n决定 multi_seed
    Main->>S1: 场景1 + printResults
    Main->>S2: 场景2 + printResults
    Main->>S3: 场景3 + printResults
    Main->>S4: 场景4 + printResults + 吞吐行
```

每个场景内部：对 **四种策略各自** 使用 **同一操作序列**（或场景4中四路分片并行执行），先 **预热 put**（代码中各场景有不同预热键范围），再按 `Op` 序列混合 `put`/`get`，累加 `hits` 与 `get_ops`（仅统计 `get` 请求上的命中）。

---

## 5. LRU 实现要点

`LruCache`（`include/policy/LruCache.h`）采用 **哈希表 + 双向链表**，并用 **哨兵节点** 简化边界。

**`std::unordered_map<Key, NodePtr>`** 中 `NodePtr = std::shared_ptr<Node>`：`iterator->second` 指向链表节点，故存在「**Map 的 value 是 `shared_ptr<Node>`**」这一层间接（与文档中 “`it->second->value`” 的表述一致）。

**为何 `next` 用 `shared_ptr`、`prev` 用 `weak_ptr`？**

- `shared_ptr`：**强引用**，保证沿 `next` 方向可达的节点存活。
- `weak_ptr`：**不增加引用计数**，用于 `prev`，避免 **`next` / `prev` 若均为 `shared_ptr` 时形成环**（A↔B），导致引用计数不归零、**节点无法释放**。

---

## 6. ARC 原理与代码映射

### 6.1 概念：四个列表与参数 \(p\)

总容量记为 \(c\)（代码中 `ArcCache::c_`）。

| 列表   | 含义（概念）                                                                                              |
| ------ | --------------------------------------------------------------------------------------------------------- |
| **T1** | 近期真实项：偏向「新出现/最近访问」的数据，带 **Value**。                                                 |
| **B1** | T1 侧 **幽灵**：仅存于链表中用于元信息；**淘汰进 B1 时 `Value` 被置为 `Value{}`**（见 `moveT1LRUtoB1`）。 |
| **T2** | 频繁真实项：命中 T1/T2 后会 **迁至 T2 头部**（与「至少多次访问」的直观一致）。                            |
| **B2** | T2 侧幽灵，同上，Value 清空。                                                                             |

**\(p\)**：代码中 **`double p_`**，表示 **T1 的目标规模**（与经典 ARC 文献中 partition 含义一致）；`performReplace` 在需腾位时根据 **`t1_.size()` 与 `p_`** 等条件选择从 T1 还是 T2 尾部淘汰并转入对应 Ghost 列表。

**Ghost 命中**：仅在 **`put`** 路径对已在 B1/B2 的 Key 更新时处理；`get` **不**返回 Ghost 中的项（`get` 仅对 `InT1`/`InT2` 命中并升迁到 T2）。B1/B2 命中时会按 **`|B1|` 与 `|B2|`** 的比例调整 **`p_`**（见 `ArcCache::put` 中 `delta` 计算）。

### 6.2 实现结构（与代码一致）

当前实现为 **单一类** `ArcCache`（`include/policy/ArcCache.h`），内部为：

- 四个 `std::list<Node>`
- `std::unordered_map<Key, MapEntry>`：`MapEntry` 保存 **链表迭代器 + `Location`（InT1/InT2/InB1/InB2）**
- 互斥量 `mutex_` 保护 `put`/`get`/`purge`

这与「拆分为 `ArcLruPart` / `ArcLfuPart` 两个类」的**早期构思**不同；以 **`ArcCache.h` 为准**。

### 6.3 ARC 逻辑结构（Mermaid）

```mermaid
flowchart TB
    subgraph L1["L1：Recency"]
        T1[T1 真实]
        B1[B1 幽灵]
    end
    subgraph L2["L2：Frequency"]
        T2[T2 真实]
        B2[B2 幽灵]
    end

    New[新 Key / Miss 后插入] --> T1
    HitT1T2[T1/T2 命中 Get 或 Put] --> T2
    B1 -->|Put 命中 Ghost| AdjP1[增大 p_]
    B2 -->|Put 命中 Ghost| AdjP2[减小 p_]
    AdjP1 --> Rep[performReplace\n从 T1 或 T2 尾淘汰]
    AdjP2 --> Rep
    Rep --> T2
```

---

## 7. 其他策略概要

- **LRU-K**（`LruKCache.h`）：未达 K 次访问前进入 **历史区**，达到 K 次后进入热区；功能测试中构造参数见 `main.cpp`（如 `LruKCache<std::string,int>(2,2,5)`；压测中整数 Key 场景使用更大 `history` 容量）。
- **LFU**（`LfuCache.h`）：按频次组织；带 **老化**逻辑（测试中通过拉高平均访问次数触发 `checkAging` 相关路径）。
- **分片**（`ShardedCache.h`）：`num_shards <= 0` 时使用 `std::thread::hardware_concurrency()`，若为 0 则回退 **4** 片。

---

## 8. 性能测试套件

### 8.1 策略与输出

- 固定 **4** 种策略：**LRU、LRU-K、LFU、ARC**（`NUM_POLICIES = 4`，`POLICY_NAMES`）。
- `printResults` 打印：**命中率%、未命中率%、(命中数/GET 总数)**，以及整段计时 **`elapsed_ms`**（毫秒）。
- **GET 统计**：仅在对操作序列执行 **`get`** 时递增 `get_ops`；**命中**时递增 `hits`。`put` 不计入命中率分母。

### 8.2 场景定义（与源码常量一致）

| 场景       | 函数                    | 容量 | 操作数  | 随机种子                            | 说明                                                                                                                                                                                                                           |
| ---------- | ----------------------- | ---- | ------- | ----------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ |
| 1 热点     | `runHotDataAccess`      | 20   | 500 000 | 默认 `12345, 54321, 99999` 聚合平均 | Key：`70%` 落在 **20** 个热点，`30%` 落在 **5000** 个冷 Key；每条操作 **`30%` 概率 put**，否则 get。预热：对每个策略先 `put` Key `0..HOT_KEYS-1`。LRU-K：`k=2`，history **200**。                                              |
| 2 循环扫描 | `runLoopPattern`        | 50   | 200 000 | 同上                                | 环长 **500**；`mode = op % 100`：**60%** 顺序前进、`30%` 环内随机、**10%** 环外 Key；**20%** put。预热：`put` Key `0 .. LOOP_SIZE/5 - 1`。LRU-K history **300**。                                                              |
| 3 负载迁移 | `runWorkloadShift`      | 30   | 80 000  | 同上                                | 五阶段，`PHASE_LENGTH = operations/5`；各阶段 put 概率与 Key 分布不同（顺序/随机/局部性混合）。预热：`put` Key `0..29`。LRU-K history **150**。                                                                                |
| 4 分片并发 | `runShardedConcurrency` | 20   | 200 000 | **固定 `12345`**                    | **4 分片**、**8 线程**；操作序列与场景1相同的 `genHotDataOps`；四路 `ShardedCache` 在同一组 `get_ops`/`hits` 上累加（每线程一段连续子区间）。额外打印吞吐估算：`200000 * 4 / (elapsed_s)` 作为 **四策略合计 ops/s** 的参考值。 |

**`--quick`**：`multi_seed = false`，每个场景 **只跑第一个种子**；**不**改变单场景内的操作数与容量。

**多种子聚合**：`aggregateResults` 对 `hits`、`get_ops` **求和**，`elapsed_ms` 取 **算术平均**（用于展示“多次重复的大致耗时”，非严格统计意义上的置信区间）。

---

## 9. 典型结果与结论

下列为 **定性示例**，用于理解策略差异；**绝对命中率随 CPU、编译优化级别（Debug/Release）、编译器版本变化**，请以本机 `./PerformanceTest` 输出为准。

### 9.1 场景一：热点数据访问

- **LRU**：大量冷请求易造成 **缓存污染**，热点易被挤出；命中率通常偏低。
- **LFU**：频次累积有利于 **锚定热点**；命中率通常较高。
- **ARC**：自适应增大「频繁侧」权重后，表现常 **接近 LFU**。

### 9.2 场景二：循环扫描

- 工作集远大于容量时，顺序扫描易导致 **抖动**；LRU 命中率通常很差。
- LFU / ARC 仍受物理容量限制，但 ARC 借助 Ghost 反馈可在一定程度上缓解 pure LRU 的劣势。

### 9.3 场景三：工作负载剧烈变化

- **LFU** 可能残留 **陈旧高频** Key，对新局部性适应慢。
- **ARC** 同时保留「新近」（T1）与「高频」（T2）通路，常在该场景 **综合表现较好**。

### 9.4 策略选型简表

| 策略  | 适用倾向                 | 优点           | 代价               |
| ----- | ------------------------ | -------------- | ------------------ |
| LRU   | 最近性明显、实现简单     | 低延迟、易理解 | 抗扫描弱           |
| LRU-K | 需要过滤偶然访问         | 减轻单次噪声   | 参数多、内存多历史 |
| LFU   | 稳定热点                 | 保护热点强     | 老化与参数敏感     |
| ARC   | 混合、对抗扫描与模式切换 | 自适应         | 实现与元数据开销大 |

---

## 10. 仓库结构

```text
BMCacheSystem/
├── CMakeLists.txt
├── README.md
├── docs/                    # 补充文档（如调试说明、项目文档）
├── include/
│   ├── CachePolicy.h        # 策略抽象基类
│   ├── container/
│   │   └── ShardedCache.h   # 分片容器
│   └── policy/
│       ├── LruCache.h
│       ├── LruKCache.h
│       ├── LfuCache.h
│       ├── HashLfuCache.h   # （扩展/备用实现，入口测试未直接使用）
│       └── ArcCache.h
└── src/
    ├── main.cpp             # → BMCacheSystem
    └── test_performance.cpp # → PerformanceTest
```

更多调试与内部说明可参考 `docs/` 目录中的 Markdown。
