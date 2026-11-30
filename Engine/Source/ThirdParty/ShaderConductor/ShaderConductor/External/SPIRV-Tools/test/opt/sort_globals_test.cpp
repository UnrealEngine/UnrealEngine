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

#include <memory>
#include <string>
#include <vector>

#include "test/opt/pass_fixture.h"
#include "test/opt/pass_utils.h"

namespace spvtools {
namespace opt {
namespace {

class SortGlobalsTest : public PassTest<::testing::Test> {
 protected:
  // Runs the pass and then the compact ids pass on |text|, and returns the
  // disassembly of the result.  The result is also validated.
  std::string SortAndCompact(const std::string& text) {
    std::unique_ptr<IRContext> context = AssembleModule(text);
    EXPECT_NE(nullptr, context) << "Assembling failed for shader:\n" << text;
    if (!context) {
      return std::string();
    }

    SortGlobalsPass sort_globals;
    EXPECT_NE(Pass::Status::Failure, sort_globals.Run(context.get()));
    CompactIdsPass compact_ids;
    EXPECT_NE(Pass::Status::Failure, compact_ids.Run(context.get()));

    std::vector<uint32_t> binary;
    context->module()->ToBinary(&binary, /* skip_nop = */ false);

    SpirvTools tools(SPV_ENV_UNIVERSAL_1_3);
    tools.SetMessageConsumer(consumer());
    std::string disassembly;
    EXPECT_TRUE(tools.Disassemble(binary, &disassembly));
    EXPECT_TRUE(tools.Validate(binary)) << disassembly;
    return disassembly;
  }

  // Runs the pass on the instructions of |original| and expects the ones of
  // |expected|.  Both are written with their ids as numbers.
  void RunAndCheck(const std::vector<const char*>& original,
                   const std::vector<const char*>& expected,
                   bool do_validation) {
    SetAssembleOptions(SPV_TEXT_TO_BINARY_OPTION_PRESERVE_NUMERIC_IDS);
    SetDisassembleOptions(SPV_BINARY_TO_TEXT_OPTION_NO_HEADER);
    SinglePassRunAndCheck<SortGlobalsPass>(JoinAllInsts(original),
                                           JoinAllInsts(expected),
                                           /* skip_nop = */ false,
                                           do_validation);
  }
};

// The case the pass was written for: one constant is defined early in a
// module and late in the other one, which also shifts the ids of the
// definitions between the two places.
TEST_F(SortGlobalsTest, SameModuleWhenAConstantIsDefinedEarlierOrLater) {
  const std::string before = R"(
               OpCapability Shader
               OpMemoryModel Logical GLSL450
               OpEntryPoint Fragment %main "main" %out_color
               OpExecutionMode %main OriginUpperLeft
               OpName %main "main"
               OpName %out_color "out_color"
               OpDecorate %out_color Location 0
       %void = OpTypeVoid
      %float = OpTypeFloat 32
        %int = OpTypeInt 32 1
    %v4float = OpTypeVector %float 4
)";
  const std::string after = R"(
%_ptr_Output_v4float = OpTypePointer Output %v4float
    %fn_type = OpTypeFunction %void
  %out_color = OpVariable %_ptr_Output_v4float Output
       %main = OpFunction %void None %fn_type
      %entry = OpLabel
          %a = OpConvertSToF %float %int_35
          %b = OpConvertSToF %float %int_7
          %c = OpFMul %float %a %float_2
          %d = OpFMul %float %b %float_3
          %e = OpCompositeConstruct %v4float %a %b %c %d
               OpStore %out_color %e
               OpReturn
               OpFunctionEnd
)";
  const std::string defined_early = R"(
     %int_35 = OpConstant %int 35
    %float_2 = OpConstant %float 2
      %int_7 = OpConstant %int 7
    %float_3 = OpConstant %float 3
)";
  const std::string defined_late = R"(
    %float_2 = OpConstant %float 2
      %int_7 = OpConstant %int 7
    %float_3 = OpConstant %float 3
     %int_35 = OpConstant %int 35
)";

  EXPECT_EQ(SortAndCompact(before + defined_early + after),
            SortAndCompact(before + defined_late + after));
}

// Types, constants and variables given in two different valid orders.
TEST_F(SortGlobalsTest, SameModuleWhenTypesAndVariablesAreInAnotherOrder) {
  const std::string before = R"(
               OpCapability Shader
               OpMemoryModel Logical GLSL450
               OpEntryPoint Fragment %main "main" %out_color
               OpExecutionMode %main OriginUpperLeft
               OpName %main "main"
               OpName %out_color "out_color"
               OpName %Globals "Globals"
               OpMemberName %Globals 0 "Color"
               OpMemberName %Globals 1 "Count"
               OpName %globals "globals"
               OpDecorate %out_color Location 0
               OpDecorate %Globals Block
               OpMemberDecorate %Globals 0 Offset 0
               OpMemberDecorate %Globals 1 Offset 16
               OpDecorate %globals DescriptorSet 0
               OpDecorate %globals Binding 0
)";
  const std::string after = R"(
       %main = OpFunction %void None %fn_type
      %entry = OpLabel
      %chain = OpAccessChain %_ptr_Uniform_v4float %globals %int_0
      %color = OpLoad %v4float %chain
               OpStore %out_color %color
               OpReturn
               OpFunctionEnd
)";
  const std::string one_order = R"(
       %void = OpTypeVoid
      %float = OpTypeFloat 32
        %int = OpTypeInt 32 1
    %v4float = OpTypeVector %float 4
    %Globals = OpTypeStruct %v4float %int
