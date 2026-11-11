// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "SceneTypes.h"
#include "RHIShaderPlatform.h"
#include "Containers/Array.h"
#include "Math/MathFwd.h"
#include "Misc/MemStack.h"
#include "Materials/MIR/MIRUtils.h"

#if WITH_EDITOR

//------------------------------------------------------------------------
//                          Forward declarations
//------------------------------------------------------------------------

enum EMaterialProperty : int;
enum EMaterialDomain : int;
enum EMaterialUsage : int;

class FMaterial;
class FMaterialShaderMapId;
class FMemStackBase;
class ITargetPlatform;
class UMaterial;
class UMaterialExpression;
class UMaterialExpressionCustomOutput;
class UMaterialExpressionMaterialFunctionCall;
class UMaterialInterface;
class USparseVolumeTexture;
class UTexture;
class UTextureCollection;

struct FExpressionInput;
struct FExpressionOutput;
struct FMaterialExternalCodeDeclaration;
struct FMaterialInputDescription;
struct FMaterialInsights;
struct FShaderCompilerEnvironment;
struct FStaticParameterSet;

namespace Substrate { struct FSubstrateTranslatorData; };
namespace UE::Shader { struct FValue; }
namespace ERHIFeatureLevel { enum Type : int; }

namespace MIR
{
	class FEmitter;
	class FModule;
	struct FAggregate;
	struct FBlock;
	struct FExtern;
	struct FExternImpl;
	struct FExternPrinterHLSL;
	struct FInstruction;
	struct FMetadataBuilder;
	struct FPrimitive;
	struct FSetMaterialOutput;
	struct FSubgraphContext;
	struct FTupleType;
	struct FType;
	struct FValue;
	struct FValueRef;
	struct FUserData;
	struct FPreshaderEmitter;

	namespace Internal
	{
		struct FModuleBuilder;
		struct FModuleAnalyzer;
	}
}

namespace MIR
{

// Identifies the block of execution in which an instruction runs.
// Note: If you introduce a new stage, make sure you update EValueFlags accordingly.
enum EStage
{
	Stage_Vertex,
	Stage_Pixel,
	Stage_Compute,
	NumStages
};

// Bitmask of execution stages, aligned with EStage indices.
enum class EStageMask : uint8
{
	None    = 0,
	Vertex  = 1 << 0,
	Pixel   = 1 << 1,
	Compute = 1 << 2,
	PixelAndCompute = Pixel | Compute,
	Any     = Vertex | Pixel | Compute
};

ENUM_CLASS_FLAGS(EStageMask);

// Gets the mask from the specified stage.
static inline EStageMask StageToMask(EStage Stage)
{
	return (EStageMask)(1 << (uint32)Stage);
}

// Returns whether given Stage is in given Mask.
static inline bool IsStageInMask(EStage Stage, EStageMask Mask)
{
	return (1 << (uint32)Stage & (uint32)Mask) != 0;
}

// Returns the string representation of given stage.
static inline const TCHAR* LexToString(EStage Stage)
{
	switch (Stage)
	{
		case Stage_Vertex:	return TEXT("Vertex");
		case Stage_Pixel: 	return TEXT("Pixel");
		case Stage_Compute: return TEXT("Compute");
		case NumStages: 	check(false);
	}
	return nullptr;
}

// A collection of graph properties used by a value.
//
// If a graph property is true, it generally means that either the value itself has that property,
// or one of its dependencies (direct or indirect) has it. These flags are automatically propagated
// (OR-union) from a value's uses up to itself during analysis. For example, if "ReadsPixelNormal"
// is true on a specific value it means that either that value itself or some other upstream value
// it depends on reads the pixel normal.
enum class EGraphProperties : uint8
{
	None = 0,

	// This value is only meaningful and available in the pixel stage.
	PixelStageOnly = 1 << 0,

	// Some value reads the pixel normal.
	ReadsPixelNormal = 1 << 1,

	// Some value is impure (see FInstruction::IsPure), so this value is evaluated where its users are.
	Impure = 1 << 2,
};

ENUM_CLASS_FLAGS(EGraphProperties);

// A collection of precision related flags.
enum class EPrecisionFlags : uint8
{
	None = 0,

