#ifndef BTREE_H
#define BTREE_H

#include "pager.h"
#include "table.h"
#include <stdint.h>

/*
 * B+ tree node capacities.
 * Kept at 32 keys per node (well under the 4096-byte page limit) so leaf splits,
 * internal node splits, and multi-level trees are easy to trigger and inspect.
 */
#define BTREE_LEAF_MAX_KEYS     32
#define BTREE_INTERNAL_MAX_KEYS 32

/* B+ tree operation status codes */
#define BTREE_OK             0
#define BTREE_ERR           -1
#define BTREE_ERR_DUPLICATE -2
#define BTREE_ERR_NOT_FOUND -3

/*
 * Look up `key` in the B+ tree rooted at `root_page_id`.
 * On success, stores the matching RowLocation in `out_loc` and returns BTREE_OK.
 * Returns BTREE_ERR_NOT_FOUND if `root_page_id == 0` or `key` is not present.
 */
int btree_search(Pager *pager,
                 uint32_t root_page_id,
                 int32_t key,
                 RowLocation *out_loc);

/*
 * Insert (key -> loc) into the B+ tree.
 * If `*root_page_id == 0`, allocates the first leaf page and sets `*root_page_id`.
 * If the root splits, allocates a new internal root and updates `*root_page_id`.
 * Returns BTREE_ERR_DUPLICATE if `key` already exists.
 */
int btree_insert(Pager *pager,
                 uint32_t *root_page_id,
                 int32_t key,
                 RowLocation loc);

/*
 * Remove `key` from its leaf page (lazy deletion without rebalancing).
 * Returns BTREE_OK if removed, or BTREE_ERR_NOT_FOUND if not present.
 */
int btree_delete(Pager *pager, uint32_t root_page_id, int32_t key);

/*
 * Verify full B+ tree structural integrity:
 *   - Valid page magics ("BTL1" / "BTI1")
 *   - Strictly sorted keys in every node
 *   - All subtree keys respect parent separator bounds
 *   - All leaves sit at the same depth
 *   - Leaf `next_leaf` chain visits every key in strictly ascending order
 * Stores total key count in `out_total_keys` if non-NULL.
 */
int btree_verify(Pager *pager, uint32_t root_page_id, uint32_t *out_total_keys);

#endif