%_ptr_Uniform_Globals = OpTypePointer Uniform %Globals
    %globals = OpVariable %_ptr_Uniform_Globals Uniform
      %int_0 = OpConstant %int 0
%_ptr_Uniform_v4float = OpTypePointer Uniform %v4float
%_ptr_Output_v4float = OpTypePointer Output %v4float
  %out_color = OpVariable %_ptr_Output_v4float Output
    %fn_type = OpTypeFunction %void
)";
  const std::string another_order = R"(
        %int = OpTypeInt 32 1
      %int_0 = OpConstant %int 0
       %void = OpTypeVoid
    %fn_type = OpTypeFunction %void
      %float = OpTypeFloat 32
    %v4float = OpTypeVector %float 4
%_ptr_Output_v4float = OpTypePointer Output %v4float
  %out_color = OpVariable %_ptr_Output_v4float Output
%_ptr_Uniform_v4float = OpTypePointer Uniform %v4float
    %Globals = OpTypeStruct %v4float %int
%_ptr_Uniform_Globals = OpTypePointer Uniform %Globals
    %globals = OpVariable %_ptr_Uniform_Globals Uniform
)";

  EXPECT_EQ(SortAndCompact(before + one_order + after),
            SortAndCompact(before + another_order + after));
}

// Definitions that are the same instruction, but not the same thing, are told
// apart by their decorations.
TEST_F(SortGlobalsTest, SameModuleWhenOnlyDecorationsTellApart) {
  const std::string before = R"(
               OpCapability Shader
               OpMemoryModel Logical GLSL450
               OpEntryPoint GLCompute %main "main"
               OpExecutionMode %main LocalSize 1 1 1
               OpName %main "main"
               OpName %first "first"
               OpName %second "second"
               OpDecorate %spec_a SpecId 0
               OpDecorate %spec_b SpecId 1
               OpDecorate %first DescriptorSet 0
               OpDecorate %first Binding 0
               OpDecorate %second DescriptorSet 0
               OpDecorate %second Binding 1
       %void = OpTypeVoid
       %uint = OpTypeInt 32 0
    %sampler = OpTypeSampler
%_ptr_UniformConstant_sampler = OpTypePointer UniformConstant %sampler
%_ptr_Private_uint = OpTypePointer Private %uint
       %sink = OpVariable %_ptr_Private_uint Private
    %fn_type = OpTypeFunction %void
)";
  const std::string after = R"(
       %main = OpFunction %void None %fn_type
      %entry = OpLabel
               OpStore %sink %spec_a
               OpStore %sink %spec_b
          %a = OpLoad %sampler %first
          %b = OpLoad %sampler %second
               OpReturn
               OpFunctionEnd
)";
  const std::string one_order = R"(
     %spec_a = OpSpecConstant %uint 5
     %spec_b = OpSpecConstant %uint 5
      %first = OpVariable %_ptr_UniformConstant_sampler UniformConstant
     %second = OpVariable %_ptr_UniformConstant_sampler UniformConstant
)";
  const std::string another_order = R"(
     %second = OpVariable %_ptr_UniformConstant_sampler UniformConstant
     %spec_b = OpSpecConstant %uint 5
      %first = OpVariable %_ptr_UniformConstant_sampler UniformConstant
     %spec_a = OpSpecConstant %uint 5
)";

  EXPECT_EQ(SortAndCompact(before + one_order + after),
            SortAndCompact(before + another_order + after));
}

// The order itself: by depth, so that definitions stay ahead of their uses,
// then by opcode, then by operands.
TEST_F(SortGlobalsTest, SortsByDepthThenByContent) {
  const std::vector<const char*> original = {
      // clang-format off
      "OpCapability Shader",
      "OpCapability Linkage",
      "OpMemoryModel Logical GLSL450",
      "%1 = OpTypeVoid",
      "%2 = OpTypeFunction %1",
      "%3 = OpTypeInt 32 0",
      "%4 = OpConstant %3 4",
      "%5 = OpTypeFloat 32",
      "%6 = OpTypeArray %5 %4",
      "%7 = OpConstant %5 1",
      "%8 = OpConstantComposite %6 %7 %7 %7 %7",
      "%9 = OpTypePointer Private %6",
      "%10 = OpVariable %9 Private %8",
      "%11 = OpConstant %3 2",
      // clang-format on
  };
  const std::vector<const char*> expected = {
      // clang-format off
      "OpCapability Shader",
      "OpCapability Linkage",
      "OpMemoryModel Logical GLSL450",
      // Depth 0, by opcode.
      "%1 = OpTypeVoid",
      "%3 = OpTypeInt 32 0",
      "%5 = OpTypeFloat 32",
      // Depth 1: the function type, then the constants by type and value.
      "%2 = OpTypeFunction %1",
      "%11 = OpConstant %3 2",
      "%4 = OpConstant %3 4",
      "%7 = OpConstant %5 1",
      // Depth 2.
      "%6 = OpTypeArray %5 %4",
      // Depth 3.
      "%9 = OpTypePointer Private %6",
      "%8 = OpConstantComposite %6 %7 %7 %7 %7",
      // Depth 4.
      "%10 = OpVariable %9 Private %8",
      // clang-format on
  };

  RunAndCheck(original, expected, /* do_validation = */ true);
}