	// User requested half precision.
	HalfRequested = 1 << 0,

	// User requested full precision.  Note that both half and full can be set if the same node appears with different precision markup.
	FullRequested = 1 << 1,

	// Set for expressions that are unbounded, and therefore not representable as half precision.  These values cannot be cast to half,
	// except by passing them through a bounded-output operation (sin/cos/fmod/frac/saturate/smoothstep/etc), which implicitly reduce the
	// value to a known range, regardless of the input magnitude.  Use cases for this are Time, which requires precision proportional
	// to the frame delta (~0.016s at 60 fps), which is lost within a few seconds at half precision, and world position.  Propagated by
	// the analyzer until a bounded-output operator is reached, at which point EValueFlags::Analysis_BoundedOutput is set, indicating
	// that the instruction in question should run on its inputs at full precision, but its output can be demoted to half precision.
	// fmod / modulo are the exception to "regardless of the input magnitude": their output range is their divisor, so they only stop
	// the propagation when that divisor is a constant, and only demote to half when it is within
	// r.Material.Translator.PrecisionFmodMaxHalfConstant (see GetFmodOutputKind in MIRModuleAnalyzer.cpp).
	// The flag is seeded on the leaf externs that produce these values (see EmitGameTime/EmitRealTime/EmitWorldPosition in
	// MaterialToMIR.cpp).  If the user wants to prevent the resulting auto-demotion at a bounded-output operator,
	// they can manually override precision on the relevant node.
	Unbounded = 1 << 2,

	// Scratch flags written by PerformBackwardPrecisionPropagation. A consumer's resolved precision stamps one of these onto each of its
	// float operands while the pass walks in reverse topological order; when the operand itself is processed, it consults these flags
	// to decide whether to promote/demote.
	BackwardVotedHalf = 1 << 3,
	BackwardVotedFull = 1 << 4,

	// Marks a value that is fed directly into an FSetMaterialOutput (i.e. it is the Arg of a material output instruction). The flag
	// is set by FEmitter::Private_SetMaterialOutput at emit time, and consumed by PerformBackwardPrecisionPropagation.
	MaterialOutput = 1 << 5,
};

ENUM_CLASS_FLAGS(EPrecisionFlags);

// Identifies the inner expression and output index that produces an output of a subgraph scope.
struct FSubgraphOutputMapping
{
	UMaterialExpression* Expression;
	int32 OutputIndex;
};

// Specifies the axis for computing screen-space derivatives.
//
// This enum is used to indicate whether a partial derivative should be taken
// along the X or Y screen-space direction, corresponding to HLSL's ddx and ddy
// functions.
enum class EDerivativeAxis : unsigned char
{
	X, Y,
};

// Returns a stable per-type opaque token unique to T, suitable for type-identity checks without RTTI.
template <typename T>
uintptr_t GetTypeToken()
{
	static uint8 Token = 0;
	return reinterpret_cast<uintptr_t>(&Token);
}

// Generic HLSL print tags. Streamed with Printer << TagName to emit the corresponding chunk.
namespace PrintTokens {

	// No-op tag. Useful as a "return nothing" sentinel from a function that expects a printer chain element.
	enum ENoOp { NoOp };

	// Emits a newline followed by current-line indentation.
	enum ENewLine { NewLine };

	// Terminates an HLSL statement: adds ';' if not already present (and not after '}') then breaks the line.
	enum EEndOfStatement { EndOfStatement };

	// Opens a new indented HLSL block: '{' on a new line, then increases indent.
	enum EOpenBlock { OpenBlock };

	// Closes the current HLSL block: decreases indent, writes '}'.
	enum ECloseBlock { CloseBlock };

	// Writes the current line indentation (tabs).
	enum EIndentation { Indentation };

	// Argument-list tags. Use the typical pattern:
	//   Printer << TEXTVIEW("MyFunc") << BeginArgs << ListSeparator << ArgA << ListSeparator << ArgB << EndArgs;
	enum EBeginArgs { BeginArgs };
	enum EEndArgs { EndArgs };
	enum EListSeparator { ListSeparator };

} // namespace PrintTokens

} // namespace MIR

#endif // #if WITH_EDITOR
