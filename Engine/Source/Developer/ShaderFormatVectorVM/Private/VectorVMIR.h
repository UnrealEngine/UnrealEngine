// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
//
// IR (intermediate representation) for the VectorVM SPIR-V translator.
//
// The IR is a scalar-only value graph. Each FIrNode represents one scalar operation producing one (or more, for
// multi-output ops) scalar results. Vector SPIR-V operations are expanded into N scalar nodes at parse time - the IR
// never contains vector-typed nodes.
//
// Edges (FIrEdge) form the graph. Each edge is owned by its consumer node. Producers maintain an intrusive use-list of
// all edges pointing to them. When FIrModule::Disconnect removes an edge, if the producer's use count drops to zero
// (and it is not side-effectful), the producer is recursively disconnected and removed from its block - this is the
// primary DCE mechanism.
//
// Passes operate on FIrModule in sequence:
//   Phase 2 - VectorVMSpirvToIR.cpp  : SPIR-V -> FIrModule (scalar-only)
//   Phase 3 - VectorVMIRPasses.cpp   : constant fold, fuse (mul->mad, etc.), lower to VVM ops
//   Phase 4 - VectorVMIRCodegen.cpp  : register allocation
//   Phase 5 - VectorVMIRCodegen.cpp  : bytecode emission
//   Phase 6 - VectorVMIRAssembly.cpp : assembly text generation (independent of Phase 5)

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Misc/AssertionMacros.h"
#include "Templates/Tuple.h"
#include "Templates/UniquePtr.h"
#include "ShaderFormatVectorVM.h"
#include "VectorVM.h"

// ---------------------------------------------------------------------------
// EIrScalarKind - scalar base type for an IR node result
// ---------------------------------------------------------------------------

enum class EIrScalarKind : uint8
{
	Float,
	Int,   // signed 32-bit
	Bool,
	Void,  // side-effectful ops with no result (OutputData, branch, etc.)
};

// ---------------------------------------------------------------------------
// EVvmIrOp - IR opcode
// ---------------------------------------------------------------------------
// Covers both ops sourced from SPIR-V (present before Phase 3) and VVM-specific ops introduced during Phase 3 lowering
// (Mad, Lerp, Rcp, B2I) and IR-structural ops that never map to a VVM bytecode op (Literal, CbufferLoad).
//
// During codegen (Phase 5) each surviving node's op is mapped to EVectorVMOp. Structural ops (Literal, CbufferLoad)
// contribute constant/cbuffer table entries rather than bytecode ops.

enum class EVvmIrOp : uint8
{
	// ------------------------------------------------------------------
	// SPIR-V arithmetic - float
	// ------------------------------------------------------------------
	FAdd,
	FSub,
	FMul,
	FDiv,
	FNeg,
	FMod,

	// ------------------------------------------------------------------
	// SPIR-V arithmetic - int
	// ------------------------------------------------------------------
	IAdd,
	ISub,
	IMul,
	SDiv,   // signed divide
	SNeg,
	SRem,   // signed remainder (truncated toward zero)
	SMod,   // signed modulo (floored, matches GLSL %)

	// ------------------------------------------------------------------
	// SPIR-V bitwise / logical
	// ------------------------------------------------------------------
	Shl,
	Shr,    // arithmetic right shift
	UShr,   // logical right shift
	BitOr,
	BitXor,
	BitAnd,
	BitNot,
	LogAnd,
	LogOr,
	LogNot,

	// ------------------------------------------------------------------
	// SPIR-V comparisons - float input, int (0/1) result
	// ------------------------------------------------------------------
	// Only the comparisons the VM has: FCmp* are ordered (false if either input is NaN) and FUCmpNe is unordered (true
	// if either input is NaN). The front end maps the other SPIR-V float comparisons onto these.
	FCmpEq,    // OpFOrdEqual, cmpeq
	FCmpLt,    // OpFOrdLessThan, cmplt
	FCmpLe,    // OpFOrdLessThanEqual, cmple
	FCmpGt,    // OpFOrdGreaterThan, cmpgt
	FCmpGe,    // OpFOrdGreaterThanEqual, cmpge
	FUCmpNe,   // OpFUnordNotEqual, cmpneq

