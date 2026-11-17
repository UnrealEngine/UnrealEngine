// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Engine/TextureDefines.h"
#include "Materials/MIR/MIRCommon.h"
#include "Materials/MIR/MIRTypes.h"
#include "Materials/MIR/MIRExtern.h"
#include "Materials/MaterialParameters.h" // @todo remove this dependency

#include <type_traits>

#define UE_API ENGINE_API

#if WITH_EDITOR

enum class EPreshader2Opcode : uint8;

namespace MIR
{

// A collection of bit flags for a specific Value instance.
enum class EValueFlags : uint16
{
	None = 0,

	// Value has been analyzed for the vertex stage.
	AnalyzedForStageVertex = 1 << 0,

	// Value has been analyzed for the pixel stage.
	AnalyzedForStagePixel = 1 << 1,

	// Value has been analyzed for the compute stage.
	AnalyzedForStageCompute = 1 << 2,

	// Mask that includes all the analyzed flag in all stages.
	AnalyzedInAllStagesMask = AnalyzedForStageVertex | AnalyzedForStagePixel | AnalyzedForStageCompute,
	
	// This value has entered pre-analysis.
	Analysis_PreAnalyzed = 1 << 3,
	
	// This value is intrinsically uniform, its result does not vary across shader invocations.
	// It is set by the emitter on leaf uniform values (e.g. Parameters) and on other supported instructions when
	// their operands are all uniform.
	Uniform = 1 << 4,

	// This value is evaluated on the CPU-side by the preshader. An exception is if TrivialTailSwizzle below is also set.
	Preshader = 1 << 5,

	// This preshader value is additionally consumed by at least one non-uniform value, i.e. it is an exit
	// value of the preshader subgraph. Its result gets a GPU-visible uniform buffer slot which the GPU
	// reads at the reference site.
	PreshaderOut = 1 << 6,
	
	// This preshader parameter uses the LWC representation for double values.
	PreshaderEncodeDoubleAsLWC = 1 << 7,

	// This value is a trivial tail swizzle, meaning a subscript or composite of elements from a single source vector
	// (and optionally any number of constant elements) at the root of a subexpression tree that can be expanded on the
	// GPU for "free".  Forces the code required to expand the value to be emitted to the GPU, even if also a Preshader.
	TrivialTailSwizzle = 1 << 8,

	// Analysis resolved precision -- if set, half precision, otherwise full precision.
	Analysis_Half = 1 << 9,

	// Analysis result: at least one of this value's operands resolved to half precision (EValueFlags::Analysis_Half).
	// Stamped by the analyzer's final precision walk (CountPrecisionUsage), so consumers can read it instead of
	// re-deriving it from the operand list.
	Analysis_HalfOperand = 1 << 10,

	// Analysis marker for an operation whose output range is intrinsically bounded (e.g. sin/cos return
	// [-1, 1], frac / fmod return a bounded fraction). Set when the operation absorbs a Time or world position
	// dependent input, meaning the result has a statically known range even though the input does not.  That
	// absorption is where Unbounded propagation stops, and usually triggers an automatic cast to half, with an
	// exception for fmod / modulo ops with a large or dynamic divisor that would lose too much precision as half.
	Analysis_BoundedOutput = 1 << 11,

	// This Uniform value depends on a comparison, logical op or select, which the legacy translator never evaluates as
	// uniform expressions.  Propagated alongside Uniform, so Compatibility rules mirroring legacy uniform behavior can
	// tell these values apart without walking the graph.
	NonLegacyUniform = 1 << 12,
};

ENUM_CLASS_FLAGS(EValueFlags);


// Enumeration of all different structs deriving from FValue. Used for dynamic casting.
enum EValueKind
{
	// Values

	VK_Invalid,
	VK_AnalysisError,
	VK_Constant,
	VK_Builtin,
	VK_MaterialParameterCollection,
	VK_ShadingModel,
	VK_PrimitiveUniform,
	VK_TextureUniform,
	VK_TextureCollectionUniform,
	VK_GetVertexInterpolator,
	VK_SubsurfaceColorDefault,

	// Instructions

	VK_InstructionBegin,

	VK_Nop,
	VK_SideEffect,
	VK_SetMaterialOutput,
	VK_Composite,
	VK_Operator,
	VK_Branch,
	VK_Subscript,
	VK_Scalar,
	VK_PrecisionCast,
	VK_ApplyAddressMode,
	VK_TextureRead,
	VK_TextureFromCollection,
	VK_TextureCollectionCount,
	VK_Extern,
	VK_SubstrateDefaultSlab,
	VK_SubstrateSlab,
	VK_SubstrateShadingModels,
	VK_SubstrateToon,
	VK_SubstrateHorizontalMixing,
	VK_SubstrateVerticalLayering,
	VK_SubstrateCoverageWeight,
	VK_SubstrateAdd,
	VK_SubstrateSelect,
	VK_SubstratePromoteToOperator,
	VK_SubstrateDefaultToonProfileId,
	VK_StageSwitch,
	VK_PartialDerivative,
	VK_SetVertexInterpolator,
	VK_Call,
	VK_CallParameterOutput,
	VK_PreshaderParameter,
	VK_LoopIterationValue,
	VK_LoopIterationIndex,
	VK_Loop,

	VK_InstructionEnd,
};

// Returns the string representation of given value kind.
const TCHAR* LexToString(EValueKind Kind);

// Bitmask describing which leaf components of a value are addressed (see FType::GetNumLeafComponents): a vector lane, a
// matrix entry, a tuple element or an aggregate attribute, those of nested aggregates and tuples included.
// Bit i corresponds to leaf component i. A value can have at most as many leaf components as fit in this mask.
using FComponentMask = uint64;

// Maximum number of leaf components a single value can have, dictated by FComponentMask's width.
inline constexpr int32 MaxLeafComponentsPerValue = 64;

// Component mask with every bit set, denoting "every leaf component of the value".
inline constexpr FComponentMask AllComponentsMask = ~FComponentMask(0);

// Returns the mask of the leaf components in [First, First + Num). Those the mask can't address are left out.
inline constexpr FComponentMask MakeComponentRangeMask(int32 First, int32 Num)
{
	if (First >= MaxLeafComponentsPerValue)
	{
		return 0;
	}
	return (Num >= MaxLeafComponentsPerValue ? AllComponentsMask : (FComponentMask(1) << Num) - 1) << First;
}

// Values

// Struct placed at the front of FValue, so it can be ignored for de-duplication purposes.
struct FValueAnalysisData
{
	// Precision related flags.
	EPrecisionFlags PrecisionFlags;

	// Graph properties this value declares for itself.
	EGraphProperties GraphProperties;

	// Index plus one of the state the module analyzer keeps for the leaf components of this value when it is an aggregate
	// or a tuple. Zero if it keeps none.
	uint16 Analysis_LeafComponentStateIndex;

	// Offset where this value will be written in the Preshader buffer plus one, with zero
	// indicating the value is not a Preshader.  During value analyze, before PreshaderFixup has
	// been called, stores a unique "register" index.  PreshaderFixup translates these registers
	// to offsets once locations in the output buffer have all been computed, taking into
	// account lifetimes and aliasing of the registers.
	int32 Analysis_PreshaderOffset;
};

// Base entity of all IR graph nodes.
//
// An IR module is a graph of values, connected by their "uses" relations. The graph of IR
// values is built by the `MaterialIRModuleBuilder` as the result of crawling through and
// analyizing the MaterialExpression graph contained in the translated Material. During
// this processing, IR values are emitted, and linked together. After the graph is
// constructed, it is itself analyzed: AnalyzeModule() will analyze it
// in each active* (i.e. truly used) value in the graph, making sure a value is analyzed only
// after its dependencies have been analyzed.
// A few notes:
// - FValues are automatically zero-initialized.
// - FValues are intended to be simple and inert data records. They cannot have non-trivia
//   ctor, dtor or copy operators.
// - The ModuleBuilder relies on this property to efficiently hashing values so that it
//   will reuse the same value instance instead of creating multiple instances of the
//   same computation (for a more efficient output shader).
// - All values have a MIR type.
// - Pure FValue instances normally do not have other dependencies (called "uses").
// - Other values with dependencies are Instructions representing calculations on those values.
struct FValue : FValueAnalysisData
{
	// The runtime type this value has.
	FType Type;

