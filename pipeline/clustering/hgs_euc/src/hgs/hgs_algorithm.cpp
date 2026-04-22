// language: cpp
#include "hgs/hgs_algorithm.hpp"

#include <fmt/format.h>
#ifdef HAS_OPENMP
#include <omp.h>
#endif

#include <algorithm>
#include <array>
#include <fstream>
#include <limits>
#include <utility>

#include "evaluation/cluster_evaluator.hpp"
#include "evaluation/solution_evaluator.hpp"
#include "exceptions/clustering_exceptions.hpp"
#include "hgs/hgs_utils.hpp"
#include "hgs/initialization.hpp"
#include "hgs/local_search_engine.hpp"
#include "hgs/population.hpp"
#include "utils/random_utils.hpp"
#include "utils/timer_utils.hpp"

namespace brpclust::hgs {
using ::Parameters;
using evaluation::ClusterEvaluator;
using evaluation::SolutionEvaluator;
using Timer = ::brpclust::utils::Timer;

namespace {
// Convert boolean parameter to EducationStrategy enum
EducationStrategy ToEducationStrategy(bool first_improvement) {
  return first_improvement ? EducationStrategy::kFirstImprovement
                           : EducationStrategy::kExhaustive;
}
}  // namespace

HGSAlgorithm::HGSAlgorithm(std::shared_ptr<const BikeClusteringProblem> problem,
                           Parameters params)
    : problem_(std::move(problem)),
      params_(std::move(params)),
      current_iteration_(0),
      iterations_without_improvement_(0),
      iterations_since_last_diversify_(0),
      best_objective_(-std::numeric_limits<double>::max()),
      improvement_anchor_(-std::numeric_limits<double>::max()) {
  // Initialize components
  eval_cache_ = std::make_shared<SolutionEvaluatorCache>(problem_);
  population_ = std::make_unique<Population>(eval_cache_);
  local_search_ = std::make_unique<LocalSearchEngine>(problem_);
}

Solution HGSAlgorithm::Run() {
  fmt::print("Starting HGS Algorithm...\n");

  // Initialize random seed for reproducibility
  const int config_seed = params_.GetRandomSeed();
  const unsigned int actual_seed =
      brpclust::utils::InitializeRandomSeed(config_seed);
  if (config_seed == 0) {
    fmt::print("Random seed: {} (auto-generated from system time)\n",
               actual_seed);
  } else {
    fmt::print("Random seed: {} (user-specified)\n", actual_seed);
  }

  // Start the algorithm timer
  algorithm_timer_.Start();
  local_search_->ResetStats();
  population_->ResetProfilingStats();

  // Open convergence log file (use path from parameters, defaults to cwd)
  const std::string& log_path = params_.GetConvergenceLogPath();
  std::ofstream convergence_log(log_path);
  if (!convergence_log.is_open()) {
    fmt::print("Warning: Could not open convergence log file: {}\n", log_path);
  }
  convergence_log << "iteration,best_objective,time_seconds,population_size,"
                  << "iter_time,evolve_time,selection_time,crossover_time,"
                  << "education_time,survivor_time,no_improvement\n";
  convergence_log.flush();  // Ensure header is written immediately
  fmt::print("Convergence log: {}\n", log_path);

  // Initialize population
  fmt::print("[PROFILE][main] Starting population initialization...\n");
  {
    Timer init_timer;
    Initialize();
    profiling_stats_.initialization_seconds += init_timer.ElapsedSeconds();
    fmt::print("[PROFILE][main] Population initialization: {:.3f}s\n",
               profiling_stats_.initialization_seconds);
  }

  // Set the initial best solution from population
  if (population_->GetSize() == 0) {
    throw exceptions::InitializationFailureException(
        "Population is empty after initialization - no valid solutions "
        "generated");
  }

  const auto best_opt = population_->GetBest();
  if (!best_opt.has_value()) {
    throw exceptions::EmptyPopulationException(
        "Cannot retrieve best solution after initialization");
  }

  const auto& eval_result = eval_cache_->GetEvaluation(*best_opt);
  best_objective_ = eval_result.objective_value;
  improvement_anchor_ =
      best_objective_;  // Initialize anchor for improvement tracking
  current_best_solution_ = *best_opt;

  // Main algorithm loop (while iter_no_imp < ItNI and cpu_time < Tmax)
  if (DebugLoggingEnabled()) {
    fmt::print("DEBUG: Entering main loop\n");
  }
  while (!ShouldTerminate()) {
    if (DebugLoggingEnabled()) {
      fmt::print("DEBUG: Starting iteration {}\n", current_iteration_);
    }
    Timer iteration_timer;
    // Snapshot the best objective at the start of this generation to apply
    // improvement logic correctly even if best gets updated within Evolve().
    const double prev_best_objective = best_objective_;

    // one iteration of parent selection, crossover, education, and survivor
    // selection
    if (DebugLoggingEnabled()) {
      fmt::print("DEBUG: Calling Evolve()\n");
    }

    // Save previous cumulative stats to compute per-iteration deltas
    const double prev_selection = profiling_stats_.selection_seconds;
    const double prev_crossover = profiling_stats_.crossover_seconds;
    const double prev_education = profiling_stats_.education_seconds;
    const double prev_survivor = profiling_stats_.survivor_seconds;

    Timer evolve_timer;
    Evolve();
    const double evolve_elapsed = evolve_timer.ElapsedSeconds();
    profiling_stats_.evolution_seconds += evolve_elapsed;

    // Compute per-iteration timing deltas
    const double iter_selection =
        profiling_stats_.selection_seconds - prev_selection;
    const double iter_crossover =
        profiling_stats_.crossover_seconds - prev_crossover;
    const double iter_education =
        profiling_stats_.education_seconds - prev_education;
    const double iter_survivor =
        profiling_stats_.survivor_seconds - prev_survivor;

    if (DebugLoggingEnabled()) {
      fmt::print("DEBUG: Evolve() completed\n");
    }

    // Check the best solution in the population and update if improved
    if (population_->GetSize() == 0) {
      throw exceptions::EmptyPopulationException(fmt::format(
          "Population became empty at iteration {}", current_iteration_));
    }

    const auto current_best = population_->GetBest();
    if (!current_best.has_value()) {
      throw exceptions::EmptyPopulationException(fmt::format(
          "Cannot retrieve best solution at iteration {}", current_iteration_));
    }

    const auto& current_eval_result = eval_cache_->GetEvaluation(*current_best);
    const double best_obj = current_eval_result.objective_value;
    const double threshold = params_.GetMinImprovementThreshold();

    if (best_obj > best_objective_) {
      // Always update global best if strictly better
      best_objective_ = best_obj;
      current_best_solution_ = *current_best;
      if (best_solution_callback_) {
        best_solution_callback_(*current_best);
      }
    }

    // Check if ACCUMULATED improvement since last reset is significant
    // Compare against anchor (best value when counter was last reset)
    // This allows small incremental improvements to accumulate
    const double improvement_from_anchor = best_obj - improvement_anchor_;
    const double improvement_ratio =
        (improvement_anchor_ != 0.0)
            ? improvement_from_anchor / std::abs(improvement_anchor_)
            : (improvement_from_anchor > 0 ? 1.0 : 0.0);

    if (improvement_ratio > threshold) {
      // Accumulated improvement exceeds threshold: reset counter and anchor
      iterations_without_improvement_ = 0;
      iterations_since_last_diversify_ = 0;
      improvement_anchor_ = best_obj;  // Update anchor to current best
    } else {
      // Not enough accumulated improvement: increment the counter
      iterations_without_improvement_ += 1;
      iterations_since_last_diversify_ += 1;
    }
    // diversification
    if (iterations_since_last_diversify_ >=
        params_.GetDiversifyIterationNumber()) {
      Timer diversify_timer;
      const double pre_diversify_best = best_objective_;
      Diversify();
      const double diversify_elapsed = diversify_timer.ElapsedSeconds();
      profiling_stats_.diversify_seconds += diversify_elapsed;

      // Check if diversification found a new best solution
      if (best_objective_ > pre_diversify_best) {
        fmt::print(
            "[PROFILE][HGS] Diversify found new best: {:.2f} -> {:.2f}, "
            "resetting NoImp counter\n",
            pre_diversify_best, best_objective_);
        iterations_without_improvement_ = 0;
        improvement_anchor_ = best_objective_;  // Update anchor too
      }

      fmt::print("[PROFILE][HGS] Diversify took {:.3f} seconds\n",
                 diversify_elapsed);
      iterations_since_last_diversify_ = 0;
    }
    current_iteration_++;

    // Progress report
    if (current_iteration_ % 100 == 0) {
      fmt::print("Iteration {}, Best: {}\n", current_iteration_,
                 best_objective_);
    }

    if (iteration_callback_) {
      iteration_callback_(current_iteration_, *population_);
    }

    const double iteration_elapsed = iteration_timer.ElapsedSeconds();
    profiling_stats_.iteration_total_seconds += iteration_elapsed;
    profiling_stats_.iterations_recorded += 1;
    profiling_stats_.iteration_max_seconds =
        std::max(profiling_stats_.iteration_max_seconds, iteration_elapsed);
    const double non_evolve = std::max(0.0, iteration_elapsed - evolve_elapsed);
    const double total_elapsed = algorithm_timer_.ElapsedSeconds();

    // Print EVERY iteration with elapsed time from start
    fmt::print(
        "[PROFILE][HGS] Iter {:5d}: {:.3f}s (evolve {:.3f}s) | Elapsed: "
        "{:.1f}s | Best: {:.2f} | NoImp: {} | Pop: {}\n",
        current_iteration_, iteration_elapsed, evolve_elapsed, total_elapsed,
        best_objective_, iterations_without_improvement_,
        population_->GetSize());

    // Log convergence data with per-iteration timing
    convergence_log << current_iteration_ << "," << best_objective_ << ","
                    << algorithm_timer_.ElapsedSeconds() << ","
                    << population_->GetSize() << "," << iteration_elapsed << ","
                    << evolve_elapsed << "," << iter_selection << ","
                    << iter_crossover << "," << iter_education << ","
                    << iter_survivor << "," << iterations_without_improvement_
                    << "\n";
    convergence_log.flush();  // Ensure data is written immediately
  }

  convergence_log.close();
  fmt::print("Convergence data saved to {}\n", log_path);

  Solution best_solution = current_best_solution_;

  // Final repair to ensure cluster size constraints are satisfied
  const int min_cluster_size = params_.GetMinClusterSize();
  const int max_cluster_size = params_.GetMaxClusterSize();
  hgs::utils::RepairClusterSizes(best_solution, problem_->GetDissimilarityMatrix(),
                                 min_cluster_size, max_cluster_size);

  // Verify cluster sizes after repair
  bool sizes_valid = true;
  for (size_t i = 0; i < best_solution.clusters.size(); ++i) {
    const int cluster_size = static_cast<int>(best_solution.clusters[i].station_ids.size());
    if (cluster_size < min_cluster_size || cluster_size > max_cluster_size) {
      fmt::print("WARNING: Cluster {} has {} stations (min={}, max={})\n",
                 i, cluster_size, min_cluster_size, max_cluster_size);
      sizes_valid = false;
    }
  }
  if (sizes_valid) {
    fmt::print("All cluster sizes within constraints [{}, {}]\n",
               min_cluster_size, max_cluster_size);
  }

  fmt::print("HGS Algorithm completed after {} iterations\n",
             current_iteration_);
  fmt::print("Total time: {:.2f} seconds\n", algorithm_timer_.ElapsedSeconds());
  const auto& final_eval_result = eval_cache_->GetEvaluation(best_solution);
  fmt::print("Best solution objective: {}\n",
             final_eval_result.objective_value);
  PrintProfilingSummary();

  return best_solution;
}

void HGSAlgorithm::Initialize() {
  fmt::print("Initializing population...\n");
  const int target_size = 4 * params_.GetMinSubpopulationSize();
  fmt::print("  Target: {} solutions (4 × min_population_size={})\n",
             target_size, params_.GetMinSubpopulationSize());
  GenerateAndEducate(target_size);
  fmt::print("Population initialized with {} solutions\n",
             population_->GetSize());
}

void HGSAlgorithm::GenerateAndEducate(const int count,
                                      const bool track_profile) {
  fmt::print("  [Init] Creating KMedoids instance...\n");
  const Timer kmedoids_create_timer;
  const KMedoids kmedoids(Problem().GetStations(),
                          Problem().GetDissimilarityMatrix(), Params());
  fmt::print("  [Init] KMedoids creation: {:.3f}s\n",
             kmedoids_create_timer.ElapsedSeconds());

  const int max_size = params_.GetMinSubpopulationSize() +
                       params_.GetOffspringNumberInOneGeneration();

  const bool use_parallel = params_.GetEnableParallelInitialization();

  // Determine education strategy for initialization
  // If thorough_initialization is enabled, use exhaustive strategy regardless
  const bool thorough_init = params_.GetThoroughInitialization();
  const auto strategy =
      thorough_init ? EducationStrategy::kExhaustive  // Truly exhaustive
                    : ToEducationStrategy(params_.GetFirstImprovement());

  if (thorough_init) {
    fmt::print(
        "  [Init] Using THOROUGH initialization:\n"
        "         - Exhaustive education (run each operator until no "
        "improvement)\n"
        "         - No time limit\n"
        "         - All operators enabled\n");
  }

  double total_generation_time = 0.0;
  double total_education_time = 0.0;
  double total_add_time = 0.0;
  double total_eval_time = 0.0;

#ifdef HAS_OPENMP
  if (use_parallel) {
    // === PARALLEL VERSION ===
    const int num_threads = params_.GetInitializationThreads();
    if (num_threads > 0) {
      omp_set_num_threads(num_threads);
    }
    const int actual_threads = omp_get_max_threads();
    fmt::print("  [Init] Parallel generation with {} threads...\n",
               actual_threads);

    // Pre-allocate storage for all solutions
    std::vector<Solution> all_solutions(count);
    std::vector<double> generation_times(count);
    std::vector<double> education_times(count);

    // Track best solution found across threads
    Solution best_solution_in_batch;
    double best_objective_in_batch = -std::numeric_limits<double>::infinity();

    // Derive a unique batch seed so that each GenerateAndEducate invocation
    // (initial population, diversification rounds) uses a distinct seed space.
    const unsigned int batch_seed = brpclust::utils::MixSeeds(
        brpclust::utils::GetGlobalSeed(),
        static_cast<unsigned int>(generation_batch_counter_));

    Timer parallel_timer;

#pragma omp parallel
    {
      // Each thread needs its own LocalSearchEngine (has internal state)
      LocalSearchEngine thread_local_search(problem_);

#pragma omp for schedule(static)
      for (int i = 0; i < count; i++) {
        // Deterministic per-iteration seeding: solution i always gets the same
        // RNG seed regardless of which thread executes it or how many threads
        // are active.  This is the key enabler for cross-machine / cross-vCPU
        // reproducibility.
        brpclust::utils::SeedThreadLocalRNG(
            brpclust::utils::MixSeeds(batch_seed, static_cast<unsigned int>(i)));

        Timer gen_timer;
        std::mt19937& rng = brpclust::utils::GetThreadLocalRNG();
        Solution solution = kmedoids.Run(100, &rng);
        generation_times[i] = gen_timer.ElapsedSeconds();

        // Repair cluster sizes before education
        hgs::utils::RepairClusterSizes(solution, problem_->GetDissimilarityMatrix(),
                                       params_.GetMinClusterSize(),
                                       params_.GetMaxClusterSize());

        // Educate with thread-local LocalSearchEngine
        // If thorough_init: unlimited time (0.0), enable all operators
        Timer edu_timer;
        thread_local_search.Educate(solution, strategy,
                                    thorough_init ? 0.0 : -1.0,
                                    thorough_init);  // enable_all_operators
        education_times[i] = edu_timer.ElapsedSeconds();

        // Store solution (each thread writes to unique index)
        all_solutions[i] = std::move(solution);
      }
    }

    // Restore main thread RNG to a deterministic state after the parallel
    // section.  This ensures the sequential evolution loop that follows starts
    // from the same RNG state regardless of thread scheduling.
    brpclust::utils::SeedThreadLocalRNG(
        brpclust::utils::MixSeeds(batch_seed, static_cast<unsigned int>(count)));

    const double parallel_elapsed = parallel_timer.ElapsedSeconds();

    // Aggregate timing stats
    for (int i = 0; i < count; i++) {
      total_generation_time += generation_times[i];
      total_education_time += education_times[i];
    }

    fmt::print("  [Init] Parallel phase complete: {:.3f}s ({} solutions)\n",
               parallel_elapsed, count);

    // Sequential phase: Add to population and find best
    Timer add_timer;
    for (int i = 0; i < count; i++) {
      population_->Add(all_solutions[i], true);  // defer_proximity_update

      // Track best solution
      Timer eval_timer;
      const auto& eval = eval_cache_->GetEvaluation(all_solutions[i]);
      total_eval_time += eval_timer.ElapsedSeconds();

      if (eval.objective_value > best_objective_in_batch) {
        best_objective_in_batch = eval.objective_value;
        best_solution_in_batch = all_solutions[i];
      }
    }
    total_add_time = add_timer.ElapsedSeconds();

    // Update global best if improved
    if (best_objective_in_batch > best_objective_) {
      best_objective_ = best_objective_in_batch;
      current_best_solution_ = best_solution_in_batch;
      if (best_solution_callback_) {
        best_solution_callback_(current_best_solution_);
      }
    }

    // Survivor selection
    population_->SelectSurvivors(max_size);

    if (track_profile) {
      profiling_stats_.generation_seconds += total_generation_time;
      profiling_stats_.generated_solutions += count;
      profiling_stats_.education_seconds += total_education_time;
      profiling_stats_.education_calls += count;
    }

  } else
#endif  // HAS_OPENMP
  {
    // === SEQUENTIAL VERSION ===
    double total_survivor_time = 0.0;

    for (int i = 0; i < count; i++) {
      if (i % 10 == 0 || i == count - 1) {
        fmt::print(
            "  [Init] Generating solution {}/{} (avg: gen={:.3f}s, "
            "edu={:.3f}s, eval={:.3f}s)...\n",
            i + 1, count, i > 0 ? total_generation_time / i : 0.0,
            i > 0 ? total_education_time / i : 0.0,
            i > 0 ? total_eval_time / i : 0.0);
      }

      Timer solution_timer;
      std::mt19937& seq_rng = brpclust::utils::GetThreadLocalRNG();
      Solution solution = kmedoids.Run(1000, &seq_rng);
      const double generate_elapsed = solution_timer.ElapsedSeconds();
      total_generation_time += generate_elapsed;
      if (track_profile) {
        profiling_stats_.generation_seconds += generate_elapsed;
        profiling_stats_.generated_solutions += 1;
      }

      // Repair cluster sizes before education
      hgs::utils::RepairClusterSizes(solution, problem_->GetDissimilarityMatrix(),
                                     params_.GetMinClusterSize(),
                                     params_.GetMaxClusterSize());

      // If thorough_init: unlimited time (0.0), enable all operators
      Timer education_timer;
      local_search_->Educate(solution, strategy, thorough_init ? 0.0 : -1.0,
                             thorough_init);  // enable_all_operators
      const double education_elapsed = education_timer.ElapsedSeconds();
      total_education_time += education_elapsed;
      if (track_profile) {
        profiling_stats_.education_seconds += education_elapsed;
        profiling_stats_.education_calls += 1;
      }

      Timer add_timer;
      population_->Add(solution, true);
      total_add_time += add_timer.ElapsedSeconds();

      Timer eval_timer;
      const auto& eval = eval_cache_->GetEvaluation(solution);
      total_eval_time += eval_timer.ElapsedSeconds();

      if (eval.objective_value > best_objective_) {
        best_objective_ = eval.objective_value;
        current_best_solution_ = solution;
        if (best_solution_callback_) {
          best_solution_callback_(solution);
        }
      }

      Timer survivor_timer;
      population_->SelectSurvivors(max_size);
      total_survivor_time += survivor_timer.ElapsedSeconds();
    }

    fmt::print("    - Total survivor select:  {:.3f}s ({:.3f}s avg)\n",
               total_survivor_time, total_survivor_time / count);
  }

  // Advance batch counter for next GenerateAndEducate invocation
  generation_batch_counter_++;

  // Rebuild proximity lists (already parallelized in Phase 2)
  Timer proximity_timer;
  population_->RebuildAllProximityLists();
  const double proximity_rebuild_time = proximity_timer.ElapsedSeconds();
  fmt::print("  [Init] Proximity lists rebuilt in {:.3f}s\n",
             proximity_rebuild_time);

  fmt::print("\n  [Init] Timing breakdown for {} solutions:\n", count);
  fmt::print("    - Total generation:       {:.3f}s ({:.3f}s avg)\n",
             total_generation_time, total_generation_time / count);
  fmt::print("    - Total education:        {:.3f}s ({:.3f}s avg)\n",
             total_education_time, total_education_time / count);
  fmt::print("    - Total population add:   {:.3f}s ({:.3f}s avg)\n",
             total_add_time, total_add_time / count);
  fmt::print("    - Total evaluation:       {:.3f}s ({:.3f}s avg)\n",
             total_eval_time, total_eval_time / count);
  const double total_tracked = total_generation_time + total_education_time +
                               total_add_time + total_eval_time +
                               proximity_rebuild_time;
  fmt::print("    - TOTAL (incl. proximity): {:.3f}s ({:.3f}s per solution)\n",
             total_tracked, total_tracked / count);
}

/**
 * The Evolve function implements one generation of the genetic algorithm:
 * 1. Parent Selection (delegated to Population)
 * 2. Crossover (genetic recombination)
 * 3. Education (local search optimization)
 * 4. Survivor Selection (population size control)
 *
 * Population Management (from Vidal et al. 2012):
 * - Population size ranges from μ (min) to μ + λ (max)
 * - λ represents "generation size" (buffer for population growth)
 * - When population reaches μ + λ, survivor selection removes excess to return
 * to μ
 * - Each Evolve() generates 2 offspring (fixed), but λ controls when selection
 * occurs
 */
void HGSAlgorithm::Evolve() const {
  const bool debug = DebugLoggingEnabled();
  if (debug) {
    fmt::print("DEBUG: Evolve - Selecting parents\n");
  }

  // ===== 1. Parent Selection =====
  // Uses binary tournament selection (implemented in Population class)
  // Batch selection is more efficient - computes biased fitness once for both
  // parents
  const Timer section_timer;
  const auto parents = population_->SelectRandomBatch(2);
  const auto& parent1 = parents[0];
  const auto& parent2 = parents[1];
  if (debug) {
    fmt::print("DEBUG: Evolve - parents selected\n");
  }
  profiling_stats_.selection_seconds += section_timer.ElapsedSeconds();

  // ===== 2. Crossover =====
  // Cluster-based crossover: inherits half-clusters from each parent
  if (debug) {
    fmt::print("DEBUG: Evolve - Starting crossover 1\n");
  }
  const Timer crossover_timer;
  auto offspring1 = hgs::utils::Crossover(parent1, parent2,
                                          problem_->GetDissimilarityMatrix(),
                                          problem_->GetNumStations(), debug);
  if (debug) {
    fmt::print("DEBUG: Evolve - Starting crossover 2\n");
  }
  auto offspring2 = hgs::utils::Crossover(parent2, parent1,
                                          problem_->GetDissimilarityMatrix(),
                                          problem_->GetNumStations(), debug);
  if (debug) {
    fmt::print("DEBUG: Evolve - Crossover completed\n");
  }
  profiling_stats_.crossover_seconds += crossover_timer.ElapsedSeconds();

  // ===== 2.5. Repair Cluster Sizes =====
  // Ensure offspring satisfy min/max cluster size constraints before education
  const int min_cluster_size = params_.GetMinClusterSize();
  const int max_cluster_size = params_.GetMaxClusterSize();
  hgs::utils::RepairClusterSizes(offspring1, problem_->GetDissimilarityMatrix(),
                                 min_cluster_size, max_cluster_size);
  hgs::utils::RepairClusterSizes(offspring2, problem_->GetDissimilarityMatrix(),
                                 min_cluster_size, max_cluster_size);

  // ===== 3. Education =====
  // Local search to optimize offspring (delegated to LocalSearchEngine)
  const Timer education_timer;
  const auto strategy = ToEducationStrategy(params_.GetFirstImprovement());
  local_search_->Educate(offspring1, strategy);
  local_search_->Educate(offspring2, strategy);
  const double education_elapsed = education_timer.ElapsedSeconds();
  profiling_stats_.education_seconds += education_elapsed;
  profiling_stats_.education_calls += 2;

  // ===== 4. Survivor Selection =====
  // Add offspring to population and maintain population size
  const Timer survivor_timer;
  population_->Add(offspring1);
  population_->Add(offspring2);

  // Remove the worst individuals based on biased fitness
  const auto max_size = params_.GetMinSubpopulationSize() +
                        params_.GetOffspringNumberInOneGeneration();
  const int pop_before = population_->GetSize();
  if (pop_before > max_size) {
    population_->SelectSurvivors(max_size);
  }
  const double survivor_elapsed = survivor_timer.ElapsedSeconds();
  profiling_stats_.survivor_seconds += survivor_elapsed;

  // Log if survivor selection took too long or didn't trigger
  if (survivor_elapsed > 0.1) {
    fmt::print("  [Evolve] Survivor selection: {:.3f}s (pop {} -> {})\n",
               survivor_elapsed, pop_before, population_->GetSize());
  }
}

void HGSAlgorithm::Diversify() {
  fmt::print("Diversifying population...\n");

  const int min_pop_size = params_.GetMinSubpopulationSize();
  const int elite_keep = std::max(1, min_pop_size / 3);
  const auto& current_solutions = population_->GetSolutions();
  const auto& current_ids = population_->GetSolutionIds();
  std::vector<std::pair<double, int>> ranked;
  ranked.reserve(current_solutions.size());
  for (int i = 0; i < static_cast<int>(current_solutions.size()); ++i) {
    const double obj =
        eval_cache_->GetEvaluation(current_solutions[i]).objective_value;
    ranked.emplace_back(obj, i);
  }
  std::sort(ranked.begin(), ranked.end(), [](const auto& lhs, const auto& rhs) {
    return lhs.first > rhs.first;
  });
  const int keep_count = std::min(elite_keep, static_cast<int>(ranked.size()));
  std::vector<Solution> elites;
  std::vector<int64_t> elite_ids;
  elites.reserve(keep_count);
  elite_ids.reserve(keep_count);
  for (int i = 0; i < keep_count; ++i) {
    const int idx = ranked[i].second;
    elites.push_back(current_solutions[idx]);
    elite_ids.push_back(current_ids[idx]);
  }
  const Timer restructure_timer;
  population_->ReplaceAll(elites, elite_ids);
  const double restructure_elapsed = restructure_timer.ElapsedSeconds();
  fmt::print("Retained {} elite solutions, regenerating...\n", keep_count);

  const int solutions_to_generate =
      std::max(0, (4 * min_pop_size) - keep_count);
  const Timer regenerate_timer;
  if (solutions_to_generate > 0) {
    GenerateAndEducate(solutions_to_generate);
  }
  const double regenerate_elapsed = regenerate_timer.ElapsedSeconds();

  fmt::print("Diversification complete. Population size: {}\n",
             population_->GetSize());
  fmt::print(
      "[PROFILE][HGS] Diversify detail: retain {:.3f}s, regenerate {:.3f}s ({} "
      "new "
      "solutions)\n",
      restructure_elapsed, regenerate_elapsed, solutions_to_generate);
  profiling_stats_.diversify_clear_seconds += restructure_elapsed;
  profiling_stats_.diversify_regen_seconds += regenerate_elapsed;
}

bool HGSAlgorithm::ShouldTerminate() const {
  // Stop if no improvement for ItNI iterations
  if (iterations_without_improvement_ >=
      params_.GetMaxIterationWithoutImprovement()) {
    fmt::print("Maximum iterations without improvement reached\n");
    return true;
  }

  // Check time limit using Timer utility
  if (algorithm_timer_.HasTimedOut(params_.GetTimeLimit())) {
    fmt::print("Time limit reached after {:.2f} seconds\n",
               algorithm_timer_.ElapsedSeconds());
    return true;
  }

  // Stop if maximum iterations reached
  if (current_iteration_ >= params_.GetMaxIteration()) {
    fmt::print("Maximum iterations reached\n");
    return true;
  }

  return false;
}

void HGSAlgorithm::UpdateBestSolution(const Solution& solution) {
  const auto& eval_result = eval_cache_->GetEvaluation(solution);
  if (eval_result.objective_value > best_objective_) {
    best_objective_ = eval_result.objective_value;
    current_best_solution_ = solution;
    // Call callback if set
    if (best_solution_callback_) {
      best_solution_callback_(solution);
    }
  }
}

/**
 * @brief Registers a callback function to be called after each iteration.
 * @param callback The callback function to register.
 */
void HGSAlgorithm::OnIteration(
    std::function<void(int, const Population&)> callback) {
  iteration_callback_ = std::move(callback);
}

void HGSAlgorithm::OnBestSolutionUpdate(
    std::function<void(const Solution&)> callback) {
  best_solution_callback_ = std::move(callback);
}

void HGSAlgorithm::PrintProfilingSummary() const {
  fmt::print("\n[PROFILE][HGS] === Timing Summary ===\n");
  fmt::print("[PROFILE][HGS] Initialization: {:.3f}s\n",
             profiling_stats_.initialization_seconds);
  const double iteration_total = profiling_stats_.iteration_total_seconds;
  const double evolve_total = profiling_stats_.evolution_seconds;
  const double other_total = std::max(0.0, iteration_total - evolve_total);
  const int iter_count = std::max(1, profiling_stats_.iterations_recorded);
  fmt::print("[PROFILE][HGS] Evolution (Evolve): {:.3f}s\n", evolve_total);
  fmt::print("[PROFILE][HGS] Non-evolve iteration work: {:.3f}s\n",
             other_total);
  fmt::print("[PROFILE][HGS] Diversification: {:.3f}s\n",
             profiling_stats_.diversify_seconds);
  fmt::print("[PROFILE][HGS]   - Clear stage: {:.3f}s\n",
             profiling_stats_.diversify_clear_seconds);
  fmt::print("[PROFILE][HGS]   - Regenerate stage: {:.3f}s\n",
             profiling_stats_.diversify_regen_seconds);
  fmt::print(
      "[PROFILE][HGS] Evolve breakdown "
      "(selection/crossover/education/survivor): "
      "{:.3f}s / {:.3f}s / {:.3f}s / {:.3f}s\n",
      profiling_stats_.selection_seconds, profiling_stats_.crossover_seconds,
      profiling_stats_.education_seconds, profiling_stats_.survivor_seconds);
  if (profiling_stats_.education_calls > 0) {
    fmt::print(
        "[PROFILE][HGS] Avg education call: {:.4f}s over {} calls\n",
        profiling_stats_.education_seconds / profiling_stats_.education_calls,
        profiling_stats_.education_calls);
  }
  fmt::print(
      "[PROFILE][HGS] Solution generation (k-medoids builds): {:.3f}s for {} "
      "solutions\n",
      profiling_stats_.generation_seconds,
      profiling_stats_.generated_solutions);
  fmt::print("[PROFILE][HGS] Avg iteration time: {:.3f}s ({} iterations)\n",
             iteration_total / iter_count,
             profiling_stats_.iterations_recorded);
  fmt::print("[PROFILE][HGS] Max iteration time: {:.3f}s\n",
             profiling_stats_.iteration_max_seconds);
  fmt::print("[PROFILE][HGS] Accounted runtime: {:.3f}s\n",
             profiling_stats_.initialization_seconds + iteration_total +
                 profiling_stats_.diversify_seconds);

  const auto& ls_stats = local_search_->GetStats();
  fmt::print(
      "\n[PROFILE][HGS][LS] Total education time: {:.3f}s across {} calls\n",
      ls_stats.total_seconds, ls_stats.education_calls);
  static constexpr std::array<const char*, kNumOperators> kOperatorNames = {
      "RelocateStation", "SwapStations",      "MergeSplitClusters",
      "RelocatePair",    "SwapPairForSingle", "SwapPairForPair"};
  for (int op = 0; op < kNumOperators; ++op) {
    if (ls_stats.operator_seconds[op] <= 0.0 &&
        ls_stats.operator_iterations[op] == 0) {
      continue;
    }
    const double avg =
        ls_stats.operator_successes[op] > 0
            ? ls_stats.operator_seconds[op] /
                  static_cast<double>(ls_stats.operator_successes[op])
            : 0.0;
    fmt::print(
        "[PROFILE][HGS][LS]   {:>20}: time {:.3f}s, successes {}, "
        "iterations {}, avg per success {:.4f}s\n",
        kOperatorNames[op], ls_stats.operator_seconds[op],
        ls_stats.operator_successes[op], ls_stats.operator_iterations[op], avg);
  }

  const auto& pop_stats = population_->GetProfilingStats();
  fmt::print(
      "\n[PROFILE][HGS][Population] SelectRandom: {:.3f}s over {} calls\n",
      pop_stats.select_random_seconds, pop_stats.select_random_calls);
  fmt::print(
      "[PROFILE][HGS][Population] SelectSurvivors: {:.3f}s over {} calls "
      "(removed {})\n",
      pop_stats.select_survivors_seconds, pop_stats.select_survivors_calls,
      pop_stats.select_survivors_removals);
  fmt::print(
      "[PROFILE][HGS][Population] ComputeBiasedFitness: {:.3f}s over {} calls "
      "(fitness {:.3f}s, diversity {:.3f}s, ranks {:.3f}s)\n",
      pop_stats.compute_biased_seconds, pop_stats.compute_biased_calls,
      pop_stats.compute_fitness_rank_seconds,
      pop_stats.compute_diversity_contrib_seconds,
      pop_stats.compute_diversity_rank_seconds);
  fmt::print(
      "[PROFILE][HGS][Population] Diversity distance: {:.3f}s across {} "
      "calls\n",
      pop_stats.diversity_distance_seconds, pop_stats.diversity_distance_calls);

  // ATS (cluster evaluation) profiling
  const auto& ats_stats = local_search_->GetATSStats();
  fmt::print(
      "\n[PROFILE][HGS][ATS] Total ATS evaluation: {:.3f}s across {} calls\n",
      ats_stats.total_evaluation_seconds, ats_stats.evaluation_calls);
  fmt::print("[PROFILE][HGS][ATS] Cache hits: {} ({:.1f}%%), misses: {}\n",
             ats_stats.cache_hits,
             ats_stats.evaluation_calls > 0
                 ? 100.0 * static_cast<double>(ats_stats.cache_hits) /
                       static_cast<double>(ats_stats.evaluation_calls)
                 : 0.0,
             ats_stats.cache_misses);
  fmt::print("[PROFILE][HGS][ATS] Max single evaluation: {:.4f}s\n",
             ats_stats.max_evaluation_seconds);
  if (ats_stats.cache_misses > 0) {
    fmt::print("[PROFILE][HGS][ATS] Avg evaluation (cache miss): {:.4f}s\n",
               ats_stats.total_evaluation_seconds /
                   static_cast<double>(ats_stats.cache_misses));
  }
  // Print time by cluster size (top 5 sizes by total time)
  if (!ats_stats.time_by_cluster_size.empty()) {
    std::vector<std::pair<double, int>> by_time;
    by_time.reserve(ats_stats.time_by_cluster_size.size());
    for (const auto& [size, time] : ats_stats.time_by_cluster_size) {
      by_time.emplace_back(time, size);
    }
    std::ranges::sort(by_time, std::greater<>());
    fmt::print("[PROFILE][HGS][ATS] Top cluster sizes by time:\n");
    for (int i = 0; i < std::min(5, static_cast<int>(by_time.size())); ++i) {
      const int size = by_time[i].second;
      const long calls = ats_stats.calls_by_cluster_size.at(size);
      fmt::print(
          "  Size {:3d}: {:.3f}s total, {} evals, {:.4f}s avg\n", size,
          by_time[i].first, calls,
          calls > 0 ? by_time[i].first / static_cast<double>(calls) : 0.0);
    }
  }
}

bool HGSAlgorithm::DebugLoggingEnabled() const {
  return params_.GetEnableOperatorDebug();
}

}  // namespace brpclust::hgs
