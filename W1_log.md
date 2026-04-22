# W1 修改记录

起点:2026-04-21。每项完成后追加条目。按时间倒序看最新。

---

## T0.4 目录重构到 include/ + src/ (2026-04-21 完成)

**输入:** `hgsadc_sbc/` 原 flat layout (PascalCase .h/.cpp + helpers/)。

**输出:** 和 hgs_euc 一致的 CMake 模块化 layout:
```
hgsadc_sbc/
├── CMakeLists.txt
├── cmake/{Sources,Library}.cmake
├── include/
│   ├── config/   args.hpp
│   ├── core/     alias, individual, rep_info, reposition_scheme, station
│   ├── hgs/      genetic, local_search, population
│   ├── problem/  instance, params
│   └── utils/    cmdparser, file_helper, sort_helper, time_helper, utils
├── src/
│   ├── config/   args.cpp
│   ├── core/     individual.cpp
│   ├── hgs/      {genetic,local_search,population}.cpp
│   ├── problem/  {instance,params}.cpp
│   └── utils/    {time_helper,utils}.cpp
└── main.cpp
```

- PascalCase → snake_case,`.h` → `.hpp`
- 不加 namespace,不换 cmdparser
- 所有 #include 路径批量 sed 替换到 project-relative(include/* 下)
- CMake 改 glob:`src/*/*.cpp` + `include/*/*.hpp`
- **验证:** `cmake --build` 100% 通过(hgsadc_sbc executable + BRP-cluster + libBRP-model.a)

---

## T1.1 删除 Args namespace → SolverConfig (2026-04-21 完成)

**输入:** `Args` namespace(17 个 extern 全局 + parseArgs free function)散布在 `main.cpp` 和 `file_helper.hpp`。

**输出:**
- **新文件:**
  - `include/config/solver_config.hpp`:`InstanceConfig` + `OperationsConfig` + `AlgorithmConfig` + `SolverConfig`(组合三者);`isProportion()` getter;`effectiveTimeBudget()` method;`defaultTimeBudgetForSize(int)` free function。
  - `include/config/cli_args.hpp`:`SolverConfig parseCliArgs(int, char**)` 声明。
  - `src/config/cli_args.cpp`:把原 `Args::parseArgs` 的 cmdparser 逻辑搬过来,return SolverConfig。

- **删除:** `include/config/args.hpp`,`src/config/args.cpp`。

- **修改:**
  - `include/problem/instance.hpp`:`Instance` ctor 签名改为 `(int, std::string, std::optional<double>)` —— 原 `(double, bool)` 双参数冗余。
  - `src/problem/instance.cpp`:`isProportion = brokenProportion.has_value()`,`proportionRatio = brokenProportion.value_or(0.0)`。
  - `include/utils/file_helper.hpp`:`saveResult` 签名扩展为 `(..., int nbTrk, int nbRpm, double timeBudgetSec, ...)`,去掉对 `Args::` 的访问;去掉 `#include "config/args.hpp"`。
  - `main.cpp`:完全重写,从 SolverConfig 构造 Instance + Params,调 `Solve` 前身(`Genetic genetic; genetic.run()`),`saveResult` 传显式参数。

**分类决策(精确无模糊边界,避免胡乱错分):**
- `InstanceConfig` = { `nbStns`, `nbInst`, `brokenProportion` } —— 三者参与 instance 文件名识别 + broken-bike 计算语义。
- `OperationsConfig` = { `nbTrk`, `nbRpm`, `vehicleCapacity`, `loadingTime`, `repairTime`, `timeBudget` } —— 可调运营资源 + 运营时间窗(同一 instance 可跑不同车队配置)。
- `AlgorithmConfig` = { `mu`, `lambda`, `nbIterPenaltyManagement`, `targetFeasible`, `nbIterNoImp`, `timeLimit`, `penaltyCapacity`, `itEDU` } —— HGS 超参。
- 边界理由:`timeBudget` 是运营资源(repositioning 操作窗);`timeLimit` 是算法 wall-clock 停止条件(GA 跑多久)。两者语义不同,分到不同 struct。

**sentinel cleanup(Q5 选 B):**
- 原 `brokenProp < 0` → `isProportion=false`(-0.5 是 magic sentinel)。
- 新:`brokenProportion = std::optional<double>`,`nullopt` 等义于原 `!isProportion`。
- `timeBudget` 同样 `std::optional<double>`,nullopt 触发 `effectiveTimeBudget()` 的 nbStns 查表 fallback(7200/10800/14400/18000 四档)。

**Review 结论:** grep `Args::|namespace Args|Args\.h` 全 0;CLI 17 参数 + help 默认值比对与原 Args.cpp 严格一致(见 `--help` 输出)。Paper 3 整仓库 clean build 100% 通过。

---

## T1.2 参数化 Instance 路径 (2026-04-21 完成)

**改动:**
- `InstanceConfig::instanceDir` 新字段,默认 `"../Instances"`(向后兼容 Paper 1 原 CWD 相对路径)。
- `Instance` ctor 新增第 4 参数 `const std::string &instance_dir`;内部 `pathToInstance = instance_dir + "/" + ...`。
- CLI 新增 `-idir / --instance_dir`,默认 `"../Instances"`。
- `main.cpp` 传 `cfg.instance.instanceDir`。