	// Used to discern the concrete C++ type of this value (e.g. Subscript)
	TEnumAsByte<EValueKind> Kind;

	// Set of fundamental flags true for this value.
	EValueFlags Flags;

	// Returns whether this value has been analyzed for specified stage.
	bool IsAnalyzed(EStage State) const;

	// Returns whether this value has been analyzed in any stage. Values are analyzed after their live uses, and never if dead.
	bool IsAnalyzedInAnyStage() const
	{
		return EnumHasAnyFlags(Flags, EValueFlags::AnalyzedInAllStagesMask);
	}

	// Returns whether specified flags are true for this value.
	bool HasFlags(EValueFlags InFlags) const;

	// Enables the specified flags without affecting others.
	void SetFlags(EValueFlags InFlags);

	// Disables the specified flags without affecting others.
	void ClearFlags(EValueFlags InFlags);

	// Returns the graph properties this value declares for itself.
	EGraphProperties GetGraphProperties() const;

	// Returns whether this value declares all the requested properties for itself.
	bool HasGraphProperties(EGraphProperties Properties) const;

	// Returns what this value and all of its dependencies declared in the given entry point.
	EGraphProperties GetAccumulatedGraphProperties(int32 EntryPointIndex) const;

	// Returns whether this value or any of its dependencies declares all the requested properties.
	bool HasAccumulatedGraphProperties(EGraphProperties Properties, int32 EntryPointIndex) const;

	// OR-merges the given properties into the set this value declares for itself. Used to declare properties that hold
	// regardless of which entry point reaches the value (e.g. "this extern reads the pixel normal").
	void SetGraphProperties(EGraphProperties Properties);

	// Returns the size in bytes of this value instance.
	uint32 GetSizeInBytes() const;

	// Gets the immutable array of all this value uses.
	// An use is another value referenced by this one (e.g. the operands of a binary expression).
	// Returns the immutable array of uses.
	TConstArrayView<FValue*> GetUses() const;

	// Gets the immutable array of this value uses filtered for a specific stage.
	// Returns the immutable array of uses.
	TConstArrayView<FValue*> GetUsesInStage(MIR::EStage Stage) const;

	// Returns the leaf components this value reads from its use with specified index (in GetUses or GetUsesInStage),
	// given the caller wants the ConsumerMask leaf components of this value.
	FComponentMask MapComponentsToUse(int32 UseIndex, FComponentMask ConsumerMask) const;

	// The other way around: returns the leaf components of this value that are the UseMask leaf components of its use
	// with specified index. Zero if this value isn't made of that use (e.g. the condition of a branch) or doesn't have
	// leaf components of its own to map them to.
	FComponentMask MapComponentsFromUse(int32 UseIndex, FComponentMask UseMask) const;

	// Returns true iff this value's use set, or the components it reads from its uses, depend on the live components it has.
	bool HasPerComponentUses() const;

	// Returns the mask of the leaf components live for this value, in the specified entry point.
	// Note that only instructions have per-entry-point dynamic component mask; values simply
	// return all-components mask.
	FComponentMask GetLiveComponents(int32 EntryPointIndex) const;

	// Returns whether the given component (a vector lane, a matrix entry, an aggregate attribute or a tuple element) is
	// live in the given entry point. A component holding an aggregate or a tuple is live when any of its leaf
	// components is.
	bool IsComponentLive(int32 ComponentIndex, int32 EntryPointIndex) const;

	// Returns whether any of the leaf components in [FirstLeafComponent, FirstLeafComponent + NumLeafComponents) is
	// live in the given entry point.
	bool IsAnyLeafComponentLive(int32 FirstLeafComponent, int32 NumLeafComponents, int32 EntryPointIndex) const;

	// Returns whether this value is of specified kind.
	bool IsA(EValueKind InKind) const { return Kind == InKind; }

	// Returns whether this is the invalid sentinel.
	bool IsInvalid() const { return Kind == VK_Invalid; }

	// If this is an FStageSwitch, returns its arm for Stage. Otherwise returns this.
	FValue* GetStageValue(MIR::EStage Stage);

	// Returns whether this value is a constant boolean with value true.
	bool IsTrue() const;

	// Returns whether this value is a constant boolean with value false.
	bool IsFalse() const;

	// Returns whether this value is boolean and all components are true.
	bool AreAllTrue() const;

	// Returns whether this value is boolean and all components are false.
	bool AreAllFalse() const;

	// Returns whether this value is arithmetic and all components are exactly zero.
	bool AreAllExactlyZero() const;

	// Returns whether this value is arithmetic and all components are approximately zero.
	bool AreAllNearlyZero() const;

	// Returns whether this value is arithmetic and all components are exactly one.
	bool AreAllExactlyOne() const;

	// Returns whether this value is arithmetic and all components are approximately one.
	bool AreAllNearlyOne() const;

	// Returns whether this value is a constant (or composite of constants) with every component >= 0.
	// Non-constant (dynamic) values return false, since non-negativity cannot be proven statically.
	bool AreAllNonNegative() const;

	// Returns whether this value is a constant (or composite of constants) with every component < 0.
	// Non-constant (dynamic) values return false, since negativity cannot be proven statically.
	bool AreAllNegative() const;

	//
	bool IsConstant() const;

	// Returns whether this value is an integer or float with integral value.
	bool IsIntegralConstant() const;

	// Returns whether this value is a composite with identical components.
	bool IsSplat() const;

	// Returns whether this value exactly equals Other.
	bool Equals(const FValue* Other) const;

	// Returns whether this value equals the given constant scalar.
	bool EqualsConstant(float Value) const;

	// Returns whether this value equals the given constant vector.
	bool EqualsConstant(FVector4f Value) const;

	// Returns this value after removing any enclosing side-effect wrappers.
	FValue* GetUnderlyingValue();
	const FValue* GetUnderlyingValue() const;

	// Returns the texture-like UObject backing this value if it exists. Returns null otherwise.
	UObject* GetTextureObject() const;

	// Returns the texture uniform from this value if it exists. Returns null otherwise.
	const struct FTextureUniform* GetTextureUniform() const;

	// Returns the uniform index if this value associated to this value if its a uniform (primitive, texture, etc). Returns INDEX_NONE otherwise.
	int32 GetUniformIndex() const;

	// Returns the referenced-texture index if this value is backed by a texture uniform. Returns INDEX_NONE otherwise.
	int32 GetTextureReferenceIndex() const;

	// Tries to cast this value to specified type T and returns the casted pointer, if possible (nullptr otherwise).
	template <typename T>
	T* As() { return IsA(T::TypeKind) ? static_cast<T*>(this) : nullptr; }

	// Tries to cast this value to specified type T and returns the casted pointer, if possible (nullptr otherwise).
	template <typename T>
	const T* As() const { return IsA(T::TypeKind) ? static_cast<const T*>(this) : nullptr; }

	// If this value is an FExtern whose definition type is TDefinition, returns a pointer to that definition. Returns nullptr otherwise.
	template <typename TDefinition>
	TDefinition* AsExternDefinition();

