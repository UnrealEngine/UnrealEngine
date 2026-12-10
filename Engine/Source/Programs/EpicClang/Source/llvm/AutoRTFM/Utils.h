// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "llvm/ADT/ArrayRef.h"
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/SmallVector.h"
#include "llvm/ADT/StringExtras.h"

#include "AutoRTFM/Constants.h"

#include <optional>
#include <string>
#include <variant>

namespace llvm {
class BasicBlock;
class CallBase;
class ConstantInt;
class DominatorTree;
class Function;
class Instruction;
class IntrinsicInst;
class LLVMContext;
class Module;
class TargetLibraryInfo;
class Value;
}

namespace llvm::AutoRTFM {

using GetTLIFn = function_ref<const TargetLibraryInfo& (Function&)>;

static constexpr StringRef AutoRTFMPrefix = "__RTFM.";

// Returns the mode stamped on the function as the `autortfm` attribute, which
// the Clang frontend resolves and CodeGen writes. A function carrying no
// attribute reads back as autortfm_mode_enable, the default the frontend leaves
// unstamped, and the value is never autortfm_mode_infer.
autortfm_mode GetStampedMode(const Function&);

// Stamps the AutoRTFM mode on the given function.
void SetMode(Function&, autortfm_mode);

// Returns true if the function carries the AutoRTFMNoSanitize attribute,
// indicating that the AutoRTFM sanitizer should be suspended for the function
// body. The no-sanitize property is orthogonal to the AutoRTFM mode.
bool HasNoSanitize(const Function&);

// Sets or removes the AutoRTFMNoSanitize attribute on the function.
void SetNoSanitize(Function&, bool);

// Returns the called function, peeking through GlobalAlias (e.g. C1 -> C2
// constructor aliases). Returns nullptr for indirect calls.
Function* GetCalledFunctionThroughAliases(CallBase* CB);

// Returns a pointer value to a string describing the instruction.
Value* MakeInstructionMessageString(Instruction& I, const StringRef Message = "");

// Attempts to demangle the given string, returning std::nullopt if the string
// cannot be demangled.
std::optional<std::string> Demangle(StringRef Mangled);

// Attempts to demangle the given string, returning Mangled if the string
// cannot be demangled.
std::string DemangleOrMangled(StringRef Mangled);

// Returns true if the Value V is a pointer derived from a heap allocation.
bool IsFromAllocationFn(Value* V, GetTLIFn GetTLI);

// Returns true if the call CB is a call to a function that allocates new memory
// from the heap.
bool IsAllocationFn(CallBase* const CB, GetTLIFn GetTLI);

// Returns true if the write that I makes through Ptr was emitted by the
// compiler's own instrumentation rather than by the program. Such a write
// carries !nosanitize (gcov, SanitizerCoverage and clang's sanitizer checks
// tag theirs) or addresses an InstrProf counter or MC/DC bitmap, which
// -fprofile-instr-generate emits untagged, directly or through the
// bias-relocated address of -runtime-counter-relocation.
//
// Clang also tags the array cookie it writes for AddressSanitizer, so that
// store is skipped as well. This only matters for memory from an allocator
// AutoRTFM cannot recognize as returning fresh memory, and is accepted.
bool IsInstrumentationWrite(const Instruction& I, Value* Ptr);

// Returns all CallBase users that directly call F (i.e. F is the call target,
// not an argument). Useful for iterating over the call sites of an intrinsic.
SmallVector<CallBase*, 8> GetDirectCallers(Function& F);

// Dumps the IR of any function that contains a call to autortfm_debug_dump_ir().
// The label identifies the pipeline stage (e.g. "pre-EarlyPass").
// Calls are stripped if bStrip is true.
void DebugDumpTaggedFunctions(Module& M, StringRef Label, bool bStrip = false);

// Computes the set of basic blocks that are provably only executed in open
// (non-closed) context, by tracking autortfm_is_closed() predicates through
// branches and dominator relationships.
//
// A block is "open-only" if all paths to it pass through a guard that
// establishes we are not in closed context:
//   - false-successor of `br i1 %autortfm_is_closed(), ...`
//   - true-successor of `br i1 %is_open, ...` where %is_open = !%is_closed
//   - blocks dominated by such successors
//
// Used by EarlyPass to validate disabled function calls before optimisation.
DenseSet<BasicBlock*> ComputeOpenOnlyBlocks(Function& F, DominatorTree& DT);

// Returns true if V equals Target, or if V is a PHI node with Target among
// its incoming values.  Used by the mode stack analysis to match
// autortfm_end_mode handles that the optimizer merged via PHI nodes.
bool ValueEqualsThroughPhi(Value* V, Value* Target);

// Returned by ComputeInstructionModes. Avoids building a DenseSet when
// the result is trivially "all" or "none" (the common case for functions
// that haven't inlined code from other modes).
struct InstructionModeSet
{
    enum class Kind { All, None, Partial };
    Kind K = Kind::None;
    DenseSet<Instruction*> Set; // only populated for Partial

    bool Contains(const Instruction* I) const
    {
        switch (K)
        {
            case Kind::All: return true;
            case Kind::None: return false;
            case Kind::Partial: return Set.count(const_cast<Instruction*>(I));
        }
        return false;
    }

    bool Empty() const
    {
        switch (K)
        {
            case Kind::All: return false;
            case Kind::None: return true;
            case Kind::Partial: return Set.empty();
        }
        return true;
    }
};

// Returns the set of instructions whose effective mode is in TargetModes.
//
// BaseMode is the effective mode for instructions outside any
// begin_mode/end_mode region (e.g. autortfm_mode_open for an uninstrumented
// function variant, or autortfm_mode_enable for a closed clone).
//
// The effective mode of an instruction is the innermost (top of stack) mode,
// or BaseMode if the mode stack is empty.
//
// enable and infer markers are never emitted by EmitModeMarkers, so they
// do not appear on the stack. The no-sanitize property is orthogonal to the
// mode and is tracked separately by ComputeNoSanitizeInstructions().
InstructionModeSet ComputeInstructionModes(
    Function& F, Module& M, autortfm_mode BaseMode,
    ArrayRef<autortfm_mode> TargetModes);

struct DoesNotWrite {};

// A write that isn't relevant to AutoRTFM.
enum class UninterestingWrite
{
	OtherAddressSpace,  // The write to was a non-zero address space
	StackAllocation,    // The write is to a stack allocation
	HeapAllocation,     // The write is to a fresh heap allocation
	BenignInstruction,  // The instruction is known to have no AutoRTFM effects
};

// A write instruction that is disallowed because it is atomic
struct DisallowedAtomicWrite {};

// A write instruction that isn't currently supported
struct UnsupportedWrite
{
    const char* Reason;
};

// A fixed-size write
struct FixedSizeWrite
{
	Value* Pointer;
	uint64_t Size;
};

// A masked write
struct MaskedWrite
{
	Value* Pointer;              // Pointer to the memory being written
	Value* Mask;                 // Mask as bitfield packed into an uintptr_t
	ConstantInt* NumMaskBits;    // Number of bits used in Mask (starting from LSB)
	ConstantInt* ValueSizeBytes; // The size of each element in bytes
};

using IntrinsicInstWrites = std::variant<DoesNotWrite, UninterestingWrite, DisallowedAtomicWrite, UnsupportedWrite, FixedSizeWrite, MaskedWrite>;

IntrinsicInstWrites WritesForIntrinsicInst(IntrinsicInst& I, GetTLIFn GetTLI);

} // namespace llvm::AutoRTFM

