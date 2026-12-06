#include "btree.h"
#include <limits.h>
#include <string.h>

/*
 * On-disk B+ tree page layouts (4096 bytes each):
 *
 * 1) Leaf Page ("BTL1"):
 *    Offset  Size  Field
 *    ------  ----  ---------------------------------------------
 *    0       4     Magic: "BTL1"
 *    4       4     key_count (uint32_t LE)
 *    8       4     next_leaf (uint32_t LE; 0 if rightmost leaf)
 *    12      4     reserved (0)
 *    16      ...   key_count entries, 12 bytes each:
 *                    +0 (4B) key (int32_t LE)
 *                    +4 (4B) row page_id (uint32_t LE)
 *                    +8 (4B) row slot_index (uint32_t LE)
 *
 * 2) Internal Page ("BTI1"):
 *    Offset  Size  Field
 *    ------  ----  ---------------------------------------------
 *    0       4     Magic: "BTI1"
 *    4       4     key_count (uint32_t LE; number of separator keys)
 *    8       8     reserved (0)
 *    16      ...   (key_count + 1) child page_ids (4B uint32_t LE each),
 *                  followed immediately by key_count separator keys (4B int32_t LE each).
 *
 *    Invariant:
 *      children[0]           has keys <  keys[0]
 *      children[i]           has keys >= keys[i - 1] and < keys[i]
 *      children[key_count]   has keys >= keys[key_count - 1]
 */

#define LEAF_MAGIC          "BTL1"
#define INTERNAL_MAGIC      "BTI1"
#define NODE_HEADER_SIZE    16
#define LEAF_ENTRY_SIZE     12

/* In-memory unpacked representation of a leaf node (with +1 room for overflow split) */
typedef struct {
    uint32_t key_count;
    uint32_t next_leaf;
    int32_t keys[BTREE_LEAF_MAX_KEYS + 1];
    RowLocation locs[BTREE_LEAF_MAX_KEYS + 1];
} LeafNode;

/* In-memory unpacked representation of an internal node (with +1 room for overflow split) */
typedef struct {
    uint32_t key_count;
    uint32_t children[BTREE_INTERNAL_MAX_KEYS + 2];
    int32_t keys[BTREE_INTERNAL_MAX_KEYS + 1];
} InternalNode;

/* Returned upward during recursive insert when a child splits */
typedef struct {
    int did_split;
    int32_t promoted_key;
    uint32_t right_page_id;
} SplitInfo;

/* --- Little-endian helpers --- */

static void write_u32_le(uint8_t *dest, uint32_t value) {
    dest[0] = (uint8_t)(value & 0xFFu);
    dest[1] = (uint8_t)((value >> 8) & 0xFFu);
    dest[2] = (uint8_t)((value >> 16) & 0xFFu);
    dest[3] = (uint8_t)((value >> 24) & 0xFFu);
}

static uint32_t read_u32_le(const uint8_t *src) {
    return (uint32_t)src[0] |
           ((uint32_t)src[1] << 8) |
           ((uint32_t)src[2] << 16) |
           ((uint32_t)src[3] << 24);
}

static int is_leaf_page(const uint8_t page[PAGE_SIZE]) {
    return memcmp(page, LEAF_MAGIC, 4) == 0;
}

static int is_internal_page(const uint8_t page[PAGE_SIZE]) {
    return memcmp(page, INTERNAL_MAGIC, 4) == 0;
}

/* --- Leaf & Internal Page Serialization --- */

static int decode_leaf(const uint8_t page[PAGE_SIZE], LeafNode *out) {
    if (!is_leaf_page(page)) {
        return BTREE_ERR;
    }
    memset(out, 0, sizeof(*out));
    out->key_count = read_u32_le(page + 4);
    out->next_leaf = read_u32_le(page + 8);
    if (out->key_count > BTREE_LEAF_MAX_KEYS) {
        return BTREE_ERR;
    }

    for (uint32_t i = 0; i < out->key_count; i++) {
        const uint8_t *entry = page + NODE_HEADER_SIZE + i * LEAF_ENTRY_SIZE;
        out->keys[i] = (int32_t)read_u32_le(entry);
        out->locs[i].page_id = read_u32_le(entry + 4);
        out->locs[i].slot_index = read_u32_le(entry + 8);
    }
    return BTREE_OK;
}