	// If this value is an FExtern whose definition type is TDefinition, returns a pointer to that definition. Returns nullptr otherwise.
	template <typename TDefinition>
	const TDefinition* AsExternDefinition() const;
};

// Tries to cast a value to a derived type.
// If specified value is not null, it tries to cast this value T and returns it. Otherwise, it returns null.
template <typename T>
T* As(FValue* Value)
{
	return Value && Value->IsA(T::TypeKind) ? static_cast<T*>(Value) : nullptr;
}

// Tries to cast a value to a derived type.
// If specified value is not null, it tries to cast this value T and returns it. Otherwise, it returns null.
template <typename T>
const T* As(const FValue* Value)
{
	return Value && Value->IsA(T::TypeKind) ? static_cast<const T*>(Value) : nullptr;
}

// If Value is non-null and is an FExtern whose definition type is TDefinition, returns a pointer to that definition. Returns nullptr otherwise.
template <typename TDefinition>
TDefinition* AsExternDefinition(FValue* Value)
{
	return Value ? Value->AsExternDefinition<TDefinition>() : nullptr;
}

// If Value is non-null and is an FExtern whose definition type is TDefinition, returns a pointer to that definition. Returns nullptr otherwise.
template <typename TDefinition>
const TDefinition* AsExternDefinition(const FValue* Value)
{
	return Value ? Value->AsExternDefinition<TDefinition>() : nullptr;
}

// Casts a value to an instruction.
// If specified value is not null, it tries to cast this value to an instruction and returns it. Otherwise, it returns null.
FInstruction* AsInstruction(FValue* Value);

// Casts a value to an instruction.
// If specified value is not null, it tries to cast this value to an instruction and returns it. Otherwise, it returns null.
const FInstruction* AsInstruction(const FValue* Value);

// Whether a consumer pushes its own resolved precision (EValueFlags::Analysis_Half) down onto its operands.
//
// Most values do: an operand with no precision of its own -- a constant, or something the emitter folded away before
// analysis -- is emitted at whatever precision its consumer resolved to.  Texture reads are the exception.  They define
// their result precision through the sample function they call rather than through their operands, and their float UV
// operands address a texture rather than feed math, and are full precision in every TextureSampleFunctions.ush
// overload regardless of what the read itself resolved to.
UE_API bool ConsumerImposesPrecisionOnOperands(const FValue* Consumer);

template <EValueKind TTypeKind>
struct TValue : FValue
{
	static constexpr EValueKind TypeKind = TTypeKind;
};

// The singleton value used when emission cannot produce a usable value.
// It has poison type so emitter APIs propagate it without attempting the operation.
struct FInvalid : TValue<VK_Invalid>
{
	UE_API static FInvalid* Get();
};

// A utility value whose sole purpose is to report a semantic error if and when it is analyzed.
// This value is used to mark an invalid path, for example, in combination with StageSwitch, to ensure
// that a value is only available in a subset of stages.
// Note: this error is reported only if this value is analyzed. If the builder determines that this value
// does not contribute to the final output, no error is reported (since the value will not be analyzed either).
struct FAnalysisError : TValue<VK_AnalysisError>
{
	// The expression originating the invalid operation.
	UMaterialExpression* Expression;

	// The expression subgraph originating the invalid operation.
	const FSubgraphContext* Subgraph;

	// The error message.
	FSimpleStringView Message;

	// Assigned when the error is created, before analysis determines whether it is live.
	uint32 ReportIndex;
};

// The integer type used inside MIR.
using TInteger = int64_t;

// The floating point type used inside MIR.
using TFloat = float;

// The double precision / LWC floating point type used inside MIR.
using TDouble = double;

// A constant value.
//
// A constant represents a translation-time known scalar primitive value. Operations on
// constant values can be folded by the builder, that is they can be evaluated statically
// while the builder constructs the IR graph of an input material.
struct FConstant : TValue<VK_Constant>
{
	union
	{
		bool  		Boolean;
		TInteger	Integer;
		TFloat 		Float;
		TDouble		Double;
	};

	// Returns the constant value of given type T. The type must be bool, integral or floating point.
	template <typename T>
	T Get() const
	{
		if constexpr (std::is_same_v<T, bool>)
		{
			return Boolean;
		}
		else if constexpr (std::is_integral_v<T>)
		{
			return Integer;
		}
		else if constexpr (std::is_floating_point_v<T>)
		{
			return Float;
		}
		else
		{
			check(false && "unexpected type T.");
		}
	}
};

// Enumeration of builtin values.
enum class EBuiltin
{
	TextureMipBias,				// A globally defined bias to the mip index used in texture sampling with automatic view mip bias
	TextureDerivativeMultiply,	// Used in texture sampling with automatic bip bias to correctly calculate texcoord screen differentials
};

// Returns the string representation of given builtin.
const TCHAR* LexToString(EBuiltin ID);

// It builtin is symbolic value known to the Material IR but provided externally.
// The actual numerical value is left to the backend, which can resolve it to a constant or any other uniform expression.
struct FBuiltin : TValue<VK_Builtin>
{
	EBuiltin Id;
};

// It represents a Material Parameter Collection object value.
struct FMaterialParameterCollection : TValue<VK_MaterialParameterCollection>
{
	UMaterialParameterCollection* Collection;

	// Index of this collection in the list of collections referenced by the material.
	// Note: This field is automatically set by the builder.
	int32 Analysis_CollectionIndex;
};

// An externally provided primitive uniform value, referenced by a given name.
struct FPrimitiveUniform : TValue<VK_PrimitiveUniform>
{
	// A uniquely identifying name.
	FScriptName Name; // Is FMinimalName ok too?

	// A *constant* value this uniform is initialized to if left unassigned at runtime.
	FValue* DefaultConstant;

	// Whether this parameter belongs to a layer, blend, or is global. Used to disambiguate
	// parameters with the same name that appear in different layers of a material layers stack.
	TEnumAsByte<EMaterialParameterAssociation> Association;

	// Layer or blend index this parameter belongs to. INDEX_NONE for global parameters.
	int32 LayerIndex;

	// Index of this uniform in the uniform expression set generated during analysis.
	int16 Analysis_UniformIndex;

	// Mask of which components of this uniform parameter are actually used.
	int32 Analysis_ComponentMask;

	// Number of components of this uniform parameter that are actually used.  Asserts if Analysis_ComponentMask hasn't been initialized.
	int32 Analysis_NumComponents() const;
};

// It represents a texture-like uniform value backed by a UObject.
struct FTextureUniform : TValue<VK_TextureUniform>
{
	// A uniquely identifying name.
	FScriptName Name; // Is FMinimalName ok too?

	// The texture-like UObject this uniform binds.
	UObject* Texture;

	// The sampler type associated to this texture object.
	EMaterialSamplerType SamplerType : 16;

	// Whether this parameter belongs to a layer, blend, or is global.
	TEnumAsByte<EMaterialParameterAssociation> Association;

	// Layer or blend index this parameter belongs to. INDEX_NONE for global parameters.
	int32 LayerIndex;

	// Index of this texture in the material's referenced-textures array. Written during analysis.
	int32 Analysis_TextureReferenceIndex;

	// Index of this uniform in the uniform expression set generated during analysis.
	int16 Analysis_UniformIndex;
};

// A UTextureCollection uniform value.
struct FTextureCollectionUniform : TValue<VK_TextureCollectionUniform>
{
	// The texture collection asset bound by this uniform.
	UTextureCollection* TextureCollection;

	// A uniquely identifying parameter name (NAME_None for non-parameter literal references).
	FScriptName ParameterName;