	// ------------------------------------------------------------------
	// SPIR-V comparisons - int input, int (0/1) result
	// ------------------------------------------------------------------
	ICmpEq,
	ICmpNe,
	SCmpLt,
	SCmpLe,
	SCmpGt,
	SCmpGe,
	UCmpLt,
	UCmpLe,
	UCmpGt,
	UCmpGe,
	LogCmpEq,  // OpLogicalEqual
	LogCmpNe,  // OpLogicalNotEqual

	// ------------------------------------------------------------------
	// SPIR-V conversions
	// ------------------------------------------------------------------
	ConvFToS,  // float -> int (truncate)
	ConvSToF,  // int -> float
	Bitcast,   // reinterpret bits

	// ------------------------------------------------------------------
	// SPIR-V select  -  inputs: [cond, true_val, false_val]
	// ------------------------------------------------------------------
	Select,

	// ------------------------------------------------------------------
	// GLSLstd450 scalar math (scalar only; vectors expanded at parse time)
	// ------------------------------------------------------------------
	Sin,     Cos,     Tan,
	Asin,    Acos,    Atan,    Atan2,
	Exp,     Exp2,    Log,     Log2,    Pow,
	Sqrt,    Rsq,
	Abs,     AbsI,   Sign,    SignI,
	Floor,   Ceil,    Round,   Trunc,   Frac,
	FMin,    FMax,    FClamp,
	IMin,    IMax,    IClamp,
	Fma,              // inputs: [a, b, c]  ->  a*b + c
	Mix,              // inputs: [a, b, t]  ->  lerp(a, b, t)  (alias for Lerp after lowering)
	SmoothStep,       // inputs: [edge0, edge1, x]
	Noise,            // inputs: [x]        (HLSL noise(float))
	Noise2D,          // inputs: [x, y]     (HLSL noise(float2))
	Noise3D,          // inputs: [x, y, z]  (HLSL noise(float3))

	// ------------------------------------------------------------------
	// VVM fused / lowered ops  (introduced in Phase 3)
	// ------------------------------------------------------------------
	Mad,     // a*b + c  (fused; replaces FAdd(FMul(a,b), c))
	Lerp,    // a + t*(b-a)  (replaces Mix / Fma(t, FSub(b,a), a))
	Rcp,     // 1.0 / x  (replaces FDiv(Literal_1, x))
	B2I,     // bool-to-int: select(cond, 1, 0)  (replaces Select pattern)

	// ------------------------------------------------------------------
	// VVM intrinsic reads  (produce a register value, not side-effectful)
	// ------------------------------------------------------------------
	ExecIndex,
	InputDataFloat,
	InputDataInt,
	InputDataHalf,
	InputDataNoAdvanceFloat,
	InputDataNoAdvanceInt,
	InputDataNoAdvanceHalf,

	// ------------------------------------------------------------------
	// VVM intrinsic writes  (side-effectful; bAlwaysLive = true)
	// ------------------------------------------------------------------
	OutputDataFloat,
	OutputDataInt,
	OutputDataHalf,

	// ------------------------------------------------------------------
	// VVM random
	// ------------------------------------------------------------------
	Rand,
	Randomi,
	RandomAdd,
	Random2X,

	// ------------------------------------------------------------------
	// VVM ID ops  (side-effectful)
	// ------------------------------------------------------------------
	AcquireIndex,
	// AcquireID has two outputs: output 0 = index, output 1 = id. Consumers use FIrEdge::OutputIdx to select the
	// desired output.
	AcquireID,
	UpdateID,

	// ------------------------------------------------------------------
	// VVM stat scope  (side-effectful; no output)
	// ------------------------------------------------------------------
	EnterStatScope,
	ExitStatScope,

	// ------------------------------------------------------------------
	// External function call  (may have side effects, multi-input, multi-output)
	// Output i is referenced by FIrEdge::OutputIdx == i.
	// ------------------------------------------------------------------
	ExternalFuncCall,

	// ------------------------------------------------------------------
	// IR structural  (never emit a bytecode op; contribute to constant tables)
	// ------------------------------------------------------------------

	// Compile-time literal value baked into InternalConstantData. No inputs. Value stored in FIrNodePayload::Literal.
	Literal,

	// Runtime cbuffer slot, accessed by flat byte offset.
	// No inputs. Offset stored in FIrNodePayload::CbufferLoad.
	CbufferLoad,