static void encode_leaf(const LeafNode *node, uint8_t page[PAGE_SIZE]) {
    memset(page, 0, PAGE_SIZE);
    memcpy(page, LEAF_MAGIC, 4);
    write_u32_le(page + 4, node->key_count);
    write_u32_le(page + 8, node->next_leaf);

    for (uint32_t i = 0; i < node->key_count; i++) {
        uint8_t *entry = page + NODE_HEADER_SIZE + i * LEAF_ENTRY_SIZE;
        write_u32_le(entry, (uint32_t)node->keys[i]);
        write_u32_le(entry + 4, node->locs[i].page_id);
        write_u32_le(entry + 8, node->locs[i].slot_index);
    }
}

static int decode_internal(const uint8_t page[PAGE_SIZE], InternalNode *out) {
    if (!is_internal_page(page)) {
        return BTREE_ERR;
    }
    memset(out, 0, sizeof(*out));
    out->key_count = read_u32_le(page + 4);
    if (out->key_count > BTREE_INTERNAL_MAX_KEYS) {
        return BTREE_ERR;
    }

    uint32_t offset = NODE_HEADER_SIZE;
    for (uint32_t i = 0; i <= out->key_count; i++) {
        out->children[i] = read_u32_le(page + offset);
        offset += 4;
    }
    for (uint32_t i = 0; i < out->key_count; i++) {
        out->keys[i] = (int32_t)read_u32_le(page + offset);
        offset += 4;
    }
    return BTREE_OK;
}

static void encode_internal(const InternalNode *node, uint8_t page[PAGE_SIZE]) {
    memset(page, 0, PAGE_SIZE);
    memcpy(page, INTERNAL_MAGIC, 4);
    write_u32_le(page + 4, node->key_count);

    uint32_t offset = NODE_HEADER_SIZE;
    for (uint32_t i = 0; i <= node->key_count; i++) {
        write_u32_le(page + offset, node->children[i]);
        offset += 4;
    }
    for (uint32_t i = 0; i < node->key_count; i++) {
        write_u32_le(page + offset, (uint32_t)node->keys[i]);
        offset += 4;
    }
}

/* Choose which child index to descend into for `key` inside an internal node. */
static uint32_t internal_find_child(const InternalNode *node, int32_t key) {
    uint32_t low = 0;
    uint32_t high = node->key_count;
    while (low < high) {
        uint32_t mid = low + (high - low) / 2;
        if (key < node->keys[mid]) {
            high = mid;
        } else {
            low = mid + 1;
        }
    }
    return low;
}

/* Find the first index `i` in leaf where leaf->keys[i] >= key. */
static uint32_t leaf_lower_bound(const LeafNode *leaf, int32_t key) {
    uint32_t low = 0;
    uint32_t high = leaf->key_count;
    while (low < high) {
        uint32_t mid = low + (high - low) / 2;
        if (leaf->keys[mid] < key) {
            low = mid + 1;
        } else {
            high = mid;
        }
    }
    return low;
}

/* --- Search --- */

int btree_search(Pager *pager,
                 uint32_t root_page_id,
                 int32_t key,
                 RowLocation *out_loc) {
    if (pager == NULL || out_loc == NULL) {
        return BTREE_ERR;
    }
    if (root_page_id == 0) {
        return BTREE_ERR_NOT_FOUND;
    }

    uint32_t current_page = root_page_id;
    uint8_t page_buf[PAGE_SIZE];

    while (1) {
        if (pager_read(pager, current_page, page_buf) != 0) {
            return BTREE_ERR;
        }

        if (is_leaf_page(page_buf)) {
            LeafNode leaf;
            if (decode_leaf(page_buf, &leaf) != BTREE_OK) {
                return BTREE_ERR;
            }
            uint32_t pos = leaf_lower_bound(&leaf, key);
            if (pos < leaf.key_count && leaf.keys[pos] == key) {
                *out_loc = leaf.locs[pos];
                return BTREE_OK;
            }
            return BTREE_ERR_NOT_FOUND;
        } else if (is_internal_page(page_buf)) {
            InternalNode node;
            if (decode_internal(page_buf, &node) != BTREE_OK) {
                return BTREE_ERR;
            }
            uint32_t child_idx = internal_find_child(&node, key);
            current_page = node.children[child_idx];
        } else {
            return BTREE_ERR;
        }
    }
}

/* --- Recursive Insert with Leaf & Internal Splitting --- */