	// Whether this parameter belongs to a layer, blend, or is global.
	TEnumAsByte<EMaterialParameterAssociation> Association;

	// Layer or blend index this parameter belongs to. INDEX_NONE for global parameters.
	int32 LayerIndex;

	// Index of this uniform in UniformExpressionSet.UniformTextureCollectionParameters. Set during Analyze.
	int16 Analysis_UniformIndex;

	// Zero-based slot index used to specialize collection access. Set during Analyze.
	int16 Analysis_TypePrefixIndex;
};

// A value that identifies a specific shading model
struct FShadingModel : TValue<VK_ShadingModel>
{
	EMaterialShadingModel Id;
};

// Non-vertex-stage value that reads the value written by its paired vertex-stage instruction.
struct FGetVertexInterpolator : TValue<VK_GetVertexInterpolator>
{
	// Paired vertex-stage write.
	struct FSetVertexInterpolator* SetInstr;
};

// Value for a SubsurfaceColor attribute default which can only be resolved at lower time.
struct FSubsurfaceColorDefault : TValue<VK_SubsurfaceColorDefault>
{
};

/*------------------------------------ Instructions ------------------------------------*/

// Where instruction linking prefers to place the instructions a block uses.
enum class EBlockPlacement : uint8
{
	// As many instructions as possible are placed inside the block, e.g. in a branch arm, so that they are only evaluated
	// when the block runs.
	Inside,

	// As many instructions as possible are placed outside of the block, e.g. in a loop body, so that they are evaluated
	// once rather than each time the block runs.
	Outside,
};

// A block of instructions.
//
// A block is a sequence of instructions in order of execution. Blocks are organized in a
// tree-like structure, used to model blocks nested inside other blocks.
//
// Some values are scoped to a block: they are only available inside it, such as the iteration value of a loop body
// (see FInstruction::IsBlockScoped).
struct FBlock
{
	// This block's parent block, if any. If this is null, this is a *root block.
	FBlock* Parent;

	// The linked-list head of the instructions contained in this block.
	// Links are contained in the FInstruction::Next field.
	FInstruction* Instructions;

	// Depth of this block in the tree structure (root blocks have level zero).
	uint16 Level;

	// Where the instructions this block uses are preferably placed. Instructions depending on the values scoped to this block
	// are always placed inside of it.
	EBlockPlacement Placement : 8;

	// Bitmask of the values scoped to this block and the blocks it is nested in, as in FInstructionLinkage::ScopeMask. Set
	// during instruction linking.
	uint32 ScopeMask;

	// The number of times this block runs per invocation of its entry point, an iteration of a loop body counting once per
	// iteration of the loops around it. At most one above the maximum number of loop iterations. Set during instruction linking.
	uint32 NumRuns;

	// Finds and returns the common block between this and Other, if any. It returns null
	// if no common block was found.
	// Note: This has O(n) complexity, where n is the maximum depth of the tree structure.
	FBlock* FindCommonParentWith(MIR::FBlock* Other);
};

// The maximum number of block-scoped values (e.g. loops) in an entry point, one per bit of FInstructionLinkage::ScopeMask.
inline constexpr int32 MaxNumBlockScopedValues = 32;

//
struct FInstructionLinkage
{
	// The next instruction executing after this one.
	FInstruction* Next;

	// This instruction parent block.
	FBlock* Block;

	// How many users (i.e., dependencies) this instruction has.
	uint32 NumUsers;

	// Whether instruction linking has reached this instruction in this entry point.
	bool bLinkVisited;

	// Bitmask of the block-scoped values that weren't available to some user of this instruction when that user was analyzed
	// (e.g. the iteration value of a loop analyzed before or after it). This instruction coming to depend on one of them
	// later, as more of its components are analyzed, means it is used outside of the block of that value.
	uint32 UnavailableScopeMask;

	// Bitmask of the leaf components of this instruction that some downstream consumer requested in this entry point.
	// Populated by the component-aware analysis pass; consumed by code generation and instruction linking to skip
	// dead components. Bits beyond the instruction's actual leaf component count are unused.
	FComponentMask LiveComponentMask;

	// Bitmask of the leaf components of this instruction known to have a value or not in this entry point, and bitmask of
	// those of them that have none: the Optional attributes left unassigned. Resolved by the analysis pass from the uses
	// of this instruction, for the values an aggregate or a tuple flows through and the components read out of one.
	FComponentMask ResolvedComponentMask;
	FComponentMask UnsetComponentMask;

	// Graph properties accumulated for this instruction in this entry point.
	// Propagated upward as the analysis pass visits each consumer. Holds only what came from dependencies.
	// Not to be confused with FValueAnalysisData::GraphProperties, which is what the instruction declares for itself.
	EGraphProperties GraphProperties;

	// Bitmask of the block-scoped values this instruction depends on, one bit per block-scoped value in the entry point (see
	// FInstruction::IsBlockScoped and MaxNumBlockScopedValues). Propagated upward as the analysis pass visits each consumer,
	// then used by instruction linking to place instructions outside of the blocks preferring it (see EBlockPlacement) whose
	// scoped values they don't depend on.
	uint32 ScopeMask;
};

// Base struct of an instruction value.
//
// An instruction is a value in a well defined order of evaluation.
// Instructions have a parent block and are organized in a linked list: the Next field
// indicates the instruction that will execute immediately after this one.
// Since the material shader has multiple stages, the same instruction can belong to two
// different graphs of execution, which explains why all fields in this structure have
// a different possible value per stage.
//
// Note: All fields in this struct are not expected to be set by the user when emitting
//      an instruction, and are instead automatically populated by the builder.
struct FInstruction : FValue
{
	// Array of linkage information (how this instruction is connected inside the IR graph)
	// for each entry point registered in the module.
	TArrayView<FInstructionLinkage> Linkage;

	// Lazily allocates and zero-initializes all per-entry-point storage owned by this instruction.
	// Idempotent. Covers Linkage and any kind-specific per-entry-point arrays (e.g. Branch's TrueBlock/FalseBlock).
	void AllocatePerEntryPointStorage(int32 NumEntryPoints, FMemStackBase& Allocator);

	// Returns the block in which the dependency with specified index should execute.
	FBlock* GetTargetBlockForUse(int32 EntryPointIndex, int32 UseIndex);

	// Returns whether this instruction is block-scoped: a value only available inside the block it is scoped to, which is
	// the target block of the scoping use of it by its owner instruction (see IsScopingUse).
	bool IsBlockScoped() const;

	// Returns whether the use with specified index scopes the value it uses to its target block, making this instruction
	// the owner of that value. The owner defines the scoped value from its own components (e.g. a loop's iteration value
	// is the loop's value at the previous iteration), so the live components of the scoped value are live in the owner.
	bool IsScopingUse(int32 UseIndex) const;

	// Returns the number of leading uses that must be fully analyzed before the analysis pass visits the others.
	int32 GetNumPriorityUses() const;

	// Returns whether the blocks this instruction scopes values to may run a different number of times in neighboring
	// pixels (e.g. a loop with an exit condition), making screen-space derivatives inside them undefined.
	bool HasDivergentScopes() const;

	// Returns whether this instruction has no effect other than computing its value from its uses, so it can be evaluated
	// anywhere they are available (e.g. hoisted out of a loop). Externs are pure only if they say so, and calls to user
	// functions (e.g. custom HLSL) never are.
	bool IsPure() const;

	// Returns whether this instruction reads screen-space derivatives in the pixel stage, i.e. the values of neighboring pixels.
	bool UsesScreenSpaceDerivatives() const;

	// Returns the next instruction in specified entry point. 
	FInstruction* GetNext(int32 EntryPointIndex) const { return Linkage[EntryPointIndex].Next; }

