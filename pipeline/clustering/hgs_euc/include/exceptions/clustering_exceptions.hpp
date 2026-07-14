#pragma once

#include <stdexcept>
#include <string>

namespace brpclust::exceptions {

/**
 * Base exception class for all clustering-related errors.
 */
class ClusteringException : public std::runtime_error {
 public:
  explicit ClusteringException(const std::string& message)
      : std::runtime_error(message) {}
};

/**
 * Exception thrown when the population becomes unexpectedly empty during
 * algorithm execution.
 */
class EmptyPopulationException final : public ClusteringException {
 public:
  explicit EmptyPopulationException(const std::string& context)
      : ClusteringException("Empty population: " + context) {}
};

/**
 * Exception thrown when algorithm initialization fails.
 */
class InitializationFailureException final : public ClusteringException {
 public:
  explicit InitializationFailureException(const std::string& reason)
      : ClusteringException("Initialization failed: " + reason) {}
};

/**
 * Exception thrown when a solution is invalid or malformed.
 */
class InvalidSolutionException final : public ClusteringException {
 public:
  explicit InvalidSolutionException(const std::string& details)
      : ClusteringException("Invalid solution: " + details) {}
};

}  // namespace brpclust::exceptions