static int insert_recursive(Pager *pager,
                            uint32_t page_id,
                            int32_t key,
                            RowLocation loc,
                            SplitInfo *out_split) {
    out_split->did_split = 0;

    uint8_t page_buf[PAGE_SIZE];
    if (pager_read(pager, page_id, page_buf) != 0) {
        return BTREE_ERR;
    }

    /* Case 1: Leaf node */
    if (is_leaf_page(page_buf)) {
        LeafNode leaf;
        if (decode_leaf(page_buf, &leaf) != BTREE_OK) {
            return BTREE_ERR;
        }

        uint32_t pos = leaf_lower_bound(&leaf, key);
        if (pos < leaf.key_count && leaf.keys[pos] == key) {
            return BTREE_ERR_DUPLICATE;
        }

        /* Shift entries right to make room at `pos` */
        for (uint32_t i = leaf.key_count; i > pos; i--) {
            leaf.keys[i] = leaf.keys[i - 1];
            leaf.locs[i] = leaf.locs[i - 1];
        }
        leaf.keys[pos] = key;
        leaf.locs[pos] = loc;
        leaf.key_count++;

        /* Fits without splitting */
        if (leaf.key_count <= BTREE_LEAF_MAX_KEYS) {
            encode_leaf(&leaf, page_buf);
            return (pager_write(pager, page_id, page_buf) == 0) ? BTREE_OK : BTREE_ERR;
        }

        /* Leaf overflow: split into left (existing page_id) and right (new page) */
        uint32_t right_page_id = 0;
        if (pager_alloc(pager, &right_page_id) != 0) {
            return BTREE_ERR;
        }

        uint32_t left_count = leaf.key_count / 2;
        uint32_t right_count = leaf.key_count - left_count;

        LeafNode right_leaf;
        memset(&right_leaf, 0, sizeof(right_leaf));
        right_leaf.key_count = right_count;
        right_leaf.next_leaf = leaf.next_leaf;
        for (uint32_t i = 0; i < right_count; i++) {
            right_leaf.keys[i] = leaf.keys[left_count + i];
            right_leaf.locs[i] = leaf.locs[left_count + i];
        }

        leaf.key_count = left_count;
        leaf.next_leaf = right_page_id;

        uint8_t right_buf[PAGE_SIZE];
        encode_leaf(&leaf, page_buf);
        encode_leaf(&right_leaf, right_buf);

        if (pager_write(pager, right_page_id, right_buf) != 0 ||
            pager_write(pager, page_id, page_buf) != 0) {
            return BTREE_ERR;
        }

        /* Copy the first key of the right leaf up to the parent */
        out_split->did_split = 1;
        out_split->promoted_key = right_leaf.keys[0];
        out_split->right_page_id = right_page_id;
        return BTREE_OK;
    }

    /* Case 2: Internal node */
    if (is_internal_page(page_buf)) {
        InternalNode node;
        if (decode_internal(page_buf, &node) != BTREE_OK) {
            return BTREE_ERR;
        }

        uint32_t child_idx = internal_find_child(&node, key);
        SplitInfo child_split;
        int rc = insert_recursive(pager, node.children[child_idx], key, loc, &child_split);
        if (rc != BTREE_OK || !child_split.did_split) {
            return rc;
        }

        /* Insert promoted_key at `child_idx` and right_page_id at `child_idx + 1` */
        for (uint32_t i = node.key_count; i > child_idx; i--) {
            node.keys[i] = node.keys[i - 1];
            node.children[i + 1] = node.children[i];
        }
        node.keys[child_idx] = child_split.promoted_key;
        node.children[child_idx + 1] = child_split.right_page_id;
        node.key_count++;

        /* Fits without splitting */
        if (node.key_count <= BTREE_INTERNAL_MAX_KEYS) {
            encode_internal(&node, page_buf);
            return (pager_write(pager, page_id, page_buf) == 0) ? BTREE_OK : BTREE_ERR;
        }

        /* Internal overflow: split and push middle separator key up to parent */
        uint32_t right_page_id = 0;
        if (pager_alloc(pager, &right_page_id) != 0) {
            return BTREE_ERR;
        }

        uint32_t mid = node.key_count / 2;
        int32_t promoted_key = node.keys[mid];

        InternalNode right_node;
        memset(&right_node, 0, sizeof(right_node));
        right_node.key_count = node.key_count - mid - 1;
        for (uint32_t i = 0; i < right_node.key_count; i++) {
            right_node.keys[i] = node.keys[mid + 1 + i];
        }
        for (uint32_t i = 0; i <= right_node.key_count; i++) {
            right_node.children[i] = node.children[mid + 1 + i];
        }

        node.key_count = mid;

        uint8_t right_buf[PAGE_SIZE];
        encode_internal(&node, page_buf);
        encode_internal(&right_node, right_buf);

        if (pager_write(pager, right_page_id, right_buf) != 0 ||
            pager_write(pager, page_id, page_buf) != 0) {
            return BTREE_ERR;
        }

        out_split->did_split = 1;
        out_split->promoted_key = promoted_key;
        out_split->right_page_id = right_page_id;
        return BTREE_OK;
    }

    return BTREE_ERR;
}