// Sorting a module that is already sorted reports no change.
TEST_F(SortGlobalsTest, SortedModuleIsNotChanged) {
  const std::vector<const char*> sorted = {
      // clang-format off
      "OpCapability Shader",
      "OpCapability Linkage",
      "OpMemoryModel Logical GLSL450",
      "%1 = OpTypeVoid",
      "%3 = OpTypeInt 32 0",
      "%5 = OpTypeFloat 32",
      "%2 = OpTypeFunction %1",
      "%11 = OpConstant %3 2",
      "%4 = OpConstant %3 4",
      "%7 = OpConstant %5 1",
      "%6 = OpTypeArray %5 %4",
      "%9 = OpTypePointer Private %6",
      "%8 = OpConstantComposite %6 %7 %7 %7 %7",
      "%10 = OpVariable %9 Private %8",
      // clang-format on
  };

  RunAndCheck(sorted, sorted, /* do_validation = */ true);
}

// Definitions that cannot be told apart keep the order they came in, and so do
// the definitions that use them.
TEST_F(SortGlobalsTest, KeepsTheOrderOfDefinitionsThatCannotBeToldApart) {
  const std::vector<const char*> original = {
      // clang-format off
      "OpCapability Shader",
      "OpCapability Linkage",
      "OpMemoryModel Logical GLSL450",
      "%1 = OpTypeFloat 32",
      "%2 = OpTypeStruct %1",
      "%3 = OpTypePointer Private %2",
      "%4 = OpVariable %3 Private",
      "%5 = OpTypeStruct %1",
      "%6 = OpTypePointer Private %5",
      "%7 = OpVariable %6 Private",
      "%8 = OpTypeInt 32 0",
      // clang-format on
  };
  const std::vector<const char*> expected = {
      // clang-format off
      "OpCapability Shader",
      "OpCapability Linkage",
      "OpMemoryModel Logical GLSL450",
      "%8 = OpTypeInt 32 0",
      "%1 = OpTypeFloat 32",
      "%2 = OpTypeStruct %1",
      "%5 = OpTypeStruct %1",
      "%3 = OpTypePointer Private %2",
      "%6 = OpTypePointer Private %5",
      "%4 = OpVariable %3 Private",
      "%7 = OpVariable %6 Private",
      // clang-format on
  };

  RunAndCheck(original, expected, /* do_validation = */ true);
}

// A name is not part of what a definition is: definitions that only differ by
// their name, or by the names of their members, keep the order they came in.
// Two modules that are the same code under different names get the same order.
TEST_F(SortGlobalsTest, NamesDoNotTellDefinitionsApart) {
  const std::vector<const char*> text = {
      // clang-format off
      "OpCapability Shader",
      "OpCapability Linkage",
      "OpMemoryModel Logical GLSL450",
      "OpName %5 \"b\"",
      "OpName %6 \"a\"",
      "OpMemberName %2 0 \"y\"",
      "OpMemberName %3 0 \"x\"",
      "%1 = OpTypeFloat 32",
      "%2 = OpTypeStruct %1",
      "%3 = OpTypeStruct %1",
      "%4 = OpTypePointer Private %1",
      "%5 = OpVariable %4 Private",
      "%6 = OpVariable %4 Private",
      // clang-format on
  };

  RunAndCheck(text, text, /* do_validation = */ true);
}

// A struct that points to itself needs its pointer type declared ahead of its
// definition, which no order by depth can express: the module is left alone.
TEST_F(SortGlobalsTest, ModuleWithForwardPointerIsNotChanged) {
  const std::vector<const char*> text = {
      // clang-format off
      "OpCapability Shader",
      "OpCapability Linkage",
      "OpCapability PhysicalStorageBufferAddresses",
      "OpExtension \"SPV_KHR_physical_storage_buffer\"",
      "OpMemoryModel PhysicalStorageBuffer64 GLSL450",
      "OpTypeForwardPointer %1 PhysicalStorageBuffer",
      "%2 = OpTypeFloat 32",
      "%3 = OpTypeInt 32 0",
      "%4 = OpTypeStruct %2 %1",
      "%1 = OpTypePointer PhysicalStorageBuffer %4",
      // clang-format on
  };

  RunAndCheck(text, text, /* do_validation = */ false);
}

}  // namespace
}  // namespace opt
}  // namespace spvtools
