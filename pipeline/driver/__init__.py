"""Paper 3 end-to-end driver (Tier C).

Modules:
    persist   — clusters.json serialization (Stage A output persistence)
    adapter   — instance.h5 + station_ids → in-memory Instance kwargs
    dispatch  — ProcessPoolExecutor-based parallel Stage B invocation
"""