int btree_insert(Pager *pager,
                 uint32_t *root_page_id,
                 int32_t key,
                 RowLocation loc) {
    if (pager == NULL || root_page_id == NULL) {
        return BTREE_ERR;
    }

    /* Empty tree: create the first leaf page as root */
    if (*root_page_id == 0) {
        uint32_t new_root = 0;
        if (pager_alloc(pager, &new_root) != 0) {
            return BTREE_ERR;
        }

        LeafNode leaf;
        memset(&leaf, 0, sizeof(leaf));
        leaf.key_count = 1;
        leaf.next_leaf = 0;
        leaf.keys[0] = key;
        leaf.locs[0] = loc;

        uint8_t page_buf[PAGE_SIZE];
        encode_leaf(&leaf, page_buf);
        if (pager_write(pager, new_root, page_buf) != 0) {
            return BTREE_ERR;
        }

        *root_page_id = new_root;
        return BTREE_OK;
    }

    SplitInfo root_split;
    int rc = insert_recursive(pager, *root_page_id, key, loc, &root_split);
    if (rc != BTREE_OK) {
        return rc;
    }

    /* If the root itself split, create a new internal root above both halves */
    if (root_split.did_split) {
        uint32_t new_root_id = 0;
        if (pager_alloc(pager, &new_root_id) != 0) {
            return BTREE_ERR;
        }

        InternalNode new_root;
        memset(&new_root, 0, sizeof(new_root));
        new_root.key_count = 1;
        new_root.children[0] = *root_page_id;
        new_root.children[1] = root_split.right_page_id;
        new_root.keys[0] = root_split.promoted_key;

        uint8_t page_buf[PAGE_SIZE];
        encode_internal(&new_root, page_buf);
        if (pager_write(pager, new_root_id, page_buf) != 0) {
            return BTREE_ERR;
        }

        *root_page_id = new_root_id;
    }

    return BTREE_OK;
}

/* --- Delete (lazy leaf removal) --- */

int btree_delete(Pager *pager, uint32_t root_page_id, int32_t key) {
    if (pager == NULL) {
        return BTREE_ERR;
    }
    if (root_page_id == 0) {
        return BTREE_ERR_NOT_FOUND;
    }

    uint32_t current_page = root_page_id;
    uint8_t page_buf[PAGE_SIZE];

    while (1) {
        if (pager_read(pager, current_page, page_buf) != 0) {
            return BTREE_ERR;
        }

        if (is_leaf_page(page_buf)) {
            LeafNode leaf;
            if (decode_leaf(page_buf, &leaf) != BTREE_OK) {
                return BTREE_ERR;
            }

            uint32_t pos = leaf_lower_bound(&leaf, key);
            if (pos >= leaf.key_count || leaf.keys[pos] != key) {
                return BTREE_ERR_NOT_FOUND;
            }

            /* Shift remaining entries left */
            for (uint32_t i = pos; i + 1 < leaf.key_count; i++) {
                leaf.keys[i] = leaf.keys[i + 1];
                leaf.locs[i] = leaf.locs[i + 1];
            }
            leaf.key_count--;

            encode_leaf(&leaf, page_buf);
            return (pager_write(pager, current_page, page_buf) == 0) ? BTREE_OK : BTREE_ERR;
        } else if (is_internal_page(page_buf)) {
            InternalNode node;
            if (decode_internal(page_buf, &node) != BTREE_OK) {
                return BTREE_ERR;
            }
            uint32_t child_idx = internal_find_child(&node, key);
            current_page = node.children[child_idx];
        } else {
            return BTREE_ERR;
        }
    }
}