	// Returns the number of user sin specified entry point.
	uint32 GetNumUsers(int32 EntryPointIndex) const { return Linkage[EntryPointIndex].NumUsers; }

	// Returns the block this instruction belongs to in specified entry point.
	const FBlock* GetBlock(int32 EntryPointIndex) const { return Linkage[EntryPointIndex].Block; }

	// Retrieves a user-specified name string if this instruction provides one.
	FStringView GetName() const;

	// Retrieves the priority if this instruction is used as a entry point output.
	int32 GetOutputPriority() const;
};

template <EValueKind TTypeKind, uint32 TNumStaticUses = 0>
struct TInstruction : FInstruction
{
	// The kind of this instruction.
	static constexpr EValueKind TypeKind = TTypeKind;

	// The number of values this instruction uses statically. Some instructions have a
	// dynamic number of uses, in which case NumStaticUses is 0.
	static constexpr uint32 NumStaticUses = TNumStaticUses;
};
// Analyzes its arguments without evaluating them. Primitive Nops produce their type's default
// value; poison-typed Nops retain the dependencies of a failed operation for analysis.
struct FNop : TInstruction<VK_Nop, 0>
{
	// Returns the analysis-only operands stored after this instruction.
	TConstArrayView<FValue*> GetArguments() const;

	int32 NumArguments;
};

// Forward a value while keeping a side effect instruction live in the block.
// The PassthroughValue field is emitted in place of this instruction. The SideEffectValue field is present to prevent DCE.
struct FSideEffect : TInstruction<VK_SideEffect, 2>
{
	// The value being forwarded.
	FValue* PassthroughValue;

	// A side effect dependency kept alive by this instruction.
	FValue* SideEffectValue;
};

// An aggregate of other values.
//
// A dimensional is a fixed array of other values. This value is used to model vectors and matrices, as well as values
// of aggregate and tuple types, which hold one component per attribute or element.
struct FComposite : TInstruction<VK_Composite, 0>
{
	// Returns the constant array of component values.
	TConstArrayView<FValue*> GetComponents() const;

	// Returns the mutable array of component values.
	TArrayView<FValue*> GetMutableComponents();

	// Returns whether all components are constant (i.e., they're instances of FConstant).
	bool AreComponentsConstant() const;

	// Returns whether all components are identical (point to the same underlying value).
	bool AreComponentsIdentical() const;
};

template <int TSize>
struct TComposite : FComposite
{
	FValue* Components[TSize];
};

// Whether a material output should be computed per-vertex or per-pixel.
enum class EMaterialOutputFrequency
{
	PerVertex,
	PerPixel,
};

// Instruction that sets material attribute (i.e., "BaseColor") to its value.
struct FSetMaterialOutput : TInstruction<VK_SetMaterialOutput, 1>
{
	// The material attribute to set.
	EMaterialProperty Property : 16;
	
	// Whether this output is evaluated per-vertex or per-pixel.
	EMaterialOutputFrequency Frequency : 16;

	// The name of this material output (e.g. "BaseColor")
	FSimpleStringView Name;

	// The value this material attribute should be set to.
	FValue* Arg;

	// Values in a module EntryPoint are sorted by this priority index (lowest to highest).
	// This value is used to give an order of evaluation of SetMaterialOutput instructions in an entry point.
	int Priority;
};

// Provides an implementation of a user-specified Extern definition.  
struct FExternImpl
{
	// The byte size of the whole Extern value.
	uint32 ByteSize;

	// Stable per-definition-type token for safe downcasting (see AsExternDefinition).
	uintptr_t DefinitionTypeTag;

	// Returns a const pointer to the TDefinition subobject, performing the layout-correct downcast.
	const void* (*GetDefinition)(const FExtern* Extern);

	// Pointers to the trampoline functions to the user definition methods.
	// Note: it implements the CExternDefinition plus all optional functions
	TConstArrayView<FValue*> (*GetArguments)(const FExtern* Extern);
	void (*SetArgument)(FExtern* Extern, int32 Index, FValue* Value);
	MIR::FExternInfo (*GetInfo)(const FExtern* Extern);
	void (*PreAnalyze)(FExtern* Extern, FExternPreAnalysisContext& Context);
	void (*Analyze)(FExtern* Extern, FExternAnalysisContext& Context);
	void (*AnalyzeInStage)(FExtern* Extern, FExternAnalysisContext& Context, EStage Stage);
	void (*ToHLSL)(const FExtern* Extern, FExternPrinterHLSL& Printer);
	void (*EmitDebugInfo)(const FExtern* Extern, FString& Out);
};

// An Extern represents a user-defined, backend-facing operation in the Material IR.
// It is a generic instruction whose behavior is fully described by a user provided
// struct that implements the CExternDefinition concept, which provides methods for argument access,
// type/info description, analysis, stage-specific analysis, HLSL emission, and optional debug output.
// The Extern instruction provides the extensibility point for users to model material-specific functionality
// not directly natively provided by MIR.
// See `MIR::CExternDefinition` for more information.
struct FExtern : TInstruction<VK_Extern, 0>
{
	// Pointer to the implementation table.
	const FExternImpl* Impl;

	// Returns the number of argument values which correspond to this instruction's uses.
	TConstArrayView<FValue*> GetArguments() const { return Impl->GetArguments(this); }

	// See `MIR::CExternDefinition`
	FExternInfo GetInfo() const { return Impl->GetInfo(this); }

	// See `MIR::CExternDefinition`
	void PreAnalyze(FExternPreAnalysisContext& Context)
	{
		Impl->PreAnalyze(this, Context);
	}

	// See `MIR::CExternDefinition`
	void Analyze(FExternAnalysisContext& Context) { Impl->Analyze(this, Context); }

	// See `MIR::CExternDefinition`
	void AnalyzeInStage(FExternAnalysisContext& Context, EStage Stage) { Impl->AnalyzeInStage(this, Context, Stage); }
	
	// See `MIR::CExternDefinition`
	void ToHLSL(FExternPrinterHLSL& Printer) const { Impl->ToHLSL(this, Printer); }

	// See `MIR::CExternDefinition`
	void EmitDebugInfo(FString& Out) const { Impl->EmitDebugInfo(this, Out); }
};

template <typename TDefinition>
TDefinition* FValue::AsExternDefinition()
{
	return const_cast<TDefinition*>(MIR::AsExternDefinition<TDefinition>(static_cast<const FValue*>(this)));
}

template <typename TDefinition>
const TDefinition* FValue::AsExternDefinition() const
{
	const FExtern* Extern = As<FExtern>();
	return Extern && Extern->Impl->DefinitionTypeTag == GetTypeToken<TDefinition>()
		? static_cast<const TDefinition*>(Extern->Impl->GetDefinition(Extern))
		: nullptr;
}

// Operator enumeration.
//
// Note: If you modify this enum, update the implementations of the helper functions below.
enum EOperator
{
	O_Invalid,

	// Unary
	UO_FirstUnaryOperator,

	// Unary operators
	UO_BitwiseNot = UO_FirstUnaryOperator, // ~(x)
	UO_Negate, // Arithmetic negation: negate(5) -> -5
	UO_Not, // Logical negation: not(true) -> false

