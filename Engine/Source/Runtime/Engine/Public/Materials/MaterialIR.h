// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Materials/MaterialIRCommon.h"
#include "MaterialTypes.h"

#if WITH_EDITOR

struct FMaterialExternalCodeDeclaration;

namespace MIR {

// Identifies the block of execution in which an instruction runs.
// Note: if you introduce a new stage, make sure you update EValueFlags accordingly.
enum EStage
{
	Stage_Vertex,
	Stage_Fragment,
	NumStages
};

// Returns the stage in which specified material property shall be evaluated.
EStage GetMaterialOutputStage(EMaterialProperty Property);

// A collection of bit flags for a specific Value instance.
enum class EValueFlags : uint8
{
	None = 0,

	// Value has been analyzed for the vertex stage.
	AnalyzedForStageVertex = 1 << 0,

	// Value has been analyzed for the fragment stage.
	AnalyzedForStageFragment = 1 << 1,

	// Mask that includes all "analyzed in stage" flags.
	AnalyzedInAnyStageMask = AnalyzedForStageVertex | AnalyzedForStageFragment,

	// Whether to skip substution of abstract tokens like "<PREV>". Only true for custom nodes.
	SubstituteTagsInInlineHLSL = 1 << 2,
};

ENUM_CLASS_FLAGS(EValueFlags);

static_assert(uint32(1 << NumStages) - 1 == uint32(EValueFlags::AnalyzedInAnyStageMask), "Discrepancy between the number of stages in NumStages and the flags in EValueFlags.");

// A collection of graph properties used by a value. If a graph property is true, it means
// that either the value itself makes has of that property, or one of its dependencies
// (direct or indirect) has it. This entails these flags are automatically propagated to
// all dependant values (values that depend on a given one).
// As an example, if "ReadsPixelNormal" is true on a specific value it means that either
// that value itself or some other upstream value that value is dependent on reads
// the pixel normal.
enum class EGraphProperties : uint8
{
	None = 0,

	// Some value reads the pixel normal.
	ReadsPixelNormal = 1 << 0,
};

ENUM_CLASS_FLAGS(EGraphProperties);

// Enumeration of all different structs deriving from FValue. Used for dynamic casting.
enum EValueKind
{
	/* Values */

	VK_Poison,
	VK_Constant,
	VK_ExternalInput,
	VK_TextureObject,
	VK_UniformParameter,

	/* Instructions */

	VK_InstructionBegin,

	VK_Dimensional,
	VK_SetMaterialOutput,
	VK_Operator,
	VK_Branch,
	VK_Subscript,
	VK_Cast,
	VK_TextureSample,
	VK_InlineHLSL,

	VK_InstructionEnd,
};

const TCHAR* ValueKindToString(EValueKind Kind);

/* Values */

// Base entity of all IR graph nodes.
// An IR module is a graph of values, connected by their "uses" relations. The graph of IR
// values is built by the `MaterialIRModuleBuilder` as the result of crawling through and 
// analyizing the MaterialExpression graph contained in the translated Material. During 
// this processing, IR values are emitted, and linked together. After the graph is 
// constructed, it is itself analyzed: the builder will call `FMaterialIRValueAnalyzer::Analyze()`
// in each active* (i.e. truly used) value in the graph, making sure a value is analyzed only 
// after its dependencies have been analyzed.
// A few notes:
//  - FValues are automatically zero-initialized.
//  - FValues are intended to be simple and inert data records. They cannot have non-trivia
//    ctor, dtor or copy operators.
//  - The ModuleBuilder relies on this property to efficiently hashing values so that it
//    will reuse the same value instance instead of creating multiple instances of the
//    same computation (for a more efficient output shader).
//  - All values have a MIR type.
//  - Pure FValue instances are values that do not have other dependencies (called "uses").
//  - If a value has some other value as dependency, it means that it is the result of a
//    calculation on those values. Values that have dependencies are Instructions (they
//    derive from FInstruction).
struct FValue
{
	// Used to discern the concrete C++ type of this value (e.g. Subscript)
	EValueKind Kind : 8;