**Build:** hgsadc_sbc target 100% 通过。

**Smoke 观察(仅 T1.2 作为副产品):**
- CLI `-idir /abs/path -ns 10 -i 1` 能正确加载 instance,Genetic 启动成功。
- **但 Debug build 下 10 站 instance 在 "BUILDING INITIAL POPULATION" 阶段触发 `_GLIBCXX_ASSERTIONS` 崩溃:** `vector::operator[]` index out of bounds,栈里是 LS operators 列表(`std::pair<std::function<...>, std::string>`)。
- 这是 **Paper 1 原代码的 pre-existing 越界 bug**,与 T0.4/T1.1/T1.2 改动无关(algorithm 内部文件未被触及)。Release build 可能不崩(`_GLIBCXX_ASSERTIONS` 关闭)。
- **Action:** 推迟到 T1.9 smoke test 时解决 —— 届时要么用 Release build,要么定位 LS operators vector 的 size 错配。
- 留作给 user 的 flag。

---

## T1.3 in-memory Instance 构造函数 (2026-04-21 完成)

**改动:** `Instance` 新增第二个 ctor overload:
```cpp
Instance(int nbClient,
         std::optional<double> brokenProportion,
         std::vector<std::vector<double>> dist_mtx,
         std::vector<Station> networkInfo,
         std::vector<std::vector<std::vector<double>>> dissatTable,
         std::vector<std::vector<std::vector<double>>> priorityTable,
         std::vector<std::vector<std::vector<double>>> priorityTableR);
```
By-value 参数 + `std::move` 赋给 member,zero-copy。跳过所有 `read*FromFile`。

**Caller convention(写在 header 注释里):** 传入的 vector 必须已符合 Paper 1 的 file-based convention(depot 占位、dissatTable[0] 空、priorityTable 不含 depot 等)。Glue layer 里会有 cluster_serializer 专门处理这个。

**Build:** 100% 通过。未写 unit test(现阶段无 test harness)。

---

## T1.4 library API wrapper (2026-04-21 完成)

**改动:**
- 新建 `include/api/hgsadc_sbc.hpp`:导出 `Individual Solve(Instance&, const SolverConfig&);`
- 新建 `src/api/hgsadc_sbc.cpp`:实现,从 SolverConfig 构造 Params → `Genetic(params, instance).run()` → 返回 Individual。无文件 I/O,无 global。
- `cmake/Sources.cmake`:glob 改为 `GLOB_RECURSE src/*.cpp`(和 `include/*.hpp`),避免未来每加子目录都要改 cmake。
- `main.cpp`:保留原 Params+Genetic+saveResult 逻辑(不调 Solve)—— 见下方 rationale。

**Rationale —— CLI 为什么不调 Solve:** Paper 1 的 `FileHelper::saveResult` 需要活的 `Genetic&`(调其 `saveResults` 方法)和 `Params&`(为 metadata)。如果 CLI 先 `Solve` 再 saveResult,就得 rebuild Params+Genetic,GA 初始化重跑一遍,2x 浪费。T1.5 解耦 saveResult 之前,CLI 走原样。Library caller(test/glue layer)用 `Solve`,得到 Individual 后自己序列化。

**`Instance &` 非 const:** 计划里希望 const-correct,但 Genetic/Params 构造函数存 non-const `Instance &` 引用,Paper 1 API 约束。要 const 化须改 Genetic/Params/LocalSearch/Population —— 超出 T1.4,推到未来 cleanup。Header 注释写明这是 API 约束,非语义 mutation。

**Build:** 100% 通过;api/hgsadc_sbc.cpp 被 GLOB_RECURSE pick up。

---

## Paper 1 pre-existing runtime bugs (2026-04-22 已修 2 个)

### Bug #1 (已修):`LocalSearch::run` 的 move_list-after-erase 越界

**文件:** `LocalSearch.cpp:37-49`(上游) / `src/hgs/local_search.cpp`(paper3)

**根因:**
```cpp
int index = getRand(move_list.size());
EduOp edu_op = move_list[index].first;
...
move_list.erase(move_list.begin() + index);  // ← 先删了
...
while (...) {
  executeAndDisplayMove(edu_op, educated_ind, move_list[index].second);  // ← 越界:erase 后 move_list[index] 读过界
  ...
}
```
当 `index == size - 1` 且 outer loop 走入 inner while(第一次 move 改进了 obj)时,`move_list[index]` 读超过 end()。Debug `_GLIBCXX_ASSERTIONS` 精确抓;Release 下越界读多数触发 core dump。

**修复:** erase 之前 cache `.second`:
```cpp
std::string op_name = move_list[index].second;
move_list.erase(move_list.begin() + index);
... executeAndDisplayMove(edu_op, educated_ind, op_name);
```

### Bug #2 (已修):`Individual::fixZeroLoading` 的 find_if with size < 2

**文件:** `Individual.cpp:287`(上游) / `src/core/individual.cpp`(paper3)

**根因(ASan 抓):**
```cpp
auto zeroLoadingIt = std::find_if(newScheme.begin() + 1, newScheme.end() - 1, ...);
```
当 `newScheme.size() < 2` 时,`begin()+1 > end()-1`,`find_if` iterator 直接越过 `end()` 然后 `*first` 读 one-past-the-end。ASan 日志里栈顶是 `std::__shared_ptr<RepositionSchemeTRK>::__shared_ptr(const&)`,copy 了越界的 shared_ptr。