	// Unary intrinsics
	UO_Abs,
	UO_ACos,
	UO_ACosFast,
	UO_ACosh,
	UO_ASin,
	UO_ASinFast,
	UO_ASinh,
	UO_ATan,
	UO_ATanFast,
	UO_ATanh,
	UO_Ceil,
	UO_Cos,
	UO_Cosh,
	UO_Exponential,
	UO_Exponential2,
	UO_Floor,
	UO_Frac,
	UO_IsFinite,
	UO_IsInf,
	UO_IsNan,
	UO_Length,
	UO_Logarithm,
	UO_Logarithm10,
	UO_Logarithm2,
	UO_LWCTile,
	UO_Normalize,
	UO_Reciprocal,
	UO_Round,
	UO_Rsqrt,
	UO_Saturate,
	UO_Sign,
	UO_Sin,
	UO_Sinh,
	UO_Sqrt,
	UO_Tan,
	UO_Tanh,
	UO_Transpose,
	UO_Truncate,
	
	BO_FirstBinaryOperator,

	// Binary comparisons
	BO_Equals = BO_FirstBinaryOperator,
	BO_GreaterThan,
	BO_GreaterThanOrEquals,
	BO_LessThan,
	BO_LessThanOrEquals,
	BO_NotEquals,

	// Binary logical
	BO_And,
	BO_Or,

	// Binary arithmetic
	BO_Add,
	BO_Subtract,
	BO_Multiply,
	BO_MatrixMultiply,
	BO_DivideFast,			// Converted to Divide or Multiply by Reciprocal in TrySimplifyOperator, depending on arguments.
	BO_Divide,
	BO_Modulo,
	BO_BitwiseAnd,
	BO_BitwiseOr,
	BO_BitwiseXor,
	BO_BitShiftLeft,
	BO_BitShiftRight,
	
	// Binary intrinsics
	BO_ATan2,
	BO_ATan2Fast,
	BO_Cross,
	BO_Distance,
	BO_Dot,
	BO_Fmod,
	BO_Max,
	BO_Min,
	BO_Pow,
	BO_Step,

	TO_FirstTernaryOperator,

	// Ternary intrinsics
	TO_Clamp = TO_FirstTernaryOperator,
	TO_Lerp,
	TO_Select,
	TO_Smoothstep,

	OperatorCount,
};

// Whether the given operator identifies a unary operator.
bool IsUnaryOperator(EOperator Op);

// Whether the given operator identifies a binary operator.
bool IsBinaryOperator(EOperator Op);

// Whether the given operator identifies a ternary operator.
bool IsTernaryOperator(EOperator Op);

// Returns the arity of the operator (the number of arguments it take, 1, 2 or 3).
int GetOperatorArity(EOperator Op);

// Returns the string representation of the given operator.
const TCHAR* LexToString(EOperator Op);

// Translates the given MIR operator to a Preshader2 opcode.
// Returns EPreshader2Opcode::Invalid if no corresponding opcode.
EPreshader2Opcode ToPreshader2Opcode(EOperator Op);

// A mathematical operator instruction.
//
// This instruction identifies a built-in operation on one, two or three argument values.
struct FOperator : TInstruction<VK_Operator, 3>
{
	// The first argument of the operation. This value is never null.
	FValue* AArg;

	// The second argument of the operation. This value is null for unary operators.
	FValue* BArg;

	// The third argument of the operation. This value is null for unary and binary operators.
	FValue* CArg;

	// It identifies which supported operation to carry.
	EOperator Op;
};

// A branch instruction.
//
// This instruction evaluates to one or another argument based on whether a third boolean
// condition argument is true or false. The builder will automatically place as many
// instructions as possible in the true/false inner blocks whilst respecting dependency
// requirements. This is done in an effort to avoid the unnecessary computation of the
// input value that was not selected by the condition.
struct FBranch : TInstruction<VK_Branch, 3>
{
	// The boolean condition argument used to forward the "true" or "false" argument.
	FValue* ConditionArg;

	// Value this branch evaluates to when the condition is true.
	FValue* TrueArg;

	// Value this branch evaluates to when the condition is false.
	FValue* FalseArg;

	// The inner block (in each module entry point) the subgraph evaluating `TrueArg` should be placed in.
	TArrayView<FBlock> TrueBlock;

	// The inner block (in each module entry point) the subgraph evaluating `FalseArg` should be placed in.
	TArrayView<FBlock> FalseBlock;
};

// A subscript instruction.
//
// This instruction is used to pull the inner value making a compound one. For example,
// it is used to extract an individual component of a vector value.
struct FSubscript : TInstruction<VK_Subscript, 1>
{
	// The argument to subscript.
	FValue* Arg;

	// The subscript index, i.e. the index of the component to extract.
	int32 Index;
};

// A scalar construction instruction.
//
// This instruction constructs a scalar from another (of possibly a different scalar kind).
struct FScalar : TInstruction<VK_Scalar, 1>
{
	// The initializing argument value.
	FValue* Arg;
};

// A precision-only passthrough wrapper.
//
// Emitted by FEmitter::Output when expression-level precision markup (Half/Full) needs to be applied to a folded
// operator result, without affecting the underlying FValue, which may be shared with other uses.  MarkupFlags holds
// a deduplication visible copy of the precision markup, as precision flags of FValue are otherwise ignored for
// deduplication purposes by design.  Generates a local-variable assignment of Arg in the shader.
struct FPrecisionCast : TInstruction<VK_PrecisionCast, 1>
{
	// The wrapped value (same type as this instruction).
	FValue* Arg;

	// Deduplication visible copy of the precision markup applied to this wrapper.
	EPrecisionFlags MarkupFlags;
};

// An LWC texture coordinate demotion that preserves tile-relative position.
//
// A texture coordinate derived from absolute world position is an LWC value. A plain demotion to float discards
// the world space magnitude, which can leave the sample reading the wrong texels. This instruction applies the
// sampler's address mode per component while demoting, so the fractional position within the tile survives and
// the texture unit performs the final coordinate wrapping.
struct FApplyAddressMode : TInstruction<VK_ApplyAddressMode, 1>
{
	// The LWC (double) coordinate to demote. Its component count determines this instruction's type, and is always
	// two or three: WSApplyAddressMode has no four component overload, so the emitter demotes a four component cube
	// array coordinate directly instead of routing it here. Only three address modes are therefore ever needed.
	FValue* Arg;

	// The address mode applied to each component. Components beyond the coordinate's width are normalized to
	// TA_Wrap by the emitter, as a populated unused component would split two otherwise identical instructions.
	TextureAddress AddressX : 8;
	TextureAddress AddressY : 8;
	TextureAddress AddressZ : 8;
};

// What texture gather mode to use in a texture read instruction (none indicates a sample).
enum class ETextureReadMode
{
	// Gather the four red components in a 2x2 pixel block.
	GatherRed,

	// Gather the four green components in a 2x2 pixel block.
	GatherGreen,

	// Gather the four blue components in a 2x2 pixel block.
	GatherBlue,

	// Gather the four alpha components in a 2x2 pixel block.
	GatherAlpha,

	// Texture gather with automatically calculated mip level
	MipAuto,

	// Texture gather with user specified mip level
	MipLevel,

	// Texture gather with automatically calculated mip level plus user specified bias
	MipBias,

	// Texture gather using automatically caluclated mip level based on user provided partial derivatives
	Derivatives,
};

// Returns the string representation of given mode.
const TCHAR* LexToString(ETextureReadMode Mode);

// This instruction performs texture read operaation (sample or gather).
struct FTextureRead : TInstruction<VK_TextureRead, 5>
{
	// The texture to sample.
	FValue* TextureUniform;

	// The texture coordinate at which to sample.
	FValue* TexCoord;

	// Optional. The mip index to sample, if any provided.
	FValue* MipValue;

	// Optional. The analytical partial derivative of the coordinates along the X axis.
	FValue* TexCoordDdx;

	// Optional. The analytical partial derivative of the coordinates along the Y axis.
	FValue* TexCoordDdy;

	// The mip value mode to use for sampling.
	ETextureReadMode Mode : 8;