	// Set of fundamental flags true for this value.
	EValueFlags Flags;

	// The set of properties that are true for this value. Some flags might have been
	// set but some upstream dependency leading to this value and not this value directly.
	// See `EGraphProperties` for more information.
	EGraphProperties GraphProperties;

	// The runtime type this value has.
	FTypePtr Type;

	// Returns whether this value has been analyzed for specified stage.
	bool IsAnalyzed(EStage State) const;

	// Returns whether specified flags are true for this value.
	bool HasFlags(EValueFlags InFlags) const;

	// Enables the specified flags without affecting others.
	void SetFlags(EValueFlags InFlags);

	// Disables the specified flags without affecting others.
	void ClearFlags(EValueFlags InFlags);

	// Returns whether specified properties are true for this value.
	bool HasSubgraphProperties(EGraphProperties Properties) const;

	// Enables specified properties for this value.
	void UseSubgraphProperties(EGraphProperties Properties);

	// Returns the size in bytes of this value instance.
	uint32 GetSizeInBytes() const;
	
	// Returns whether this value is of specified kind.
	bool IsA(EValueKind InKind) const;

	// Returns the array of this value's uses. An use is another value referenced by this 
	// one (e.g. the operands of a binary expression).
	TArrayView<const FValue*> GetUses() const;

	// Returns the array of this value's uses. An use is another value referenced by this one (e.g. the operands of a binary expression).
	TArrayView<FValue*> GetUses();

	// Returns whether this value is poison.
	bool IsPoison() const;

	// Returns whether this value exactly equals Other.
	bool Equals(const FValue* Other) const;

	// Returns whether this value is a scalar (its type is Primitive with exactly 1 component).
	bool IsScalar() const;

	// Returns whether this value is a vector (tis type is Primitive with 1-4 rows and exactly 1 column).
	bool IsVector() const;

	// Returns whether this value is a constant boolean with value true.
	bool IsTrue() const;

	// Returns whether this value is a constant boolean with value false.
	bool IsFalse() const;

	// Returns whether this value is arithmetic and exactly zero.
	bool AreAllExactlyZero() const;

	// Returns whether this value is arithmetic and approximately zero.
	bool AreAllNearlyZero() const;

	// Returns whether this value is arithmetic and exactly one.
	bool AreAllExactlyOne() const;

	// Returns whether this value is arithmetic and approximately one.
	bool AreAllNearlyOne() const;
	
	// Tries to cast this value to specified type T and returns the casted pointer, if possible (nullptr otherwise).
	template <typename T>
	T* As() { return IsA(T::TypeKind) ? static_cast<T*>(this) : nullptr; }

	// Tries to cast this value to specified type T and returns the casted pointer, if possible (nullptr otherwise).
	template <typename T>
	const T* As() const { return IsA(T::TypeKind) ? static_cast<const T*>(this) : nullptr; }
};

// If specified value is not null, it tries to cast this value T and returns it.
// Otherwise, it returns null.
template <typename T>
T* As(FValue* Value)
{
	return Value && Value->IsA(T::TypeKind) ? static_cast<T*>(Value) : nullptr;
}

// If specified value is not null, it tries to cast this value T and returns it.
// Otherwise, it returns null.
template <typename T>
const T* As(const FValue* Value)
{
	return Value && Value->IsA(T::TypeKind) ? static_cast<const T*>(Value) : nullptr;
}

// If specified value is not null, it tries to cast this value to an instruction and returns it.
// Otherwise, it returns null.
FInstruction* AsInstruction(FValue* Value);

// If specified value is not null, it tries to cast this value to an instruction and returns it.
// Otherwise, it returns null.
const FInstruction* AsInstruction(const FValue* Value);

template <EValueKind TTypeKind>
struct TValue : FValue
{
	static constexpr EValueKind TypeKind = TTypeKind;
};

// A poison value represents an invalid value. It is produced by the emitter when an
// invalid operation is performed. Poison values can be passed as arguments to other operations,
// but they are "contagious": any instruction emitted with a poison value as an argument
// will itself produce a poison value.
struct FPoison : TValue<VK_Poison>
{
	static FPoison* Get();
};

using TInteger = int64_t;
using TFloat = float;

struct FConstant : TValue<VK_Constant>
{
	union
	{
		bool  		Boolean;
		TInteger	Integer;
		TFloat 		Float;
	};