**修复:** 开头加 guard:
```cpp
if (newScheme.size() < 2) { return; }
```

### Bug #3 (已修):`combineTheConsecutiveDuplicateNode` short-circuit order

**文件:** `helpers/Utils.cpp:759`(上游) / `src/utils/utils.cpp`(paper3)

**根因:** 原代码
```cpp
if (route[0] == 0 && route[1] == 0 && route.size() == 2) { continue; }
```
short-circuit 顺序错:先访问 `route[0]`、`route[1]`,再检查 `route.size() == 2`。当 `route.size() < 2` 时 `route[0]` 或 `route[1]` 越界。Debug `_GLIBCXX_ASSERTIONS` 抓到;Release 下静默读越界多数没触发 crash(但时序差异下偶发 core dump)。

**修复:** size 检查放 short-circuit 最前:
```cpp
if (route.size() == 2 && route[0] == 0 && route[1] == 0) { continue; }
```

**定位过程:** 用 `src/utils/debug_abort_hook.cpp`(SIGABRT + set_terminate handler,调 `backtrace_symbols_fd`)在 Debug build 抓栈。只在 executable target 直接 link(不放 static library,避免 linker elimination 把 static init 对象扔掉)。Debug build 启用 `-rdynamic` 让 symbol 在 backtrace 里可读。栈顶:`vector<int>::operator[]` → `combineTheConsecutiveDuplicateNode` → `Individual::buildIndividual` → `Individual::Individual(route)` → `LocalSearch::move_9` → GA 主循环。

### 三 bug 修复后综合稳定性(2026-04-22)

| 配置 | 结果 |
|---|---|
| 上游 Release(BRPWR-HGSADC-SBC/build) | 10/10 ✓ |
| 上游 Debug(build-debug,`_GLIBCXX_ASSERTIONS`) | 10/10 ✓ |
| 上游 ASan(build-asan) | 3/3 ✓ |
| paper3 Release(build-release) | 10/10 ✓ |
| paper3 Debug(build,with hook) | 20/20 ✓ |
| paper3 library smoke(`Solve()`) | ✓ obj=262.17 |

所有 build 类型全部跑通;越界问题全部消除。

### 诊断过程

1. 从 paper3 smoke test "BUILDING INITIAL POPULATION" 崩开始(2026-04-21)。
2. 确认不是 T0/T1 重构引起:在未经重构的 `BRPWR-HGSADC-SBC/` 独立 build Release 并用 `small.sh` exact 参数 `-ns 10 -i 1 -edu 40 -tb 7200`,同样 core dump。
3. Debug build assertion message 指向 `std::pair<std::function<Individual(Individual&)>, std::string>` vector `operator[]` 越界 → 搜到 `LocalSearch.cpp:17` 的 move_list,发现 erase-then-[index] bug。
4. 修 bug #1 后上游 Release 仍崩在 INITIAL POPULATION,ASan build 抓到栈顶是 `fixZeroLoading` 的 `find_if` 读越界,`newScheme.size() < 2` 时 begin+1 > end-1。修 bug #2。
5. 修完两 bug:上游 Release 10/10 稳定,paper3 Release 20/20 稳定,paper3 library smoke `Solve()` 返回 262.17 ✓。

---

## ⚠ Paper 1 pre-existing runtime bug (2026-04-21 发现,2026-04-22 已修 2/3)

**症状:** 跑 10 站 Paper 1 instance(`-ns 10 -i 1`)在 `Genetic::run()` 的 `population.generateInitialPopulation(params)` 里崩溃,`"----- BUILDING INITIAL POPULATION -----"` 打印后 core dump。

**Debug build:** `_GLIBCXX_ASSERTIONS` 报 `vector::operator[]` index out of bounds,栈里是 LS operators 列表(`std::pair<std::function<Individual(Individual&)>, std::string>`)。

**Release build:** 同样 core dump(无 assertion 详细信息)。

**确认不是我的改动:** 用原始 `/home/runqiu/brp-series/BRPWR-HGSADC-SBC/` **未经 Paper 3 重构**的源码,用 `cmake Release` 独立 build 一份原 executable,在正确 CWD (`BRPWR-HGSADC-SBC/build-test/`) 下跑 `-ns 10 -i 1 -noimp 200 -tl 30`,**同样在 "BUILDING INITIAL POPULATION" 阶段 core dump**。

**结论:** Paper 1 **pre-existing bug**,与 T0.4/T1.1-T1.6 所有重构无关。重构只动 API/config 层,algorithm 内部文件原样保留。

**阻塞项:**
- T1.7 station-subset invariants 验证(需要 `Solve` 能跑成功才能测 cluster 子集)
- T1.9 library smoke test(同)

**推荐 user 行动:**
- 定位 `Population::generateInitialPopulation` 或其调用的 LS 初始化里的 vector 越界。
- 观察:原代码 `small.sh` 用 20 个 run/instance loop,不知道是否每次都这样失败还是偶发。
- 如果是原 Paper 1 运行脚本漏了某个 flag/环境变量,补齐。

**不阻塞项(可继续推):** T1.8 CMake library/CLI 拆分、Tier 2 glue stubs、Tier 3 skeleton、D4 已由文献解决。