	// The sampler source mode to use for sampling.
	ESamplerSourceMode SamplerSourceMode : 8;

	// The sampler type to use for sampling.
	EMaterialSamplerType SamplerType : 8;

	// Whether this read requested the automatic view mip bias. For shared sampler source modes this
	// selects between the view's mip-biased samplers and the material's unbiased group samplers.
	uint32 bAutomaticViewMipBias : 1;

};

// Resolves a member texture from a UTextureCollection at runtime. The instruction's Type encodes
// the result texture kind (Texture2D, TextureCube, ...). Lowers to TextureFromCollection_<Type>(col, idx).
struct FTextureFromCollection : TInstruction<VK_TextureFromCollection, 2>
{
	// The FTextureCollectionUniform value being indexed into.
	FValue* Collection;

	// Runtime index (int scalar). Bounds are not validated; relies on the shader's runtime check.
	FValue* Index;
};

// Returns the number of entries in a UTextureCollection at runtime, as an int scalar.
struct FTextureCollectionCount : TInstruction<VK_TextureCollectionCount, 1>
{
	// The FTextureCollectionUniform value being queried.
	FValue* Collection;
};

// Utility value for selecting a different value based on the execution stage.
struct FStageSwitch : TInstruction<VK_StageSwitch, 1>
{
	// The argument for to be bypassed in each stage.
	FValue* Args[NumStages];

	// Use the specified value argument in the pixel stage, and another specified
	// argument for other stages.
	void SetArgs(FValue* PixelStageArg, FValue* OtherStagesArg);
};

// This instruction represents the screen-space partial derivative of a given value along an axis.
struct FPartialDerivative : TInstruction<VK_PartialDerivative, 1>
{
	// The value argument being differentiated.
	// If bHardwareDerivative is true, this can be any (valid) value that supports calculating the partial derivatives
	// by means of 2x2 quad differentiation.
	// If bHardwareDerivative is false, this argument value kind supports generating the differential somehow. For example
	// Arg may be an Extern or GetVertexInterpolator instruction.
	FValue* Arg;

	// The direction of partial derivative.
	EDerivativeAxis Axis : 1;
	
	// Whether this should use hardware differential calculation.
	bool bHardwareDerivative : 1;
};

// Instruction executed in the vertex stage that sets the value of some interpolated data, available
// in the pixel and compute stages via its matching Get- value.
struct FSetVertexInterpolator : TInstruction<VK_SetVertexInterpolator, 1>
{
	struct FComponentAllocation
	{
		uint8 PageIndex;
		uint8 SlotIndex;
	};

	static constexpr int32 MaxNumComponents = 4;

	// The value being set to the interpolator.
	FValue* Arg;

	// The vertex stage entry point this instruction is added to as an output when its paired FGetVertexInterpolator is used.
	int32 EntryPointIndex;

	// Backend-neutral allocation computed during analysis for each value component.
	FComponentAllocation Analysis_ComponentAllocations[MaxNumComponents];
};

// Kind of user-specified function.
enum class FFunctionKind : uint8
{
	HLSL,
};

// Describes a function parameter.
struct FFunctionParameter
{
	// The parameter name (used as identifier).
	FName Name;
	
	// The parameter type.
	FType Type;

	bool operator==(const FFunctionParameter&) const = default;

	friend uint32 GetTypeHash(const FFunctionParameter& F);
};

// Maximum number of parameters a user function can have.
constexpr uint32 MaxNumFunctionParameters = 68;

// Defines a user-specified function.
struct FFunction
{
	// The kind of function this is.
	FFunctionKind Kind;

	// Mask of stages this function is called in.
	EStageMask Analysis_CallStageMask;

	// This function's name (could be used as identifier).
	FStringView Name;

	// The function return value type
	FType ReturnType;

	// Number of input-only parameters.
	uint16 NumInputOnlyParams;

	// Number of input-output parameters.
	uint16 NumInputAndOutputParams;

	// Total number of parameters (input-only + input-output + output-only)
	uint16 NumParameters;

	// A module-unique id assigned to this function to disambiguate it with other functions with identical name.
	uint16 UniqueId;

	// The parameters this function has (in order: input-only, then input-output, finally output-only).
	FFunctionParameter Parameters[MaxNumFunctionParameters];

	// Returns the number of output parameters (input-output + output-only).
	uint32 GetNumOutputParameters() const { return NumParameters - NumInputOnlyParams; }

	// Returns the input-output/output-only parameter with given index.
	const FFunctionParameter& GetOutputParameter(uint32 Index) const { return Parameters[Index + NumInputOnlyParams]; }

	// Returns whether parameter with specified index is input.
	bool IsInputParameter(uint32 Index) const { return Index < NumInputAndOutputParams; }
	
	// Returns whether parameter with specified index is output.
	bool IsOutputParameter(uint32 Index) const { return Index >= NumInputOnlyParams; }

	// Whether this function equals specified (they have the same data).
	bool Equals(const FFunction* Other) const;

	friend uint32 GetTypeHash(const FFunction& F);
};

// Describes an HLSL preprocessor define, .e.g "#define MyDefine 123"
struct FFunctionHLSLDefine
{
	// The define name.
	FStringView Name;
	
	// The define value.
	FStringView Value;

	bool operator==(const FFunctionHLSLDefine& Other) const = default;

	friend uint32 GetTypeHash(const FFunctionHLSLDefine& D)
	{
		return HashCombine(GetTypeHash(D.Name), GetTypeHash(D.Value));
	}
};

// A user-function defined with user-provided HLSL code.
struct FFunctionHLSL : FFunction
{
	// The HLSL code of the body of this function.
	FStringView Code;

	// HLSL pasted as-is before this function (after includes). Intended for helper functions.
	FStringView Preamble;

	// Array of #defines to declare in the material shader.
	TConstArrayView<FFunctionHLSLDefine> Defines;

	// Array of include directives to declare in the material shader.
	TConstArrayView<FStringView> Includes;

	// Whether this function equals specified (they have the same data).
	bool Equals(const FFunctionHLSL* Other) const;

	friend uint32 GetTypeHash(const FFunctionHLSL& F);
};

// A call instruction to a user-function.
struct FCall : TInstruction<VK_Call, 0>
{
	// The user-function to call.
	FFunction* Function;

	// The arguments to pass to the function parameters.
	FValue* Arguments[MaxNumFunctionParameters];
	
	// The number of arguments.
	int NumArguments;
};

// Instruction that evaluates some user-function call output parameter result.
struct FCallParameterOutput : TInstruction<VK_CallParameterOutput, 1>
{
	// The function call.
	FValue* Call;
	
	// The index of the output parameter to fetch the value from.
	int32 	Index;
};

// @massimo.tristano review this value for better integration and support of preshaders within new translator
struct FPreshaderParameterPayload
{
	// Opcode-specific texture operation data.
	int32 TextureOpData;
};
static_assert(std::has_unique_object_representations_v<FPreshaderParameterPayload>);

struct FPreshaderParameter : TInstruction<VK_PreshaderParameter, 1>
{
	// Argument that points to the source parameter this dynamic parameter depends on.
	FValue* SourceParameter;

	// Specifies the opcode that needs to be encoded for this parameter. For now, only a small subset of opcodes are supported for material preshader parameters.
	EPreshader2Opcode Opcode;

	// Index into UMaterialInterface::GetReferencedTextures() pointing to the source parameter's texture.
	// MIR_TODO remove this dependency.
	int32 TextureIndex;