	bool IsBool() const;
	bool IsInteger() const;
	bool IsFloat() const;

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

enum class EExternalInput
{
	None,

	TexCoord0,
	TexCoord1,
	TexCoord2,
	TexCoord3,
	TexCoord4,
	TexCoord5,
	TexCoord6,
	TexCoord7,

	TexCoord0_Ddx,
	TexCoord1_Ddx,
	TexCoord2_Ddx,
	TexCoord3_Ddx,
	TexCoord4_Ddx,
	TexCoord5_Ddx,
	TexCoord6_Ddx,
	TexCoord7_Ddx,

	TexCoord0_Ddy,
	TexCoord1_Ddy,
	TexCoord2_Ddy,
	TexCoord3_Ddy,
	TexCoord4_Ddy,
	TexCoord5_Ddy,
	TexCoord6_Ddy,
	TexCoord7_Ddy,

	Count,
};

//
static constexpr int TexCoordMaxNum = 8;

//
const TCHAR* ExternalInputToString(EExternalInput Input);

//
FTypePtr GetExternalInputType(EExternalInput Id);

//
MIR::EExternalInput TexCoordIndexToExternalInput(int TexCoordIndex);

//
bool IsExternalInputTexCoord(EExternalInput Id);

//
bool IsExternalInputTexCoordDdx(EExternalInput Id);

//
bool IsExternalInputTexCoordDdy(EExternalInput Id);

//
struct FExternalInput : TValue<VK_ExternalInput>
{
	EExternalInput Id;
};

//
struct FTextureObject : TValue<VK_TextureObject>
{
	UTexture* Texture;

	EMaterialSamplerType SamplerType;

	// Index of this parameter in the uniform expression set
	uint32 Analysis_UniformParameterIndex;
};

//
struct FUniformParameter: TValue<VK_UniformParameter>
{
	// Index of the parameter as registered in the module.
	uint32 ParameterIdInModule;

	// Eventual sampler type to use to sample this parameter's texture (if it is one)
	EMaterialSamplerType SamplerType;

	// Index of this parameter in the uniform expression set
	uint32 Analysis_UniformParameterIndex;
};


/* Instructions */

//
struct FBlock
{
	FBlock* Parent;
	FInstruction* Instructions;
	int32 Level;

	FBlock* FindCommonParentWith(MIR::FBlock* Other);
};

//
struct FInstruction : FValue
{
	FInstruction* Next[NumStages];
	FBlock* Block[NumStages];
	uint32 NumUsers[NumStages];
	uint32 NumProcessedUsers[NumStages];

	// Returns the block in which use with specified index should execute.
	FBlock* GetDesiredBlockForUse(EStage Stage, int32 UseIndex); 
};

template <EValueKind TTypeKind>
struct TInstruction : FInstruction
{
	static constexpr EValueKind TypeKind = TTypeKind;
};

//
struct FDimensional : TInstruction<VK_Dimensional>
{
	static constexpr int MaxNumComponents = 16;

	// Returns the constant array of component values. 
	TArrayView<FValue* const> GetComponents() const;

	// Returns the mutable array of component values. 
	TArrayView<FValue*> GetComponents();