---

## T1.6 RNG thread-safety 核查 (2026-04-21 完成)

**核查结果:**
- `Params::ran` (`std::mt19937`) 是 Params instance member,**非 static/global**。
- 所有 RNG 用点遍历(grep 全 codebase):全部走 `params.ran`:
  - `params.ran()` 3 处(individual.cpp)
  - `dist(params.ran)` / `dis(params.ran)` / `distr(params.ran)` 各处(genetic.cpp/population.cpp/local_search.cpp)
- Params.cpp 构造默认 time-based seed。

**新增可重现性支持:**
- `AlgorithmConfig::seed` 字段(`std::optional<unsigned>`,nullopt = 原时间 seed,set = 固定 seed)。
- `Solve(instance, cfg)` 和 CLI main.cpp 在构造 Params 后,如 `seed.has_value()`,调 `params.ran.seed(*cfg.algo.seed)` 覆盖。
- CLI 新增 `-seed / --random_seed`(默认 -1,负数 = time-based)。

**Thread-safety 结论:** 每个线程(或进程 worker)拥有独立 Params instance 即线程安全。Paper 3 的 ProcessPoolExecutor 架构天然满足。

**Build:** 100% 通过。

---

## T1.7 Station-subset invariants 验证 (2026-04-22 完成,Release 稳定)

**静态审查(2026-04-21):** 见下方。

