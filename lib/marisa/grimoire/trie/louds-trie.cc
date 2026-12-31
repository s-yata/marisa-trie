#include "marisa/grimoire/trie/louds-trie.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <functional>
#include <queue>
#include <stdexcept>
#include <type_traits>

#include "marisa/grimoire/algorithm/sort.h"
#include "marisa/grimoire/trie/header.h"
#include "marisa/grimoire/trie/range.h"
#include "marisa/grimoire/trie/state.h"
#include "marisa/grimoire/vector/pop-count.h"
#include "marisa/grimoire/vector/rank-index.h"

namespace marisa::grimoire::trie {
namespace {

using Unit = BitVector::Unit;
using vector::RankIndex;

constexpr std::size_t RequiredAlignment = 8;
constexpr std::size_t MaxNodeDegree = 256;
constexpr std::size_t MaxExtraValueSize = 24;
constexpr std::size_t MinRootCacheSize = 256;

template <typename T>
T load_at(const char *data, std::size_t index) noexcept {
  static_assert(std::is_trivially_copyable_v<T>);
  T value;
  std::memcpy(&value, data + (index * sizeof(T)), sizeof(T));
  return value;
}

std::size_t ceil_div_512(std::size_t x) noexcept {
  return (x / 512) + (((x % 512) != 0) ? 1 : 0);
}

std::size_t rank_rel(const RankIndex &rank, std::size_t sub) noexcept {
  switch (sub) {
    case 1:
      return rank.rel1();
    case 2:
      return rank.rel2();
    case 3:
      return rank.rel3();
    case 4:
      return rank.rel4();
    case 5:
      return rank.rel5();
    case 6:
      return rank.rel6();
    case 7:
      return rank.rel7();
    default:
      return 0;
  }
}

std::size_t select_bit_in_unit(Unit unit, std::size_t k) noexcept {
  for (std::size_t bit = 0; bit < MARISA_WORD_SIZE; ++bit) {
    if ((unit & (Unit{1} << bit)) != 0) {
      if (k == 0) {
        return bit;
      }
      --k;
    }
  }
  return MARISA_WORD_SIZE;
}

class BufferCursor {
 public:
  BufferCursor(const char *ptr, std::size_t size) noexcept
      : ptr_(ptr), remaining_(size) {}

  bool read_bytes(std::size_t count, const char *&out) noexcept {
    if (count > remaining_) {
      return false;
    }
    out = ptr_;
    ptr_ += count;
    remaining_ -= count;
    return true;
  }

  template <typename T>
  bool read_pod(T &out) noexcept {
    if (sizeof(T) > remaining_) {
      return false;
    }
    std::memcpy(&out, ptr_, sizeof(T));
    ptr_ += sizeof(T);
    remaining_ -= sizeof(T);
    return true;
  }

  template <typename T>
  bool read_vector(const char *&out_data, std::size_t &out_count) noexcept {
    uint64_t total_size = 0;
    if (!read_pod(total_size)) {
      return false;
    }
    if ((total_size > SIZE_MAX) || ((total_size % sizeof(T)) != 0)) {
      return false;
    }
    const auto byte_size = static_cast<std::size_t>(total_size);
    const std::size_t pad = (8 - (byte_size % 8)) % 8;
    if ((byte_size > remaining_) || (pad > (remaining_ - byte_size))) {
      return false;
    }
    out_data = ptr_;
    out_count = byte_size / sizeof(T);
    ptr_ += byte_size + pad;
    remaining_ -= byte_size + pad;
    return true;
  }

 private:
  const char *ptr_;
  std::size_t remaining_;
};

struct BitVectorView {
  const char *units = nullptr;
  const char *ranks = nullptr;
  const char *select1s = nullptr;
  std::size_t size = 0;
  std::size_t num_1s = 0;

  [[nodiscard]] bool get(std::size_t i) const noexcept {
    const Unit unit = load_at<Unit>(units, i / MARISA_WORD_SIZE);
    return (unit & (Unit{1} << (i % MARISA_WORD_SIZE))) != 0;
  }

  [[nodiscard]] std::size_t rank1(std::size_t i) const noexcept {
    const RankIndex rank = load_at<RankIndex>(ranks, i / 512);
    std::size_t offset = rank.abs() + rank_rel(rank, (i / 64) % 8);
#if MARISA_WORD_SIZE == 32
    if (((i / 32) & 1U) == 1U) {
      offset += vector::popcount(load_at<Unit>(units, (i / 32) - 1));
    }
#endif
    const Unit mask = (Unit{1} << (i % MARISA_WORD_SIZE)) - 1;
    offset +=
        vector::popcount(load_at<Unit>(units, i / MARISA_WORD_SIZE) & mask);
    return offset;
  }

  [[nodiscard]] std::size_t select1(std::size_t i) const noexcept {
    const std::size_t select_id = i / 512;
    if ((i % 512) == 0) {
      return load_at<uint32_t>(select1s, select_id);
    }
    std::size_t begin = load_at<uint32_t>(select1s, select_id) / 512;
    std::size_t end = ceil_div_512(load_at<uint32_t>(select1s, select_id + 1));
    while ((begin + 1) < end) {
      const std::size_t middle = (begin + end) / 2;
      if (i < load_at<RankIndex>(ranks, middle).abs()) {
        end = middle;
      } else {
        begin = middle;
      }
    }
    const RankIndex rank = load_at<RankIndex>(ranks, begin);
    i -= rank.abs();

    std::size_t sub = 0;
    for (std::size_t next_sub = 1; next_sub < 8; ++next_sub) {
      if (i < rank_rel(rank, next_sub)) {
        break;
      }
      sub = next_sub;
    }
    i -= rank_rel(rank, sub);

#if MARISA_WORD_SIZE == 64
    const std::size_t unit_id = (begin * 8) + sub;
    return (unit_id * 64) +
           select_bit_in_unit(load_at<Unit>(units, unit_id), i);
#else
    const std::size_t unit_id = (begin * 16) + (sub * 2);
    const Unit lo = load_at<Unit>(units, unit_id);
    const std::size_t lo_ones = vector::popcount(lo);
    if (i < lo_ones) {
      return (unit_id * 32) + select_bit_in_unit(lo, i);
    }
    const Unit hi = load_at<Unit>(units, unit_id + 1);
    return ((unit_id + 1) * 32) + select_bit_in_unit(hi, i - lo_ones);
#endif
  }
};

struct FlatVectorView {
  const char *units = nullptr;
  std::size_t value_size = 0;
  uint32_t mask = 0;
  std::size_t size = 0;

  [[nodiscard]] uint32_t get(std::size_t i) const noexcept {
    const uint64_t pos = static_cast<uint64_t>(i) * value_size;
    const auto unit_id = static_cast<std::size_t>(pos / MARISA_WORD_SIZE);
    const auto unit_offset = static_cast<std::size_t>(pos % MARISA_WORD_SIZE);
    const Unit lo = load_at<Unit>(units, unit_id);
    if ((unit_offset + value_size) <= MARISA_WORD_SIZE) {
      return static_cast<uint32_t>(lo >> unit_offset) & mask;
    }
    const Unit hi = load_at<Unit>(units, unit_id + 1);
    return static_cast<uint32_t>((lo >> unit_offset) |
                                 (hi << (MARISA_WORD_SIZE - unit_offset))) &
           mask;
  }
};

struct TailView {
  const char *buf = nullptr;
  std::size_t size = 0;
  TailMode mode = MARISA_TEXT_TAIL;
  std::size_t max_len = 0;