	// ------------------------------------------------------------------
	// Future control flow  (not used in single-block scripts)
	// ------------------------------------------------------------------
	Branch,  // inputs: [cond (optional)]  -  bAlwaysLive, no result
	Phi,     // phi-node; inputs: one value per predecessor block

	COUNT
};

// ---------------------------------------------------------------------------
// FIrNodePayload - per-op extra data that does not fit in the edge graph
// ---------------------------------------------------------------------------
// Only one variant is active per node, determined by EVvmIrOp.
// Nodes whose op does not appear below have no payload (all zeroes).

struct FIrNodePayload
{
	union
	{
		// EVvmIrOp::Literal
		struct
		{
			uint32        Bits;   // raw 32-bit value (reinterpreted as float or int)
			EIrScalarKind Kind;
		} Literal;

		// EVvmIrOp::CbufferLoad
		struct
		{
			int32 ByteOffset;  // flat byte offset in the VVM cbuffer layout
		} CbufferLoad;

		// InputDataFloat/Int/Half and NoAdvance variants
		// OutputDataFloat/Int/Half
		// AcquireIndex / AcquireID
		struct
		{
			uint16 DatasetIdx;
			uint16 RegisterIdx;  // 0xFFFF = not yet assigned / culled
		} DataIo;

		// EnterStatScope / ExitStatScope
		struct
		{
			int32 ScopeIdx;
		} StatScope;

		// ExternalFuncCall
		struct
		{
			int32 FuncTableIdx;
			int32 NumInputs;
			int32 NumOutputs;
			bool  bImpure;     // _UEImpureCall suffix
		} ExtFunc;
	};

	FIrNodePayload();
};

// ---------------------------------------------------------------------------
// Forward declarations
// ---------------------------------------------------------------------------

struct FIrNode;
struct FIrBlock;
struct FIrFunction;
struct FIrModule;

// ---------------------------------------------------------------------------
// FIrEdge - directed edge from producer to consumer
// ---------------------------------------------------------------------------
// Each edge is owned by the consumer (stored in FIrNode::Inputs). The producer maintains an intrusive singly-linked
// use-list via NextUse.

struct FIrEdge
{
	FIrNode* Producer  = nullptr;  // node whose output this edge carries
	uint8    OutputIdx = 0;        // which output of Producer (0 for single-output nodes)
	FIrNode* Consumer  = nullptr;  // node that holds this edge as an input
	uint8    InputIdx  = 0;        // which input slot of Consumer

	// Intrusive linked-list of all edges pointing to the same Producer. Head is FIrNode::FirstUse. Maintained by
	// FIrModule::Connect/Disconnect.
	FIrEdge* NextUse = nullptr;
};

// ---------------------------------------------------------------------------
// FIrNode - one scalar operation with a use-list
// ---------------------------------------------------------------------------

struct FIrNode
{
	EVvmIrOp      Op;
	EIrScalarKind Kind;           // scalar type of this node's result (Void if no result)
	uint32        SpvId;          // origin SPIR-V result ID (0 for synthetic nodes)

	// Side-effectful nodes (OutputData, ExternalFuncCall, AcquireID, stat scope, branch, etc.) must never be removed by
	// DCE regardless of use count.
	bool          bAlwaysLive;

	// Per-op extra data (literal value, cbuffer offset, dataset indices, etc.)
	FIrNodePayload Payload;

	// Niagara stat scope (index into the script's StatScopes) the node was written in, INDEX_NONE outside any scope.
	// VectorVMIRRunPasses removes the stat scope markers first and keeps the scope here, for Niagara's non-finite
	// constant warning and per-module measurements.
	int32 StatScopeIdx = INDEX_NONE;

	// External function name (only valid when Op == ExternalFuncCall). Stored out-of-band because it cannot live in the
	// union.
	FString        ExtFuncName;

	// ---- Input edges (owned by this node) ----
	// Inputs[i] is the edge carrying this node's i-th input value.
	TArray<FIrEdge*> Inputs;

	// ---- Use-list (not owned) ----
	// Head of the intrusive linked list of all FIrEdge* whose Producer == this. Maintained exclusively by
	// FIrModule::Connect / FIrModule::Disconnect.
	FIrEdge* FirstUse = nullptr;