	// Returns whether all components are constant.
	bool AreComponentsConstant() const;
};

template <int TDimension>
struct TDimensional : FDimensional
{
	FValue* Components[TDimension];
};

//
struct FSetMaterialOutput : TInstruction<VK_SetMaterialOutput>
{
	EMaterialProperty Property;
	FValue* Arg;
};

// MIR instruction for external code declarations; See BaseMaterialExpressions.ini file.
struct FInlineHLSL : TInstruction<VK_InlineHLSL>
{
	const TCHAR* Code;
};

// Note: if you modify this enum, update the implementations of the
// helper functions below.
enum EOperator
{
	O_Invalid,

	/* Unary */
	UO_FirstUnaryOperator,

	UO_Negate = UO_FirstUnaryOperator, 	// Arithmetic negation: negate(5) -> -5
	UO_Not,								// Logical negation: not(true) -> false
	
	/* Unary Intrinsic Operators */
	UO_Abs,
	UO_ACos,
	UO_ASin,
	UO_ATan,
	UO_Ceil,
	UO_Cos,
	UO_Exponential,
	UO_Exponential2,
	UO_Floor,
	UO_Frac,
	UO_Length,
	UO_Logarithm,
	UO_Logarithm2,
	UO_Logarithm10,
	UO_Round,
	UO_Saturate,
	UO_Sin,
	UO_Sqrt,
	UO_Tan,
	UO_Truncate,

	/* Binary Comparison Operators */
	BO_FirstBinaryOperator,

	BO_GreaterThan = BO_FirstBinaryOperator,
	BO_GreaterThanOrEquals,
	BO_LessThan,
	BO_LessThanOrEquals,
	BO_Equals,
	BO_NotEquals,

	/* Binary Arithmetic Operators */
	BO_Add,
	BO_Subtract,
	BO_Multiply,
	BO_Divide,
	BO_Fmod,
	BO_Max,
	BO_Min,

	/* Binary Logical Operators */
	BO_Or,
	BO_And,
	BO_Xor,

	/* Binary Intrinsic Operators */
	BO_Dot,
	BO_Cross,

	/* Ternary Arithmetic Operators */
	TO_FirstTernaryOperator,

	TO_Clamp = TO_FirstTernaryOperator,
	TO_Lerp,
	TO_Smoothstep,

	OperatorCount,
};

//
bool IsComparisonOperator(EOperator Op);

//
bool IsBitOperator(EOperator Op);

//
bool IsUnaryOperator(EOperator Op);

//
bool IsBinaryOperator(EOperator Op);

//
bool IsTernaryOperator(EOperator Op);

//
const TCHAR* OperatorToString(EOperator Op);

//
struct FOperator : TInstruction<VK_Operator>
{
	EOperator Op;
	FValue* AArg;
	FValue* BArg;
	FValue* CArg;
};

//
struct FBranch : TInstruction<VK_Branch>
{
	FValue* ConditionArg;
	FValue* TrueArg;
	FValue* FalseArg;
	FBlock TrueBlock[NumStages];
	FBlock FalseBlock[NumStages];
};

//
struct FSubscript : TInstruction<VK_Subscript>
{
	FValue* Arg;
	int Index;
};

//
struct FCast : TInstruction<VK_Cast>
{
	FValue* Arg;
};

//
struct FTextureSample : TInstruction<VK_TextureSample>
{
	FValue* TextureObject;
	FValue* TexCoordArg;
	FValue* MipValueArg;
	FValue* AutomaticMipBiasArg;
	ESamplerSourceMode SamplerSourceMode;
	ETextureMipValueMode MipValueMode;
	EMaterialSamplerType SamplerType;
	// TODO: TexCoordDerivatives;
};

// --- Helper functions ---

static inline bool IsAnyNonNullAPoison()
{
	return false;
}

// Returns whether there is a poison in the values specified, which could be null.
template <typename... TTail>
bool IsAnyNonNullAPoison(const FValue* Head, TTail... Tail)
{
	if (Head && Head->IsPoison())
	{
		return true;
	}
	else
	{
		return IsAnyNonNullAPoison(Tail...);
	}
}

} // namespace MIR
#endif