/* --- Integrity Verification --- */

static int verify_subtree(Pager *pager,
                          uint32_t page_id,
                          int has_min,
                          int32_t min_key,
                          int has_max,
                          int32_t max_key,
                          int depth,
                          int *expected_leaf_depth,
                          uint32_t *tree_key_count,
                          uint32_t *leftmost_leaf) {
    uint8_t page_buf[PAGE_SIZE];
    if (pager_read(pager, page_id, page_buf) != 0) {
        return BTREE_ERR;
    }

    if (is_leaf_page(page_buf)) {
        LeafNode leaf;
        if (decode_leaf(page_buf, &leaf) != BTREE_OK) {
            return BTREE_ERR;
        }
        if (*expected_leaf_depth == -1) {
            *expected_leaf_depth = depth;
        } else if (*expected_leaf_depth != depth) {
            return BTREE_ERR; /* Leaves must all be at the same depth */
        }
        if (*leftmost_leaf == 0) {
            *leftmost_leaf = page_id;
        }

        for (uint32_t i = 0; i < leaf.key_count; i++) {
            int32_t k = leaf.keys[i];
            if (has_min && k < min_key) return BTREE_ERR;
            if (has_max && k >= max_key) return BTREE_ERR;
            if (i > 0 && leaf.keys[i - 1] >= k) return BTREE_ERR;
        }
        *tree_key_count += leaf.key_count;
        return BTREE_OK;
    }

    if (is_internal_page(page_buf)) {
        InternalNode node;
        if (decode_internal(page_buf, &node) != BTREE_OK || node.key_count == 0) {
            return BTREE_ERR;
        }

        for (uint32_t i = 0; i < node.key_count; i++) {
            if (i > 0 && node.keys[i - 1] >= node.keys[i]) {
                return BTREE_ERR;
            }
        }

        for (uint32_t i = 0; i <= node.key_count; i++) {
            int child_has_min = (i > 0) ? 1 : has_min;
            int32_t child_min = (i > 0) ? node.keys[i - 1] : min_key;
            int child_has_max = (i < node.key_count) ? 1 : has_max;
            int32_t child_max = (i < node.key_count) ? node.keys[i] : max_key;

            if (verify_subtree(pager,
                               node.children[i],
                               child_has_min, child_min,
                               child_has_max, child_max,
                               depth + 1,
                               expected_leaf_depth,
                               tree_key_count,
                               leftmost_leaf) != BTREE_OK) {
                return BTREE_ERR;
            }
        }
        return BTREE_OK;
    }

    return BTREE_ERR;
}

int btree_verify(Pager *pager, uint32_t root_page_id, uint32_t *out_total_keys) {
    if (pager == NULL) {
        return BTREE_ERR;
    }
    if (root_page_id == 0) {
        if (out_total_keys != NULL) *out_total_keys = 0;
        return BTREE_OK;
    }

    int expected_leaf_depth = -1;
    uint32_t tree_key_count = 0;
    uint32_t leftmost_leaf = 0;

    if (verify_subtree(pager, root_page_id, 0, 0, 0, 0, 0,
                       &expected_leaf_depth, &tree_key_count, &leftmost_leaf) != BTREE_OK) {
        return BTREE_ERR;
    }

    /* Walk the linked list of leaves and ensure keys are globally sorted */
    uint32_t chain_key_count = 0;
    int has_prev = 0;
    int32_t prev_key = 0;
    uint32_t leaf_page = leftmost_leaf;

    while (leaf_page != 0) {
        uint8_t page_buf[PAGE_SIZE];
        LeafNode leaf;
        if (pager_read(pager, leaf_page, page_buf) != 0 ||
            decode_leaf(page_buf, &leaf) != BTREE_OK) {
            return BTREE_ERR;
        }

        for (uint32_t i = 0; i < leaf.key_count; i++) {
            if (has_prev && prev_key >= leaf.keys[i]) {
                return BTREE_ERR;
            }
            prev_key = leaf.keys[i];
            has_prev = 1;
            chain_key_count++;
        }

        leaf_page = leaf.next_leaf;
    }

    if (chain_key_count != tree_key_count) {
        return BTREE_ERR;
    }

    if (out_total_keys != NULL) {
        *out_total_keys = tree_key_count;
    }
    return BTREE_OK;
}