	// Payload data that depends on the opcode.
	FPreshaderParameterPayload Payload;
};

// The iteration value of a loop: the value at the beginning of the current iteration. It is the InitArg of its FLoop on
// the first iteration, then the NextArg computed by the previous iteration.
// It is scoped to the body block of its loop: the loop body is made of the values depending on it, which must only
// flow out of the loop through its FLoop.
//
// Note: Iteration values are never deduplicated, as each identifies a distinct loop.
struct FLoopIterationValue : TInstruction<VK_LoopIterationValue, 0>
{
};

// The index of the current iteration of a loop, in [0, Count).
struct FLoopIterationIndex : TInstruction<VK_LoopIterationIndex, 1>
{
	// The iteration value of the loop this is the index of, identifying the loop.
	FValue* IterationValueArg;
};

// A loop with fold semantics: it runs CountArg iterations (or fewer, if it has an exit condition), each computing
// the value of the next iteration from the current one, and evaluates to the iteration value after the last
// iteration (or to the initial value, if the loop runs no iterations).
struct FLoop : TInstruction<VK_Loop, 5>
{
	// The iteration value of the first iteration.
	FValue* InitArg;

	// The number of iterations, a constant integer scalar.
	FValue* CountArg;

	// The iteration value of this loop, scoped to its body block.
	FValue* IterationValueArg;

	// The value of the next iteration, computed by the body of the loop.
	FValue* NextArg;

	// Optional boolean scalar computed by the body of the loop. When false, the loop stops after the current iteration.
	FValue* ConditionArg;

	// The inner block (in each module entry point) the loop body is placed in, preferring instructions outside of it.
	TArrayView<FBlock> BodyBlock;
};



//------------------------------------------------------------------------
//                        SUBSTRATE INSTRUCTIONS
//------------------------------------------------------------------------

// Material IR representation of the FSubstrateData shader parameter to transition legacy materials into Substrate.
struct FSubstrateDefaultSlab : TInstruction<VK_SubstrateDefaultSlab, 0>
{
	FValue* Dummy;
};

struct FSubstrateSlab : TInstruction<VK_SubstrateSlab, 27> 
{
	FValue* Normal;
	FValue* DiffuseAlbedo;
	FValue* F0;
	FValue* F90;
	FValue* Roughness;
	FValue* Anisotropy;
	FValue* SSSProfileId;
	FValue* SSSMFP;
	FValue* SSSMFPScale;
	FValue* SSSPhaseAniso;
	FValue* SSSType;
	FValue* EmissiveColor;
	FValue* SecondRoughness;
	FValue* SecondRoughnessWeight;
	FValue* SecondRoughnessAsSimpleClearCoat;
	FValue* ClearCoatUseSecondNormal;
	FValue* ClearCoatBottomNormal;
	FValue* FuzzAmount;
	FValue* FuzzColor;
	FValue* FuzzRoughness;
	FValue* GlintValue;
	FValue* GlintUV;
	FValue* SpecularProfileId;
	FValue* Thickness;
	FValue* IsThin;
	FValue* IsAtBottom;
	FValue* LocalBasisIndex;

	bool bFullySimplifiedInstruction;
};

struct FSubstrateShadingModels : TInstruction<VK_SubstrateShadingModels, 24>
{
	FValue* BaseColor;
	FValue* Specular;
	FValue* Metallic;
	FValue* Roughness;
	FValue* Anisotropy;
	FValue* SubSurfaceColor;
	FValue* SubSurfaceProfileId;
	FValue* ClearCoat;
	FValue* ClearCoatRoughness;
	FValue* EmissiveColor;
	FValue* Opacity;
	FValue* ThinTranslucentTransmittanceColor;
	FValue* ThinTranslucentSurfaceCoverage;
	FValue* WaterScatteringCoefficients;
	FValue* WaterAbsorptionCoefficients;
	FValue* WaterPhaseG;
	FValue* ColorScaleBehindWater;
	FValue* ShadingModel;
	FValue* Normal;
	FValue* Tangent;
	FValue* ClearCoatNormal;
	FValue* CustomTangent;
	FValue* BasisIndexMacro;
	FValue* ClearCoat_BasisIndexMacro;

	bool bHasDynamicShadingModels;
	bool bFullySimplifiedInstruction;
};

struct FSubstrateToon : TInstruction<VK_SubstrateToon, 11> 
{
	FValue* Normal;
	FValue* ToonProfileId;
	FValue* BaseColor;
	FValue* Metallic;
	FValue* Specular;
	FValue* Roughness;
	FValue* EmissiveColor;
	FValue* PatternUVs;
	FValue* Anisotropy;
	FValue* IsAtBottom;
	FValue* LocalBasisIndex;

	bool bFullySimplifiedInstruction;
};

struct FSubstrateHorizontalMixing : TInstruction<VK_SubstrateHorizontalMixing, 9>
{
	FValue* Background;
	FValue* Foreground;
	FValue* Mix;

	// ParameterBlending = 0
	FValue* OperatorIndex;
	FValue* MaxDistanceFromLeaves;

	// ParameterBlending = 1
	FValue* NormalMix;
	FValue* SharedLocalBasisIndexMacro;
	FValue* BackgroundNoV;
	FValue* ForegroundNoV;

	// Settings
	bool bParameterBlendingEnabled;
	bool bFullySimplifiedInstruction;
};

struct FSubstrateVerticalLayering : TInstruction<VK_SubstrateVerticalLayering, 7>
{
	FValue* Top;
	FValue* Base;

	// ParameterBlending = 0
	FValue* OperatorIndex;
	FValue* MaxDistanceFromLeaves;

	// ParameterBlending = 1
	FValue* SharedLocalBasisIndexMacro;
	FValue* TopNoV;
	FValue* BaseNoV;

	// Settings
	bool bParameterBlendingEnabled;
	bool bFullySimplifiedInstruction;
};

struct FSubstrateCoverageWeight : TInstruction<VK_SubstrateCoverageWeight, 4>
{
	FValue* A;
	FValue* Weight;

	// ParameterBlending = 0
	FValue* OperatorIndex;
	FValue* MaxDistanceFromLeaves;

	// Settings
	bool bParameterBlendingEnabled;
	bool bFullySimplifiedInstruction;
};

struct FSubstrateAdd : TInstruction<VK_SubstrateAdd, 8>
{
	FValue* A;
	FValue* B;

	// ParameterBlending = 0
	FValue* OperatorIndex;
	FValue* MaxDistanceFromLeaves;

	// ParameterBlending = 1
	FValue* NormalMix;
	FValue* SharedLocalBasisIndexMacro;
	FValue* ANoV;
	FValue* BNoV;

	// Settings
	bool bParameterBlendingEnabled;
	bool bFullySimplifiedInstruction;
};

struct FSubstrateSelect : TInstruction<VK_SubstrateSelect, 6>
{
	FValue* A;
	FValue* B;
	FValue* SelectValue;

	// ParameterBlending = 0
	FValue* OperatorIndex;
	FValue* MaxDistanceFromLeaves;

	// ParameterBlending = 1
	FValue* SharedLocalBasisIndexMacro;

	// Settings
	bool bParameterBlendingEnabled;
	bool bFullySimplifiedInstruction;
};

struct FSubstratePromoteToOperator : TInstruction<VK_SubstratePromoteToOperator, 5>
{
	FValue* SubstrateDataInput;
	FValue* OperatorIndex;
	FValue* BSDFIndex;
	FValue* LayerDepth;
	FValue* bIsBottom;

	// Settings
	bool bFullySimplifiedInstruction;
};

// Represent the default Toon profile index of type MCT_ToonPRofile mapping to a float uniform parameter.
struct FSubstrateDefaultToonProfileId : TInstruction<VK_SubstrateDefaultToonProfileId, 0>
{
	FValue* DefaultToonProfileId;
};


} // namespace MIR

#endif // WITH_EDITOR

#undef UE_API