  [[nodiscard]] bool empty() const noexcept {
    return size == 0;
  }
};

struct LevelView {
  BitVectorView louds;
  BitVectorView link_flags;
  const char *bases = nullptr;
  FlatVectorView extras;
  TailView tail;
  std::size_t num_nodes = 0;
  std::size_t root_degree = 0;
  std::size_t max_depth = 0;
};

bool validate_bit_vector(BufferCursor &cursor, bool has_ranks, bool has_select0,
                         bool has_select1, BitVectorView &out) noexcept {
  std::size_t num_units = 0;
  if (!cursor.read_vector<Unit>(out.units, num_units)) {
    return false;
  }
  uint32_t size = 0;
  uint32_t num_1s = 0;
  if (!cursor.read_pod(size) || !cursor.read_pod(num_1s)) {
    return false;
  }
  if (num_1s > size) {
    return false;
  }
  const uint64_t expected_units_bytes =
      (size == 0) ? 0 : ((((uint64_t{size} - 1) / 64) + 1) * 8);
  if ((static_cast<uint64_t>(num_units) * sizeof(Unit)) !=
      expected_units_bytes) {
    return false;
  }

  const char *select0s = nullptr;
  std::size_t ranks_count = 0;
  std::size_t select0s_count = 0;
  std::size_t select1s_count = 0;
  if (!cursor.read_vector<RankIndex>(out.ranks, ranks_count) ||
      !cursor.read_vector<uint32_t>(select0s, select0s_count) ||
      !cursor.read_vector<uint32_t>(out.select1s, select1s_count)) {
    return false;
  }

  const std::size_t num_blocks = ceil_div_512(size);
  if (ranks_count != (has_ranks ? (num_blocks + 1) : 0)) {
    return false;
  }
  const std::size_t num_0s = size - num_1s;
  const std::size_t expected_select0s =
      has_select0 ? (ceil_div_512(num_0s) + 1) : 0;
  if (select0s_count != expected_select0s) {
    return false;
  }
  const std::size_t expected_select1s =
      has_select1 ? (ceil_div_512(num_1s) + 1) : 0;
  if (select1s_count != expected_select1s) {
    return false;
  }

  const std::size_t active_units =
      (size == 0) ? 0 : (((size - 1) / MARISA_WORD_SIZE) + 1);
  for (std::size_t unit_id = active_units; unit_id < num_units; ++unit_id) {
    if (load_at<Unit>(out.units, unit_id) != 0) {
      return false;
    }
  }
  if ((size % MARISA_WORD_SIZE) != 0) {
    const Unit valid_mask = (Unit{1} << (size % MARISA_WORD_SIZE)) - 1;
    if ((load_at<Unit>(out.units, active_units - 1) & ~valid_mask) != 0) {
      return false;
    }
  }

  std::size_t seen_0s = 0;
  std::size_t seen_1s = 0;
  std::size_t select0_idx = 0;
  std::size_t select1_idx = 0;
  RankIndex cur_rank;
  for (std::size_t unit_id = 0; unit_id < active_units; ++unit_id) {
    const std::size_t bit_id = unit_id * MARISA_WORD_SIZE;
    if (has_ranks && ((bit_id % 64) == 0)) {
      const std::size_t sub = (bit_id / 64) % 8;
      if (sub == 0) {
        cur_rank = load_at<RankIndex>(out.ranks, bit_id / 512);
        if (cur_rank.abs() != seen_1s) {
          return false;
        }
      } else if (rank_rel(cur_rank, sub) != (seen_1s - cur_rank.abs())) {
        return false;
      }
    }

    const Unit unit = load_at<Unit>(out.units, unit_id);
    const std::size_t unit_num_1s = vector::popcount(unit);

    if (has_select0) {
      const std::size_t bits_in_unit =
          std::min<std::size_t>(size - bit_id, MARISA_WORD_SIZE);
      const std::size_t unit_num_0s = bits_in_unit - unit_num_1s;
      const std::size_t zero_bit_id = (512 - (seen_0s % 512)) % 512;
      if (unit_num_0s > zero_bit_id) {
        if ((select0_idx + 1) >= select0s_count) {
          return false;
        }
        const std::size_t expected_pos =
            bit_id + select_bit_in_unit(~unit, zero_bit_id);
        if (load_at<uint32_t>(select0s, select0_idx) != expected_pos) {
          return false;
        }
        ++select0_idx;
      }
      seen_0s += unit_num_0s;
    }

    if (has_select1) {
      const std::size_t one_bit_id = (512 - (seen_1s % 512)) % 512;
      if (unit_num_1s > one_bit_id) {
        if ((select1_idx + 1) >= select1s_count) {
          return false;
        }
        const std::size_t expected_pos =
            bit_id + select_bit_in_unit(unit, one_bit_id);
        if (load_at<uint32_t>(out.select1s, select1_idx) != expected_pos) {
          return false;
        }
        ++select1_idx;
      }
    }

    seen_1s += unit_num_1s;
  }

  if (seen_1s != num_1s) {
    return false;
  }
  if (has_ranks) {
    if ((size % 512) != 0) {
      const std::size_t last_sub = ((size - 1) / 64) % 8;
      const std::size_t expected_rel = seen_1s - cur_rank.abs();
      for (std::size_t sub = last_sub + 1; sub < 8; ++sub) {
        if (rank_rel(cur_rank, sub) != expected_rel) {
          return false;
        }
      }
    }
    if (load_at<RankIndex>(out.ranks, num_blocks).abs() != seen_1s) {
      return false;
    }
  }
  if (has_select0) {
    if (((select0_idx + 1) != select0s_count) ||
        (load_at<uint32_t>(select0s, select0_idx) != size)) {
      return false;
    }
  }
  if (has_select1) {
    if (((select1_idx + 1) != select1s_count) ||
        (load_at<uint32_t>(out.select1s, select1_idx) != size)) {
      return false;
    }
  }

  out.size = size;
  out.num_1s = num_1s;
  return true;
}

bool validate_extras(BufferCursor &cursor, FlatVectorView &out) noexcept {
  std::size_t num_units = 0;
  if (!cursor.read_vector<FlatVector::Unit>(out.units, num_units)) {
    return false;
  }
  uint32_t value_size = 0;
  uint32_t mask = 0;
  uint64_t size = 0;
  if (!cursor.read_pod(value_size) || !cursor.read_pod(mask) ||
      !cursor.read_pod(size)) {
    return false;
  }
  // get_link() multiplies extras_[i] by 256 in uint32_t, so values are at most
  // 24 bits wide.
  if (value_size > MaxExtraValueSize) {
    return false;
  }
  const uint32_t expected_mask =
      (value_size == 0) ? 0 : (UINT32_MAX >> (32 - value_size));
  if ((mask != expected_mask) || (size > SIZE_MAX)) {
    return false;
  }

  uint64_t expected_units_bytes = 0;
  if (size > 0) {
    if (value_size == 0) {
      expected_units_bytes = 8;
    } else {
      if (size > (UINT64_MAX / value_size)) {
        return false;
      }
      const uint64_t total_bits = size * value_size;
      expected_units_bytes = (((total_bits - 1) / 64) + 1) * 8;
    }
  }
  if ((static_cast<uint64_t>(num_units) * sizeof(FlatVector::Unit)) !=
      expected_units_bytes) {
    return false;
  }

  out.value_size = value_size;
  out.mask = mask;
  out.size = static_cast<std::size_t>(size);
  return true;
}

bool validate_tail(BufferCursor &cursor, bool compute_max_len,
                   TailView &out) noexcept {
  if (!cursor.read_vector<char>(out.buf, out.size)) {
    return false;
  }
  if (out.size > UINT32_MAX) {
    return false;
  }
  BitVectorView end_flags;
  if (!validate_bit_vector(cursor, false, false, false, end_flags)) {
    return false;
  }
  if (out.size == 0) {
    if (end_flags.size != 0) {
      return false;
    }
    out.mode = MARISA_TEXT_TAIL;
    out.max_len = 0;
    return true;
  }
  if (end_flags.size == 0) {
    if (out.buf[out.size - 1] != '\0') {
      return false;
    }
    out.mode = MARISA_TEXT_TAIL;
    if (compute_max_len) {
      std::size_t run = 0;
      for (std::size_t i = 0; i < out.size; ++i) {
        if (out.buf[i] == '\0') {
          out.max_len = std::max(out.max_len, run);
          run = 0;
        } else {
          ++run;
        }
      }
    }
    return true;
  }
  if ((end_flags.size != out.size) || !end_flags.get(out.size - 1)) {
    return false;
  }
  out.mode = MARISA_BINARY_TAIL;
  if (compute_max_len) {
    std::size_t run = 0;
    const std::size_t active_units = ((out.size - 1) / MARISA_WORD_SIZE) + 1;
    for (std::size_t unit_id = 0; unit_id < active_units; ++unit_id) {
      const Unit unit = load_at<Unit>(end_flags.units, unit_id);
      const std::size_t base_pos = unit_id * MARISA_WORD_SIZE;
      const std::size_t bits =
          std::min<std::size_t>(MARISA_WORD_SIZE, out.size - base_pos);
      for (std::size_t bit = 0; bit < bits; ++bit) {
        ++run;
        if ((unit & (Unit{1} << bit)) != 0) {
          out.max_len = std::max(out.max_len, run);
          run = 0;
        }
      }
    }
  }
  return true;
}

bool validate_louds_shape(const BitVectorView &louds, bool is_root,
                          std::size_t &num_nodes, std::size_t &root_degree,
                          std::size_t &max_depth) noexcept {
  if ((louds.size < 4) || ((louds.size % 2) != 0)) {
    return false;
  }
  num_nodes = (louds.size / 2) - 1;
  if (!is_root && (num_nodes < 2)) {
    return false;
  }
  if (louds.num_1s != num_nodes) {
    return false;
  }
  const std::size_t last_pos = 2 * num_nodes;
  if (!louds.get(0) || louds.get(1) || louds.get(last_pos) ||
      louds.get(last_pos + 1)) {
    return false;
  }

  std::size_t ones = 1;
  std::size_t zeros = 1;
  std::size_t node = 0;
  std::size_t degree = 0;
  std::size_t cur_level_remaining = 1;
  std::size_t next_level_count = 0;
  root_degree = 0;
  max_depth = 0;

  const std::size_t active_units = (last_pos / MARISA_WORD_SIZE) + 1;
  for (std::size_t unit_id = 0; unit_id < active_units; ++unit_id) {
    const Unit unit = load_at<Unit>(louds.units, unit_id);
    const std::size_t base_pos = unit_id * MARISA_WORD_SIZE;
    const std::size_t start_bit = (unit_id == 0) ? 2 : 0;
    const std::size_t end_bit =
        std::min<std::size_t>(MARISA_WORD_SIZE, (last_pos - base_pos) + 1);
    for (std::size_t bit = start_bit; bit < end_bit; ++bit) {
      if ((unit & (Unit{1} << bit)) != 0) {
        ++ones;
        ++degree;
        if (degree > MaxNodeDegree) {
          return false;
        }
      } else {
        ++zeros;
        if (((base_pos + bit) < last_pos) && (ones < zeros)) {
          return false;
        }
        if (node == 0) {
          root_degree = degree;
        }
        next_level_count += degree;
        degree = 0;
        ++node;
        --cur_level_remaining;
        if ((cur_level_remaining == 0) && (next_level_count > 0)) {
          ++max_depth;
          cur_level_remaining = next_level_count;
          next_level_count = 0;
        }
      }
    }
  }
  return true;
}

bool validate_links(const LevelView &level,
                    const LevelView *next_level) noexcept {
  if (level.link_flags.num_1s == 0) {
    return true;
  }
  std::size_t link_id = 0;
  const std::size_t active_units =
      ((level.num_nodes - 1) / MARISA_WORD_SIZE) + 1;
  for (std::size_t unit_id = 0; unit_id < active_units; ++unit_id) {
    const Unit unit = load_at<Unit>(level.link_flags.units, unit_id);
    if (unit == 0) {
      continue;
    }
    const std::size_t base_node = unit_id * MARISA_WORD_SIZE;
    const std::size_t bits =
        std::min<std::size_t>(MARISA_WORD_SIZE, level.num_nodes - base_node);
    for (std::size_t bit = 0; bit < bits; ++bit) {
      if ((unit & (Unit{1} << bit)) == 0) {
        continue;
      }
      const std::size_t node_id = base_node + bit;
      const auto base = static_cast<uint8_t>(level.bases[node_id]);
      const uint32_t link = uint32_t{base} | (level.extras.get(link_id) * 256U);
      ++link_id;
      if (next_level != nullptr) {
        if ((link == 0) || (link >= next_level->num_nodes)) {
          return false;
        }
      } else {
        if (link >= level.tail.size) {
          return false;
        }
        if ((level.tail.mode == MARISA_TEXT_TAIL) &&
            (level.tail.buf[link] == '\0')) {
          return false;
        }
      }
    }
  }
  return true;
}

bool validate_cache(const char *cache_data, std::size_t cache_count,
                    const LevelView &level, bool is_root) noexcept {
  if ((cache_count == 0) || ((cache_count & (cache_count - 1)) != 0)) {
    return false;
  }
  if (is_root && (cache_count < MinRootCacheSize)) {
    return false;
  }
  const std::size_t cache_mask = cache_count - 1;
  for (std::size_t i = 0; i < cache_count; ++i) {
    const Cache entry = load_at<Cache>(cache_data, i);
    const std::size_t parent = entry.parent();
    const std::size_t child = entry.child();
    if ((parent == UINT32_MAX) && (child == UINT32_MAX)) {
      continue;
    }
    if ((child >= level.num_nodes) || (parent >= child)) {
      return false;
    }
    if (!is_root && ((child & cache_mask) != i)) {
      return false;
    }
    const std::size_t expected_parent =
        (child <= level.root_degree) ? 0
                                     : (level.louds.select1(child) - child - 1);
    if (parent != expected_parent) {
      return false;
    }
    if (entry.base() != static_cast<uint8_t>(level.bases[child])) {
      return false;
    }
    const bool is_link = level.link_flags.get(child);
    if (is_root && !is_link &&
        (((parent ^ (parent << 5) ^ entry.base()) & cache_mask) != i)) {
      return false;
    }
    const std::size_t expected_extra =
        !is_link ? MARISA_INVALID_EXTRA
                 : level.extras.get(level.link_flags.rank1(child));
    if (entry.extra() != expected_extra) {
      return false;
    }
  }
  return true;
}

bool validate_config_flags(uint32_t flags, std::size_t expected_num_tries,
                           TailMode expected_tail_mode,
                           uint32_t &expected_node_order) noexcept {
  if ((flags & ~static_cast<uint32_t>(MARISA_CONFIG_MASK)) != 0) {
    return false;
  }
  switch (flags & MARISA_CACHE_LEVEL_MASK) {
    case 0:
    case MARISA_HUGE_CACHE:
    case MARISA_LARGE_CACHE:
    case MARISA_NORMAL_CACHE:
    case MARISA_SMALL_CACHE:
    case MARISA_TINY_CACHE:
      break;
    default:
      return false;
  }
  if ((flags & MARISA_NUM_TRIES_MASK) != expected_num_tries) {
    return false;
  }
  if ((flags & MARISA_TAIL_MODE_MASK) !=
      static_cast<uint32_t>(expected_tail_mode)) {
    return false;
  }
  const uint32_t node_order = flags & MARISA_NODE_ORDER_MASK;
  if ((node_order != MARISA_LABEL_ORDER) &&
      (node_order != MARISA_WEIGHT_ORDER)) {
    return false;
  }
  if (expected_node_order == 0) {
    expected_node_order = node_order;
  } else if (node_order != expected_node_order) {
    return false;
  }
  return true;
}

}  // namespace

LoudsTrie::LoudsTrie() = default;

LoudsTrie::~LoudsTrie() = default;

void LoudsTrie::build(Keyset &keyset, int flags) {
  Config config;
  config.parse(flags);

  LoudsTrie temp;
  temp.build_(keyset, config);
  swap(temp);
}

void LoudsTrie::map(Mapper &mapper) {
  Header().map(mapper);

  LoudsTrie temp;
  temp.map_(mapper, 1);
  temp.mapper_.swap(mapper);
  swap(temp);
}

void LoudsTrie::read(Reader &reader) {
  Header().read(reader);

  LoudsTrie temp;
  temp.read_(reader, 1);
  swap(temp);
}

void LoudsTrie::write(Writer &writer) const {
  Header().write(writer);

  write_(writer);
}

bool LoudsTrie::validate(const void *ptr, std::size_t size,
                         bool check_key_length,
                         std::size_t max_key_length) noexcept {
  if (ptr == nullptr) {
    return false;
  }
  if ((reinterpret_cast<std::uintptr_t>(ptr) % RequiredAlignment) != 0) {
    return false;
  }

  BufferCursor cursor(static_cast<const char *>(ptr), size);
  const char *header = nullptr;
  if (!cursor.read_bytes(Header::HEADER_SIZE, header) ||
      !Header::test_header(header)) {
    return false;
  }

  std::array<LevelView, MARISA_MAX_NUM_TRIES> levels;
  std::size_t num_levels = 0;
  for (;;) {
    if (num_levels >= MARISA_MAX_NUM_TRIES) {
      return false;
    }
    const bool is_root = (num_levels == 0);
    LevelView &level = levels[num_levels];

    if (!validate_bit_vector(cursor, true, is_root, true, level.louds)) {
      return false;
    }
    BitVectorView terminal_flags;
    if (!validate_bit_vector(cursor, is_root, false, is_root, terminal_flags)) {
      return false;
    }
    if (!validate_bit_vector(cursor, true, false, false, level.link_flags)) {
      return false;
    }
    std::size_t bases_count = 0;
    if (!cursor.read_vector<uint8_t>(level.bases, bases_count)) {
      return false;
    }
    if (!validate_extras(cursor, level.extras)) {
      return false;
    }
    if (!validate_tail(cursor, check_key_length, level.tail)) {
      return false;
    }

    if (!validate_louds_shape(level.louds, is_root, level.num_nodes,
                              level.root_degree, level.max_depth)) {
      return false;
    }
    if ((bases_count != level.num_nodes) ||
        (level.link_flags.size != level.num_nodes) || level.link_flags.get(0) ||
        (level.extras.size != level.link_flags.num_1s)) {
      return false;
    }
    if (is_root) {
      if ((terminal_flags.size != (level.num_nodes + 1)) ||
          terminal_flags.get(level.num_nodes)) {
        return false;
      }
    } else if (terminal_flags.size != 0) {
      return false;
    }

    ++num_levels;
    if (level.link_flags.num_1s == 0) {
      if (!level.tail.empty()) {
        return false;
      }
      break;
    }
    if (!level.tail.empty()) {
      break;
    }
  }

  for (std::size_t i = 0; i < num_levels; ++i) {
    const LevelView *next_level =
        ((i + 1) < num_levels) ? &levels[i + 1] : nullptr;
    if (!validate_links(levels[i], next_level)) {
      return false;
    }
  }

  const TailMode leaf_tail_mode = levels[num_levels - 1].tail.mode;
  uint32_t expected_node_order = 0;
  for (std::size_t rev = 0; rev < num_levels; ++rev) {
    const std::size_t i = num_levels - 1 - rev;
    const bool is_root = (i == 0);
    const char *cache_data = nullptr;
    std::size_t cache_count = 0;
    if (!cursor.read_vector<Cache>(cache_data, cache_count)) {
      return false;
    }
    if (!validate_cache(cache_data, cache_count, levels[i], is_root)) {
      return false;
    }
    uint32_t num_l1_nodes = 0;
    uint32_t config_flags = 0;
    if (!cursor.read_pod(num_l1_nodes) || !cursor.read_pod(config_flags)) {
      return false;
    }
    if (num_l1_nodes != levels[i].root_degree) {
      return false;
    }
    if (!validate_config_flags(config_flags, rev + 1, leaf_tail_mode,
                               expected_node_order)) {
      return false;
    }
  }

  if (check_key_length) {
    uint64_t next_max_len = levels[num_levels - 1].tail.max_len;
    bool overflow = false;
    for (std::size_t rev = 0; rev < num_levels; ++rev) {
      const LevelView &level = levels[num_levels - 1 - rev];
      const uint64_t depth = level.max_depth;
      const uint64_t max_links =
          std::min<uint64_t>(depth, level.link_flags.num_1s);
      const uint64_t plain_edges = depth - max_links;
      if (max_links > 0) {
        if (overflow || (next_max_len > (UINT64_MAX / max_links))) {
          overflow = true;
          continue;
        }
        const uint64_t link_bytes = max_links * next_max_len;
        if (plain_edges > (UINT64_MAX - link_bytes)) {
          overflow = true;
          continue;
        }
        next_max_len = link_bytes + plain_edges;
      } else {
        overflow = false;
        next_max_len = plain_edges;
      }
    }
    if (overflow || (next_max_len > max_key_length)) {
      return false;
    }
  }

  return true;
}

bool LoudsTrie::lookup(Agent &agent) const {
  assert(agent.has_state());

  State &state = agent.state();
  state.lookup_init();
  while (state.query_pos() < agent.query().length()) {
    if (!find_child(agent)) {
      return false;
    }
  }
  if (!terminal_flags_[state.node_id()]) {
    return false;
  }
  agent.set_key(agent.query().ptr(), agent.query().length());
  agent.set_key(terminal_flags_.rank1(state.node_id()));
  return true;
}

void LoudsTrie::reverse_lookup(Agent &agent) const {
  assert(agent.has_state());
  MARISA_THROW_IF(agent.query().id() >= size(), std::out_of_range);

  State &state = agent.state();
  state.reverse_lookup_init();

  state.set_node_id(terminal_flags_.select1(agent.query().id()));
  if (state.node_id() == 0) {
    agent.set_key(state.key_buf().data(), state.key_buf().size());
    agent.set_key(agent.query().id());
    return;
  }
  for (;;) {
    if (link_flags_[state.node_id()]) {
      const std::size_t prev_key_pos = state.key_buf().size();
      restore(agent, get_link(state.node_id()));
      std::reverse(
          state.key_buf().begin() + static_cast<ptrdiff_t>(prev_key_pos),
          state.key_buf().end());
    } else {
      state.key_buf().push_back(static_cast<char>(bases_[state.node_id()]));
    }

    if (state.node_id() <= num_l1_nodes_) {
      std::reverse(state.key_buf().begin(), state.key_buf().end());
      agent.set_key(state.key_buf().data(), state.key_buf().size());
      agent.set_key(agent.query().id());
      return;
    }
    state.set_node_id(louds_.select1(state.node_id()) - state.node_id() - 1);
  }
}

bool LoudsTrie::common_prefix_search(Agent &agent) const {
  assert(agent.has_state());

  State &state = agent.state();
  if (state.status_code() == MARISA_END_OF_COMMON_PREFIX_SEARCH) {
    return false;
  }

  if (state.status_code() != MARISA_READY_TO_COMMON_PREFIX_SEARCH) {
    state.common_prefix_search_init();
    if (terminal_flags_[state.node_id()]) {
      agent.set_key(agent.query().ptr(), state.query_pos());
      agent.set_key(terminal_flags_.rank1(state.node_id()));
      return true;
    }
  }

  while (state.query_pos() < agent.query().length()) {
    if (!find_child(agent)) {
      state.set_status_code(MARISA_END_OF_COMMON_PREFIX_SEARCH);
      return false;
    }
    if (terminal_flags_[state.node_id()]) {
      agent.set_key(agent.query().ptr(), state.query_pos());
      agent.set_key(terminal_flags_.rank1(state.node_id()));
      return true;
    }
  }
  state.set_status_code(MARISA_END_OF_COMMON_PREFIX_SEARCH);
  return false;
}

bool LoudsTrie::predictive_search(Agent &agent) const {
  assert(agent.has_state());

  State &state = agent.state();
  if (state.status_code() == MARISA_END_OF_PREDICTIVE_SEARCH) {
    return false;
  }

  if (state.status_code() != MARISA_READY_TO_PREDICTIVE_SEARCH) {
    state.predictive_search_init();
    while (state.query_pos() < agent.query().length()) {
      if (!predictive_find_child(agent)) {
        state.set_status_code(MARISA_END_OF_PREDICTIVE_SEARCH);
        return false;
      }
    }

    History history;
    history.set_node_id(state.node_id());
    history.set_key_pos(state.key_buf().size());
    state.history().push_back(history);
    state.set_history_pos(1);

    if (terminal_flags_[state.node_id()]) {
      agent.set_key(state.key_buf().data(), state.key_buf().size());
      agent.set_key(terminal_flags_.rank1(state.node_id()));
      return true;
    }
  }

  for (;;) {
    if (state.history_pos() == state.history().size()) {
      const History &current = state.history().back();
      History next;
      next.set_louds_pos(louds_.select0(current.node_id()) + 1);
      next.set_node_id(next.louds_pos() - current.node_id() - 1);
      state.history().push_back(next);
    }

    History &next = state.history()[state.history_pos()];
    const bool link_flag = louds_[next.louds_pos()];
    next.set_louds_pos(next.louds_pos() + 1);
    if (link_flag) {
      state.set_history_pos(state.history_pos() + 1);
      if (link_flags_[next.node_id()]) {
        next.set_link_id(update_link_id(next.link_id(), next.node_id()));
        restore(agent, get_link(next.node_id(), next.link_id()));
      } else {
        state.key_buf().push_back(static_cast<char>(bases_[next.node_id()]));
      }
      next.set_key_pos(state.key_buf().size());

      if (terminal_flags_[next.node_id()]) {
        if (next.key_id() == MARISA_INVALID_KEY_ID) {
          next.set_key_id(terminal_flags_.rank1(next.node_id()));
        } else {
          next.set_key_id(next.key_id() + 1);
        }
        agent.set_key(state.key_buf().data(), state.key_buf().size());
        agent.set_key(next.key_id());
        return true;
      }
    } else if (state.history_pos() != 1) {
      History &current = state.history()[state.history_pos() - 1];
      current.set_node_id(current.node_id() + 1);
      const History &prev = state.history()[state.history_pos() - 2];
      state.key_buf().resize(prev.key_pos());
      state.set_history_pos(state.history_pos() - 1);
    } else {
      state.set_status_code(MARISA_END_OF_PREDICTIVE_SEARCH);
      return false;
    }
  }
}

std::size_t LoudsTrie::total_size() const {
  return louds_.total_size() + terminal_flags_.total_size() +
         link_flags_.total_size() + bases_.total_size() + extras_.total_size() +
         tail_.total_size() +
         ((next_trie_ != nullptr) ? next_trie_->total_size() : 0) +
         cache_.total_size();
}

std::size_t LoudsTrie::io_size() const {
  return Header().io_size() + louds_.io_size() + terminal_flags_.io_size() +
         link_flags_.io_size() + bases_.io_size() + extras_.io_size() +
         tail_.io_size() +
         ((next_trie_ != nullptr) ? (next_trie_->io_size() - Header().io_size())
                                  : 0) +
         cache_.io_size() + (sizeof(uint32_t) * 2);
}

void LoudsTrie::clear() noexcept {
  LoudsTrie().swap(*this);
}

void LoudsTrie::swap(LoudsTrie &rhs) noexcept {
  louds_.swap(rhs.louds_);
  terminal_flags_.swap(rhs.terminal_flags_);
  link_flags_.swap(rhs.link_flags_);
  bases_.swap(rhs.bases_);
  extras_.swap(rhs.extras_);
  tail_.swap(rhs.tail_);
  next_trie_.swap(rhs.next_trie_);
  cache_.swap(rhs.cache_);
  std::swap(cache_mask_, rhs.cache_mask_);
  std::swap(num_l1_nodes_, rhs.num_l1_nodes_);
  config_.swap(rhs.config_);
  mapper_.swap(rhs.mapper_);
}

void LoudsTrie::build_(Keyset &keyset, const Config &config) {
  Vector<Key> keys;
  keys.resize(keyset.size());
  for (std::size_t i = 0; i < keyset.size(); ++i) {
    keys[i].set_str(keyset[i].ptr(), keyset[i].length());
    keys[i].set_weight(keyset[i].weight());
  }

  Vector<uint32_t> terminals;
  build_trie(keys, &terminals, config, 1);

  using TerminalIdPair = std::pair<uint32_t, uint32_t>;
  const std::size_t pairs_size = terminals.size();
  std::unique_ptr<TerminalIdPair[]> pairs(new TerminalIdPair[pairs_size]);
  for (std::size_t i = 0; i < pairs_size; ++i) {
    pairs[i].first = terminals[i];
    pairs[i].second = static_cast<uint32_t>(i);
  }
  terminals.clear();
  std::sort(pairs.get(), pairs.get() + pairs_size);

  std::size_t node_id = 0;
  for (std::size_t i = 0; i < pairs_size; ++i) {
    while (node_id < pairs[i].first) {
      terminal_flags_.push_back(false);
      ++node_id;
    }
    if (node_id == pairs[i].first) {
      terminal_flags_.push_back(true);
      ++node_id;
    }
  }
  while (node_id < bases_.size()) {
    terminal_flags_.push_back(false);
    ++node_id;
  }
  terminal_flags_.push_back(false);
  terminal_flags_.build(false, true);

  for (std::size_t i = 0; i < keyset.size(); ++i) {
    keyset[pairs[i].second].set_id(terminal_flags_.rank1(pairs[i].first));
  }
}

template <typename T>
void LoudsTrie::build_trie(Vector<T> &keys, Vector<uint32_t> *terminals,
                           const Config &config, std::size_t trie_id) {
  build_current_trie(keys, terminals, config, trie_id);

  Vector<uint32_t> next_terminals;
  if (!keys.empty()) {
    build_next_trie(keys, &next_terminals, config, trie_id);
  }

  if (next_trie_ != nullptr) {
    config_.parse(static_cast<int>((next_trie_->num_tries() + 1)) |
                  next_trie_->tail_mode() | next_trie_->node_order());
  } else {
    config_.parse(1 | tail_.mode() | config.node_order() |
                  config.cache_level());
  }

  link_flags_.build(false, false);
  std::size_t node_id = 0;
  for (std::size_t i = 0; i < next_terminals.size(); ++i) {
    while (!link_flags_[node_id]) {
      ++node_id;
    }
    bases_[node_id] = static_cast<uint8_t>(next_terminals[i] % 256);
    next_terminals[i] /= 256;
    ++node_id;
  }
  extras_.build(next_terminals);
  fill_cache();
}

template <typename T>
void LoudsTrie::build_current_trie(Vector<T> &keys, Vector<uint32_t> *terminals,
                                   const Config &config, std::size_t trie_id) {
  for (std::size_t i = 0; i < keys.size(); ++i) {
    keys[i].set_id(i);
  }
  const std::size_t num_keys = algorithm::sort(keys.begin(), keys.end());
  reserve_cache(config, trie_id, num_keys);

  louds_.push_back(true);
  louds_.push_back(false);
  bases_.push_back('\0');
  link_flags_.push_back(false);

  Vector<T> next_keys;
  std::queue<Range> queue;
  Vector<WeightedRange> w_ranges;

  queue.push(make_range(0, keys.size(), 0));
  while (!queue.empty()) {
    const std::size_t node_id = link_flags_.size() - queue.size();

    Range range = queue.front();
    queue.pop();

    while ((range.begin() < range.end()) &&
           (keys[range.begin()].length() == range.key_pos())) {
      keys[range.begin()].set_terminal(node_id);
      range.set_begin(range.begin() + 1);
    }

    if (range.begin() == range.end()) {
      louds_.push_back(false);
      continue;
    }

    w_ranges.clear();
    double weight = double{keys[range.begin()].weight()};
    for (std::size_t i = range.begin() + 1; i < range.end(); ++i) {
      if (keys[i - 1][range.key_pos()] != keys[i][range.key_pos()]) {
        w_ranges.push_back(make_weighted_range(
            range.begin(), i, range.key_pos(), static_cast<float>(weight)));
        range.set_begin(i);
        weight = 0.0;
      }
      weight += double{keys[i].weight()};
    }
    w_ranges.push_back(make_weighted_range(range.begin(), range.end(),
                                           range.key_pos(),
                                           static_cast<float>(weight)));
    if (config.node_order() == MARISA_WEIGHT_ORDER) {
      std::stable_sort(w_ranges.begin(), w_ranges.end(),
                       std::greater<WeightedRange>());
    }

    if (node_id == 0) {
      num_l1_nodes_ = w_ranges.size();
    }

    for (std::size_t i = 0; i < w_ranges.size(); ++i) {
      WeightedRange &w_range = w_ranges[i];
      std::size_t key_pos = w_range.key_pos() + 1;
      while (key_pos < keys[w_range.begin()].length()) {
        std::size_t j;
        for (j = w_range.begin() + 1; j < w_range.end(); ++j) {
          if (keys[j - 1][key_pos] != keys[j][key_pos]) {
            break;
          }
        }
        if (j < w_range.end()) {
          break;
        }
        ++key_pos;
      }
      cache<T>(node_id, bases_.size(), w_range.weight(),
               keys[w_range.begin()][w_range.key_pos()]);

      if (key_pos == w_range.key_pos() + 1) {
        bases_.push_back(static_cast<unsigned char>(
            keys[w_range.begin()][w_range.key_pos()]));
        link_flags_.push_back(false);
      } else {
        bases_.push_back('\0');
        link_flags_.push_back(true);
        T next_key;
        next_key.set_str(keys[w_range.begin()].ptr(),
                         keys[w_range.begin()].length());
        next_key.substr(w_range.key_pos(), key_pos - w_range.key_pos());
        next_key.set_weight(w_range.weight());
        next_keys.push_back(next_key);
      }
      w_range.set_key_pos(key_pos);
      queue.push(w_range.range());
      louds_.push_back(true);
    }
    louds_.push_back(false);
  }

  louds_.push_back(false);
  louds_.build(trie_id == 1, true);
  bases_.shrink();

  build_terminals(keys, terminals);
  keys.swap(next_keys);
}

template <>
void LoudsTrie::build_next_trie(Vector<Key> &keys, Vector<uint32_t> *terminals,
                                const Config &config, std::size_t trie_id) {
  if (trie_id == config.num_tries()) {
    Vector<Entry> entries;
    entries.resize(keys.size());
    for (std::size_t i = 0; i < keys.size(); ++i) {
      entries[i].set_str(keys[i].ptr(), keys[i].length());
    }
    tail_.build(entries, terminals, config.tail_mode());
    return;
  }
  Vector<ReverseKey> reverse_keys;
  reverse_keys.resize(keys.size());
  for (std::size_t i = 0; i < keys.size(); ++i) {
    reverse_keys[i].set_str(keys[i].ptr(), keys[i].length());
    reverse_keys[i].set_weight(keys[i].weight());
  }
  keys.clear();
  next_trie_.reset(new LoudsTrie);
  next_trie_->build_trie(reverse_keys, terminals, config, trie_id + 1);
}

template <>
void LoudsTrie::build_next_trie(Vector<ReverseKey> &keys,
                                Vector<uint32_t> *terminals,
                                const Config &config, std::size_t trie_id) {
  if (trie_id == config.num_tries()) {
    Vector<Entry> entries;
    entries.resize(keys.size());
    for (std::size_t i = 0; i < keys.size(); ++i) {
      entries[i].set_str(keys[i].ptr(), keys[i].length());
    }
    tail_.build(entries, terminals, config.tail_mode());
    return;
  }
  next_trie_.reset(new LoudsTrie);
  next_trie_->build_trie(keys, terminals, config, trie_id + 1);
}

template <typename T>
void LoudsTrie::build_terminals(const Vector<T> &keys,
                                Vector<uint32_t> *terminals) const {
  Vector<uint32_t> temp;
  temp.resize(keys.size());
  for (std::size_t i = 0; i < keys.size(); ++i) {
    temp[keys[i].id()] = static_cast<uint32_t>(keys[i].terminal());
  }
  terminals->swap(temp);
}

template <>
void LoudsTrie::cache<Key>(std::size_t parent, std::size_t child, float weight,
                           char label) {
  assert(parent < child);

  const std::size_t cache_id = get_cache_id(parent, label);
  if (weight > cache_[cache_id].weight()) {
    cache_[cache_id].set_parent(parent);
    cache_[cache_id].set_child(child);
    cache_[cache_id].set_weight(weight);
  }
}

void LoudsTrie::reserve_cache(const Config &config, std::size_t trie_id,
                              std::size_t num_keys) {
  std::size_t cache_size = (trie_id == 1) ? 256 : 1;
  while (cache_size < (num_keys / config.cache_level())) {
    cache_size *= 2;
  }
  cache_.resize(cache_size);
  cache_mask_ = cache_size - 1;
}

template <>
void LoudsTrie::cache<ReverseKey>(std::size_t parent, std::size_t child,
                                  float weight, char) {
  assert(parent < child);

  const std::size_t cache_id = get_cache_id(child);
  if (weight > cache_[cache_id].weight()) {
    cache_[cache_id].set_parent(parent);
    cache_[cache_id].set_child(child);
    cache_[cache_id].set_weight(weight);
  }
}

void LoudsTrie::fill_cache() {
  for (std::size_t i = 0; i < cache_.size(); ++i) {
    const std::size_t node_id = cache_[i].child();
    if (node_id != 0) {
      cache_[i].set_base(bases_[node_id]);
      cache_[i].set_extra(!link_flags_[node_id]
                              ? MARISA_INVALID_EXTRA
                              : extras_[link_flags_.rank1(node_id)]);
    } else {
      cache_[i].set_parent(UINT32_MAX);
      cache_[i].set_child(UINT32_MAX);
    }
  }
}

void LoudsTrie::map_(Mapper &mapper, std::size_t depth) {
  louds_.map(mapper);
  terminal_flags_.map(mapper);
  link_flags_.map(mapper);
  bases_.map(mapper);
  extras_.map(mapper);
  tail_.map(mapper);
  if ((link_flags_.num_1s() != 0) && tail_.empty()) {
    MARISA_THROW_IF(depth >= MARISA_MAX_NUM_TRIES, std::runtime_error);
    next_trie_.reset(new LoudsTrie);
    next_trie_->map_(mapper, depth + 1);
  }
  cache_.map(mapper);
  cache_mask_ = cache_.size() - 1;
  {
    uint32_t temp_num_l1_nodes;
    mapper.map(&temp_num_l1_nodes);
    num_l1_nodes_ = temp_num_l1_nodes;
  }
  {
    uint32_t temp_config_flags;
    mapper.map(&temp_config_flags);
    config_.parse(static_cast<int>(temp_config_flags));
  }
}

void LoudsTrie::read_(Reader &reader, std::size_t depth) {
  louds_.read(reader);
  terminal_flags_.read(reader);
  link_flags_.read(reader);
  bases_.read(reader);
  extras_.read(reader);
  tail_.read(reader);
  if ((link_flags_.num_1s() != 0) && tail_.empty()) {
    MARISA_THROW_IF(depth >= MARISA_MAX_NUM_TRIES, std::runtime_error);
    next_trie_.reset(new LoudsTrie);
    next_trie_->read_(reader, depth + 1);
  }
  cache_.read(reader);
  cache_mask_ = cache_.size() - 1;
  {
    uint32_t temp_num_l1_nodes;
    reader.read(&temp_num_l1_nodes);
    num_l1_nodes_ = temp_num_l1_nodes;
  }
  {
    uint32_t temp_config_flags;
    reader.read(&temp_config_flags);
    config_.parse(static_cast<int>(temp_config_flags));
  }
}

void LoudsTrie::write_(Writer &writer) const {
  louds_.write(writer);
  terminal_flags_.write(writer);
  link_flags_.write(writer);
  bases_.write(writer);
  extras_.write(writer);
  tail_.write(writer);
  if (next_trie_ != nullptr) {
    next_trie_->write_(writer);
  }
  cache_.write(writer);
  writer.write(static_cast<uint32_t>(num_l1_nodes_));
  writer.write(static_cast<uint32_t>(config_.flags()));
}

bool LoudsTrie::find_child(Agent &agent) const {
  assert(agent.state().query_pos() < agent.query().length());

  State &state = agent.state();
  const std::size_t cache_id =
      get_cache_id(state.node_id(), agent.query()[state.query_pos()]);
  if (state.node_id() == cache_[cache_id].parent()) {
    if (cache_[cache_id].extra() != MARISA_INVALID_EXTRA) {
      if (!match(agent, cache_[cache_id].link())) {
        return false;
      }
    } else {
      state.set_query_pos(state.query_pos() + 1);
    }
    state.set_node_id(cache_[cache_id].child());
    return true;
  }

  std::size_t louds_pos = louds_.select0(state.node_id()) + 1;
  if (!louds_[louds_pos]) {
    return false;
  }
  state.set_node_id(louds_pos - state.node_id() - 1);
  std::size_t link_id = MARISA_INVALID_LINK_ID;
  do {
    if (link_flags_[state.node_id()]) {
      link_id = update_link_id(link_id, state.node_id());
      const std::size_t prev_query_pos = state.query_pos();
      if (match(agent, get_link(state.node_id(), link_id))) {
        return true;
      }
      if (state.query_pos() != prev_query_pos) {
        return false;
      }
    } else if (bases_[state.node_id()] ==
               static_cast<uint8_t>(agent.query()[state.query_pos()])) {
      state.set_query_pos(state.query_pos() + 1);
      return true;
    }
    state.set_node_id(state.node_id() + 1);
    ++louds_pos;
  } while (louds_[louds_pos]);
  return false;
}

bool LoudsTrie::predictive_find_child(Agent &agent) const {
  assert(agent.state().query_pos() < agent.query().length());

  State &state = agent.state();
  const std::size_t cache_id =
      get_cache_id(state.node_id(), agent.query()[state.query_pos()]);
  if (state.node_id() == cache_[cache_id].parent()) {
    if (cache_[cache_id].extra() != MARISA_INVALID_EXTRA) {
      if (!prefix_match(agent, cache_[cache_id].link())) {
        return false;
      }
    } else {
      state.key_buf().push_back(cache_[cache_id].label());
      state.set_query_pos(state.query_pos() + 1);
    }
    state.set_node_id(cache_[cache_id].child());
    return true;
  }

  std::size_t louds_pos = louds_.select0(state.node_id()) + 1;
  if (!louds_[louds_pos]) {
    return false;
  }
  state.set_node_id(louds_pos - state.node_id() - 1);
  std::size_t link_id = MARISA_INVALID_LINK_ID;
  do {
    if (link_flags_[state.node_id()]) {
      link_id = update_link_id(link_id, state.node_id());
      const std::size_t prev_query_pos = state.query_pos();
      if (prefix_match(agent, get_link(state.node_id(), link_id))) {
        return true;
      }
      if (state.query_pos() != prev_query_pos) {
        return false;
      }
    } else if (bases_[state.node_id()] ==
               static_cast<uint8_t>(agent.query()[state.query_pos()])) {
      state.key_buf().push_back(static_cast<char>(bases_[state.node_id()]));
      state.set_query_pos(state.query_pos() + 1);
      return true;
    }
    state.set_node_id(state.node_id() + 1);
    ++louds_pos;
  } while (louds_[louds_pos]);
  return false;
}

void LoudsTrie::restore(Agent &agent, std::size_t link) const {
  if (next_trie_ != nullptr) {
    next_trie_->restore_(agent, link);
  } else {
    tail_.restore(agent, link);
  }
}

bool LoudsTrie::match(Agent &agent, std::size_t link) const {
  if (next_trie_ != nullptr) {
    return next_trie_->match_(agent, link);
  }
  return tail_.match(agent, link);
}

bool LoudsTrie::prefix_match(Agent &agent, std::size_t link) const {
  if (next_trie_ != nullptr) {
    return next_trie_->prefix_match_(agent, link);
  }
  return tail_.prefix_match(agent, link);
}

void LoudsTrie::restore_(Agent &agent, std::size_t node_id) const {
  assert(node_id != 0);

  State &state = agent.state();
  for (;;) {
    const std::size_t cache_id = get_cache_id(node_id);
    if (node_id == cache_[cache_id].child()) {
      if (cache_[cache_id].extra() != MARISA_INVALID_EXTRA) {
        restore(agent, cache_[cache_id].link());
      } else {
        state.key_buf().push_back(cache_[cache_id].label());
      }

      node_id = cache_[cache_id].parent();
      if (node_id == 0) {
        return;
      }
      continue;
    }

    if (link_flags_[node_id]) {
      restore(agent, get_link(node_id));
    } else {
      state.key_buf().push_back(static_cast<char>(bases_[node_id]));
    }

    if (node_id <= num_l1_nodes_) {
      return;
    }
    node_id = louds_.select1(node_id) - node_id - 1;
  }
}

bool LoudsTrie::match_(Agent &agent, std::size_t node_id) const {
  assert(agent.state().query_pos() < agent.query().length());
  assert(node_id != 0);

  State &state = agent.state();
  for (;;) {
    const std::size_t cache_id = get_cache_id(node_id);
    if (node_id == cache_[cache_id].child()) {
      if (cache_[cache_id].extra() != MARISA_INVALID_EXTRA) {
        if (!match(agent, cache_[cache_id].link())) {
          return false;
        }
      } else if (cache_[cache_id].label() == agent.query()[state.query_pos()]) {
        state.set_query_pos(state.query_pos() + 1);
      } else {
        return false;
      }

      node_id = cache_[cache_id].parent();
      if (node_id == 0) {
        return true;
      }
      if (state.query_pos() >= agent.query().length()) {
        return false;
      }
      continue;
    }

    if (link_flags_[node_id]) {
      if (next_trie_ != nullptr) {
        if (!match(agent, get_link(node_id))) {
          return false;
        }
      } else if (!tail_.match(agent, get_link(node_id))) {
        return false;
      }
    } else if (bases_[node_id] ==
               static_cast<uint8_t>(agent.query()[state.query_pos()])) {
      state.set_query_pos(state.query_pos() + 1);
    } else {
      return false;
    }

    if (node_id <= num_l1_nodes_) {
      return true;
    }
    if (state.query_pos() >= agent.query().length()) {
      return false;
    }
    node_id = louds_.select1(node_id) - node_id - 1;
  }
}

bool LoudsTrie::prefix_match_(Agent &agent, std::size_t node_id) const {
  assert(agent.state().query_pos() < agent.query().length());
  assert(node_id != 0);

  State &state = agent.state();
  for (;;) {
    const std::size_t cache_id = get_cache_id(node_id);
    if (node_id == cache_[cache_id].child()) {
      if (cache_[cache_id].extra() != MARISA_INVALID_EXTRA) {
        if (!prefix_match(agent, cache_[cache_id].link())) {
          return false;
        }
      } else if (cache_[cache_id].label() == agent.query()[state.query_pos()]) {
        state.key_buf().push_back(cache_[cache_id].label());
        state.set_query_pos(state.query_pos() + 1);
      } else {
        return false;
      }

      node_id = cache_[cache_id].parent();
      if (node_id == 0) {
        return true;
      }
    } else {
      if (link_flags_[node_id]) {
        if (!prefix_match(agent, get_link(node_id))) {
          return false;
        }
      } else if (bases_[node_id] ==
                 static_cast<uint8_t>(agent.query()[state.query_pos()])) {
        state.key_buf().push_back(static_cast<char>(bases_[node_id]));
        state.set_query_pos(state.query_pos() + 1);
      } else {
        return false;
      }

      if (node_id <= num_l1_nodes_) {
        return true;
      }
      node_id = louds_.select1(node_id) - node_id - 1;
    }

    if (state.query_pos() >= agent.query().length()) {
      restore_(agent, node_id);
      return true;
    }
  }
}

std::size_t LoudsTrie::get_cache_id(std::size_t node_id, char label) const {
  return (node_id ^ (node_id << 5) ^ static_cast<uint8_t>(label)) & cache_mask_;
}

std::size_t LoudsTrie::get_cache_id(std::size_t node_id) const {
  return node_id & cache_mask_;
}

std::size_t LoudsTrie::get_link(std::size_t node_id) const {
  return bases_[node_id] | (extras_[link_flags_.rank1(node_id)] * 256);
}

std::size_t LoudsTrie::get_link(std::size_t node_id,
                                std::size_t link_id) const {
  return bases_[node_id] | (extras_[link_id] * 256);
}

std::size_t LoudsTrie::update_link_id(std::size_t link_id,
                                      std::size_t node_id) const {
  return (link_id == MARISA_INVALID_LINK_ID) ? link_flags_.rank1(node_id)
                                             : (link_id + 1);
}

}  // namespace marisa::grimoire::trie
