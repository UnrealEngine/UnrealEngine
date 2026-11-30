// Copyright Epic Games, Inc. All Rights Reserved.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include "source/opt/sort_globals_pass.h"

#include <algorithm>
#include <limits>
#include <memory>
#include <numeric>
#include <unordered_map>
#include <utility>
#include <vector>

#include "source/operand.h"
#include "source/opt/instruction.h"
#include "source/opt/module.h"

namespace spvtools {
namespace opt {
namespace {

// What a global is, as words that do not depend on any id: two globals with
// the same key cannot be told apart.
using Key = std::vector<uint32_t>;

// Starts an operand that is an id in a key.  An operand that is not an id
// starts with its number of words, which is never 0.
constexpr uint32_t kIdOperand = 0;

// Stands for an id that has no rank: it is not a global, or it is a global
// that is not sorted yet.
constexpr uint32_t kNoRank = std::numeric_limits<uint32_t>::max();

// Sorts the globals of a module.  See the description of the pass.
class GlobalSorter {
 public:
  explicit GlobalSorter(Module* module) : module_(module) {}

  // Returns true if the order of the globals was changed.
  bool Sort();

 private:
  // Fills |globals_| and |depth_|.  Returns false if the globals cannot be
  // sorted by depth, because one of them uses an id that is defined after it.
  bool CollectGlobals();

  // Fills |decorations_| with the decorations of the globals.
  void CollectDecorations();

  // Appends to |key| the operands of |inst|, starting with the one at index
  // |first_operand| and leaving out the result id.  An id is replaced with the
  // rank of the global it refers to.
  void AppendOperands(const Instruction& inst, uint32_t first_operand,
                      Key* key) const;

  // Returns the key of the global at |index|.  The globals it uses must have
  // their rank.
  Key MakeKey(uint32_t index) const;

  // Fills |rank_| and returns the indices of the globals in sorted order.
  std::vector<uint32_t> ComputeOrder();

  Module* module_;

  // The globals, in the order they are in the module.
  std::vector<Instruction*> globals_;

  // The index in |globals_| of the global that defines each id.
  std::unordered_map<uint32_t, uint32_t> index_of_id_;

  // For each global: 0 if it uses no other global, otherwise one more than
  // the deepest global it uses.
  std::vector<uint32_t> depth_;

  // For each global, once it is sorted: the position it was sorted to, among
  // the globals that can be told apart.  Globals with the same key have the
  // same rank.
  std::vector<uint32_t> rank_;