	// Cached use count - updated by Connect/Disconnect. Do not modify directly.
	int32 CachedUseCount = 0;

	// ---- Register allocation result (written by Phase 4) ----
	// AllocatedReg[i] is the VVM register index for output i.
	// For single-output nodes only AllocatedReg[0] is used.
	// 0xFFFF means "dead / not allocated" (e.g. culled external-func output). TInlineAllocator<8> keeps up to 8 outputs
	// inline (soft limit); ExternalFuncCall nodes with more outputs heap-allocate via the fallback path and trigger an
	// ensure.
	TArray<uint16, TInlineAllocator<8>> AllocatedReg;

	// ---- Block membership (written during parse) ----
	FIrBlock* Block    = nullptr;
	int32     BlockPos = INDEX_NONE;  // index in Block->Nodes

	// Convenience: total number of edges pointing to any of this node's outputs.
	int32 UseCount() const;

	// True if the node is pure and provably dead (eligible for automatic DCE).
	bool IsDead() const;

	FIrNode();
};

// ---------------------------------------------------------------------------
// FIrBlock - one basic block
// ---------------------------------------------------------------------------
// For current single-block scripts, each function has exactly one block. The Preds/Succs fields are populated but
// unused until branch support lands.

struct FIrBlock
{
	uint32             LabelSpvId = 0;
	TArray<FIrNode*>   Nodes;       // in execution order; dead nodes are removed in-place

	// Control-flow graph edges (populated even for single-block functions so branch support can be added without
	// changing the block structure).
	TArray<FIrBlock*>  Preds;
	TArray<FIrBlock*>  Succs;

	// Terminal: nullptr = fall-through / return.
	FIrNode*  BranchCond  = nullptr;
	FIrBlock* TrueSucc    = nullptr;
	FIrBlock* FalseSucc   = nullptr;

	FIrFunction* Function = nullptr;  // back-pointer to owning function
};

// ---------------------------------------------------------------------------
// FIrFunction - one function (currently always the SPIR-V entry function)
// ---------------------------------------------------------------------------

struct FIrFunction
{
	uint32             SpvFuncId = 0;
	FString            Name;
	TArray<FIrBlock*>  Blocks;       // Blocks[0] is the entry block
	TArray<FIrNode*>   Params;       // function parameters (not yet used for entry func)

	// When false, this function should be emitted as a separate callable VVM function rather than inlined into the
	// entry script. Reserved for future shared-function support.
	bool bShouldInline = true;

	FIrBlock* EntryBlock() const;
};

// ---------------------------------------------------------------------------
// FIrModule - owns all IR objects; coordinates graph mutation
// ---------------------------------------------------------------------------

struct FIrModule
{
	// ---- Functions ----
	TArray<FIrFunction*>  Functions;
	FIrFunction*          EntryFunction = nullptr;

	// ---- Module-level type / name tables (populated during SPIR-V parse) ----
	// These mirror the SPIR-V declaration section and are used during parse only. Downstream passes do not read them -
	// all type information is baked into FIrNode::Kind at parse time.

	// SpvId -> scalar kind (from OpType* declarations)
	TMap<uint32, EIrScalarKind> ScalarKindByTypeId;
	// SpvId -> vector component count (1 = scalar)
	TMap<uint32, uint32>        VecCountByTypeId;
	// SpvId -> debug name (from OpName)
	TMap<uint32, FString>       Names;

	// ---- Cbuffer layout (set by BuildCbufferLayout before parse) ----
	uint32 CbufferTotalSizeBytes = 0;
	// Flat byte offset -> struct member name, for assembly listing. One entry per cbuffer struct member (not per scalar
	// component).
	TMap<int32, FString> CbufferSlotNames;

	// ---- Literal constant deduplication ----
	// Key: ((uint64)Kind << 32) | RawBits  ->  FIrNode* of op Literal.
	// Shared across all functions; literals are module-level singletons. All literal nodes live in a synthetic
	// "constants block" (not in any function).
	TMap<uint64, FIrNode*> LiteralNodeByKey;

	// ---- Allocation arenas (own all objects) ----
	TArray<TUniquePtr<FIrNode>>     NodePool;
	TArray<TUniquePtr<FIrEdge>>     EdgePool;
	TArray<TUniquePtr<FIrBlock>>    BlockPool;
	TArray<TUniquePtr<FIrFunction>> FuncPool;

