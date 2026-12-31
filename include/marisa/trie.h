#ifndef MARISA_TRIE_H_
#define MARISA_TRIE_H_

#include <cstddef>
#include <memory>

#include "marisa/agent.h"   // IWYU pragma: export
#include "marisa/keyset.h"  // IWYU pragma: export

namespace marisa {
namespace grimoire::trie {

class LoudsTrie;

}  // namespace grimoire::trie

class Trie {
  friend class TrieIO;

 public:
  Trie();
  ~Trie();

  Trie(const Trie &) = delete;
  Trie &operator=(const Trie &) = delete;

  Trie(Trie &&) noexcept;
  Trie &operator=(Trie &&) noexcept;

  void build(Keyset &keyset, int config_flags = 0);

  void mmap(const char *filename, int flags = 0);
  void map(const void *ptr, std::size_t size);

  // Validates a serialized trie buffer before calling map(). Returns false if
  // ptr is null; otherwise [ptr, ptr + size) must be readable and remain
  // unchanged until map() completes and while mapped. Checks 8-byte alignment,
  // header, section bounds, bit-vector contents and rank/select indices, LOUDS
  // tree structure, links, cache entries (slot indices are checked on nested
  // levels and on non-link root entries), and config flags in O(size log size)
  // worst-case time (at most 23 binary-search steps per cache entry) and O(1)
  // extra space without allocating or throwing. Trailing bytes after the
  // serialized trie are allowed, matching map(); check io_size() == size after
  // mapping to require an exact-length buffer. Note that map() may still throw
  // std::bad_alloc.
  [[nodiscard]] static bool validate(const void *ptr,
                                     std::size_t size) noexcept;

  // Same as validate(ptr, size), and also rejects tries whose conservative
  // O(1)-space upper bound on expanded key length exceeds max_key_length.
  // Callers running reverse_lookup() or predictive_search() on untrusted tries
  // should pass a bounded max_key_length (at most UINT32_MAX, since Key stores
  // lengths as uint32_t) to guard against exponential key expansion, though
  // this may reject valid multi-level tries with a large product of per-level
  // depths.
  [[nodiscard]] static bool validate(const void *ptr, std::size_t size,
                                     std::size_t max_key_length) noexcept;

  void load(const char *filename);
  void read(int fd);

  void save(const char *filename) const;
  void write(int fd) const;

  bool lookup(Agent &agent) const;
  void reverse_lookup(Agent &agent) const;
  bool common_prefix_search(Agent &agent) const;
  bool predictive_search(Agent &agent) const;

  std::size_t num_tries() const;
  std::size_t num_keys() const;
  std::size_t num_nodes() const;

  TailMode tail_mode() const;
  NodeOrder node_order() const;

  bool empty() const;
  std::size_t size() const;
  std::size_t total_size() const;
  std::size_t io_size() const;

  void clear() noexcept;
  void swap(Trie &rhs) noexcept;

 private:
  std::unique_ptr<grimoire::trie::LoudsTrie> trie_;
};

}  // namespace marisa

#endif  // MARISA_TRIE_H_
