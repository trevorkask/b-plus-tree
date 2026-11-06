# B+ Tree

A B+ tree index for the CMU 15-445 BusTub project. It stores keys in sorted pages and supports lookups, insertions, deletions, and range scans.

Some key features that I implemented:

- Leaf and internal pages backed by the buffer pool
- Binary-search lookups and page splitting when inserting keys
- Deletion with tombstones, borrowing, merging, and root updates
- Ordered iteration that skips deleted entries
- Optimistic page locking for concurrent reads and updates

The B+ tree tests pass with UndefinedBehaviorSanitizer enabled, and the concurrent benchmark runs successfully.
