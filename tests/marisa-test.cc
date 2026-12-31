#include <marisa.h>
#include <marisa/grimoire/io.h>
#include <marisa/grimoire/trie/cache.h>
#include <marisa/grimoire/vector.h>
#include <marisa/grimoire/vector/rank-index.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "marisa-assert.h"

namespace {

std::random_device seed_gen;
std::mt19937 random_engine(seed_gen());

void TestEmptyTrie() {
  TEST_START();

  marisa::Trie trie;

  EXCEPT(trie.save("marisa-test.dat"), std::logic_error);
#ifdef _MSC_VER
  EXCEPT(trie.write(::_fileno(stdout)), std::logic_error);
#else   // _MSC_VER
  EXCEPT(trie.write(::fileno(stdout)), std::logic_error);
#endif  // _MSC_VER
  EXCEPT(std::cout << trie, std::logic_error);
  EXCEPT(marisa::fwrite(stdout, trie), std::logic_error);

  marisa::Agent agent;

  EXCEPT(trie.lookup(agent), std::logic_error);
  EXCEPT(trie.reverse_lookup(agent), std::logic_error);
  EXCEPT(trie.common_prefix_search(agent), std::logic_error);
  EXCEPT(trie.predictive_search(agent), std::logic_error);

  EXCEPT(trie.num_tries(), std::logic_error);
  EXCEPT(trie.num_keys(), std::logic_error);
  EXCEPT(trie.num_nodes(), std::logic_error);

  EXCEPT(trie.tail_mode(), std::logic_error);
  EXCEPT(trie.node_order(), std::logic_error);

  EXCEPT(trie.empty(), std::logic_error);
  EXCEPT(trie.size(), std::logic_error);
  EXCEPT(trie.total_size(), std::logic_error);
  EXCEPT(trie.io_size(), std::logic_error);

  marisa::Keyset keyset;
  trie.build(keyset);

  ASSERT(!trie.lookup(agent));
  EXCEPT(trie.reverse_lookup(agent), std::out_of_range);
  ASSERT(!trie.common_prefix_search(agent));
  ASSERT(!trie.predictive_search(agent));

  ASSERT(trie.num_tries() == 1);
  ASSERT(trie.num_keys() == 0);
  ASSERT(trie.num_nodes() == 1);

  ASSERT(trie.tail_mode() == MARISA_DEFAULT_TAIL);
  ASSERT(trie.node_order() == MARISA_DEFAULT_ORDER);

  ASSERT(trie.empty());
  ASSERT(trie.size() == 0);
  ASSERT(trie.total_size() != 0);
  ASSERT(trie.io_size() != 0);

  keyset.push_back("");
  trie.build(keyset);

  ASSERT(trie.lookup(agent));
  trie.reverse_lookup(agent);
  ASSERT(trie.common_prefix_search(agent));
  ASSERT(!trie.common_prefix_search(agent));
  ASSERT(trie.predictive_search(agent));
  ASSERT(!trie.predictive_search(agent));

  ASSERT(trie.num_keys() == 1);
  ASSERT(trie.num_nodes() == 1);

  ASSERT(!trie.empty());
  ASSERT(trie.size() == 1);
  ASSERT(trie.total_size() != 0);
  ASSERT(trie.io_size() != 0);

  TEST_END();
}

void TestTinyTrie() {
  TEST_START();

  marisa::Keyset keyset;
  keyset.push_back("bach");
  keyset.push_back("bet");
  keyset.push_back("chat");
  keyset.push_back("check");
  keyset.push_back("check");

  marisa::Trie trie;
  trie.build(keyset, 1);

  ASSERT(trie.num_tries() == 1);
  ASSERT(trie.num_keys() == 4);
  ASSERT(trie.num_nodes() == 7);

  ASSERT(trie.tail_mode() == MARISA_DEFAULT_TAIL);
  ASSERT(trie.node_order() == MARISA_DEFAULT_ORDER);

  ASSERT(keyset[0].id() == 2);
  ASSERT(keyset[1].id() == 3);
  ASSERT(keyset[2].id() == 1);
  ASSERT(keyset[3].id() == 0);
  ASSERT(keyset[4].id() == 0);

  marisa::Agent agent;
  for (std::size_t i = 0; i < keyset.size(); ++i) {
    agent.set_query(keyset[i].ptr(), keyset[i].length());
    ASSERT(trie.lookup(agent));
    ASSERT(agent.key().id() == keyset[i].id());

    agent.set_query(keyset[i].id());
    trie.reverse_lookup(agent);
    ASSERT(agent.key().length() == keyset[i].length());
    ASSERT(std::memcmp(agent.key().ptr(), keyset[i].ptr(),
                       agent.key().length()) == 0);
  }

  agent.set_query("be");
  ASSERT(!trie.common_prefix_search(agent));
  agent.set_query("beX");
  ASSERT(!trie.common_prefix_search(agent));
  agent.set_query("bet");
  ASSERT(trie.common_prefix_search(agent));
  ASSERT(!trie.common_prefix_search(agent));
  agent.set_query("betX");
  ASSERT(trie.common_prefix_search(agent));
  ASSERT(!trie.common_prefix_search(agent));

  agent.set_query("chatX");
  ASSERT(!trie.predictive_search(agent));
  agent.set_query("chat");
  ASSERT(trie.predictive_search(agent));
  ASSERT(agent.key().length() == 4);
  ASSERT(!trie.predictive_search(agent));

  agent.set_query("cha");
  ASSERT(trie.predictive_search(agent));
  ASSERT(agent.key().length() == 4);
  ASSERT(!trie.predictive_search(agent));

  agent.set_query("c");
  ASSERT(trie.predictive_search(agent));
  ASSERT(agent.key().length() == 5);
  ASSERT(std::memcmp(agent.key().ptr(), "check", 5) == 0);
  ASSERT(trie.predictive_search(agent));
  ASSERT(agent.key().length() == 4);
  ASSERT(std::memcmp(agent.key().ptr(), "chat", 4) == 0);
  ASSERT(!trie.predictive_search(agent));

  agent.set_query("ch");
  ASSERT(trie.predictive_search(agent));
  ASSERT(agent.key().length() == 5);
  ASSERT(std::memcmp(agent.key().ptr(), "check", 5) == 0);
  ASSERT(trie.predictive_search(agent));
  ASSERT(agent.key().length() == 4);
  ASSERT(std::memcmp(agent.key().ptr(), "chat", 4) == 0);
  ASSERT(!trie.predictive_search(agent));

  trie.build(keyset, 1 | MARISA_LABEL_ORDER);

  ASSERT(trie.num_tries() == 1);
  ASSERT(trie.num_keys() == 4);
  ASSERT(trie.num_nodes() == 7);

  ASSERT(trie.tail_mode() == MARISA_DEFAULT_TAIL);
  ASSERT(trie.node_order() == MARISA_LABEL_ORDER);

  ASSERT(keyset[0].id() == 0);
  ASSERT(keyset[1].id() == 1);
  ASSERT(keyset[2].id() == 2);
  ASSERT(keyset[3].id() == 3);
  ASSERT(keyset[4].id() == 3);

  for (std::size_t i = 0; i < keyset.size(); ++i) {
    agent.set_query(keyset[i].ptr(), keyset[i].length());
    ASSERT(trie.lookup(agent));
    ASSERT(agent.key().id() == keyset[i].id());

    agent.set_query(keyset[i].id());
    trie.reverse_lookup(agent);
    ASSERT(agent.key().length() == keyset[i].length());
    ASSERT(std::memcmp(agent.key().ptr(), keyset[i].ptr(),
                       agent.key().length()) == 0);
  }

  agent.set_query("");
  for (std::size_t i = 0; i < trie.size(); ++i) {
    ASSERT(trie.predictive_search(agent));
    ASSERT(agent.key().id() == i);
  }
  ASSERT(!trie.predictive_search(agent));

  TEST_END();
}

void MakeKeyset(std::size_t num_keys, marisa::TailMode tail_mode,
                marisa::Keyset *keyset) {
  char key_buf[16];
  for (std::size_t i = 0; i < num_keys; ++i) {
    const std::size_t length =
        static_cast<std::size_t>(random_engine()) % sizeof(key_buf);
    for (std::size_t j = 0; j < length; ++j) {
      key_buf[j] = static_cast<char>(random_engine() % 10);
      if (tail_mode == MARISA_TEXT_TAIL) {
        key_buf[j] = static_cast<char>(key_buf[j] + '0');
      }
    }
    keyset->push_back(key_buf, length);
  }
}

void TestLookup(const marisa::Trie &trie, const marisa::Keyset &keyset) {
  marisa::Agent agent;
  for (std::size_t i = 0; i < keyset.size(); ++i) {
    agent.set_query(keyset[i].ptr(), keyset[i].length());
    ASSERT(trie.lookup(agent));
    ASSERT(agent.key().id() == keyset[i].id());

    agent.set_query(keyset[i].id());
    trie.reverse_lookup(agent);
    ASSERT(agent.key().length() == keyset[i].length());
    ASSERT(std::memcmp(agent.key().ptr(), keyset[i].ptr(),
                       agent.key().length()) == 0);
  }
}

void TestCommonPrefixSearch(const marisa::Trie &trie,
                            const marisa::Keyset &keyset) {
  marisa::Agent agent;
  for (std::size_t i = 0; i < keyset.size(); ++i) {
    agent.set_query(keyset[i].ptr(), keyset[i].length());
    ASSERT(trie.common_prefix_search(agent));
    ASSERT(agent.key().id() <= keyset[i].id());
    while (trie.common_prefix_search(agent)) {
      ASSERT(agent.key().id() <= keyset[i].id());
    }
    ASSERT(agent.key().id() == keyset[i].id());
  }
}

void TestCommonPrefixSearchAgentCopy(const marisa::Trie &trie,
                                     const marisa::Keyset &keyset) {
  if (keyset.empty()) return;
  marisa::Agent agent;
  agent.set_query(keyset[0].ptr(), keyset[0].length());
  ASSERT(trie.common_prefix_search(agent));
  const std::string original_agent_key(agent.key().ptr(), agent.key().length());
  marisa::Agent agent_copy = agent;
  trie.common_prefix_search(agent);
  ASSERT(std::string(agent_copy.key().ptr(), agent_copy.key().length()) ==
         original_agent_key);
}

void TestPredictiveSearch(const marisa::Trie &trie,
                          const marisa::Keyset &keyset) {
  marisa::Agent agent;
  for (std::size_t i = 0; i < keyset.size(); ++i) {
    agent.set_query(keyset[i].ptr(), keyset[i].length());
    ASSERT(trie.predictive_search(agent));
    ASSERT(agent.key().id() == keyset[i].id());
    while (trie.predictive_search(agent)) {
      ASSERT(agent.key().id() > keyset[i].id());
    }
  }
}

void TestPredictiveSearchAgentCopy(const marisa::Trie &trie,
                                   const marisa::Keyset &keyset) {
  marisa::Agent agent;
  for (std::size_t i = 0; i < keyset.size(); ++i) {
    agent.set_query(keyset[i].ptr(), keyset[i].length());
    ASSERT(trie.predictive_search(agent));
    ASSERT(agent.key().id() == keyset[i].id());

    std::vector<marisa::Agent> agent_copies;
    std::vector<std::size_t> ids;
    std::vector<std::string> keys;
    while (trie.predictive_search(agent)) {
      ASSERT(agent.key().id() > keyset[i].id());
      ids.push_back(agent.key().id());
      keys.emplace_back(agent.key().ptr(), agent.key().length());

      // Tests copy constructor.
      agent_copies.push_back(agent);
    }

    for (std::size_t j = 0; j < agent_copies.size(); ++j) {
      marisa::Agent agent_copy;

      // Tests copy assignment.
      agent_copy = agent_copies[j];

      ASSERT(agent_copy.key().id() == ids[j]);
      ASSERT(std::string(agent_copy.key().ptr(), agent_copy.key().length()) ==
             keys[j]);
      if (j + 1 < agent_copies.size()) {
        ASSERT(trie.predictive_search(agent_copy));
        ASSERT(agent_copy.key().id() == ids[j + 1]);
        ASSERT(std::string(agent_copy.key().ptr(), agent_copy.key().length()) ==
               keys[j + 1]);
      } else {
        ASSERT(!trie.predictive_search(agent_copy));
      }
    }
  }
}

void TestPredictiveSearchAgentMove(const marisa::Trie &trie,
                                   const marisa::Keyset &keyset) {
  marisa::Agent agents[2];
  std::size_t current_agent = 0;

  const auto move_agent = [&]() {
    const std::size_t other_agent = (current_agent + 1) % 2;
    agents[other_agent] = std::move(agents[current_agent]);
    agents[current_agent] = {};
    current_agent = other_agent;
  };

  for (std::size_t i = 0; i < keyset.size(); ++i) {
    agents[current_agent].set_query(keyset[i].ptr(), keyset[i].length());
    move_agent();

    ASSERT(trie.predictive_search(agents[current_agent]));
    move_agent();

    ASSERT(agents[current_agent].key().id() == keyset[i].id());

    while (trie.predictive_search(agents[current_agent])) {
      move_agent();
      ASSERT(agents[current_agent].key().id() > keyset[i].id());
    }
  }
}

void TestTrie(int num_tries, marisa::TailMode tail_mode,
              marisa::NodeOrder node_order, marisa::Keyset &keyset) {
  for (std::size_t i = 0; i < keyset.size(); ++i) {
    keyset[i].set_weight(1.0F);
  }

  marisa::Trie trie;
  trie.build(keyset, num_tries | tail_mode | node_order);

  ASSERT(trie.num_tries() == static_cast<std::size_t>(num_tries));
  ASSERT(trie.num_keys() <= keyset.size());

  ASSERT(trie.tail_mode() == tail_mode);
  ASSERT(trie.node_order() == node_order);

  TestLookup(trie, keyset);
  TestCommonPrefixSearch(trie, keyset);
  TestCommonPrefixSearchAgentCopy(trie, keyset);
  TestPredictiveSearch(trie, keyset);
  TestPredictiveSearchAgentCopy(trie, keyset);
  TestPredictiveSearchAgentMove(trie, keyset);

  trie.save("marisa-test.dat");

  trie.clear();
  trie.load("marisa-test.dat");

  ASSERT(trie.num_tries() == static_cast<std::size_t>(num_tries));
  ASSERT(trie.num_keys() <= keyset.size());

  ASSERT(trie.tail_mode() == tail_mode);
  ASSERT(trie.node_order() == node_order);

  TestLookup(trie, keyset);

  {
    std::FILE *file;
#ifdef _MSC_VER
    ASSERT(::fopen_s(&file, "marisa-test.dat", "wb") == 0);
#else   // _MSC_VER
    file = std::fopen("marisa-test.dat", "wb");
    ASSERT(file != nullptr);
#endif  // _MSC_VER
    marisa::fwrite(file, trie);
    std::fclose(file);
    trie.clear();
#ifdef _MSC_VER
    ASSERT(::fopen_s(&file, "marisa-test.dat", "rb") == 0);
#else   // _MSC_VER
    file = std::fopen("marisa-test.dat", "rb");
    ASSERT(file != nullptr);
#endif  // _MSC_VER
    marisa::fread(file, &trie);
    std::fclose(file);
  }

  ASSERT(trie.num_tries() == static_cast<std::size_t>(num_tries));
  ASSERT(trie.num_keys() <= keyset.size());

  ASSERT(trie.tail_mode() == tail_mode);
  ASSERT(trie.node_order() == node_order);

  TestLookup(trie, keyset);

  trie.clear();
  trie.mmap("marisa-test.dat");

  ASSERT(trie.num_tries() == static_cast<std::size_t>(num_tries));
  ASSERT(trie.num_keys() <= keyset.size());

  ASSERT(trie.tail_mode() == tail_mode);
  ASSERT(trie.node_order() == node_order);

  TestLookup(trie, keyset);

  {
    std::stringstream stream;
    stream << trie;
    const std::string raw = stream.str();
    ASSERT((raw.size() % sizeof(std::uint64_t)) == 0);
    std::vector<std::uint64_t> aligned(raw.size() / sizeof(std::uint64_t));
    std::memcpy(aligned.data(), raw.data(), raw.size());
    ASSERT(marisa::Trie::validate(aligned.data(), raw.size()));
    trie.clear();
    stream >> trie;
  }

  ASSERT(trie.num_tries() == static_cast<std::size_t>(num_tries));
  ASSERT(trie.num_keys() <= keyset.size());

  ASSERT(trie.tail_mode() == tail_mode);
  ASSERT(trie.node_order() == node_order);

  TestLookup(trie, keyset);
}

void TestTrie(marisa::TailMode tail_mode, marisa::NodeOrder node_order,
              marisa::Keyset &keyset) {
  TEST_START();
  std::cout << ((tail_mode == MARISA_TEXT_TAIL) ? "TEXT" : "BINARY") << ", ";
  std::cout << ((node_order == MARISA_WEIGHT_ORDER) ? "WEIGHT" : "LABEL")
            << ": ";

  for (int i = 1; i < 5; ++i) {
    TestTrie(i, tail_mode, node_order, keyset);
  }

  TEST_END();
}

void TestTrie(marisa::TailMode tail_mode) {
  marisa::Keyset keyset;
  MakeKeyset(1000, tail_mode, &keyset);

  TestTrie(tail_mode, MARISA_WEIGHT_ORDER, keyset);
  TestTrie(tail_mode, MARISA_LABEL_ORDER, keyset);
}

void TestTrie() {
  TestTrie(MARISA_TEXT_TAIL);
  TestTrie(MARISA_BINARY_TAIL);
}

void AppendBytes(std::vector<char> *buf, const void *data, std::size_t size) {
  const auto *ptr = static_cast<const char *>(data);
  buf->insert(buf->end(), ptr, ptr + size);
}

template <typename T>
void AppendPod(std::vector<char> *buf, T value) {
  AppendBytes(buf, &value, sizeof(value));
}

void AppendEmptyBitVector(std::vector<char> *buf, std::uint32_t size = 0,
                          std::uint32_t num_1s = 0) {
  AppendPod<std::uint64_t>(buf, 0);  // units_
  AppendPod<std::uint32_t>(buf, size);
  AppendPod<std::uint32_t>(buf, num_1s);
  AppendPod<std::uint64_t>(buf, 0);  // ranks_
  AppendPod<std::uint64_t>(buf, 0);  // select0s_
  AppendPod<std::uint64_t>(buf, 0);  // select1s_
}

std::vector<std::uint64_t> MakeNestedTrieBuffer(std::size_t num_levels) {
  std::vector<char> raw;
  const char header[16] = "We love Marisa.";
  AppendBytes(&raw, header, sizeof(header));

  for (std::size_t i = 0; i < num_levels; ++i) {
    const bool has_next = (i + 1) < num_levels;
    AppendEmptyBitVector(&raw);  // louds_
    AppendEmptyBitVector(&raw);  // terminal_flags_
    AppendEmptyBitVector(&raw, has_next ? 1 : 0,
                         has_next ? 1 : 0);  // link_flags_
    AppendPod<std::uint64_t>(&raw, 0);       // bases_
    // extras_ (empty FlatVector)
    AppendPod<std::uint64_t>(&raw, 0);
    AppendPod<std::uint32_t>(&raw, 0);
    AppendPod<std::uint32_t>(&raw, 0);
    AppendPod<std::uint64_t>(&raw, 0);
    // tail_ (empty Tail)
    AppendPod<std::uint64_t>(&raw, 0);
    AppendEmptyBitVector(&raw);
  }

  for (std::size_t i = 0; i < num_levels; ++i) {
    // cache_ (1 entry = 12 bytes + 4 bytes padding)
    AppendPod<std::uint64_t>(&raw, 12);
    AppendPod<std::uint32_t>(&raw, UINT32_MAX);
    AppendPod<std::uint32_t>(&raw, UINT32_MAX);
    AppendPod<std::uint32_t>(&raw, 0);
    AppendPod<std::uint32_t>(&raw, 0);
    AppendPod<std::uint32_t>(&raw, 0);  // num_l1_nodes_
    const std::uint32_t flags =
        static_cast<std::uint32_t>((i + 1) & MARISA_NUM_TRIES_MASK) |
        MARISA_TEXT_TAIL | MARISA_WEIGHT_ORDER;
    AppendPod<std::uint32_t>(&raw, flags);
  }

  ASSERT((raw.size() % sizeof(std::uint64_t)) == 0);
  std::vector<std::uint64_t> aligned(raw.size() / sizeof(std::uint64_t));
  std::memcpy(aligned.data(), raw.data(), raw.size());
  return aligned;
}

void TestMaxNumTries() {
  TEST_START();

  {
    const auto buf = MakeNestedTrieBuffer(MARISA_MAX_NUM_TRIES);
    const std::size_t byte_size = buf.size() * sizeof(std::uint64_t);
    marisa::Trie trie;
    trie.map(buf.data(), byte_size);
    ASSERT(trie.num_tries() == MARISA_MAX_NUM_TRIES);

    std::string raw(reinterpret_cast<const char *>(buf.data()), byte_size);
    std::istringstream stream(raw, std::ios::binary);
    trie.clear();
    stream >> trie;
    ASSERT(trie.num_tries() == MARISA_MAX_NUM_TRIES);
  }

  {
    const auto buf = MakeNestedTrieBuffer(MARISA_MAX_NUM_TRIES + 1);
    const std::size_t byte_size = buf.size() * sizeof(std::uint64_t);
    marisa::Trie trie;
    EXCEPT(trie.map(buf.data(), byte_size), std::runtime_error);

    std::string raw(reinterpret_cast<const char *>(buf.data()), byte_size);
    std::istringstream stream(raw, std::ios::binary);
    EXCEPT(stream >> trie, std::runtime_error);
  }

  TEST_END();
}

std::vector<std::uint64_t> SerializeTrie(const marisa::Trie &trie) {
  std::stringstream stream;
  stream << trie;
  const std::string raw = stream.str();
  ASSERT((raw.size() % sizeof(std::uint64_t)) == 0);
  std::vector<std::uint64_t> aligned(raw.size() / sizeof(std::uint64_t));
  std::memcpy(aligned.data(), raw.data(), raw.size());
  return aligned;
}

std::vector<std::uint64_t> ToAligned(const std::vector<char> &raw) {
  const std::size_t words = (raw.size() + 7) / 8;
  std::vector<std::uint64_t> aligned(words, 0);
  if (!raw.empty()) {
    std::memcpy(aligned.data(), raw.data(), raw.size());
  }
  return aligned;
}

bool ValidateRaw(const std::vector<char> &raw) {
  const auto aligned = ToAligned(raw);
  return marisa::Trie::validate(aligned.data(), raw.size());
}

bool ValidateRaw(const std::vector<char> &raw, std::size_t max_key_length) {
  const auto aligned = ToAligned(raw);
  return marisa::Trie::validate(aligned.data(), raw.size(), max_key_length);
}

bool ValidateWords(const std::vector<std::uint64_t> &words) {
  return marisa::Trie::validate(words.data(),
                                words.size() * sizeof(std::uint64_t));
}

bool ValidateWords(const std::vector<std::uint64_t> &words,
                   std::size_t max_key_length) {
  return marisa::Trie::validate(
      words.data(), words.size() * sizeof(std::uint64_t), max_key_length);
}

template <typename T>
T ReadAt(const std::vector<std::uint64_t> &words, std::size_t offset) {
  T value;
  std::memcpy(&value, reinterpret_cast<const char *>(words.data()) + offset,
              sizeof(T));
  return value;
}

template <typename T>
void WriteAt(std::vector<std::uint64_t> &words, std::size_t offset, T value) {
  std::memcpy(reinterpret_cast<char *>(words.data()) + offset, &value,
              sizeof(T));
}

struct VecSpan {
  std::size_t len_off = 0;
  std::size_t data_off = 0;
  std::size_t bytes = 0;
};

struct BvOffsets {
  VecSpan units;
  std::size_t size_off = 0;
  std::size_t num_1s_off = 0;
  VecSpan ranks;
  VecSpan select0s;
  VecSpan select1s;
};

struct LevelOffsets {
  BvOffsets louds;
  BvOffsets terminal_flags;
  BvOffsets link_flags;
  VecSpan bases;
  VecSpan extras_units;
  std::size_t extras_value_size_off = 0;
  std::size_t extras_mask_off = 0;
  std::size_t extras_size_off = 0;
  VecSpan tail_buf;
  BvOffsets tail_end_flags;
  VecSpan cache;
  std::size_t num_l1_nodes_off = 0;
  std::size_t config_flags_off = 0;
};

VecSpan ParseVec(const std::vector<std::uint64_t> &words, std::size_t &off) {
  VecSpan s;
  s.len_off = off;
  s.bytes = static_cast<std::size_t>(ReadAt<std::uint64_t>(words, off));
  off += 8;
  s.data_off = off;
  off += (s.bytes + 7) & ~std::size_t{7};
  return s;
}

BvOffsets ParseBv(const std::vector<std::uint64_t> &words, std::size_t &off) {
  BvOffsets b;
  b.units = ParseVec(words, off);
  b.size_off = off;
  off += 4;
  b.num_1s_off = off;
  off += 4;
  b.ranks = ParseVec(words, off);
  b.select0s = ParseVec(words, off);
  b.select1s = ParseVec(words, off);
  return b;
}

std::vector<LevelOffsets> ParseTrieOffsets(
    const std::vector<std::uint64_t> &words) {
  std::size_t off = 16;
  std::vector<LevelOffsets> levels;
  for (;;) {
    LevelOffsets l;
    l.louds = ParseBv(words, off);
    l.terminal_flags = ParseBv(words, off);
    l.link_flags = ParseBv(words, off);
    l.bases = ParseVec(words, off);
    l.extras_units = ParseVec(words, off);
    l.extras_value_size_off = off;
    off += 4;
    l.extras_mask_off = off;
    off += 4;
    l.extras_size_off = off;
    off += 8;
    l.tail_buf = ParseVec(words, off);
    l.tail_end_flags = ParseBv(words, off);
    const auto link_ones =
        ReadAt<std::uint32_t>(words, l.link_flags.num_1s_off);
    const bool has_next = (link_ones != 0) && (l.tail_buf.bytes == 0);
    levels.push_back(l);
    if (!has_next) {
      break;
    }
  }
  for (std::size_t rev = 0; rev < levels.size(); ++rev) {
    LevelOffsets &l = levels[levels.size() - 1 - rev];
    l.cache = ParseVec(words, off);
    l.num_l1_nodes_off = off;
    off += 4;
    l.config_flags_off = off;
    off += 4;
  }
  ASSERT(off == words.size() * sizeof(std::uint64_t));
  return levels;
}

void AppendPaddedVector(std::vector<char> *buf, const void *data,
                        std::size_t bytes) {
  AppendPod<std::uint64_t>(buf, bytes);
  if (bytes > 0) {
    AppendBytes(buf, data, bytes);
  }
  const std::size_t pad = (8 - (bytes % 8)) % 8;
  buf->insert(buf->end(), pad, '\0');
}

void AppendBitVector(std::vector<char> *buf,
                     const marisa::grimoire::BitVector &bv) {
  std::stringstream stream;
  {
    marisa::grimoire::Writer writer;
    writer.open(stream);
    bv.write(writer);
  }
  const std::string raw = stream.str();
  AppendBytes(buf, raw.data(), raw.size());
}

void AppendFlatVector(std::vector<char> *buf,
                      const marisa::grimoire::FlatVector &fv) {
  std::stringstream stream;
  {
    marisa::grimoire::Writer writer;
    writer.open(stream);
    fv.write(writer);
  }
  const std::string raw = stream.str();
  AppendBytes(buf, raw.data(), raw.size());
}

void FillBv(const std::vector<bool> &bits, bool build, bool select0,
            bool select1, marisa::grimoire::BitVector &bv) {
  for (bool b : bits) {
    bv.push_back(b);
  }
  if (build) {
    bv.build(select0, select1);
  }
}

void AppendBits(std::vector<char> *buf, const std::vector<bool> &bits,
                bool build, bool select0, bool select1) {
  marisa::grimoire::BitVector bv;
  FillBv(bits, build, select0, select1, bv);
  AppendBitVector(buf, bv);
}

struct SyntheticLevel {
  std::vector<bool> louds;
  bool build_terminal = false;
  std::vector<bool> terminal_flags;
  std::vector<bool> link_flags;
  bool link_select0 = false;
  std::vector<std::uint8_t> bases;
  std::vector<std::uint32_t> extras;
  bool override_extras_raw = false;
  std::size_t raw_extras_units_bytes = 0;
  std::uint32_t raw_extras_value_size = 0;
  std::uint32_t raw_extras_mask = 0;
  std::uint64_t raw_extras_size = 0;
  std::string tail_buf;
  std::vector<bool> tail_end_flags;
  bool build_tail_end_flags = false;
  std::size_t cache_count = 1;
  std::vector<marisa::grimoire::trie::Cache> cache_entries;
  std::uint32_t num_l1_nodes = 0;
  std::uint32_t config_flags = 0;
  bool extra_legacy_select0 = false;
};

std::vector<char> BuildSyntheticTrie(
    const std::vector<SyntheticLevel> &levels) {
  std::vector<char> raw;
  const char header[16] = "We love Marisa.";
  AppendBytes(&raw, header, sizeof(header));

  for (std::size_t i = 0; i < levels.size(); ++i) {
    const SyntheticLevel &l = levels[i];
    const bool is_root = (i == 0);
    if (!l.extra_legacy_select0) {
      AppendBits(&raw, l.louds, true, is_root, true);
    } else {
      // Serialize louds with one extra select0s_ entry before the sentinel,
      // matching the pre-fix 32-bit build_index trailing-word quirk.
      marisa::grimoire::BitVector bv;
      FillBv(l.louds, true, is_root, true, bv);
      std::stringstream stream;
      {
        marisa::grimoire::Writer writer;
        writer.open(stream);
        bv.write(writer);
      }
      marisa::grimoire::Reader reader;
      reader.open(stream);
      marisa::grimoire::Vector<marisa::grimoire::BitVector::Unit> units;
      units.read(reader);
      std::uint32_t sz = 0;
      std::uint32_t ones = 0;
      reader.read(&sz);
      reader.read(&ones);
      marisa::grimoire::Vector<marisa::grimoire::vector::RankIndex> ranks;
      ranks.read(reader);
      marisa::grimoire::Vector<std::uint32_t> s0;
      s0.read(reader);
      marisa::grimoire::Vector<std::uint32_t> s1;
      s1.read(reader);

      std::vector<std::uint32_t> s0_mod(s0.begin(), s0.end());
      ASSERT(!s0_mod.empty());
      const std::uint32_t sentinel = s0_mod.back();
      s0_mod.back() = (sz & ~63U) + 32U;
      s0_mod.push_back(sentinel);

      AppendPaddedVector(&raw, units.begin(), units.total_size());
      AppendPod<std::uint32_t>(&raw, sz);
      AppendPod<std::uint32_t>(&raw, ones);
      AppendPaddedVector(&raw, ranks.begin(), ranks.total_size());
      AppendPaddedVector(&raw, s0_mod.data(),
                         s0_mod.size() * sizeof(std::uint32_t));
      AppendPaddedVector(&raw, s1.begin(), s1.total_size());
    }
    AppendBits(&raw, l.terminal_flags, l.build_terminal, false,
               l.build_terminal);
    AppendBits(&raw, l.link_flags, true, l.link_select0, false);
    AppendPaddedVector(&raw, l.bases.data(), l.bases.size());
    if (l.override_extras_raw) {
      std::vector<char> zeros(l.raw_extras_units_bytes, '\0');
      AppendPaddedVector(&raw, zeros.data(), zeros.size());
      AppendPod<std::uint32_t>(&raw, l.raw_extras_value_size);
      AppendPod<std::uint32_t>(&raw, l.raw_extras_mask);
      AppendPod<std::uint64_t>(&raw, l.raw_extras_size);
    } else {
      marisa::grimoire::Vector<std::uint32_t> vals;
      for (std::uint32_t v : l.extras) {
        vals.push_back(v);
      }
      marisa::grimoire::FlatVector fv;
      fv.build(vals);
      AppendFlatVector(&raw, fv);
    }
    AppendPaddedVector(&raw, l.tail_buf.data(), l.tail_buf.size());
    AppendBits(&raw, l.tail_end_flags, l.build_tail_end_flags, false, false);
  }

  for (std::size_t rev = 0; rev < levels.size(); ++rev) {
    const SyntheticLevel &l = levels[levels.size() - 1 - rev];
    std::vector<marisa::grimoire::trie::Cache> cache = l.cache_entries;
    if (cache.empty() && l.cache_count > 0) {
      marisa::grimoire::trie::Cache empty_slot;
      empty_slot.set_parent(UINT32_MAX);
      empty_slot.set_child(UINT32_MAX);
      cache.assign(l.cache_count, empty_slot);
    }
    AppendPaddedVector(&raw, cache.data(),
                       cache.size() * sizeof(marisa::grimoire::trie::Cache));
    AppendPod<std::uint32_t>(&raw, l.num_l1_nodes);
    AppendPod<std::uint32_t>(&raw, l.config_flags);
  }
  return raw;
}

SyntheticLevel MakeSingleChainLevel(bool is_root, std::size_t depth,
                                    bool all_links, std::uint32_t link_target,
                                    std::size_t remaining_tries,
                                    marisa::TailMode tail_mode) {
  SyntheticLevel l;
  const std::size_t n = depth + 1;
  l.louds = {true, false};
  for (std::size_t i = 0; i < depth; ++i) {
    l.louds.push_back(true);
    l.louds.push_back(false);
  }
  l.louds.push_back(false);
  l.louds.push_back(false);
  if (is_root) {
    l.build_terminal = true;
    l.terminal_flags.assign(n + 1, false);
    if (depth > 0) {
      l.terminal_flags[n - 1] = true;
    }
  }
  l.link_flags.assign(n, false);
  l.bases.assign(n, 'a');
  l.bases[0] = 0;
  if (all_links) {
    for (std::size_t i = 1; i < n; ++i) {
      l.link_flags[i] = true;
      l.bases[i] = static_cast<std::uint8_t>(link_target & 0xFFU);
      l.extras.push_back(link_target >> 8);
    }
  }
  l.cache_count = is_root ? 256 : 1;
  l.num_l1_nodes = (depth > 0) ? 1 : 0;
  l.config_flags =
      static_cast<std::uint32_t>(remaining_tries & MARISA_NUM_TRIES_MASK) |
      static_cast<std::uint32_t>(tail_mode) | MARISA_WEIGHT_ORDER;
  return l;
}

void TestValidateValidTries() {
  TEST_START();

  static_assert(noexcept(marisa::Trie::validate(nullptr, 0)));
  static_assert(noexcept(marisa::Trie::validate(nullptr, 0, 16)));

  const auto check_valid = [](marisa::Keyset &ks, int flags) {
    marisa::Trie trie;
    trie.build(ks, flags);
    const auto words = SerializeTrie(trie);
    const std::size_t byte_size = words.size() * sizeof(std::uint64_t);
    ASSERT(marisa::Trie::validate(words.data(), byte_size));

    // Trailing bytes are allowed, matching map().
    auto padded = words;
    padded.push_back(0xDEADBEEFCAFEBABEULL);
    ASSERT(marisa::Trie::validate(padded.data(), byte_size + 1));
    ASSERT(marisa::Trie::validate(padded.data(), byte_size + 8));

    marisa::Trie mapped;
    mapped.map(padded.data(), byte_size + 8);
    ASSERT(mapped.io_size() == byte_size);
    ASSERT(mapped.size() == trie.size());
    ASSERT(mapped.num_nodes() == trie.num_nodes());
    ASSERT(mapped.num_tries() == trie.num_tries());
    ASSERT(mapped.tail_mode() == trie.tail_mode());
    ASSERT(mapped.node_order() == trie.node_order());

    marisa::Agent agent;
    for (std::size_t i = 0; i < ks.size(); ++i) {
      agent.set_query(ks[i].ptr(), ks[i].length());
      ASSERT(mapped.lookup(agent));
      ASSERT(agent.key().id() == ks[i].id());
    }
    for (std::size_t id = 0; id < mapped.size(); ++id) {
      agent.set_query(id);
      mapped.reverse_lookup(agent);
    }
    agent.set_query("");
    std::size_t predicted = 0;
    while (mapped.predictive_search(agent)) {
      ++predicted;
    }
    ASSERT(predicted == mapped.size());
    if (!ks.empty()) {
      agent.set_query(ks[0].ptr(), ks[0].length());
      ASSERT(mapped.common_prefix_search(agent));
    }
  };

  // Empty, empty-key, single-char, single multi-char.
  {
    marisa::Keyset ks;
    check_valid(ks, 0);
    ks.push_back("");
    check_valid(ks, 0);
  }
  {
    marisa::Keyset ks;
    ks.push_back("a");
    check_valid(ks, 1);
    check_valid(ks, 1 | MARISA_BINARY_TAIL);
  }
  {
    marisa::Keyset ks;
    ks.push_back("abcdef");
    check_valid(ks, 1);
    check_valid(ks, MARISA_MAX_NUM_TRIES);
  }

  // Embedded NULs (forces binary tail even when MARISA_TEXT_TAIL is requested).
  {
    marisa::Keyset ks;
    ks.push_back(std::string_view("\0", 1));
    ks.push_back(std::string_view("\0\0\0", 3));
    ks.push_back(std::string_view("a\0b\0c", 5));
    ks.push_back(std::string_view("foo\0bar\0", 8));
    check_valid(ks, 1 | MARISA_TEXT_TAIL);
    check_valid(ks, 3 | MARISA_BINARY_TAIL | MARISA_LABEL_ORDER);
  }

  // Exact louds.size == 512 boundary (255 nodes: root + 254 1-byte keys).
  {
    marisa::Keyset ks;
    for (int c = 0; c < 254; ++c) {
      const char ch = static_cast<char>(c);
      ks.push_back(&ch, 1);
    }
    check_valid(ks, 1);
  }

  // All 256 distinct 1-byte root children (d_0 == 256).
  {
    marisa::Keyset ks;
    for (int c = 0; c < 256; ++c) {
      const char ch = static_cast<char>(c);
      ks.push_back(&ch, 1);
    }
    check_valid(ks, 1);
    check_valid(ks, 3 | MARISA_LABEL_ORDER);
  }

  // Multi-block (>512-bit) bitvectors across cache levels, tail modes, orders,
  // and nesting depths.
  {
    marisa::Keyset ks;
    for (int i = 0; i < 2000; ++i) {
      const std::string key = "prefix_" + std::to_string(i % 17) + "_item_" +
                              std::to_string(i) + "_suffix_" +
                              std::to_string(i % 31);
      ks.push_back(key);
    }
    const int cache_levels[] = {MARISA_HUGE_CACHE, MARISA_LARGE_CACHE,
                                MARISA_NORMAL_CACHE, MARISA_SMALL_CACHE,
                                MARISA_TINY_CACHE};
    for (int cl : cache_levels) {
      check_valid(ks, 3 | cl | MARISA_TEXT_TAIL | MARISA_WEIGHT_ORDER);
    }
    check_valid(ks, 1 | MARISA_BINARY_TAIL | MARISA_LABEL_ORDER);
    check_valid(ks, 4 | MARISA_BINARY_TAIL | MARISA_WEIGHT_ORDER);
    check_valid(ks, 8 | MARISA_TEXT_TAIL | MARISA_LABEL_ORDER);
  }

  TEST_END();
}

void TestValidateCorruptions() {
  TEST_START();

  // Build a multi-block, multi-level text-tail trie and a binary-tail trie.
  marisa::Keyset ks;
  for (int i = 0; i < 1200; ++i) {
    const std::string key = "k" + std::to_string(i % 13) + "_longlabel_" +
                            std::to_string(i) + "_end";
    ks.push_back(key);
  }
  marisa::Trie text_trie;
  text_trie.build(ks, 2 | MARISA_TEXT_TAIL | MARISA_HUGE_CACHE);
  const auto text_words = SerializeTrie(text_trie);
  const std::size_t text_bytes = text_words.size() * sizeof(std::uint64_t);
  ASSERT(marisa::Trie::validate(text_words.data(), text_bytes));
  const auto text_off = ParseTrieOffsets(text_words);
  ASSERT(text_off.size() == 2);

  marisa::Trie bin_trie;
  bin_trie.build(ks, 1 | MARISA_BINARY_TAIL);
  const auto bin_words = SerializeTrie(bin_trie);
  ASSERT(ValidateWords(bin_words));
  const auto bin_off = ParseTrieOffsets(bin_words);
  ASSERT(bin_off.size() == 1);

  // Null, alignment, truncation, and header.
  ASSERT(!marisa::Trie::validate(nullptr, 0));
  ASSERT(!marisa::Trie::validate(nullptr, 16));
  {
    std::vector<std::uint64_t> buf(text_words.size() + 2, 0);
    auto *base = reinterpret_cast<char *>(buf.data());
    for (std::size_t shift : {std::size_t{1}, std::size_t{2}, std::size_t{4}}) {
      std::memcpy(base + shift, text_words.data(), text_bytes);
      ASSERT(!marisa::Trie::validate(base + shift, text_bytes));
    }
  }
  for (std::size_t len = 0; len < 16; ++len) {
    ASSERT(!marisa::Trie::validate(text_words.data(), len));
  }
  ASSERT(!marisa::Trie::validate(text_words.data(), text_bytes - 1));
  ASSERT(!marisa::Trie::validate(text_words.data(), text_bytes / 2));
  {
    auto bad = text_words;
    WriteAt<char>(bad, 0, 'X');
    ASSERT(!ValidateWords(bad));
    bad = text_words;
    WriteAt<char>(bad, 15, '!');
    ASSERT(!ValidateWords(bad));
  }

  // Vector framing: overflow, unaligned element size.
  {
    auto bad = text_words;
    WriteAt<std::uint64_t>(bad, text_off[0].louds.units.len_off, UINT64_MAX);
    ASSERT(!ValidateWords(bad));
    bad = text_words;
    WriteAt<std::uint64_t>(bad, text_off[0].louds.ranks.len_off, 10);
    ASSERT(!ValidateWords(bad));
    bad = text_words;
    WriteAt<std::uint64_t>(bad, text_off[0].cache.len_off, 10);
    ASSERT(!ValidateWords(bad));
  }

  // BitVector corruptions on multi-block louds_.
  const BvOffsets &louds0 = text_off[0].louds;
  const auto louds0_size = ReadAt<std::uint32_t>(text_words, louds0.size_off);
  ASSERT(louds0_size > 1024);
  ASSERT(louds0.select0s.bytes >= 12);
  ASSERT(louds0.select1s.bytes >= 12);
  {
    // num_1s > size and num_1s off by 1.
    auto bad = text_words;
    WriteAt<std::uint32_t>(bad, louds0.num_1s_off, louds0_size + 1);
    ASSERT(!ValidateWords(bad));
    bad = text_words;
    const auto ones = ReadAt<std::uint32_t>(bad, louds0.num_1s_off);
    WriteAt<std::uint32_t>(bad, louds0.num_1s_off, ones - 1);
    ASSERT(!ValidateWords(bad));

    // Wrong units_bytes (smaller by 8).
    bad = text_words;
    WriteAt<std::uint64_t>(bad, louds0.units.len_off, louds0.units.bytes - 8);
    ASSERT(!ValidateWords(bad));

    // Non-zero trailing padding bit (when size % 64 != 0), endian-neutral.
    if ((louds0_size % 64) != 0) {
      using Unit = marisa::grimoire::BitVector::Unit;
      bad = text_words;
      const std::size_t unit_off =
          louds0.units.data_off +
          ((louds0_size / MARISA_WORD_SIZE) * sizeof(Unit));
      const Unit pad_bit = Unit{1} << (louds0_size % MARISA_WORD_SIZE);
      WriteAt<Unit>(bad, unit_off, ReadAt<Unit>(bad, unit_off) | pad_bit);
      ASSERT(!ValidateWords(bad));
    }

    // ranks_: abs[0], abs[1], rel1[0], partial final block rel7, sentinel abs.
    bad = text_words;
    auto r0 =
        ReadAt<marisa::grimoire::vector::RankIndex>(bad, louds0.ranks.data_off);
    r0.set_abs(r0.abs() + 1);
    WriteAt(bad, louds0.ranks.data_off, r0);
    ASSERT(!ValidateWords(bad));

    bad = text_words;
    const std::size_t r1_off =
        louds0.ranks.data_off + sizeof(marisa::grimoire::vector::RankIndex);
    auto r1 = ReadAt<marisa::grimoire::vector::RankIndex>(bad, r1_off);
    r1.set_abs(r1.abs() ^ 1U);
    WriteAt(bad, r1_off, r1);
    ASSERT(!ValidateWords(bad));

    bad = text_words;
    r0 =
        ReadAt<marisa::grimoire::vector::RankIndex>(bad, louds0.ranks.data_off);
    r0.set_rel1((r0.rel1() + 1) % 65);
    WriteAt(bad, louds0.ranks.data_off, r0);
    ASSERT(!ValidateWords(bad));

    const std::size_t num_ranks =
        louds0.ranks.bytes / sizeof(marisa::grimoire::vector::RankIndex);
    const std::size_t sentinel_off =
        louds0.ranks.data_off +
        ((num_ranks - 1) * sizeof(marisa::grimoire::vector::RankIndex));
    bad = text_words;
    auto rs = ReadAt<marisa::grimoire::vector::RankIndex>(bad, sentinel_off);
    rs.set_abs(rs.abs() + 1);
    WriteAt(bad, sentinel_off, rs);
    ASSERT(!ValidateWords(bad));

    if ((louds0_size % 512) != 0) {
      const std::size_t last_blk_off =
          sentinel_off - sizeof(marisa::grimoire::vector::RankIndex);
      bad = text_words;
      auto rl = ReadAt<marisa::grimoire::vector::RankIndex>(bad, last_blk_off);
      rl.set_rel7((rl.rel7() + 1) % 449);
      WriteAt(bad, last_blk_off, rl);
      ASSERT(!ValidateWords(bad));
    }

    // select0s_ and select1s_: first, second, and sentinel.
    for (const VecSpan &sel : {louds0.select0s, louds0.select1s}) {
      for (std::size_t idx_off :
           {std::size_t{0}, std::size_t{4}, sel.bytes - 4}) {
        bad = text_words;
        const std::size_t off = sel.data_off + idx_off;
        WriteAt<std::uint32_t>(bad, off, ReadAt<std::uint32_t>(bad, off) + 1);
        ASSERT(!ValidateWords(bad));
      }
    }
  }

  // Trailing padding bit in both low (bit 4) and high (bit 32) halves when
  // size == 4, endian-neutral.
  {
    using Unit = marisa::grimoire::BitVector::Unit;
    marisa::Keyset empty_ks;
    marisa::Trie empty_trie;
    empty_trie.build(empty_ks);
    const auto ew = SerializeTrie(empty_trie);
    const auto eo = ParseTrieOffsets(ew);
    for (const std::size_t bit : {std::size_t{4}, std::size_t{32}}) {
      auto bad = ew;
      const std::size_t unit_off = eo[0].louds.units.data_off +
                                   ((bit / MARISA_WORD_SIZE) * sizeof(Unit));
      const Unit mask = Unit{1} << (bit % MARISA_WORD_SIZE);
      WriteAt<Unit>(bad, unit_off, ReadAt<Unit>(bad, unit_off) | mask);
      ASSERT(!ValidateWords(bad));
    }
  }

  // FlatVector (extras_) corruptions.
  {
    auto bad = text_words;
    WriteAt<std::uint32_t>(bad, text_off[1].extras_value_size_off, 25);
    WriteAt<std::uint32_t>(bad, text_off[1].extras_mask_off,
                           UINT32_MAX >> (32 - 25));
    ASSERT(!ValidateWords(bad));

    bad = text_words;
    const auto mask = ReadAt<std::uint32_t>(bad, text_off[1].extras_mask_off);
    WriteAt<std::uint32_t>(bad, text_off[1].extras_mask_off, mask ^ 1U);
    ASSERT(!ValidateWords(bad));

    bad = text_words;
    WriteAt<std::uint64_t>(bad, text_off[1].extras_size_off, UINT64_MAX);
    ASSERT(!ValidateWords(bad));

    bad = text_words;
    const auto esz = ReadAt<std::uint64_t>(bad, text_off[1].extras_size_off);
    WriteAt<std::uint64_t>(bad, text_off[1].extras_size_off, esz + 1);
    ASSERT(!ValidateWords(bad));
  }

  // Text tail: missing trailing NUL.
  {
    auto bad = text_words;
    const VecSpan &tb = text_off[1].tail_buf;
    ASSERT(tb.bytes > 0);
    WriteAt<char>(bad, tb.data_off + tb.bytes - 1, 'Z');
    ASSERT(!ValidateWords(bad));
  }

  // Binary tail: end_flags.back() == 0, end_flags.size mismatch, num_1s wrong.
  {
    const BvOffsets &ef = bin_off[0].tail_end_flags;
    const auto ef_size = ReadAt<std::uint32_t>(bin_words, ef.size_off);
    ASSERT(ef_size == bin_off[0].tail_buf.bytes);
    auto bad = bin_words;
    using Unit = marisa::grimoire::BitVector::Unit;
    const std::size_t last_bit = ef_size - 1;
    const std::size_t unit_off =
        ef.units.data_off + ((last_bit / MARISA_WORD_SIZE) * sizeof(Unit));
    const Unit bit_mask = Unit{1} << (last_bit % MARISA_WORD_SIZE);
    WriteAt<Unit>(bad, unit_off, ReadAt<Unit>(bad, unit_off) & ~bit_mask);
    WriteAt<std::uint32_t>(bad, ef.num_1s_off,
                           ReadAt<std::uint32_t>(bad, ef.num_1s_off) - 1);
    ASSERT(!ValidateWords(bad));

    bad = bin_words;
    WriteAt<std::uint32_t>(bad, ef.num_1s_off,
                           ReadAt<std::uint32_t>(bad, ef.num_1s_off) + 1);
    ASSERT(!ValidateWords(bad));

    bad = bin_words;
    WriteAt<std::uint32_t>(bad, ef.size_off, ef_size - 1);
    ASSERT(!ValidateWords(bad));
  }

  // num_l1_nodes and config_flags corruptions.
  {
    auto bad = text_words;
    const auto l1 = ReadAt<std::uint32_t>(bad, text_off[0].num_l1_nodes_off);
    WriteAt<std::uint32_t>(bad, text_off[0].num_l1_nodes_off, l1 + 1);
    ASSERT(!ValidateWords(bad));
    if (l1 > 0) {
      bad = text_words;
      WriteAt<std::uint32_t>(bad, text_off[0].num_l1_nodes_off, l1 - 1);
      ASSERT(!ValidateWords(bad));
    }

    const auto cf0 =
        ReadAt<std::uint32_t>(text_words, text_off[0].config_flags_off);
    for (std::uint32_t bad_cf : {
             cf0 | (1U << 20),
             cf0 | (1U << 31),
             cf0 | MARISA_HUGE_CACHE | MARISA_LARGE_CACHE,
             cf0 & ~static_cast<std::uint32_t>(MARISA_NUM_TRIES_MASK),
             (cf0 & ~static_cast<std::uint32_t>(MARISA_NUM_TRIES_MASK)) | 3U,
             cf0 & ~static_cast<std::uint32_t>(MARISA_TAIL_MODE_MASK),
             (cf0 & ~static_cast<std::uint32_t>(MARISA_TAIL_MODE_MASK)) |
                 MARISA_BINARY_TAIL,
             (cf0 & ~static_cast<std::uint32_t>(MARISA_TAIL_MODE_MASK)) |
                 0x3000U,
             cf0 & ~static_cast<std::uint32_t>(MARISA_NODE_ORDER_MASK),
             (cf0 & ~static_cast<std::uint32_t>(MARISA_NODE_ORDER_MASK)) |
                 MARISA_LABEL_ORDER,
             (cf0 & ~static_cast<std::uint32_t>(MARISA_NODE_ORDER_MASK)) |
                 0x30000U,
         }) {
      bad = text_words;
      WriteAt<std::uint32_t>(bad, text_off[0].config_flags_off, bad_cf);
      ASSERT(!ValidateWords(bad));
    }
  }

  // Cache entry corruptions on a real populated slot.
  {
    using marisa::grimoire::trie::Cache;
    const std::size_t count = text_off[0].cache.bytes / sizeof(Cache);
    std::size_t used_idx = count;
    for (std::size_t i = 0; i < count; ++i) {
      const auto c = ReadAt<Cache>(
          text_words, text_off[0].cache.data_off + (i * sizeof(Cache)));
      if (c.parent() != UINT32_MAX && c.parent() > 0) {
        used_idx = i;
        break;
      }
    }
    ASSERT(used_idx < count);
    const std::size_t slot_off =
        text_off[0].cache.data_off + (used_idx * sizeof(Cache));
    const Cache orig = ReadAt<Cache>(text_words, slot_off);

    const auto check_bad_cache = [&](const Cache &c) {
      auto bad = text_words;
      WriteAt(bad, slot_off, c);
      ASSERT(!ValidateWords(bad));
    };

    Cache c = orig;
    c.set_parent(UINT32_MAX);
    check_bad_cache(c);

    c = orig;
    c.set_child(UINT32_MAX);
    check_bad_cache(c);

    c = orig;
    c.set_child(text_trie.num_nodes());
    check_bad_cache(c);

    c = orig;
    c.set_parent(orig.child());
    check_bad_cache(c);

    c = orig;
    c.set_parent(orig.parent() - 1);  // Still < child, but wrong LOUDS parent.
    check_bad_cache(c);

    c = orig;
    c.set_base(static_cast<std::uint8_t>(orig.base() ^ 1U));
    check_bad_cache(c);

    c = orig;
    c.set_extra((orig.extra() == MARISA_INVALID_EXTRA) ? 0
                                                       : MARISA_INVALID_EXTRA);
    check_bad_cache(c);
  }

  // Synthetic structural corruptions (with valid BitVector indices).
  const auto make_base = []() {
    return MakeSingleChainLevel(true, 1, false, 0, 1, MARISA_TEXT_TAIL);
  };
  ASSERT(ValidateRaw(BuildSyntheticTrie({make_base()})));

  {
    // LOUDS shape: odd size, size 2, wrong boundary bits, disconnected.
    auto l = make_base();
    l.louds = {true, false, true, false, false};
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l})));

    l = make_base();
    l.louds = {true, false};
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l})));

    l = make_base();
    l.louds = {false, true, true, false, false, false};
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l})));

    l = make_base();
    l.louds = {true, true, false, false, false, false};
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l})));

    l = make_base();
    l.louds = {true, false, false, false, true, false};
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l})));

    l = make_base();
    l.louds = {true, false, false, false, false, true};
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l})));

    l = make_base();
    l.louds = {true, false, false, true, false, false};  // ones < zeros at i=2
    l.num_l1_nodes = 0;
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l})));

    // Degree 257 rejected.
    SyntheticLevel wide;
    const std::size_t deg = 257;
    wide.louds = {true, false};
    wide.louds.insert(wide.louds.end(), deg, true);
    wide.louds.insert(wide.louds.end(), deg + 2, false);
    wide.build_terminal = true;
    wide.terminal_flags.assign(deg + 2, false);
    wide.link_flags.assign(deg + 1, false);
    wide.bases.assign(deg + 1, 'a');
    wide.cache_count = 256;
    wide.num_l1_nodes = static_cast<std::uint32_t>(deg);
    wide.config_flags = 1U | MARISA_TEXT_TAIL | MARISA_WEIGHT_ORDER;
    ASSERT(!ValidateRaw(BuildSyntheticTrie({wide})));

    // Node array mismatches.
    l = make_base();
    l.bases.push_back('b');
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l})));

    l = make_base();
    l.link_flags.push_back(false);
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l})));

    l = make_base();
    l.link_flags[0] = true;
    l.extras = {0};
    l.tail_buf = std::string("x\0", 2);
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l})));

    l = make_base();
    l.link_select0 = true;  // Unexpected select0 index on link_flags_.
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l})));

    l = make_base();
    l.terminal_flags.pop_back();
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l})));

    l = make_base();
    l.terminal_flags.back() = true;  // terminal_flags[N] must be 0.
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l})));

    // Legacy 32-bit extra select0s_ entry rejected.
    l = make_base();
    l.extra_legacy_select0 = true;
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l})));

    // extras_ exact units_bytes checks.
    l = make_base();
    l.override_extras_raw = true;
    l.raw_extras_units_bytes = 8;  // size == 0 must have 0 bytes.
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l})));

    l = MakeSingleChainLevel(true, 1, true, 0, 1, MARISA_TEXT_TAIL);
    l.tail_buf = std::string("ab\0", 3);
    ASSERT(ValidateRaw(BuildSyntheticTrie({l})));
    l.override_extras_raw = true;
    l.raw_extras_units_bytes = 0;  // size == 1, value_size == 0 must have 8.
    l.raw_extras_size = 1;
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l})));
    l.raw_extras_units_bytes = 16;  // Must be exactly 8.
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l})));
    // Isolated value_size > 24 check (with matching mask and 8-byte units_).
    l.raw_extras_units_bytes = 8;
    l.raw_extras_value_size = 24;
    l.raw_extras_mask = (1U << 24) - 1;
    ASSERT(ValidateRaw(BuildSyntheticTrie({l})));
    l.raw_extras_value_size = 25;
    l.raw_extras_mask = (1U << 25) - 1;
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l})));

    // Tail consistency: non-empty tail with no links; empty buf with end_flags;
    // link pointing at NUL or past end; indexed end_flags.
    l = make_base();
    l.tail_buf = std::string("ab\0", 3);
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l})));

    l = make_base();
    l.tail_end_flags = {true};
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l})));

    l = MakeSingleChainLevel(true, 1, true, 2, 1, MARISA_TEXT_TAIL);
    l.tail_buf = std::string("ab\0", 3);  // offset 2 is '\0'.
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l})));

    l = MakeSingleChainLevel(true, 1, true, 3, 1, MARISA_TEXT_TAIL);
    l.tail_buf = std::string("ab\0", 3);  // offset 3 is OOB.
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l})));

    l = MakeSingleChainLevel(true, 1, true, 0, 1, MARISA_BINARY_TAIL);
    l.tail_buf = "ab";
    l.tail_end_flags = {false, true};
    ASSERT(ValidateRaw(BuildSyntheticTrie({l})));
    l.build_tail_end_flags = true;
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l})));

    // Cache size checks: 0, non-power-of-two, level-0 < 256.
    for (std::size_t cs : {std::size_t{0}, std::size_t{3}, std::size_t{128}}) {
      l = make_base();
      l.cache_count = cs;
      ASSERT(!ValidateRaw(BuildSyntheticTrie({l})));
    }

    // Root non-link cache entry at wrong slot index.
    {
      l = make_base();
      marisa::grimoire::trie::Cache empty_root;
      empty_root.set_parent(UINT32_MAX);
      empty_root.set_child(UINT32_MAX);
      l.cache_entries.assign(256, empty_root);
      marisa::grimoire::trie::Cache root_slot;
      root_slot.set_parent(0);
      root_slot.set_child(1);
      root_slot.set_base('a');
      root_slot.set_extra(MARISA_INVALID_EXTRA);
      l.cache_entries[static_cast<std::uint8_t>('b')] = root_slot;
      ASSERT(!ValidateRaw(BuildSyntheticTrie({l})));
      l.cache_entries[static_cast<std::uint8_t>('b')] = empty_root;
      l.cache_entries[static_cast<std::uint8_t>('a')] = root_slot;
      ASSERT(ValidateRaw(BuildSyntheticTrie({l})));
    }

    // Nested level checks: N == 1, link == 0, link >= N, non-empty terminals,
    // wrong cache slot on nested level.
    auto l0 = MakeSingleChainLevel(true, 1, true, 1, 2, MARISA_TEXT_TAIL);
    auto l1 = MakeSingleChainLevel(false, 1, false, 0, 1, MARISA_TEXT_TAIL);
    ASSERT(ValidateRaw(BuildSyntheticTrie({l0, l1})));

    auto l1_bad = MakeSingleChainLevel(false, 0, false, 0, 1, MARISA_TEXT_TAIL);
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l0, l1_bad})));

    auto l0_link0 = MakeSingleChainLevel(true, 1, true, 0, 2, MARISA_TEXT_TAIL);
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l0_link0, l1})));

    auto l0_oob = MakeSingleChainLevel(true, 1, true, 2, 2, MARISA_TEXT_TAIL);
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l0_oob, l1})));

    l1_bad = l1;
    l1_bad.build_terminal = true;
    l1_bad.terminal_flags = {false, false, false};
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l0, l1_bad})));

    l1_bad = l1;
    l1_bad.cache_count = 2;
    marisa::grimoire::trie::Cache empty_slot;
    empty_slot.set_parent(UINT32_MAX);
    empty_slot.set_child(UINT32_MAX);
    marisa::grimoire::trie::Cache slot;
    slot.set_parent(0);
    slot.set_child(1);
    slot.set_base('a');
    slot.set_extra(MARISA_INVALID_EXTRA);
    l1_bad.cache_entries = {slot, empty_slot};  // child 1 belongs at index 1.
    ASSERT(!ValidateRaw(BuildSyntheticTrie({l0, l1_bad})));
    l1_bad.cache_entries = {empty_slot, slot};
    ASSERT(ValidateRaw(BuildSyntheticTrie({l0, l1_bad})));

    // Nesting depth: 127 valid, 128 rejected.
    const auto make_chain = [](std::size_t num_levels, std::size_t depth) {
      std::vector<SyntheticLevel> lvls;
      lvls.reserve(num_levels);
      for (std::size_t i = 0; i < num_levels; ++i) {
        const bool is_leaf = (i + 1) == num_levels;
        auto lv = MakeSingleChainLevel(
            i == 0, depth, true,
            is_leaf ? 0 : static_cast<std::uint32_t>(depth), num_levels - i,
            MARISA_TEXT_TAIL);
        if (is_leaf) {
          lv.tail_buf = std::string("ab\0", 3);
        }
        lvls.push_back(std::move(lv));
      }
      return lvls;
    };
    ASSERT(
        ValidateRaw(BuildSyntheticTrie(make_chain(MARISA_MAX_NUM_TRIES, 1))));
    ASSERT(!ValidateRaw(
        BuildSyntheticTrie(make_chain(MARISA_MAX_NUM_TRIES + 1, 1))));

    // max_key_length / trie bomb checks.
    {
      marisa::Keyset eks;
      marisa::Trie et;
      et.build(eks);
      ASSERT(ValidateWords(SerializeTrie(et), 0));
      eks.push_back("");
      et.build(eks);
      ASSERT(ValidateWords(SerializeTrie(et), 0));
    }
    {
      marisa::Keyset k1;
      k1.push_back("a");
      marisa::Trie t1;
      t1.build(k1, 1);
      const auto w1 = SerializeTrie(t1);
      ASSERT(ValidateWords(w1, 1));
      ASSERT(!ValidateWords(w1, 0));
    }
    {
      marisa::Keyset k3;
      k3.push_back("abc");
      marisa::Trie t3;
      t3.build(k3, 1);
      const auto w3 = SerializeTrie(t3);
      ASSERT(ValidateWords(w3, 3));
      ASSERT(!ValidateWords(w3, 2));
    }
    // 40 levels of depth 2 with 2-byte tail -> 2^41 expanded bytes.
    const auto bomb40 = BuildSyntheticTrie(make_chain(40, 2));
    ASSERT(ValidateRaw(bomb40));
    ASSERT(!ValidateRaw(bomb40, UINT32_MAX));
    ASSERT(!ValidateRaw(bomb40, std::size_t{1} << 20));
    // 100 levels of depth 2 with 2-byte tail -> 2^101 (overflows uint64_t).
    const auto bomb100 = BuildSyntheticTrie(make_chain(100, 2));
    ASSERT(ValidateRaw(bomb100));
    ASSERT(!ValidateRaw(bomb100, SIZE_MAX));
    // Realistic 1200-key 2-level trie fits comfortably under 1 MiB bound.
    ASSERT(ValidateWords(text_words, std::size_t{1} << 20));
  }

  TEST_END();
}

}  // namespace

int main() try {
  TestEmptyTrie();
  TestTinyTrie();
  TestTrie();
  TestMaxNumTries();
  TestValidateValidTries();
  TestValidateCorruptions();

  return 0;
} catch (const std::exception &ex) {
  std::cerr << ex.what() << "\n";
  throw;
}