  // The decorations that target each global, by its id.  The names are left
  // out: a name is not part of what a global is, and two modules that are the
  // same code under different names must get the same order.
  std::unordered_map<uint32_t, std::vector<const Instruction*>> decorations_;
};

bool GlobalSorter::CollectGlobals() {
  for (Instruction& inst : module_->types_values()) {
    // The only global without a result id is OpTypeForwardPointer.  It
    // declares a pointer type ahead of its definition, so that a struct can
    // point to itself: such globals have no depth.
    if (!inst.HasResultId()) {
      return false;
    }
    index_of_id_[inst.result_id()] = static_cast<uint32_t>(globals_.size());
    globals_.push_back(&inst);
  }

  depth_.assign(globals_.size(), 0);
  for (uint32_t index = 0; index < globals_.size(); ++index) {
    for (const Operand& operand : *globals_[index]) {
      if (!spvIsIdType(operand.type) ||
          operand.type == SPV_OPERAND_TYPE_RESULT_ID) {
        continue;
      }
      const auto used = index_of_id_.find(operand.words[0]);
      if (used == index_of_id_.end()) {
        continue;
      }
      // A global that is used before its definition has no depth.
      if (used->second >= index) {
        return false;
      }
      depth_[index] = std::max(depth_[index], depth_[used->second] + 1);
    }
  }
  return true;
}

void GlobalSorter::CollectDecorations() {
  for (const Instruction& inst : module_->annotations()) {
    // The decorations start with their target.  The decoration groups do not,
    // and are not followed to their targets.
    if (inst.NumInOperands() == 0 ||
        inst.GetInOperand(0).type != SPV_OPERAND_TYPE_ID) {
      continue;
    }
    const uint32_t target = inst.GetSingleWordInOperand(0);
    if (index_of_id_.count(target) != 0) {
      decorations_[target].push_back(&inst);
    }
  }
}

void GlobalSorter::AppendOperands(const Instruction& inst,
                                  uint32_t first_operand, Key* key) const {
  for (uint32_t index = first_operand; index < inst.NumOperands(); ++index) {
    const Operand& operand = inst.GetOperand(index);
    if (operand.type == SPV_OPERAND_TYPE_RESULT_ID) {
      continue;
    }
    if (spvIsIdType(operand.type)) {
      const auto used = index_of_id_.find(operand.words[0]);
      key->push_back(kIdOperand);
      key->push_back(used == index_of_id_.end() ? kNoRank
                                                : rank_[used->second]);
    } else {
      key->push_back(static_cast<uint32_t>(operand.words.size()));
      key->insert(key->end(), operand.words.begin(), operand.words.end());
    }
  }
}

Key GlobalSorter::MakeKey(uint32_t index) const {
  const Instruction& inst = *globals_[index];

  // The number of operands comes first, so that the end of the operands
  // cannot be taken for the start of the decorations.
  Key key;
  key.push_back(static_cast<uint32_t>(inst.opcode()));
  key.push_back(inst.NumOperands());
  AppendOperands(inst, 0, &key);

  const auto decorations = decorations_.find(inst.result_id());
  if (decorations != decorations_.end()) {
    // The decorations are sorted: the order they are in the module does not
    // say anything about the global.
    std::vector<Key> decoration_keys;
    decoration_keys.reserve(decorations->second.size());
    for (const Instruction* decoration : decorations->second) {
      Key decoration_key;
      decoration_key.push_back(static_cast<uint32_t>(decoration->opcode()));
      // Operand 0 is the target, which is this global.
      AppendOperands(*decoration, 1, &decoration_key);
      decoration_keys.push_back(std::move(decoration_key));
    }
    std::sort(decoration_keys.begin(), decoration_keys.end());
    for (const Key& decoration_key : decoration_keys) {
      key.push_back(static_cast<uint32_t>(decoration_key.size()));
      key.insert(key.end(), decoration_key.begin(), decoration_key.end());
    }
  }
  return key;
}

std::vector<uint32_t> GlobalSorter::ComputeOrder() {
  // By depth first.  The sort is stable, so the globals of a depth are still
  // in the order they came in.
  std::vector<uint32_t> order(globals_.size());
  std::iota(order.begin(), order.end(), 0u);
  std::stable_sort(order.begin(), order.end(), [this](uint32_t a, uint32_t b) {
    return depth_[a] < depth_[b];
  });

  // Then one depth at a time, from the shallowest: the key of a global needs
  // the rank of the globals it uses, which are all less deep.
  rank_.assign(globals_.size(), kNoRank);
  std::vector<Key> keys(globals_.size());
  uint32_t next_rank = 0;
  size_t begin = 0;
  while (begin < order.size()) {
    size_t end = begin;
    while (end < order.size() && depth_[order[end]] == depth_[order[begin]]) {
      ++end;
    }

    for (size_t i = begin; i < end; ++i) {
      keys[order[i]] = MakeKey(order[i]);
    }
    // Stable again: globals that cannot be told apart keep their order.
    std::stable_sort(
        order.begin() + begin, order.begin() + end,
        [&keys](uint32_t a, uint32_t b) { return keys[a] < keys[b]; });

    // The ranks are given once all the keys of the depth are made, so that no
    // key depends on the order the globals of its own depth came in.
    for (size_t i = begin; i < end; ++i) {
      if (i > begin && keys[order[i]] != keys[order[i - 1]]) {
        ++next_rank;
      }
      rank_[order[i]] = next_rank;
    }
    ++next_rank;

    begin = end;
  }
  return order;
}

bool GlobalSorter::Sort() {
  if (!CollectGlobals()) {
    return false;
  }
  CollectDecorations();

  const std::vector<uint32_t> order = ComputeOrder();

  bool sorted = true;
  for (uint32_t i = 0; i < order.size() && sorted; ++i) {
    sorted = order[i] == i;
  }
  if (sorted) {
    return false;
  }

  // Taking an instruction out of its list leaves it to the caller, who gives
  // it back to the module, at the end of the globals.
  for (const uint32_t index : order) {
    Instruction* inst = globals_[index];
    inst->RemoveFromList();
    module_->AddGlobalValue(std::unique_ptr<Instruction>(inst));
  }
  return true;
}

}  // namespace

Pass::Status SortGlobalsPass::Process() {
  GlobalSorter sorter(get_module());
  return sorter.Sort() ? Status::SuccessWithChange
                       : Status::SuccessWithoutChange;
}

}  // namespace opt
}  // namespace spvtools