	// Stat scope MakeNode gives new nodes. A pass sets it to the scope of the node it rewrites.
	int32 CurrentStatScopeIdx = INDEX_NONE;

	// ---- Graph construction API ----

	// Allocate a new node. The node is NOT inserted into any block - the caller must append it to the desired
	// FIrBlock::Nodes and set Node->Block/BlockPos.
	FIrNode* MakeNode(EVvmIrOp Op, EIrScalarKind Kind, uint32 SpvId = 0, bool bAlwaysLive = false);

	// Allocate a new literal node (or return an existing deduplicated one). Literal nodes are module-level and not
	// associated with any block.
	FIrNode* MakeLiteral(EIrScalarKind Kind, uint32 RawBits);
	FIrNode* MakeLiteralFloat(float Value);
	FIrNode* MakeLiteralInt(int32 Value);

	// Allocate a new block and register it with FuncPool (for ownership tracking). The block is NOT added to any
	// function - caller does that.
	FIrBlock* MakeBlock(uint32 LabelSpvId = 0);

	// Allocate a new function. Not added to Functions[] by default.
	FIrFunction* MakeFunction(uint32 SpvFuncId = 0, const FString& Name = FString());

	// Connect Producer[OutputIdx] -> Consumer[InputIdx].
	// Allocates and links an FIrEdge. Updates Producer->CachedUseCount. The Consumer must already own its Inputs array
	// slot (caller may need to pre-size Inputs and pass the correct InputIdx).
	// Returns the new edge (owned by EdgePool; Consumer->Inputs[InputIdx] is set).
	FIrEdge* Connect(FIrNode* Producer, uint8 OutputIdx, FIrNode* Consumer, uint8 InputIdx);

	// Convenience: Connect(Producer, 0, Consumer, InputIdx).
	FIrEdge* Connect(FIrNode* Producer, FIrNode* Consumer, uint8 InputIdx);

	// Disconnect an edge:
	//   1. Removes it from Producer's use-list.
	//   2. Decrements Producer->CachedUseCount.
	//   3. If Producer->IsDead():
	//        a. Recursively Disconnect all of Producer->Inputs.
	//        b. Removes Producer from its block (sets BlockPos = INDEX_NONE).
	//      The FIrEdge memory is returned to the pool (nulled in Consumer->Inputs).
	// After this call, Consumer->Inputs[Edge->InputIdx] == nullptr. WARNING: does NOT free Consumer->Inputs itself -
	// caller manages the slot.
	void Disconnect(FIrEdge* Edge);

	// Replace all uses of OldNode with NewNode (rewires every edge in OldNode's use-list to point to NewNode). If this
	// causes OldNode->IsDead(), it is automatically removed (Disconnect cascade).
	// OutputIdx on existing edges is preserved (correct for replacing single-output nodes with other single-output
	// nodes; use the overload below for multi-output replacements).
	void ReplaceAllUsesWith(FIrNode* OldNode, FIrNode* NewNode);

	// Same as above, but also updates OutputIdx on every rewired edge to NewOutputIdx. Use this when OldNode is a
	// single-output node whose uses must be redirected to a specific output slot of a multi-output NewNode (e.g.
	// identity folds that return one input of a fused/simplified operation).
	void ReplaceAllUsesWith(FIrNode* OldNode, FIrNode* NewNode, uint8 NewOutputIdx);

	// Remove a node from its block unconditionally (does not disconnect its inputs). Used when a node is replaced by an
	// alias (identity fold) and all its uses have already been rewired by ReplaceAllUsesWith.
	void RemoveFromBlock(FIrNode* Node);

	// ---- Utilities ----

	// Return the debug name for a SPIR-V ID (or "%ID" if unnamed).
	FString SpvIdStr(uint32 SpvId) const;

	// True if the given EVvmIrOp is a literal or cbuffer-load (no bytecode emitted).
	static bool IsConstantOp(EVvmIrOp Op);

	// True if the op is side-effectful and must never be eliminated by DCE.
	static bool IsAlwaysLiveOp(EVvmIrOp Op);