**运行时验证(2026-04-22,bug #1/#2 修完后):**
- paper3 Release 20 次 CLI smoke `-ns 10 -i 1 -edu 40 -tb 7200 -noimp 6000` 全过,GA 6200-13700 iter 收敛到 260.49。
- library smoke `Solve(instance, cfg)` 返回 Individual (obj=262.17),Individual bestSol 成功构造。
- Paper 1 原 200 站/10 站 instance 用完整 instance 跑都通过。

**未在此阶段执行(cluster subset 级别):** 还没写脚本采样 40 站子集 → in-memory ctor → Solve。但静态审查已确认 algorithm 内部无 "nbClients = 全网" 假设,D1 实验(W1 末期)会做实质 subset 跑动。

**静态审查(2026-04-21):**
- `src/problem/instance.cpp`:`readDissatisTable/readPriorityTable/readPriorityTableR` 里 `for (int i = 1; i <= nbClients; ++i)` —— **按 in-memory ctor convention,caller 已保证 nbClients = cluster-size,这些循环遍历的是 cluster 局部 index**。OK。
- 其他文件(`individual.cpp`、`genetic.cpp`、`population.cpp`、`local_search.cpp`)的 nbClients 循环同理,只要 caller 把 nbClients 设成 cluster-size 就 OK。**没有发现依赖 "nbClients = 全网 stations" 的 hardcoded 引用。**

**决议:** 静态审查通过。运行时验证 deferred 到 Paper 1 bug 修复之后。

---

## T1.8 CMake library + CLI 双 target (2026-04-21 完成)

**改动:** `cmake/Library.cmake` 从单 executable 改为 library + CLI 双 target:
- `add_library(hgsadc_sbc_lib STATIC ${HGSADC_SBC_SOURCES})` — 包含 src/ 下全部 .cpp。
- `add_executable(hgsadc_sbc main.cpp)` + `target_link_libraries(hgsadc_sbc PRIVATE hgsadc_sbc_lib)` — CLI 薄壳。
- `target_include_directories(hgsadc_sbc_lib PUBLIC include/)` — 让下游 caller(tests、glue layer)直接 include 导出 header。

**验证:** clean rebuild。产物:
- `build/pipeline/routing/hgsadc_sbc/libhgsadc_sbc_lib.a` ✓
- `build/pipeline/routing/hgsadc_sbc/hgsadc_sbc` ✓

**下游 caller 模式:** `target_link_libraries(<target> PRIVATE hgsadc_sbc_lib)` 自动获得 include path。

---

## T1.9 Library smoke test (2026-04-22 完成)

**新文件:**
- `paper3/tests/hgsadc_sbc_smoke.cpp` — 接受 `<instance_dir> [nbStns] [nbInst]`,从文件构造 Instance → 调 `Solve()` → 打印返回的 Individual。
- `paper3/tests/CMakeLists.txt` — `add_executable(hgsadc_sbc_smoke ...)`,link `hgsadc_sbc_lib`。
- `paper3/CMakeLists.txt` 加 `add_subdirectory(tests)`。

**验证(2026-04-22 在 bug #1/#2 修完后):**
- Build 通过,`hgsadc_sbc_smoke` executable 产出 ✓
- `[smoke] loading instance 10_1` → `[smoke] instance loaded (nbClients=10)` → `[smoke] calling Solve()` → GA 314 iter 收敛 → `[smoke] Solve() returned; Paper 1 runtime bug appears fixed.` ✓
- Objective 262.17,与 CLI(260.49)在同样 10 站 instance 跑的 order 一致(轻微差别因 CLI 用 `-noimp 6000`,smoke 用 `-noimp 100`)。
- **symbol 级 + 端到端均通过**

---

## Tier 2 glue layer stubs (2026-04-21 完成)

**新文件:**
- `paper3/pipeline/glue/__init__.py`
- `paper3/pipeline/glue/eudf_loader.py` (T2.1)
  - `StationEUDFData` dataclass(dissat_table / linear_diss / bcrf / bcrfr)
  - `load_station_eudf()`、`load_instance_eudf()`(memoized via lru_cache)、`load_time_matrix()` 签名
  - 注释引用 Kaspi 2017 作为 linear_diss 凸下包络的来源
- `paper3/pipeline/glue/unit_converter.py` (T2.2)
  - `SECONDS_PER_MINUTE = 60` 常量
  - `minutes_to_seconds` / `seconds_to_minutes`(标量)
  - `matrix_minutes_to_seconds` / `matrix_seconds_to_minutes`(NumPy)
  - T2.2 是唯一 fully implemented 的 stub,因为逻辑简单
- `paper3/pipeline/glue/cluster_serializer.py` (T2.3)
  - `ClusterInstance` dataclass 定义了"cluster → 传给 HGSADC-SBC in-memory ctor"的数据 contract,与 `include/problem/instance.hpp` 里的 caller convention 严格对应
  - `serialize_cluster()` 签名 + 责任清单(sub-matrix 提取、global→local ID 重映射、unit conversion、depot 占位)

**W2 scope:** load_* / serialize_cluster 实体实现。

---

## Tier 3 E-ATS skeleton (2026-04-21 完成)

**新文件:**
- `paper3/pipeline/clustering/hgs_euc/include/evaluation/eats.hpp` — placeholder `namespace brpclust::evaluation::eats` + `SelectActivatedTransfersExtended()` 声明(签名留到 W2)
- `paper3/pipeline/clustering/hgs_euc/include/evaluation/eats_utils.hpp` — placeholder `namespace brpclust::evaluation::eats_utils`

**文档化了 W2 要做的事:**
- 三类 transfer 对应三条 cache
- 每个 cluster accept transfer 时增量重算 cluster_time = MSS + depot_penalty + repair_time
- 保持 Paper 2 两阶段形状(Phase 1 priority queue 排序 / Phase 2 m-th marginal rescoring)

**Build 影响:** 无(仅 header 声明,未被 include,不影响 link)。

---

## W1 总结 (2026-04-21 end-of-day)

| Task | Status | Notes |
|---|---|---|
| T0.1 | ✓ | paper3/ 顶层目录 + superbuild CMakeLists |
| T0.2 | ✓ | Vendor Paper 1 |
| T0.3 | ✓ | Vendor Paper 2 hgs_uc → hgs_euc(目录改名,内部未改) |
| T0.4 | ✓ | hgsadc_sbc 目录重构到 include/ + src/,PascalCase → snake_case |
| T1.1 | ✓ | Args namespace → SolverConfig(3 个 sub-struct + optional sentinel cleanup) |
| T1.2 | ✓ | instance_dir 参数化 |
| T1.3 | ✓ | in-memory Instance ctor |
| T1.4 | ✓ | library API wrapper(Solve free function) |
| T1.5 | ✓ | 零改动:library 已 opt-in,CLI 继续 Paper 1 行为 |
| T1.6 | ✓ | RNG thread-safety 验证 + seed 字段 + CLI `-seed` |
| T1.7 | ◐ | 静态审查通过;运行时 blocked on Paper 1 bug |
| T1.8 | ✓ | CMake library + CLI 双 target |
| T1.9 | ◐ | Link 级验证通过;运行时 blocked on Paper 1 bug |
| T2.1-T2.3 | ✓ | Python glue stubs(T2.2 fully implemented;T2.1/T2.3 签名 only) |
| T3.1 | ✓ | eats.hpp / eats_utils.hpp placeholder |
| T3.2 | ✓ | experiments/validation/ 已在 T0.1 建好(d1/d2/d3 目录) |
| D1 | ⏸ | 需要 Paper 1 bug 修掉才能跑 |
| D2 | ⏸ | 诊断 D1 输出,同上 |
| D3 | — | W2 scope(E-ATS 实现后) |
| D4 | ✓ | 已由 Kaspi et al. (2017) §3-§4 直接回答,不需实验 |

**给 user 的 top-priority action(明天起床先看):**

**Paper 1 `Population::generateInitialPopulation` 的 pre-existing runtime bug 必须先定位。** 现象:跑任何 Paper 1 instance(10 站足以复现)都在 `"----- BUILDING INITIAL POPULATION -----"` 打印后,vector `std::pair<std::function<Individual(Individual&)>, std::string>` operator[] 越界崩溃。这个 pair-of-function-and-string 看起来是 Local Search operator 列表(name + 函数)。

**建议调查路径:**
1. 看 `Population::generateInitialPopulation` (`paper3/pipeline/routing/hgsadc_sbc/src/hgs/population.cpp`) 里是否有 `operators[...]` 这样的访问。
2. 看 `LocalSearch` 或 `Genetic` 构造时有没有 operators vector 初始化,是不是 size 和后续 access 不匹配。
3. 用 gdb / lldb 跑 smoke test 拿到完整栈。

调用脚本:
```bash
cd /home/runqiu/brp-series/paper3
/home/runqiu/brp-series/paper3/build/tests/hgsadc_sbc_smoke \
  /home/runqiu/brp-series/BRPWR-HGSADC-SBC/Instances 10 1
```

或用 CLI:
```bash
mkdir -p /tmp/wd && cd /tmp/wd
/home/runqiu/brp-series/paper3/build/pipeline/routing/hgsadc_sbc/hgsadc_sbc \
  -idir /home/runqiu/brp-series/BRPWR-HGSADC-SBC/Instances -ns 10 -i 1 -seed 42
```

Bug 修好后,T1.7/T1.9/D1/D2 可以顺序跑通,W1 闭环。


## T1.5 output 路径 opt-in 验证 (2026-04-21 完成,零改动)

**验证:** 无需代码改动,因为:
- Library path (`Solve`):**不**调用 `FileHelper::saveResult`,**不**依赖任何 `../Solutions/` 路径(见 src/api/hgsadc_sbc.cpp)。Library caller 拿到 `Individual` 后自己决定怎么用。
- CLI path (main.cpp):仍然调 `saveResult`,保持 Paper 1 原有 `../Solutions/<date>/` 行为(相对 CWD)。
- `FileHelper::saveResult` 签名已在 T1.1 扩展为显式接收 `nbTrk/nbRpm/timeBudgetSec`,不再从任何 global 读。现仅在 `main.cpp` 单点调用。

**未做:** 没加 `--output_dir` CLI 参数。保持 Paper 1 CLI 行为不变(避免 scope creep)。Library caller 不受此影响。

**可留意:** 如果未来要让 CLI 输出目录可配置,在 cli_args.cpp 加一个 `-odir` option,返回扩展 struct 给 main。目前无此需求。

---

## Routing refactor R1-R7 (2026-04-22 完成)

在 Paper 1 bug 修完、smoke test 稳定后对 routing 模块做系统性 refactor。目标:命名一致、模块边界清晰、为 W2+ 的 E-ATS 和 glue 实质实现留出干净接口。仅动 paper3/pipeline/routing/hgsadc_sbc/,上游 BRPWR-HGSADC-SBC/ 未动。每一步跑 Release+Debug+ASan smoke 对齐 obj=262.17/314 iter 基线,0 行为漂移。

**R1 — 死代码清理**
- 删 `display2DVector`、`ReachableListCandidateTRK::deliveryQuantityB` 字段(及 3 处算术依赖,0-x 化简为 -x)、`executeAndDisplayMove` wrapper(inline 到两个 call sites);清注释块(`newRouteB`/`educateAndRepair`/`displayAnIndividual()`)。
- `Population::adjustmentBasedOnProportion` 返回类型 `double` → `void`(返回值从未被使用)。
- 标记但保留:LocalSearch 内层 EDU 循环 `edu_op(educated_ind)` 返回值被丢弃 ——Paper 1 原行为,可疑但不改,加注释说明。

**R2 — 命名统一 + 魔数提取**
- Gender-inclusive 全仓库改名:`repairman/Repairman/repairmen/Repairmen` → `repairer/Repairer/repairers/Repairers`(覆盖代码 / 注释 / 输出字符串;CLI `num_repairer` 已是对的)。
- `TRK/RPM` 缩写 → `Truck/Repairer` 全词:类名(`RepositionSchemeTruck/Repairer`、`ReachableListCandidateTruck`)、typedef(`TruckSchemePtr/RepairerSchemePtr/SchemePtr`)、字段(`chromTruck/chromRepairer`、`routeTruck/routeRepairer` 等)、局部变量、方法名(`greedyAssignmentForRepairer`、`repairerSchemeAmendment`、`assignRepairerScheme`)。
- 计数字段统一:`nbVehicles/nbRepairmen/nbTrk/nbRpm` → `nbTrucks/nbRepairers`(复数化匹配 `nbStations/nbClients` 规范)。
- 容量字段清名:`truckUQ/truckBQ` → `truckUsableOnboard/truckBrokenOnboard`。
- `dissatisFaction` → `dissatisfactions`(修大小写错误)。
- `timeBudget`/`timeLimit` 消歧:per-route 的 `timeBudget` → `routeTimeBudget`;GA wall-clock 的 `timeLimit` → `gaTimeLimit`(CLI 长名同步 `-tl/ga_time_limit`)。
- 魔数抽出 `include/core/constants.hpp`:`REPAIRER_SPEED_FACTOR = 1.68`(repairer 速度因子,原散布 10 处)、`OBJ_DISSAT_WEIGHT = 2.0`、`OBJ_EMISSION_WEIGHT = 0.06`、`OBJ_TIME_WEIGHT = 1e-8`(目标函数权重,原硬编码)。

**R3 — 函数合并**
- `unSatUpdate` + `unSatUpdateOverwrite` 两个几乎相同的 15 行函数 → 单一 `unSatUpdate(..., UnsatMergeMode mode = Accumulate)`,带 enum 参数。
- `Instance` 两个 ctor(file-based / in-memory)共享字段赋值 → 抽 `initScalarFields(int, std::optional<double>)` private helper。
- R3.3(`greedyAssignmentForTrucks/Repairer` 合并)评估后放弃 —— 零值过滤逻辑差异大,模板化反而伤可读性。

**R5 — utils.cpp 拆分(777 行的 catch-all 解体)**
- 新建 `scheme/scheme.{hpp,cpp}`:19 个 scheme 构造/amend/unsat 相关函数全部搬迁(`assignTruckScheme/assignRepairerScheme/greedyAssignment/getMaxOpTime/routeAdjustment/adjust*/assign*Quantities/load*/unload*/suppLoad*/truckSchemeAmendment/repairerSchemeAmendment/unSatUpdate/extraUpdate`)。
- `SchemePtr/TruckSchemePtr/RepairerSchemePtr` typedef 移到 `core/reposition_scheme.hpp`(与结构体同居,不再借 utils.hpp)。
- `utils/utils.{hpp,cpp}` 瘦身:从 777 行 → 29 行,只保留 `getPriority/getPriorityR/combineTheConsecutiveDuplicateNode`(真 utility)。
- `include/scheme/` 作为新模块,保持 CMake glob 自动 pick up(`cmake/Sources.cmake` 无需改)。

**R6 — `EvalIndiv` 拆分(域 vs HGS)**
- `EvalIndiv` 原 13 字段混合"解代价"(域)和"种群排名中间量"(HGS)。
- 拆成两个 struct:
  - `EvalIndiv`:域指标(cost/emission/route time/feasibility/dissatisfactions),9 字段,算法无关。
  - `HgsStats`:HGS 专属(biasedFitness/similarity/rankSim/rankFit),4 字段,仅 `Population::updateAllBiasedFitness/getBiasedFitness/getBinaryTournament` 读写。
- `Individual` 持有两个成员 `eval`(域) + `stats`(HGS)。
- `HgsStats` 放在 `core/individual.hpp` 而非 `hgs/`,header 注释写明是 HGS 算法的槽位,只因 C++ 成员访问需要 O(1)(避免 Population 并行 vector 的排序麻烦)。
- `population.cpp` 13 处 `.eval.{biasedFitness,similarity,rankSim,rankFit}` → `.stats.*`。

**R7 — `Params`/`HgsParams` 拆分(深度解耦)**
- 原 `problem/params.hpp` 塞着 `AlgorithmParameters`(7 字段 GA 超参)+ `Params::itEDU`(GA 超参),15-参数 ctor。
- 新建 `include/hgs/hgs_params.hpp`:`HgsParams` struct 聚合 8 个 HGS 字段(`mu/lambda/nbIterPenaltyManagement/targetFeasible/nbIterNoImp/itEDU/penaltyCapacity/gaTimeLimit`),全部带默认值。
- `Params` 瘦身为纯 BRPWR 域:`nbClients/nbTrucks/nbRepairers/vehicleCapacity/repairTime/loadingTime/routeTimeBudget`,加一个 `HgsParams hgs` 成员 + 运行期 `startTime/ran`;ctor 从 15 参数降到 8 参数(7 个域 + 1 个 HgsParams 聚合)。
- 全仓库 `.ap.` → `.hgs.`、`params.itEDU` → `params.hgs.itEDU`、`hgs.timeLimit` → `hgs.gaTimeLimit`。
- `main.cpp` / `api/hgsadc_sbc.cpp` 显式从 `cfg.algo` 填 `HgsParams`,`SolverConfig::AlgorithmConfig::timeLimit` 同步改 `gaTimeLimit`;CLI 长名 `timeLimit` → `ga_time_limit`(`-tl` 短名保留)。
- 副产品:`SolverConfig::effectiveTimeBudget()` → `effectiveRouteTimeBudget()`、`defaultTimeBudgetForSize()` → `defaultRouteTimeBudgetForSize()`。

**验证矩阵(每步骤都跑完整)**

| 构建 | obj | 迭代 | 状态 |
|---|---|---|---|
| Release | 262.17 | 314 | ✓ 与 R0 基线一致 |
| Debug(`_GLIBCXX_ASSERTIONS`) | 262.17 | 314 | ✓ |
| ASan | 262.17 | 314 | ✓ 无内存问题 |

**最终模块结构**

```
include/
  api/       hgsadc_sbc.hpp                    # 库外入口
  config/    cli_args, solver_config           # 用户配置
  core/      alias, constants(新), individual, rep_info, reposition_scheme, station
  hgs/       genetic, hgs_params(新), local_search, population
  problem/   instance, params(瘦身)
  scheme/    scheme(新)                         # scheme 构造
  utils/     cmdparser, file_helper, sort_helper, time_helper, utils(瘦身)
```

`.cpp` 规模变化:`utils.cpp` 777 行 → 29 行(搬去 scheme.cpp 739 行);`params.cpp` 19 行 → 15 行;其他文件微调。总行数持平,结构清晰度大幅提升。

**修改面:** 全 paper3 copy;上游 `BRPWR-HGSADC-SBC/` 未动(仅保留 2026-04-22 的 Bug #1/#2/#3 修复)。

---

## W1 closure status (2026-04-22)

Paper 1 pre-existing bugs 三个已修(见前面 Bug #1/#2/#3),routing refactor R1-R7 完成,原先 blocked 的 T1.7/T1.9 runtime 验证通过。更新后的完成度:

| Task | 状态 | 备注 |
|---|---|---|
| T0.1–T0.4 | ✓ | 目录/vendoring 完成 |
| T1.1–T1.6 | ✓ | 同 W1 总结 |
| T1.7 | ✓ | 静态审查 + Release 20 次 smoke + lib `Solve` 运行时验证通过(bug 修后) |
| T1.8 | ✓ | library + CLI 双 target |
| T1.9 | ✓ | smoke obj=262.17 / 314 iter,一致基线 |
| T2.1–T2.3 | ✓ | stubs;T2.2 full impl,T2.1/T2.3 签名(W2 实体实现) |
| T3.1–T3.2 | ✓ | placeholders + 目录 |
| **Bug #1/#2/#3** | ✓ | Paper 1 pre-existing 越界 bug 三处修完(2026-04-22;#1/#2 是 iterator / vector 读越界,#3 是 short-circuit 顺序错导致的 index 越界) |
| **Routing refactor R1-R7** | ✓ | 系统性重构完成(2026-04-22,见上节) |
| D1 | ✓ | 2026-04-22 完成;8 × 5 = 40 runs all PASS(见下节) |
| D2 | ✓ | 2026-04-22 完成;0/40 invariant violations(同 D1 driver 内嵌) |
| D3 | — | W2 scope(E-ATS 实现后) |
| D4 | ✓ | Kaspi 2017 直接回答,不需实验 |

---

## D1 / D2 运行(2026-04-22 完成)

**Setup 偏离:** v1 plan 原设计是 20 disjoint × 40 = 800 station-slot,但 200 站 base instance 不够。和 user 确认"cluster disjointness 是项目基本原则",缩配置为 **8 disjoint × 25 = 200(精确 partition)× 5 seeds = 40 runs**。更大的 800 站 instance 生成放到 W3+ roadmap。

**Driver:** `experiments/validation/d1_small_cluster_stability/d1_runner.cpp`。单一 C++ 可执行,同时产出 D1 质量指标 CSV 和 D2 invariant 检查 CSV。

- 加载 base 200_1 Instance(file-based ctor)
- `partitionClusters(200, 8, 25, seed=42)`:shuffled 1..200,切 8 份,每份排序
- `makeSubInstance(base, cs)`:25 站子集 → (K+1)×(K+1) dist_mtx + 26-entry networkInfo + dissatTable + 2 priority tables → T1.3 in-memory ctor
- Per cluster × per seed(100-104):
  - `SolverConfig` cfg:1 truck、1 repairer、cap 25、repair 300s、load 60s、routeTimeBudget 3600s、gaTimeLimit 60s
  - `Solve(subInstance, cfg)` 返回 `Individual best`
  - 记 wall-clock / obj / feasible / termination(timeout vs no-improvement)
  - 同时跑 4 项 D2 invariant 检查

**D1 pass criteria(all PASS):**

| 准则 | 结果 | 要求 |
|---|---:|---|
| cluster-median solve time | **0.301 s** | < 20 s ✅ |
| max per-cluster obj std % | **0.16 %** | < 5 % ✅ |
| feasibility | **40 / 40** | = 40 ✅ |

**Per-cluster 明细:**

| cluster | med_time | obj_mean | std % | feasible |
|---:|---:|---:|---:|---:|
| 0 | 0.390s | 902.148 | 0.16% | 5/5 |
| 1 | 0.236s | 1080.949 | 0.06% | 5/5 |
| 2 | 0.285s | 812.437 | 0.00% | 5/5 |
| 3 | 0.321s | 621.595 | 0.00% | 5/5 |
| 4 | 0.300s | 1279.264 | 0.00% | 5/5 |
| 5 | 0.280s | 651.722 | 0.00% | 5/5 |
| 6 | 0.301s | 959.988 | 0.00% | 5/5 |
| 7 | 0.332s | 666.454 | 0.00% | 5/5 |

6/8 cluster 的 5 个 seed 产出完全相同 obj(std=0),GA 在 25 站规模上基本 deterministic。40 run 全部 no_improvement 终止,无人撞 60s wall-clock。

**D2 pass:** 0/40 invariant violations。4 项检查全过:
- (1) sub-Instance `dist_mtx` shape = 26 × 26 ✓
- (2) 所有 truck/repairer route 均 depot-bookended(`scheme[0].station == 0 && scheme.back().station == 0`)✓
- (3) 所有 route node station ∈ [0, K]✓
- (4) 无 depot EUDF 查询(proxy:`eval.dissatisfactions.size() == K` on feasible)✓

**结论:**
- W1 至此闭环。T1.3 in-memory ctor 和 glue serialization 逻辑正确,未来 `paper3/pipeline/glue/cluster_serializer.py` 的完整实现以 `d1_runner::makeSubInstance` 为模板。
- 25 站集群 solver latency 0.3s,Stage B 20 并发毫无压力。如果 W2 pipeline 时序显示有余裕,可进一步紧 `nbIterNoImp` 或 `gaTimeLimit`。
- 更大 base instance(800 站)在 W3+ roadmap,不阻塞 dissertation v1。

**Artifacts:**
- `experiments/validation/d1_small_cluster_stability/report.md` — D1 报告
- `experiments/validation/d1_small_cluster_stability/d1_results.csv` — 40 行质量指标
- `experiments/validation/d1_small_cluster_stability/d1_cluster_samples.csv` — 8 × 25 = 200 行 `(cluster_id, rank, global_station_id)`
- `experiments/validation/d1_small_cluster_stability/d2_diagnostics.csv` — 40 行 × 4 invariant 列
- `experiments/validation/d2_depot_handling/report.md` — D2 报告
