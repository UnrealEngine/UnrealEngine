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

#ifndef SOURCE_OPT_SORT_GLOBALS_PASS_H_
#define SOURCE_OPT_SORT_GLOBALS_PASS_H_

#include "source/opt/ir_context.h"
#include "source/opt/pass.h"

namespace spvtools {
namespace opt {

// This pass sorts the types, constants and global variables of a module (its
// "globals") into an order that depends only on what they are, and not on
// their ids or on the order they came in.
//
// A front end defines a constant the first time it meets it.  When the same
// code is compiled after different code that is later optimized away, e.g.
//
//   // Shader A, the code ahead used the integer 35 and was removed.
//   %int_35 = OpConstant %int 35
//    %int_7 = OpConstant %int 7
//
//   // Shader B, the code ahead did not use it.
//    %int_7 = OpConstant %int 7
//   %int_35 = OpConstant %int 35
//
// the two modules run the same code but are different binaries: a few
// definitions are in a different order, and so are the ids that follow them.
// After this pass both modules define their globals in the same order.  The
// ids are left as they are: run the compact ids pass after this one to give
// the definitions the same ids as well.
//
// The order is:
//
//  - By depth first, so that every definition still comes after the ones it
//    uses.  A definition that uses no other global has depth 0, and any other
//    one is one deeper than the deepest global it uses.
//  - Then by content: the opcode, then the operands, where an operand that is
//    a global stands for the position that global was sorted to, then the
//    decorations of the definition, whatever order those are in.
//  - Definitions that cannot be told apart this way, such as two variables of
//    the same type that have no decoration, keep the order they came in.
//
// Names (OpName, OpMemberName) are not looked at: a name is not part of what
// a definition is, so two modules that are the same code under different names
// get the same order.
//
// Nothing is added, removed or renumbered.  Only the globals are moved: the
// names, the decorations and the functions keep their order.
//
// A module that declares a type before defining it (OpTypeForwardPointer), or
// whose globals otherwise use an id that is defined later, is left unchanged.
class SortGlobalsPass : public Pass {
 public:
  const char* name() const override { return "sort-globals"; }
  Status Process() override;

  // No instruction is created, deleted or modified, so every analysis stays
  // valid.
  IRContext::Analysis GetPreservedAnalyses() override {
    const uint32_t mask = ((IRContext::kAnalysisEnd << 1) - 1);
    return static_cast<IRContext::Analysis>(mask);
  }
};

}  // namespace opt
}  // namespace spvtools

#endif  // SOURCE_OPT_SORT_GLOBALS_PASS_H_