	// Recursively disconnect a dead node and any producers that become dead as a result. Safe to call on any node whose
	// IsDead() returns true (CachedUseCount==0 and !bAlwaysLive).
	void DisconnectRecursive(FIrNode* Node);

	// DisconnectRecursive for many dead nodes at once. Each block they leave is compacted once, where removing them one at
	// a time renumbers the rest of the block for every node.
	void DisconnectRecursive(TConstArrayView<FIrNode*> Nodes);

private:
};

// ---------------------------------------------------------------------------
// VectorVMSpirvToIR - Phase 2 entry point (VectorVMSpirvToIR.cpp)
// ---------------------------------------------------------------------------
// Parses a SPIR-V binary and fills OutModule with a scalar-only IR graph. No fusion, folding, or register allocation is
// performed.
// Returns true on success; on failure OutErrors contains a human-readable message.

bool VectorVMSpirvToIR(
    TArrayView<const uint32>              Spirv,
    const FShaderCompilerInput&           Input,
    FIrModule&                            OutModule,
    FString&                              OutErrors,
    const TArray<TPair<FString, uint32>>* DeclaredCbufferLayout          = nullptr,
    const TMap<FString, uint32>*          DeclaredMemberCStructOffsets    = nullptr);

// Forward declaration for codegen output type (defined in ShaderFormatVectorVM.h, already included above via the
// #include chain).
struct FVectorVMCompilationOutput;

// ---------------------------------------------------------------------------
// VectorVMIRRunPasses - Phase 3 entry point (VectorVMIRPasses.cpp)
// ---------------------------------------------------------------------------
// Runs all IR optimisation passes over Module in-place:
//   - Constant folding  (all-literal inputs folded to a new Literal node)
//   - Identity folds    (mul(x,1)=x, mad(0,x,c)=c, etc.)
//   - Operator lowering (FDiv(1,x)->Rcp, Select(cond,1,0)->B2I, Mix->Lerp)
//   - Fusion rewrites   (FAdd(FMul(a,b),c)->Mad, Fma(t,FSub(b,a),a)->Lerp)
// DCE is implicit: disconnecting a node whose use-count drops to zero triggers FIrModule::Disconnect to recursively
// remove dead producers.

void VectorVMIRRunPasses(FIrModule& Module);

// The VM op a standard (non-special) IR op is emitted as; false for ops with their own encoding (data I/O, ID ops,
// external calls, stat scopes, Random2X, structural ops). Bitcast maps to fasi; codegen picks iasf for a float result.
bool VectorVMIRMapToVmOp(EVvmIrOp IrOp, EVectorVMOp& OutVmOp);

// ---------------------------------------------------------------------------
// VectorVMIRCodegen - Phases 4+5 entry point (VectorVMIRCodegen.cpp)
// ---------------------------------------------------------------------------
// Phase 4 - Register allocation:
//   Greedy linear-scan over each block's nodes. Computes last-use position per
//   node, then assigns VVM register indices from a free pool. The result is
//   written into FIrNode::AllocatedReg[i] for each output i.
// Phase 5 - Bytecode emission:
//   Topological walk over surviving nodes. Emits VVM bytecode into
//   OutOutput.ByteCode. Builds InternalConstantData (literals),
//   InternalConstantOffsets, InternalConstantTypes, and CalledVMFunctionTable.
//   Sets MaxTempRegistersUsed and NumOps.
// AssemblyAsString is NOT populated here - that is Phase 6 (VectorVMIRAssembly.cpp). Returns false (with
// OutOutput.Errors set) if any node cannot be emitted.

bool VectorVMIRCodegen(FIrModule& Module, FVectorVMCompilationOutput& OutOutput);

// ---------------------------------------------------------------------------
// VectorVMIRAssembly - Phase 6 entry point (VectorVMIRAssembly.cpp)
// ---------------------------------------------------------------------------
// Generates OutOutput.AssemblyAsString from the IR graph.
// Must run AFTER VectorVMIRCodegen so that FIrNode::AllocatedReg[] is populated. Reads AllocatedReg[] only; does not
// modify ByteCode or any other output field. Operand notation: R[N] = register, L[N] = literal constant, C[N] = cbuffer
// slot.

void VectorVMIRAssembly(FIrModule& Module, FVectorVMCompilationOutput& OutOutput);
