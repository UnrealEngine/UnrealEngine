// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MIR/MIRModuleGeneration.h"

#if WITH_EDITOR

#include "Algo/StableSort.h"
#include "Engine/Font.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureCollection.h"
#include "MaterialCachedData.h"
#include "MaterialDomain.h"
#include "MaterialShared.h"
#include "Materials/MaterialAggregate.h"
#include "Materials/MaterialExternalCodeRegistry.h"
#include "Materials/MaterialExpressionDBufferTexture.h"
#include "Materials/MaterialSharedPrivate.h"
#include "Materials/MaterialExpressionUtils.h"
#include "Materials/MIR/MIRMaterialCache.h"
#include "Materials/MIR/MIRMetadataBuilder.h"
#include "Materials/MIR/MIRModule.h"
#include "Materials/MIR/MIRDebug.h"
#include "Materials/MIR/MIRValues.h"
#include "Materials/MIR/MIRTypes.h"
#include "Materials/MIR/MIRInternal.h"
#include "Materials/MIR/MIRPreshader.h"
#include "Materials/MaterialInsights.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Materials/SubstrateTranslatorCommon.h"
#include "Misc/FileHelper.h"
#include "ParameterCollection.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "RenderUtils.h"
#include "ShaderCompiler.h"
#include "Shader/Preshader2.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"
#include "UObject/Package.h"
#include "VT/RuntimeVirtualTexture.h"

static TAutoConsoleVariable<int32> CVarMaterialPrecisionBackwardProp(
	TEXT("r.Material.Translator.PrecisionBackwardProp"),
	1,
	TEXT("Selects how the new material translator runs the backward precision propagation pass.\n")
	TEXT("  0: Off.  Only the forward pass runs.\n")
	TEXT("  1: Full (Default).  Full consumers promote their inputs; Half consumers have no effect.\n")
	TEXT("     Assumption is most math defaults to half, and full precision is rare, but where\n")
	TEXT("     chosen, we want to broadly favor correctness for the entire tree feeding it.\n")
	TEXT("  2: Full and Half.  Same as 1 plus half consumers demote their inputs.  More aggressive\n")
	TEXT("     cost reduction, but may require explicit markup in many places to counteract it."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarMaterialPrecisionTexCoordFull(
	TEXT("r.Material.Translator.PrecisionTexCoordFull"),
	1,
	TEXT("Whether the new material translator attempts to force texture coordinate math to full precision.\n")
	TEXT("  0: Off.  Texture coordinates resolve like any other math.\n")
	TEXT("  1: On (Default).  Texture coordinates propagate full precision backwards through the expression tree.\n")
	TEXT("     In practice, TexCoord and World Position (used for spatially derived texture coordinates) are already\n")
	TEXT("     full precision, making this often have no effect on the generated HLSL, as these leaf values will have\n")
	TEXT("     propagated full precision forward.  However, more exotic TexCoord math (for example, based on normals)\n")
	TEXT("     can end up half, and this more conservative setting forces cases like those to full precision as well.\n"),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<float> CVarMaterialPrecisionFmodMaxHalfConstant(
	TEXT("r.Material.Translator.PrecisionFmodMaxHalfConstant"),
	256.0f,
	TEXT("Largest constant fmod/modulo divisor for which the new material translator may demote the result of an\n")
	TEXT("unbounded (e.g. Time or world position dependent) input to half precision.  Default 256.  A non-constant\n")
	TEXT("divisor has no statically known range, and is treated as unbounded, regardless of this CVar."),
	ECVF_RenderThreadSafe);

static TAutoConsoleVariable<int32> CVarMaterialIRDebugDumpLevel(
	TEXT("r.Material.Translator.DebugDump"),
	0,
	TEXT("Whether the material translator should dump debug information about the translated module IR.\n")
	TEXT("0 (Default): No debug dump generated.\n")
	TEXT("1: Dump the material IR instructions to a human-readable textual representation (to '{SavedDir}/Materials/IRDump.txt').\n"),
	ECVF_RenderThreadSafe);

namespace MIR {
//////////////////////////////////////////////////////////////////////////////////////////
// Stateless helpers
//////////////////////////////////////////////////////////////////////////////////////////

// Maps texture EMaterialValueType values to EMaterialTextureParameterType.
static EMaterialTextureParameterType TextureMaterialValueTypeToParameterType(EMaterialValueType Type)
{
	switch (Type)
	{
		case MCT_Texture2D: return EMaterialTextureParameterType::Standard2D;
		case MCT_Texture2DArray: return EMaterialTextureParameterType::Array2D;
		case MCT_TextureCube: return EMaterialTextureParameterType::Cube;
		case MCT_TextureCubeArray: return EMaterialTextureParameterType::ArrayCube;
		case MCT_VolumeTexture: return EMaterialTextureParameterType::Volume;
		case MCT_TextureVirtual: return EMaterialTextureParameterType::Virtual;
		case MCT_SparseVolumeTexture: return EMaterialTextureParameterType::SparseVolume;
		default: UE_MIR_UNREACHABLE();
	}
}

// Maps a MIR analysis stage to the EShaderFrequency mask bit.
static EShaderFrequencyMask StageToShaderFrequencyMask(MIR::EStage Stage)
{
	switch (Stage)
	{
		case MIR::EStage::Stage_Vertex:		return static_cast<EShaderFrequencyMask>(1u << SF_Vertex);
		case MIR::EStage::Stage_Pixel:		return static_cast<EShaderFrequencyMask>(1u << SF_Pixel);
		case MIR::EStage::Stage_Compute:	return static_cast<EShaderFrequencyMask>(1u << SF_Compute);
	}
	checkNoEntry();
	return static_cast<EShaderFrequencyMask>(0);
}

static const MIR::FConstant* GetConstantComponent(const MIR::FValue* Constant, int32 Index)
{
	if (const MIR::FConstant* Scalar = MIR::As<MIR::FConstant>(Constant))
	{
		check(Index == 0);
		return Scalar;
	}
	else if (const MIR::FSubstrateDefaultToonProfileId* ToonScalar = MIR::As<MIR::FSubstrateDefaultToonProfileId>(Constant))
	{
		check(Index == 0);
		return MIR::As<MIR::FConstant>(ToonScalar->DefaultToonProfileId);
	}
	else
	{
		return MIR::As<MIR::FConstant>(MIR::As<MIR::FComposite>(Constant)->GetComponents()[Index]);
	}
}

static UE::Shader::FValue ConstantToShaderValue(const MIR::FValue* Constant)
{
	UE::Shader::FValue DefaultShaderValue;
	DefaultShaderValue.Type = Constant->Type.ToValueType();

	MIR::FPrimitive PrimitiveType = Constant->Type.GetPrimitive();
	for (int i = 0, NumComponents = PrimitiveType.NumComponents(); i < NumComponents; ++i)
	{
		switch (PrimitiveType.ScalarKind)
		{
			case MIR::EScalarKind::Boolean: DefaultShaderValue.Component.Add(GetConstantComponent(Constant, i)->Boolean); break;
			case MIR::EScalarKind::Integer: DefaultShaderValue.Component.Add((int)GetConstantComponent(Constant, i)->Integer); break;
			case MIR::EScalarKind::Float:   DefaultShaderValue.Component.Add(GetConstantComponent(Constant, i)->Float); break;
			case MIR::EScalarKind::Double:  DefaultShaderValue.Component.Add(GetConstantComponent(Constant, i)->Double); break;
		}
	}

	return DefaultShaderValue;
}

//////////////////////////////////////////////////////////////////////////////////////////
// Preshader marking
//////////////////////////////////////////////////////////////////////////////////////////

// Returns whether Value is a preshader candidate: uniform and non-constant. Pure constants are
// emitted as HLSL literals directly and do not need preshader bytecode; non-uniform values are
// evaluated per-invocation on the GPU and thus are not preshaders either.
// Texture uniforms are excluded because they are bound through texture parameter slots, not the preshader scalar buffer.
static bool IsPreshaderCandidate(const MIR::FValue* Value)
{
	return Value
		&& Value->HasFlags(MIR::EValueFlags::Uniform)
		&& !Value->IsConstant()
		&& !Value->IsA(MIR::VK_TextureUniform)
		&& !Value->IsA(MIR::VK_TextureCollectionUniform);
}

// Marks the given value as PreshaderOut: it is a uniform value directly consumed by at least one
// non-uniform value, so its result must be visible to the GPU through a uniform buffer slot.
// PreshaderOut is additive with Preshader (it does not clear it): every PreshaderOut is also a
// Preshader since it is evaluated on the CPU-side preshader. Called for uniform uses of a non-uniform
// value, i.e. on the fringe of the uniform subgraph.
static void MarkPreshaderOut(FPreshaderEmitter* Preshader, MIR::FValue* Value)
{
	if (!IsPreshaderCandidate(Value) || Value->HasFlags(MIR::EValueFlags::PreshaderOut))
	{
		return;
	}

	Value->SetFlags(MIR::EValueFlags::PreshaderOut);

	// If this is an alias, mark the underlying value as PreshaderOut as well.  This may waste some space in the output buffer
	// if there is a mix of used and unused components, but this is assumed to be rare, and we want to err on the side of avoiding
	// the need to generate extra move opcodes, to save CPU perf.
	if (Value->Analysis_PreshaderOffset)
	{
		if (MIR::FValue* Alias = Preshader->ValueInfos[Value->Analysis_PreshaderOffset].Alias)
		{
			Alias->SetFlags(MIR::EValueFlags::PreshaderOut);
		}
	}

	// Composite is emitted here, as their emission is deferred, assuming composites will often be folded into operators or
	// dead stripped by the trivial tail swizzle optimization, unless there is a case where the final result actually needs
	// to be available on the GPU (the case we are encountering here).
	if (!Value->Analysis_PreshaderOffset)
	{
		// All other preshader compatible child expressions should already have been processed.
		MIR::FComposite* Composite = Value->As<MIR::FComposite>();
		check(Composite);
		Preshader->EmitComposite(Composite);
	}
}

// Trivial Tail Swizzle optimization -- if this use is a swizzle (Composite of Subscripts all pointing to the same
// vector input value, or all identical values), we want to mark that underlying value as "PreshaderOut" rather than
// this one.  This prevents trivial tail swizzles from generating extra CPU preshader opcodes, given that swizzle on
// load is free.  For example, this is a common pattern that occurs when 3 components of a vector param are fetched:
//
//     _0 = Composite( Subscript(Param,0), Subscript(Param,1), Subscript(Param,2) );
//
// We're trying to avoid this generating an ".xyz" swizzle on the CPU.  For this example, the swizzle has the same
// order of components, but this optimization also applies if the components are reordered.  We want to apply this
// optimization here, to simplify downstream logic, which may involve multiple passes over the tree.  We can also
// accept constants as any of the parameters, as swizzling in a constant is also free.
static bool ApplyTrivialTailSwizzle(FPreshaderEmitter* Preshader, MIR::FValue* Value)
{
	if (Value->HasFlags(MIR::EValueFlags::TrivialTailSwizzle))
	{
		return true;
	}

	MIR::FComposite* Composite{};
	if (!Value->Type.IsVector() || Value->GetUses().IsEmpty() || !(Composite = Value->As<MIR::FComposite>()))
	{
		return false;
	}

	// A Subscript aliases its underlying Arg, anything else aliases itself. Constants are free to swizzle in.
	// The composite is a trivial tail swizzle if every non-constant component aliases the same source.
	// Null component slots are produced by the Branch composite-stripping optimization to mark "this attribute is
	// shared between the two arms and lives on the parent result instead", so they don't constrain the source either.
	MIR::FValue* SourceAlias = nullptr;
	for (MIR::FValue* Component : Composite->GetComponents())
	{
		if (!Component || Component->As<MIR::FConstant>())
		{
			continue;
		}

		// A Subscript aliases its underlying Arg, anything else aliases itself.
		MIR::FSubscript* ComponentAsSubscript = Component->As<MIR::FSubscript>();
		MIR::FValue* ComponentAlias = ComponentAsSubscript ? ComponentAsSubscript->Arg : Component;

		// Anchor the expected source on the first non-constant component.
		if (!SourceAlias)
		{
			SourceAlias = ComponentAlias;
		}
		// Any disagreeing alias means this composite is not a pure swizzle of a single source.
		else if (SourceAlias != ComponentAlias)
		{
			return false;
		}
	}

	// skip SourceAlias if never analyzed, so still at offset 0 and not a deferred Composite
	if (SourceAlias && SourceAlias->Analysis_PreshaderOffset == 0 && !SourceAlias->IsA(MIR::VK_Composite))
	{
		return false;
	}

	// Push GPU materialization onto the source so this composite degenerates to a free swizzle.
	if (SourceAlias)
	{
		MarkPreshaderOut(Preshader, SourceAlias);
	}

	// Tag the composite so downstream codegen knows to emit it as a swizzle on its source rather than a real value.
	Composite->SetFlags(MIR::EValueFlags::TrivialTailSwizzle);
	return true;
}

// Walks Value's operands and, for each uniform operand on the fringe of the uniform subgraph (a uniform consumed
// by a non-uniform Value), materializes it for the GPU as PreshaderOut.  Also keeps each uniform operand's used
// component mask up to date.  May re-run when an aggregate composite acquires new live operands, but this function
// only re-ORs masks and re-marks already-marked operands, both no-ops if previously done.
static void MarkPreshaderOutFringe(FPreshaderEmitter* Preshader, MIR::FValue* Value)
{
	MIR::FSubscript* ValueAsSubscript = Value->As<MIR::FSubscript>();
	for (MIR::FValue* Use : Value->GetUses())
	{
		if (!Use)
		{
			continue;
		}

		// Update used component mask of uniform values.  Can't be done in UniformParameter_Analyze, because it needs
		// access to the parent Value to fetch its subscript index.
		if (MIR::FPrimitiveUniform* UseAsPrimitiveUniform = Use->As<MIR::FPrimitiveUniform>())
		{
			UseAsPrimitiveUniform->Analysis_ComponentMask |=
				Use->Type.IsScalar() ? 1 << 0
				: ValueAsSubscript   ? 1 << FMath::Clamp(ValueAsSubscript->Index, 0, 3)
				: 0xf;
		}

		// EmitValue stamps a non-zero Analysis_PreshaderOffset on everything it analyzes, so a use still at
		// offset zero is a dead aggregate slot (e.g. an unused MaterialAttributes component) pruned upstream.
		// Composites are the exception, as their emission is deferred. This skip runs after the mask update
		// above so a uniform reached only through a pruned slot still records its used components.
		// NOTE: for HasPerComponentUses values (aggregate composites) this continue can be transiently hit for
		// a seemingly pruned operand that becomes live on a later iteration.
		if (Use->Analysis_PreshaderOffset == 0 && !Use->IsA(MIR::VK_Composite))
		{
			continue;
		}

		// If this value is not Uniform, each of its uniform uses is on the fringe of the uniform subgraph
		// and must be materialized for the GPU as PreshaderOut. Skip if the trivial tail swizzle
		// optimization applied.
		if (!Value->HasFlags(MIR::EValueFlags::Uniform) && IsPreshaderCandidate(Use))
		{
			if (!ApplyTrivialTailSwizzle(Preshader, Use))
			{
				MarkPreshaderOut(Preshader, Use);
			}
		}
	}
}

static void AnalyzeForPreshader(FPreshaderEmitter* Preshader, MIR::FValue* Value)
{
	MarkPreshaderOutFringe(Preshader, Value);

	// Every preshader candidate (uniform non-constant value) is evaluated on the CPU-side preshader and
	// receives the Preshader flag. Values on the fringe also get PreshaderOut additively (set earlier
	// via MarkPreshaderOut). Pure constants are emitted as HLSL literals and need no preshader.
	if (IsPreshaderCandidate(Value))
	{
		Value->SetFlags(MIR::EValueFlags::Preshader);
		Preshader->EmitValue(Value);
	}
}

//////////////////////////////////////////////////////////////////////////////////////////
// Precision resolution
//////////////////////////////////////////////////////////////////////////////////////////

// How an operator constrains the output range of an otherwise unbounded (e.g. Time-dependent) subexpression.
enum class EBoundedOutputKind : uint8
{
	// The output magnitude still grows with the input, so Unbounded keeps propagating through this value.
	Unbounded,

	// The output range is statically known and narrow enough to hold in half: the value absorbs Unbounded and
	// is demoted to half.
	BoundedHalf,

	// The output range is statically known but too wide to hold in half at useful resolution: the value still
	// absorbs Unbounded (a finite range means downstream math no longer needs the unbounded treatment) but stays
	// at full precision itself.
	BoundedFull,
};

// Returns the largest absolute component value of a constant, or max float if not a constant, with the assumption
// that dynamic values could have arbitrary range.
static float GetConstantMaxMagnitude(const MIR::FValue* Value)
{
	if (const MIR::FComposite* Composite = Value->As<MIR::FComposite>())
	{
		float MaxMagnitude = 0.0f;
		for (const MIR::FValue* Component : Composite->GetComponents())
		{
			MaxMagnitude = FMath::Max(MaxMagnitude, GetConstantMaxMagnitude(Component));
		}
		return MaxMagnitude;
	}

	if (const MIR::FConstant* Constant = Value->As<MIR::FConstant>())
	{
		switch (Constant->Type.GetPrimitive().ScalarKind)
		{
			case MIR::EScalarKind::Integer:	return FMath::Abs(static_cast<float>(Constant->Integer));
			case MIR::EScalarKind::Float:	return FMath::Abs(Constant->Float);
			case MIR::EScalarKind::Double:	return FMath::Abs(static_cast<float>(Constant->Double));
			default: break;
		}
	}

	return TNumericLimits<float>::Max();
}

// Classifies the output range of fmod / modulo, whose bound is the divisor rather than a fixed range like sin/cos/frac/step.
static EBoundedOutputKind GetFmodOutputKind(const MIR::FValue* Divisor)
{
	if (!Divisor || !Divisor->IsConstant())
	{
		return EBoundedOutputKind::Unbounded;
	}

	const float MaxHalfConstant = CVarMaterialPrecisionFmodMaxHalfConstant.GetValueOnAnyThread();
	return GetConstantMaxMagnitude(Divisor) <= MaxHalfConstant ? EBoundedOutputKind::BoundedHalf : EBoundedOutputKind::BoundedFull;
}

// Returns how an operator bounds its output, for operators whose mathematical output range is constrained regardless of
// input magnitude, and therefore able to absorb an input that came from a Time-dependent (unbounded) subexpression.
// Everything but fmod / modulo has a fixed range that always fits half; those two are bounded by their divisor and so
// are classified from it.
static EBoundedOutputKind GetBoundedOutputKind(const MIR::FValue* Value)
{
	if (const MIR::FOperator* Operator = Value->As<MIR::FOperator>())
	{
		switch (Operator->Op)
		{
			case MIR::UO_Cos:
			case MIR::UO_Frac:
			case MIR::UO_Saturate:
			case MIR::UO_Sin:
			case MIR::BO_Step:
			case MIR::TO_Smoothstep:
				return EBoundedOutputKind::BoundedHalf;
			case MIR::BO_Fmod:
			case MIR::BO_Modulo:
				return GetFmodOutputKind(Operator->BArg);
			default:
				return EBoundedOutputKind::Unbounded;
		}
	}
	return EBoundedOutputKind::Unbounded;
}

// Whether the operand at OperandIndex on Value should suppress precision propagation.  TO_Select's first operand
// is a boolean (or bool vector) condition.  While the bool-type filter for precision propagation also normally
// suppresses precision propagation, Time-dependence propagation iterates every operand regardless of type, so this
// solves that case, and is a spot to add similar logic in the future if necessary.
static bool IsPrecisionIrrelevantOperand(const MIR::FValue* Value, int32 OperandIndex)
{
	if (const MIR::FOperator* Operator = Value->As<MIR::FOperator>())
	{
		if (Operator->Op == MIR::TO_Select && OperandIndex == 0)
		{
			return true;
		}
	}
	return false;
}

// Returns the aggregate attribute a value reads, when that value is a subscript into an aggregate with precision markup.
// Aggregates are non-primitive types, so ResolveAnalysisPrecision exits early on them and they never carry Analysis_Half.
// That leaves reads out of an aggregate struct with no operand precision to inherit, so they need to fall back to the
// attribute's declared precision instead.
static const FMaterialAggregateAttribute* GetAggregateSubscriptWithPrecisionMarkup(const MIR::FValue* Value)
{
	const MIR::FSubscript* Subscript = Value->As<MIR::FSubscript>();
	if (!Subscript || !Subscript->Arg)
	{
		return nullptr;
	}

	const UMaterialAggregate* Aggregate = Subscript->Arg->Type.AsAggregate();
	return
		(Aggregate &&
		 Aggregate->Attributes.IsValidIndex(Subscript->Index) &&
		 Aggregate->Attributes[Subscript->Index].Precision != EMaterialAttributePrecision::Default) ? &Aggregate->Attributes[Subscript->Index] : nullptr;
}

// Resolve EValueFlags::Analysis_Half for a single value, given that all of its inputs have already been resolved
// by earlier Analyze() calls in dependency order.  Also handles propagation of EPrecisionFlags::Unbounded and
// EValueFlags::Analysis_BoundedOutput.
static void ResolveAnalysisPrecision(MIR::FValue* Value, bool bDefaultParametersHalf)
{
	// Bools, integers, textures, aggregates and the like carry neither a magnitude that can overflow half nor a half
	// representation of their own, so they terminate both the Unbounded propagation and the precision inheritance below.
	if (!Value->Type.IsAnyFloat())
	{
		return;
	}

	// Unbounded flag propagation. The flag is OR'd from any Unbounded operand onto this value, then cleared
	// (and Analysis_BoundedOutput set instead) when this value is a bounded-output op like sin/cos/frac/fmod.
	// Leaf sources (time, world position) set Unbounded directly on their emitted FExtern in
	// MaterialExpressionsToMIRCommon.cpp, which is why we also include this value's own pre-existing Unbounded
	// flag in the initial state.  Note this runs for LWC (double) values too, and not just floats, to support
	// world position getting demoted in precision by an LWC bounded output op (WSCos, WSSaturateDemote, etc).
	// All bounded output LWC functions implicitly demote to float, so further demotion to half precision will
	// only be applied to the float output for that case, never to the LWC input.
	bool bIsUnbounded = EnumHasAnyFlags(Value->PrecisionFlags, MIR::EPrecisionFlags::Unbounded);
	if (!bIsUnbounded)
	{
		// FTextureRead is handled separately below: its operand-precision channel is only the texture object's
		// PrecisionFlags, not its other operands.  Prevents time dependence from propagating through TexCoords.
		if (!Value->IsA(MIR::VK_TextureRead))
		{
			TConstArrayView<MIR::FValue*> Uses = Value->GetUses();
			for (int32 UseIndex = 0; UseIndex < Uses.Num(); ++UseIndex)
			{
				const MIR::FValue* Use = Uses[UseIndex];
				if (!Use)
				{
					continue;
				}
				if (IsPrecisionIrrelevantOperand(Value, UseIndex))
				{
					continue;
				}
				if (EnumHasAnyFlags(Use->PrecisionFlags, MIR::EPrecisionFlags::Unbounded))
				{
					bIsUnbounded = true;
					break;
				}
			}
		}
	}

	// Whether this value absorbed Time-dependence into a range that fits half precision.  Only meaningful once
	// Analysis_BoundedOutput has been set below.
	bool bBoundedOutputFitsHalf = false;

	if (bIsUnbounded)
	{
		// Bounded ops absorb Time-dependence, and set the the Analysis_BoundedOutput flag to suppress precision
		// narrowing casts that would otherwise be emitted for operands.  Note that absorbing the flag and being
		// demoted to half are separate decisions: an fmod by a large constant bounds the range (so it absorbs)
		// without that range being representable in half (so it stays full, see BoundedFull below).
		const EBoundedOutputKind BoundedOutputKind = GetBoundedOutputKind(Value);
		if (BoundedOutputKind != EBoundedOutputKind::Unbounded)
		{
			Value->Flags |= MIR::EValueFlags::Analysis_BoundedOutput;
			bIsUnbounded = false;
			bBoundedOutputFitsHalf = (BoundedOutputKind == EBoundedOutputKind::BoundedHalf);
		}
	}

	if (bIsUnbounded)
	{
		// Publish unboundedness so downstream consumers see it.
		Value->PrecisionFlags |= MIR::EPrecisionFlags::Unbounded;
	}

	// Half precision only applies to 32-bit float values. Doubles (LWC) stay full, and are only processed above so they
	// can relay the Unbounded flag.
	if (!Value->Type.IsFloat())
	{
		return;
	}

	// Explicitly marked as full precision, no further action needed.
	if (EnumHasAnyFlags(Value->PrecisionFlags, MIR::EPrecisionFlags::FullRequested))
	{
		return;
	}

	// Explicitly marked as half precision, set Analysis_Half and no further action needed.
	// Also clear time dependence on explicit half requests.
	if (EnumHasAnyFlags(Value->PrecisionFlags, MIR::EPrecisionFlags::HalfRequested))
	{
		Value->Flags |= MIR::EValueFlags::Analysis_Half;
		Value->PrecisionFlags &= ~MIR::EPrecisionFlags::Unbounded;
		return;
	}

	// Time-dependent values don't need to run further precision inheritance logic, they are implicitly full precision.
	if (bIsUnbounded)
	{
		return;
	}

	// Values that just absorbed Time-dependence are automatically demoted to half, unless the range they absorbed into
	// is too wide for half to represent usefully (an fmod / modulo by a large constant divisor), in which case the value
	// keeps the flag but stays full.  If the user wants a bounded op to stay full regardless, they can explicitly mark it
	// as Full, exiting the function before this point.  Either way operand precision inheritance is skipped: the range
	// the op imposes on its output, not its inputs, is what decides the result precision.
	if (Value->HasFlags(MIR::EValueFlags::Analysis_BoundedOutput))
	{
		if (bBoundedOutputFitsHalf)
		{
			Value->Flags |= MIR::EValueFlags::Analysis_Half;
		}
		return;
	}

	// Inherit precision from operands' resolved state.
	bool bAnyOperandFull = false;
	bool bAnyOperandHalf = false;

	if (const MIR::FTextureRead* TextureRead = Value->As<MIR::FTextureRead>())
	{
		// Texture read instructions only inherit precision from their texture object operand.  Other inputs
		// (especially TexCoord) should not propagate their precision.
		const MIR::EPrecisionFlags TexFlags = TextureRead->TextureUniform->PrecisionFlags;
		bAnyOperandFull = EnumHasAnyFlags(TexFlags, MIR::EPrecisionFlags::FullRequested);
		bAnyOperandHalf = EnumHasAnyFlags(TexFlags, MIR::EPrecisionFlags::HalfRequested);
	}
	else
	{
		TConstArrayView<MIR::FValue*> Uses = Value->GetUses();
		for (int32 UseIndex = 0; UseIndex < Uses.Num(); ++UseIndex)
		{
			const MIR::FValue* Use = Uses[UseIndex];

			// Non-float operands (bools, ints, doubles, textures, samplers, shading models, etc.)
			// carry no precision signal.  This also filters out texture resource operands -- texture
			// resource precision propagation is handled above exclusively for FTextureRead.
			if (!Use || !Use->Type.IsFloat())
			{
				continue;
			}

			if (IsPrecisionIrrelevantOperand(Value, UseIndex))
			{
				// Operand is a structural input (e.g. TO_Select's boolean condition) whose precision
				// is unrelated to the math.  While the IsFloat filter above already catches TO_Select's
				// bool first arg, this may be extended to other operands in the future.
				continue;
			}

			if (!EnumHasAnyFlags(Use->Flags, MIR::EValueFlags::AnalyzedInAllStagesMask))
			{
				// Operand hasn't been analyzed in any stage yet, so its Analysis_Half will not have been
				// initialized.  This case shows up for FStageSwitch, where the current analyzer pass only
				// processes active stages, but GetUses() returns all of the stage inputs.
				continue;
			}

			// Constants adopt precision from the types they are used with, and don't have implicit precision.
			if (Use->IsConstant())
			{
				continue;
			}

			if (Use->HasFlags(MIR::EValueFlags::Analysis_Half))
			{
				bAnyOperandHalf = true;
			}
			else
			{
				// A resolved float operand without Analysis_Half is implicitly Full.
				bAnyOperandFull = true;
			}
		}
	}

	bool bResolvedHalf;
	if (bAnyOperandFull)
	{
		bResolvedHalf = false;
	}
	else if (bAnyOperandHalf)
	{
		bResolvedHalf = true;
	}
	else if (Value->Kind == MIR::VK_PreshaderParameter)
	{
		// Preshader parameters (texture sizes, RVT uniforms, etc.) default to full precision and do not participate
		// in operand-driven inheritance.  A future option could opt them into consumer-driven demotion, but for now
		// they're full precision unless explicitly marked.
		bResolvedHalf = false;
	}
	else if (const MIR::FTextureRead* TextureRead = Value->As<MIR::FTextureRead>())
	{
		bResolvedHalf = IsLDRSamplerType(TextureRead->SamplerType);

		// HDR/float textures (incl. float render targets) stay full precision even when LDR-classified.
		if (bResolvedHalf)
		{
			bResolvedHalf = !IsHDRTexture(TextureRead->TextureUniform->GetTextureObject());
		}
	}
	else if (const FMaterialAggregateAttribute* SubscriptedAttribute = GetAggregateSubscriptWithPrecisionMarkup(Value))
	{
		// Reads out of an aggregate adopt the attribute's declared precision.
		bResolvedHalf = (SubscriptedAttribute->Precision == EMaterialAttributePrecision::Half);
	}
	else
	{
		// Parameters default to half if bDefaultParametersHalf is set.
		// Other leaves (Builtins, GetVertexInterpolator) stay full unless explicitly marked.
		bResolvedHalf = (bDefaultParametersHalf && Value->Kind == MIR::VK_PrimitiveUniform);
	}

	if (bResolvedHalf)
	{
		Value->Flags |= MIR::EValueFlags::Analysis_Half;
	}
}

//////////////////////////////////////////////////////////////////////////////////////////
// Backward precision propagation pass
//////////////////////////////////////////////////////////////////////////////////////////

// Whether the backward pass is allowed to overwrite this value's Analysis_Half.  Explicit precision markup represents
// a barrier to precision propagation, as does Unbounded (implicit full precision) and an aggregate attribute read whose
// precision is fixed by the aggregate's field declaration.
static bool BackwardPass_CanAdjust(const MIR::FValue* Value)
{
	if (!Value->Type.IsFloat())
	{
		// No Analysis_Half to change.
		return false;
	}

	if (EnumHasAnyFlags(Value->PrecisionFlags, MIR::EPrecisionFlags::HalfRequested | MIR::EPrecisionFlags::FullRequested))
	{
		// Explicit author markup is a barrier; treat it as the source of truth for this value.
		return false;
	}

	if (EnumHasAnyFlags(Value->PrecisionFlags, MIR::EPrecisionFlags::Unbounded))
	{
		// Unbounded subtrees can't be safely demoted, and promotion is moot since they're already Full.
		return false;
	}

	if (Value->HasFlags(MIR::EValueFlags::Analysis_BoundedOutput) && !Value->HasFlags(MIR::EValueFlags::Analysis_Half))
	{
		// A bounded-output op the forward pass deliberately left Full: either the author marked it Full, or the range it
		// bounded an unbounded input into is too wide for half (fmod by a large constant divisor).  Both are decisions
		// about what this value can represent, so they're a barrier like other explicit markup.
		return false;
	}

	if (GetAggregateSubscriptWithPrecisionMarkup(Value))
	{
		// A read out of an aggregate attribute that declares a precision is pinned by that declaration, and so is a
		// barrier just like explicit author markup above.  The type implicitly comes from the struct member's declaration,
		// and can't be adjusted.
		return false;
	}

	if (Value->Analysis_PreshaderOffset != 0)
	{
		// By design, any preshader-evaluated value is excluded from backward precision adjustment.  The reason
		// for this choice is that preshaders themselves always evaluate at full precision, and so there's no
		// GPU performance or correctness advantage to propagating math into them -- the precision level only
		// matters on the preshader output, which affects uniform buffer fetch bandwidth.  Allowing backward
		// precision would add complexity when dealing with aliases, as an alias could end up with different precision
		// than its underlying value, so if we change this behavior, that needs to be taken into account.
		return false;
	}

	switch (Value->Kind)
	{
		case MIR::VK_Extern:
		case MIR::VK_Call:
		case MIR::VK_PartialDerivative:
		case MIR::VK_TextureRead:
		case MIR::VK_ApplyAddressMode:
			// GPU-side leaves with implicit precision, or kinds where precision propagation isn't supported.
			// VK_PreshaderParameter and VK_PrimitiveUniform always have Analysis_PreshaderOffset set, and
			// will be handled by the condition above.
			return false;
		default:
			return true;
	}
}

// Whether this value's resolved Analysis_Half should be cast as a vote onto its operands.  Most float
// typed consumers vote; non-float ones (FSetMaterialOutput is void) carry no precision signal, and kinds
// that own their own precision channel (FTextureRead, FExtern, FCall, FPartialDerivative) don't drag their
// non-precision operands like TexCoord / function args alongside their resolved result precision.
static bool BackwardPass_VotesOnOperands(const MIR::FValue* Value)
{
	if (!Value->Type.IsFloat())
	{
		return false;
	}
	switch (Value->Kind)
	{
		case MIR::VK_TextureRead:
		case MIR::VK_Extern:
		case MIR::VK_Call:
		case MIR::VK_PartialDerivative:
			return false;
		default:
			return true;
	}
}

// Stamps a Full vote onto the texture coordinate operands of a texture fetch, so the whole subexpression feeding
// the coordinate is promoted to full precision by default (unless user markup overrides it).
static void BackwardPass_SeedTexCoordFull(MIR::FValue* Value)
{
	// The analytical derivatives are included alongside the coordinate itself.  MipValue is excluded -- it's a mip index, not a coordinate.
	MIR::FValue* Coords[3] = {};

	if (const MIR::FTextureRead* TextureRead = Value->As<MIR::FTextureRead>())
	{
		Coords[0] = TextureRead->TexCoord;
		Coords[1] = TextureRead->TexCoordDdx;
		Coords[2] = TextureRead->TexCoordDdy;
	}
	else if (const MIR::FVTPageTableRead* PageTableRead = Value->As<MIR::FVTPageTableRead>())
	{
		// Virtual texture fetches resolve their physical address on the page table read, so that's where the
		// authored coordinate lands; the FTextureRead that samples the physical page hangs off it.
		Coords[0] = PageTableRead->TexCoord;
		Coords[1] = PageTableRead->TexCoordDdx;
		Coords[2] = PageTableRead->TexCoordDdy;
	}
	else
	{
		return;
	}

	for (MIR::FValue* Coord : Coords)
	{
		// Constants adopt the precision of whatever they're used with, and non-float coordinates (integer texel
		// loads, or the LWC coordinate FApplyAddressMode demotes) have no half form to be promoted out of.
		if (Coord && Coord->Type.IsFloat() && !Coord->IsConstant())
		{
			Coord->PrecisionFlags |= MIR::EPrecisionFlags::BackwardVotedFull;
		}
	}
}

//////////////////////////////////////////////////////////////////////////////////////////
// Virtual texture stack bookkeeping
//////////////////////////////////////////////////////////////////////////////////////////

// Struct to hold source binding indices resolved from the virtual texture source during analysis.
// Which fields are meaningful depends on the source's ETypeKind.
struct FVTSourceBindingInfo
{
	int32 TextureUniformIndex = INDEX_NONE;
	int32 PreknownLayerIndex = INDEX_NONE;
	int32 PreknownPageTableIndex = INDEX_NONE;
	int32 PreallocatedStackTextureIndex = INDEX_NONE;
};

//////////////////////////////////////////////////////////////////////////////////////////
// FModuleAnalyzer
//////////////////////////////////////////////////////////////////////////////////////////

// It analyzes a value or instruction, performing semantic validation and side-effects execution.
//
// These analyze functions allow a value or instruction to perform non-trivial custom operations
// and validation. These operations may have side effects, such as setting state in
// CompilationOutput, allocating resources, etc. The reason these are done here (rather than at
// FValue emission time) is that only values which are *actually* used (not pruned as unused or
// optimized out) are analyzed. In other words, while implementing a value's analyze function, you
// are guaranteed that the value is needed in the final material.
//
// Only values that require this kind of post-emission validation or that generate sidecar
// resources should define Analyze functions. Otherwise, they can omit them.

// There are two types of analyze functions: Analyze() and AnalyzeInStage().
// - Analyze() is invoked once, regardless of which stage (vertex, pixel, or both) the value is
//   scheduled for. It runs before any per-stage logic.
// - Some values require all or part of their analysis logic to run per stage. These should
//   implement AnalyzeInStage() with that stage-specific logic.
//
// IMPORTANT: Only give a value AnalyzeInStage() if it needs per-stage analysis. If the logic is
// stage-agnostic, it belongs in Analyze(). A value can implement both Analyze() and
// AnalyzeInStage() if it needs general logic once and other logic per stage.
//
// # GraphProperties
// Analyze functions can set and read GraphProperty flags. These are per-(value, entry-point) bitflags that are
// automatically propagated as the IR graph is analyzed. When a value receives its Analyze() call,
// all its dependencies have already been analyzed, so it can freely inspect their GraphProperties
// for the current entry point. For example, it can verify that no other value sets a specific graph
// property upstream.
struct MIR::Internal::FModuleAnalyzer
{
	// Parameters this analysis run was started with.
	FAnalyzeModuleParams Params;

	// The destination module that will contain the result of material translation.
	MIR::FModule* Module{};

	FModuleAnalyzer(const FAnalyzeModuleParams& InParams, FModule& InModule)
		: Params(InParams)
		, Module(&InModule)
	{
	}

	// Preshader intermediate representation
	FPreshaderEmitter Preshader;

	// Entry point currently driving Analyze / AnalyzeInStage. INDEX_NONE outside an analyzer call.
	// Hooks read this to address per-entry-point linkage (graph properties, num users, blocks, ...).
	int32 CurrentEntryPointIndex{ INDEX_NONE };

	// Current position in the vertex interpolator allocation.
	int32 CurrentVertexInterpolatorPageIndex{ INDEX_NONE };
	int32 CurrentVertexInterpolatorSlotIndex{};

	// Maps default values to their default-value offset, as used in UniformExpressionSet (e.g. UniformExpressionSet.AddDefaultParameterValue() and UniformExpressionSet.FindOrAddNumericParameter()).
	TMap<UE::Shader::FValue, uint32> UniformPrimitiveDefaultValueOffsets{};

	// Translator specific structure during generation of VT stacks. This is later converted to FMaterialVirtualTextureStack entries in FUniformExpressionSet.
	// The equivalent in the old translator is FHLSLMaterialTranslator::FMaterialVTStackEntry.
	struct FVTStackEntry
	{
		MIR::FValue* TexCoord{};
		bool bGenerateFeedback{};
		TextureAddress AddressU{ TA_MAX };
		TextureAddress AddressV{ TA_MAX };
		MIR::FValue* MipValue{};
		ETextureMipValueMode MipValueMode{ TMVM_None };
		bool bIsAdaptive{};
		float AspectRatio{ 1.0f };
		int32 PreallocatedStackTextureIndex{ INDEX_NONE };
		MIR::ETypeKind TypeKind{ MIR::ETypeKind::Poison };
		MIR::FValue* SourceTextureUniformIndirect{};

		// First page table read acquired for this stack. Texture reads mapping to this stack repoint
		// their VTPageTable operand here so only one page table load is emitted per stack.
		MIR::FVTPageTableRead* CanonicalRead{};

		// Distinct texture source values that have reserved a layer on this stack. Used for capacity
		// checks before layers are actually allocated during texture read analysis.
		TArray<MIR::FValue const*, TInlineAllocator<VIRTUALTEXTURE_SPACE_MAXLAYERS>> ReservedTextureSources;

		// Material cache tag stack index (INDEX_NONE for non-material-cache stacks). Distinct tags never share a stack;
		// the layers of one tag do (they differ only by physical texture, resolved at lowering from the layer index).
		int32 MaterialCacheTagStackIndex{ INDEX_NONE };

		// Material cache binding primitive (null for non-material-cache stacks and for the implicit shaded primitive).
		// Two samples of one tag share a per-primitive page table only when they bind the same primitive, so the
		// primitive joins the match key. The layers of one tag carry the same primitive and still merge.
		MIR::FValue const* MaterialCachePrimitiveId{};
	};

	// VT stack entries during analysis. This is later converted to FMaterialVirtualTextureStack entries in FUniformExpressionSet.
	TArray<FVTStackEntry> VTStacks;

	// Per-kind running counters for texture collection type-prefix indices. Each counter is incremented as a new
	// collection uniform of that kind is registered, giving each collection its 0-based per-kind index without
	// scanning the UniformExpressionSet retrospectively.
	int32 NextVirtualCollectionTypePrefix{ 0 };
	int32 NextNonVirtualCollectionTypePrefix{ 0 };

	// Analyzer-side shorthand: resolves the source expression and subgraph that emitted Value via the
	// metadata builder, then forwards to the shared reporter. Keeps analyze-time call sites compact.
	void ReportError(const FValue* Value, FString Message)
	{
		const FMetadataBuilder::FValueSource Source = Params.MetadataBuilder->FindValueSource(Value);
		Internal::ReportError(Module, Source.Expression, Source.Subgraph, MoveTemp(Message));
	}

	// Returns the preallocated stack texture index for RVT sources whose layers are baked by the asset,
	// or INDEX_NONE for every other source kind. Unlike the rest of FVTSourceBindingInfo this does not
	// depend on analysis results, so it can be computed before the source value has been analyzed.
	int32 GetPreallocatedVTStackTextureIndex(MIR::FValue const* Source)
	{
		if (Source->IsA(MIR::VK_IndirectVTFromCollection))
		{
			return INDEX_NONE;
		}

		const MIR::ETypeKind SourceKind = Source->Type.GetKind();
		if (SourceKind != MIR::ETypeKind::RuntimeVirtualTexture && SourceKind != MIR::ETypeKind::AdaptiveRuntimeVirtualTexture)
		{
			return INDEX_NONE;
		}

		MIR::FTextureUniform const* VTUniform = Source->GetTextureUniform();
		checkf(VTUniform, TEXT("RuntimeVirtualTexture VT source must be an FTextureUniform"));
		if (VTUniform->VTLayerIndex == INDEX_NONE)
		{
			return INDEX_NONE;
		}

		// Layers are determined by the RVT asset and the stack is preallocated. A texture missing from the
		// referenced textures array is reported by TextureUniform_Analyze, so it's OK to degrade to INDEX_NONE here.
		return GetTextureReferenceIndex(VTUniform->Texture);
	}

	// Fills FVTSourceBindingInfo from the virtual texture source value based on the source's ETypeKind.
	// For indirect-VT-from-collection samples (the source is an FIndirectVTFromCollection, not an FTextureUniform),
	// Out is left in its default empty state since there is no per-layer UB texture parameter, and the layer index in
	// TextureVirtualSample is implicitly 0 — the runtime entry value carries the layer.
	void PopulateVTSourceBindingInfo(MIR::FValue const* Source, FVTSourceBindingInfo& Out)
	{
		if (Source->IsA(MIR::VK_IndirectVTFromCollection))
		{
			// No texture-uniform binding: the source is an FIndirectVTFromCollection instruction.
			return;
		}

		switch (Source->Type.GetKind())
		{
			case MIR::ETypeKind::VirtualTexture:
			{
				MIR::FTextureUniform const* TexUniform = Source->GetTextureUniform();
				checkf(TexUniform, TEXT("VirtualTexture VT source must be an FTextureUniform"));
				Out.TextureUniformIndex = TexUniform->Analysis_UniformIndex;
				break;
			}
			case MIR::ETypeKind::RuntimeVirtualTexture:
			case MIR::ETypeKind::AdaptiveRuntimeVirtualTexture:
			{
				MIR::FTextureUniform const* VTUniform = Source->GetTextureUniform();
				checkf(VTUniform, TEXT("RuntimeVirtualTexture VT source must be an FTextureUniform"));
				Out.TextureUniformIndex = VTUniform->Analysis_UniformIndex;
				Out.PreknownLayerIndex = VTUniform->VTLayerIndex;
				Out.PreknownPageTableIndex = VTUniform->VTPageTableIndex;
				Out.PreallocatedStackTextureIndex = GetPreallocatedVTStackTextureIndex(Source);
				break;
			}
			case MIR::ETypeKind::MeshPaintVirtualTexture:
			{
				// MeshPaint has no UB-allocated texture parameter, so no info to populate.
				break;
			}
			case MIR::ETypeKind::MaterialCacheVirtualTexture:
			{
				// Like MeshPaint, no UB-allocated per-layer texture parameter -- the per-primitive descriptor supplies the
				// page table. The tag stack index that keeps distinct tags on distinct VT stacks is resolved in
				// GetMaterialCacheVTStackTagIndex, not here.
				break;
			}
			default:
				checkf(false, TEXT("PopulateVTSourceBindingInfo: unsupported source ETypeKind"));
				break;
		}
	}

	// Returns the material cache tag stack index for MaterialCacheVirtualTexture sources, INDEX_NONE for every other
	// kind. Reads the emit-time registry (module user data) rather than FTextureUniform::Analysis_UniformIndex because
	// the pre-analysis merge in TryMergeVTPageTableRead calls FindVTStackForPageTableRead before the uniform has been
	// analyzed.
	int32 GetMaterialCacheVTStackTagIndex(MIR::FValue const* Source) const
	{
		if (Source->Type.GetKind() != MIR::ETypeKind::MaterialCacheVirtualTexture)
		{
			return INDEX_NONE;
		}

		MIR::FTextureUniform const* Uniform = Source->GetTextureUniform();
		checkf(Uniform, TEXT("MaterialCache VT source must resolve to an FTextureUniform"));
		return MIR::MaterialCacheGetUniformTagStackIndex(*Module, Uniform);
	}

	// Returns the primitive a material cache VT source binds, null for every other kind and for the implicit shaded
	// primitive (Parameters.PrimitiveId). Part of the stack match key: the per-primitive descriptor supplies the page
	// table, so samples binding different primitives must land on different stacks (mirrors legacy, whose stack key
	// hashes the page-table-uniform chunk with the primitive override embedded in it).
	static MIR::FValue const* GetMaterialCacheVTStackPrimitiveId(MIR::FValue const* Source)
	{
		MIR::FMaterialCacheTextureBinding const* Binding = Source->As<MIR::FMaterialCacheTextureBinding>();
		return Binding ? Binding->PrimitiveId : nullptr;
	}

	// Finds an existing VT stack the given page table read can share, or INDEX_NONE. The match key ignores
	// bGenerateFeedback (feedback is ORed across the stack) and the source texture itself (different textures
	// become layers of the shared stack). Stack acquisition and the pre-analysis merge in TryMergeVTPageTableRead
	// both go through this helper so their notion of "same stack" can never diverge.
	int32 FindVTStackForPageTableRead(MIR::FVTPageTableRead const& VTPageTableRead, const int32 PreallocatedStackTextureIndex) const
	{
		const MIR::ETypeKind SourceTypeKind = VTPageTableRead.TextureUniform->Type.GetKind();
		const int32 MaterialCacheTagStackIndex = GetMaterialCacheVTStackTagIndex(VTPageTableRead.TextureUniform);
		MIR::FValue const* MaterialCachePrimitiveId = GetMaterialCacheVTStackPrimitiveId(VTPageTableRead.TextureUniform);

		// Indirect-VT-from-collection sources carry their own per-collection page-table source and unpacking,
		// so two such samples can only share a stack if they reference the exact same source value.
		MIR::FValue const* SourceIndirect = MIR::As<MIR::FIndirectVTFromCollection>(VTPageTableRead.TextureUniform);

		for (int32 VTStackIndex = 0; VTStackIndex < VTStacks.Num(); ++VTStackIndex)
		{
			FVTStackEntry const& VTStack = VTStacks[VTStackIndex];

			const bool bStackIsFull =
				VTStack.ReservedTextureSources.Num() >= VIRTUALTEXTURE_SPACE_MAXLAYERS &&
				!VTStack.ReservedTextureSources.Contains(VTPageTableRead.TextureUniform);

			// TypeKind check keeps different VT variants (asset VT vs RVT vs adaptive RVT vs mesh-paint) on separate stacks
			// since they emit different HLSL, env defines, and uniform-buffer layouts.
			if (!bStackIsFull &&
				VTStack.TypeKind == SourceTypeKind &&
				VTStack.SourceTextureUniformIndirect == SourceIndirect &&
				VTStack.TexCoord == VTPageTableRead.TexCoord &&
				VTStack.AddressU == VTPageTableRead.AddressU &&
				VTStack.AddressV == VTPageTableRead.AddressV &&
				VTStack.MipValue == VTPageTableRead.MipValue &&
				VTStack.MipValueMode == VTPageTableRead.MipValueMode &&
				VTStack.bIsAdaptive == VTPageTableRead.IsAdaptive() &&
				VTStack.AspectRatio == VTPageTableRead.AspectRatio &&
				VTStack.PreallocatedStackTextureIndex == PreallocatedStackTextureIndex &&
				VTStack.MaterialCacheTagStackIndex == MaterialCacheTagStackIndex &&
				VTStack.MaterialCachePrimitiveId == MaterialCachePrimitiveId)
			{
				return VTStackIndex;
			}
		}

		return INDEX_NONE;
	}

	int32 AcquireVTStackIndex(MIR::FVTPageTableRead& VTPageTableRead, bool bGenerateFeedback, const int32 PreallocatedStackTextureIndex)
	{
		const int32 ExistingStackIndex = FindVTStackForPageTableRead(VTPageTableRead, PreallocatedStackTextureIndex);
		if (ExistingStackIndex != INDEX_NONE)
		{
			FVTStackEntry& VTStack = VTStacks[ExistingStackIndex];
			VTStack.bGenerateFeedback |= bGenerateFeedback;
			VTStack.ReservedTextureSources.AddUnique(VTPageTableRead.TextureUniform);
			return ExistingStackIndex;
		}

		// Add new VT stack entry
		FVTStackEntry& VTStack = VTStacks.AddDefaulted_GetRef();
		VTStack.MaterialCacheTagStackIndex = GetMaterialCacheVTStackTagIndex(VTPageTableRead.TextureUniform);
		VTStack.MaterialCachePrimitiveId = GetMaterialCacheVTStackPrimitiveId(VTPageTableRead.TextureUniform);
		VTStack.TexCoord = VTPageTableRead.TexCoord;
		VTStack.bGenerateFeedback = bGenerateFeedback;
		VTStack.AddressU = VTPageTableRead.AddressU;
		VTStack.AddressV = VTPageTableRead.AddressV;
		VTStack.MipValue = VTPageTableRead.MipValue;
		VTStack.MipValueMode = VTPageTableRead.MipValueMode;
		VTStack.bIsAdaptive = VTPageTableRead.IsAdaptive();
		VTStack.AspectRatio = VTPageTableRead.AspectRatio;
		VTStack.PreallocatedStackTextureIndex = PreallocatedStackTextureIndex;
		VTStack.TypeKind = VTPageTableRead.TextureUniform->Type.GetKind();
		VTStack.SourceTextureUniformIndirect = MIR::As<MIR::FIndirectVTFromCollection>(VTPageTableRead.TextureUniform);
		VTStack.CanonicalRead = &VTPageTableRead;
		VTStack.ReservedTextureSources.Add(VTPageTableRead.TextureUniform);

		const int32 NewStackIndex = Module->GetCompilationOutput().UniformExpressionSet.AddVTStack(PreallocatedStackTextureIndex);
		Module->AddVTStackTypeKind(VTStack.TypeKind);
		return NewStackIndex;
	}

		// Repoints TextureRead's page table operand to the canonical read of the VT stack it would acquire, if one
		// exists, so that a single page table load is emitted per VT stack. Must run before the operand is traversed
		// and counted by the analysis, while the duplicate read has contributed nothing to the user bookkeeping.
	void TryMergeVTPageTableRead(MIR::FTextureRead* TextureRead, MIR::EStage Stage)
	{
		if (!TextureRead->VTPageTable)
		{
			return;
		}

		MIR::FVTPageTableRead* PageTableRead = TextureRead->VTPageTable->As<MIR::FVTPageTableRead>();
		check(PageTableRead);

		const int32 PreallocatedStackTextureIndex = GetPreallocatedVTStackTextureIndex(PageTableRead->TextureUniform);
		const int32 VTStackIndex = FindVTStackForPageTableRead(*PageTableRead, PreallocatedStackTextureIndex);
		if (VTStackIndex == INDEX_NONE)
		{
			// No matching stack with a free slot exists yet, this read will acquire or create one during its own analysis.
			return;
		}

		FVTStackEntry& VTStack = VTStacks[VTStackIndex];
		check(VTStack.CanonicalRead);

		if (PageTableRead == VTStack.CanonicalRead)
		{
			// Already canonical. Refresh the stack feedback flag, since merges may have ORed bEnableFeedback
			// onto this read after the stack flag was last updated in the pixel stage.
			VTStack.bGenerateFeedback |= PageTableRead->bEnableFeedback && Stage == MIR::Stage_Pixel;
			return;
		}

		if ((PageTableRead->Flags & MIR::EValueFlags::AnalyzedInAllStagesMask) != MIR::EValueFlags::None)
		{
			// This read was already traversed and counted by the analysis, repointing now would corrupt the
			// NumUsers bookkeeping of its operands. Leave it as an independent read on the shared stack.
			return;
		}

		if (PageTableRead->TexCoordDdx != VTStack.CanonicalRead->TexCoordDdx || PageTableRead->TexCoordDdy != VTStack.CanonicalRead->TexCoordDdy)
		{
			// The stack match key ignores explicit derivatives, but folding reads with different gradients into
			// one page table load would change which derivatives drive the mip selection.
			return;
		}

		VTStack.ReservedTextureSources.AddUnique(PageTableRead->TextureUniform);
		VTStack.CanonicalRead->bEnableFeedback |= PageTableRead->bEnableFeedback;
		VTStack.bGenerateFeedback |= PageTableRead->bEnableFeedback && Stage == MIR::Stage_Pixel;
		TextureRead->VTPageTable = VTStack.CanonicalRead;
	}

	// Returns the index of the given texture in the material's referenced-textures array.
	// This is the index the texture streaming markup and FMaterialTextureInfo address textures by.
	//
	// TODO: this should *not* rely on MaterialInterface->GetDefaultTextureIdx, as this relies on CachedExpressionData
	//       which should be removed entirely. Instead, we should determine it here directly.
	int32 GetTextureReferenceIndex(UObject* TextureObject) const
	{
		return Params.MaterialInterface->GetDefaultTextureIdx(TextureObject);
	}

	int32 RegisterTextureUniform(
		FName Name,
		UObject* TextureObject,
		int32 TextureReferenceIndex,
		EMaterialValueType TextureValueType,
		int32 VTLayerIndex,
		EMaterialParameterAssociation Association = EMaterialParameterAssociation::GlobalParameter,
		int32 LayerIndex = INDEX_NONE,
		EMaterialSamplerType InSamplerType = SAMPLERTYPE_MAX)
	{
		check(VTLayerIndex <= UINT8_MAX);

		const FMaterialTextureParameterInfo TextureParameterInfo
		{
			.ParameterInfo            = { Name, Association, LayerIndex },
			.TextureIndex             = TextureReferenceIndex,
			.SamplerSource            = SSM_FromTextureAsset,
			.VirtualTextureLayerIndex = (uint8)VTLayerIndex,
			.bResolvedHalfPrecision   = IsLDRSamplerType(InSamplerType) && !IsHDRTexture(TextureObject),
		};

		const EMaterialTextureParameterType ParamType = TextureMaterialValueTypeToParameterType(TextureValueType);
		return Module->GetCompilationOutput().UniformExpressionSet.FindOrAddTextureParameter(ParamType, TextureParameterInfo);
	}

	int32 RegisterTextureExternalUniform(UTexture* TextureObject, int32 TextureReferenceIndex)
	{
		// It should not be possible to have nullptr here as we fail before translation
		check(TextureObject);

		const FMaterialExternalTextureParameterInfo ExternalTextureInfo
		{
			.ExternalTextureGuid = TextureObject->GetExternalTextureGuid(),
			.SourceTextureIndex = TextureReferenceIndex,
		};

		return Module->GetCompilationOutput().UniformExpressionSet.FindOrAddExternalTextureParameter(ExternalTextureInfo);
	}

	void AnalysisError_Analyze(MIR::FAnalysisError* AnalysisError)
	{
		MIR::Internal::ReportError(Module, AnalysisError->Expression, AnalysisError->Subgraph, AnalysisError->Message.ToString(), AnalysisError->ReportIndex);
	}

	void MaterialParameterCollection_Analyze(MIR::FMaterialParameterCollection* MaterialParameterCollection)
	{
		int32 CollectionIndex = Module->FindOrAddParameterCollection(MaterialParameterCollection->Collection);
		
		if (CollectionIndex == INDEX_NONE)
		{
			ReportError(MaterialParameterCollection, TEXT("Material references too many MaterialParameterCollections!  A material may only reference 2 different collections."));
		}

		MaterialParameterCollection->Analysis_CollectionIndex = CollectionIndex;
	}

	void PrimitiveUniform_Analyze(MIR::FPrimitiveUniform* PrimitiveUniform)
	{
		MIR::FPrimitive PrimitiveType = PrimitiveUniform->Type.GetPrimitive();
		FUniformExpressionSet& UniformExpressionSet = Module->GetCompilationOutput().UniformExpressionSet;

		// Declare the default value on the Uniform Expression Set and retrieve its uniform buffer offset.
		UE::Shader::FValue DefaultShaderValue = ConstantToShaderValue(PrimitiveUniform->DefaultConstant);

		uint32 DefaultValueOffset = 0;
		if (!MIR::Find(UniformPrimitiveDefaultValueOffsets, DefaultShaderValue, DefaultValueOffset))
		{
			DefaultValueOffset = UniformExpressionSet.AddDefaultParameterValue(DefaultShaderValue);
			UniformPrimitiveDefaultValueOffsets.Add(DefaultShaderValue, DefaultValueOffset);
		}

		// Determine the Material Parameter Type from the primitive uniform's type.
		// TODO: By the way material parameters work we are confined to only a very limited set of types that we could potentially support.
		//       We should rework the parameter system to accept any primitive type: for example, we should split parameters into "primitive" parameters
		//       and all other "object" (e.g. texture) parameters. Then make primitive parameter be of any primitive type and allocate them onto the
		//       uniform buffer efficiently.
		EMaterialParameterType MaterialParameterType;
		if (PrimitiveUniform->Type == MIR::FType::MakeFloatScalar())
		{
			MaterialParameterType = EMaterialParameterType::Scalar;
		}
		else if (PrimitiveUniform->Type == MIR::FType::MakeFloatVector(4))
		{
			MaterialParameterType = EMaterialParameterType::Vector;
		}
		else if (PrimitiveUniform->Type == MIR::FType::MakeDoubleVector(4))
		{
			MaterialParameterType = EMaterialParameterType::DoubleVector;
		}
		else if (PrimitiveUniform->Type == MIR::FType::MakeBoolScalar())
		{
			MaterialParameterType = EMaterialParameterType::StaticSwitch;
		}
		else if (PrimitiveUniform->Type == MIR::FType::MakeSubstrateToonProfileId())
		{
			MaterialParameterType = EMaterialParameterType::ToonProfile;
		}
		else
		{
			ReportError(PrimitiveUniform, FString::Printf(TEXT("Primitive uniforms can currently only be of these types: float, float4, double4, bool or ToonProfile. Specified type is '%s'."), *PrimitiveUniform->Type.GetSpelling()));
			return;
		}

		// Register the numeric parameter on the Uniform Expression Set.
		// A few important remarks and findings: FindOrAddNumericParameter` API should be improved upon. It has several "leaks":
		//    - It uses MaterialParameterXXX which are front-end concepts. It should instead have its own, decoupled way to specify a uniform, and the material should keep a "binding table" between material parameters (frontend) and uniform values (backend).
		//      This binding table would be generated by the translator and stored in MaterialCompilationOutput for instance.
		//    - With the change above, the Material runtime would "push" values to the uniform buffer, rather than the latter "pulling" from the Material, in a sort of backwards direction. (Things should always go one direction, from higher level to lower level).
		//    - UE::Shader::FValue isn't great either. It encompasses ALL possible values, coupling together primitive and "objects" for no reason. FindOrAddNumericParameter should take a "PrimitiveValue" as the default as it makes no sense to specify
		//      a non primitive Value here, or, even better, take no default value at all, and delegate it to the Material runtime to provide some value, default or overriden by the user. Another example of "backwards" dependency.
		PrimitiveUniform->Analysis_UniformIndex = UniformExpressionSet.FindOrAddNumericParameter(MaterialParameterType, { FName(PrimitiveUniform->Name), PrimitiveUniform->Association, PrimitiveUniform->LayerIndex }, DefaultValueOffset);

		// Allocate the space for the parameter on the uniform buffer.
		int32 PreshaderIndex = Preshader.AddValueInfo(PrimitiveUniform);
	 
		// Add the parameter evaluation to the uniform data.  Note that we don't know the used component count until the entire
		// tree has been processed, so the final component count is filled in during fixup.
		int32 ComponentCount = (MaterialParameterType == EMaterialParameterType::Vector || MaterialParameterType == EMaterialParameterType::DoubleVector) ? 4 : 1;
		UniformExpressionSet.AddNumericParameterEvaluation(PrimitiveUniform->Analysis_UniformIndex, PreshaderIndex, ComponentCount);
	}

	void TextureUniform_Analyze(MIR::FTextureUniform* TextureUniform)
	{
		if (TextureUniform->Type.IsMaterialCacheVirtualTexture())
		{
			// No backing UTexture and no UB texture parameter (so we skip the check(AssetTexture) path below). The tag
			// stack index was assigned at emit time; copy it onto the value here rather than at emit, where it would
			// participate in -- and corrupt -- the emitter's value dedup key.
			//
			// This must precede the referenced-texture resolution below: the uniform is emitted with a null
			// TextureObject, so that lookup yields INDEX_NONE and its guard would reject every material cache sample.
			// Analysis_TextureReferenceIndex stays at its emit-time INDEX_NONE, which is correct, there is no
			// referenced texture for the streaming markup to attribute a sample to.
			TextureUniform->Analysis_UniformIndex = MIR::MaterialCacheGetUniformTagStackIndex(*Module, TextureUniform);
			return;
		}

		const int32 TextureReferenceIndex = GetTextureReferenceIndex(TextureUniform->Texture);
		TextureUniform->Analysis_TextureReferenceIndex = TextureReferenceIndex;

		if (TextureReferenceIndex == INDEX_NONE)
		{
			ReportError(TextureUniform, FString::Printf(TEXT("Could not resolve referenced texture '%s'."), *GetNameSafe(TextureUniform->Texture)));
			return;
		}

		if (TextureUniform->Type.IsRuntimeVirtualTexture())
		{
			// RVT: layer index is baked by the asset. Forward SamplerType so RVT bindings get the same LDR/mediump classification as the sibling branches below
			TextureUniform->Analysis_UniformIndex = RegisterTextureUniform(FName(TextureUniform->Name), TextureUniform->Texture, TextureReferenceIndex, MCT_TextureVirtual, TextureUniform->VTLayerIndex, TextureUniform->Association, TextureUniform->LayerIndex, TextureUniform->SamplerType);
			return;
		}
		if (TextureUniform->Type.IsSparseVolumeTexture())
		{
			TextureUniform->Analysis_UniformIndex = RegisterTextureUniform(FName(TextureUniform->Name), TextureUniform->Texture, TextureReferenceIndex, MCT_SparseVolumeTexture, UINT8_MAX, TextureUniform->Association, TextureUniform->LayerIndex, TextureUniform->SamplerType);
			return;
		}

		UTexture* AssetTexture = Cast<UTexture>(TextureUniform->Texture);
		check(AssetTexture);
		EMaterialValueType TextureValueType = AssetTexture->GetMaterialType();
		if (TextureValueType == MCT_TextureVirtual && !TextureUniform->Type.IsVirtualTexture())
		{
			// Downgrade virtual texture to regular texture when virtual texture support is disabled.
			TextureValueType = MCT_Texture2D;
		}
		if (TextureValueType == MCT_TextureExternal)
		{
			TextureUniform->Analysis_UniformIndex = RegisterTextureExternalUniform(AssetTexture, TextureReferenceIndex);
		}
		else
		{
			TextureUniform->Analysis_UniformIndex = RegisterTextureUniform(FName(TextureUniform->Name), TextureUniform->Texture, TextureReferenceIndex, TextureValueType, UINT8_MAX, TextureUniform->Association, TextureUniform->LayerIndex, TextureUniform->SamplerType);
		}
	}

	void TextureCollectionUniform_Analyze(MIR::FTextureCollectionUniform* TextureCollectionUniform)
	{
		UTextureCollection* Collection = TextureCollectionUniform->TextureCollection;
		if (!Collection)
		{
			ReportError(TextureCollectionUniform, TEXT("Missing texture collection."));
			return;
		}

		TConstArrayView<TObjectPtr<UTextureCollection>> RefCollections = Params.MaterialInterface->GetReferencedTextureCollections();
		const int32 TextureCollectionIndex = RefCollections.Find(Collection);
		if (TextureCollectionIndex == INDEX_NONE)
		{
			ReportError(TextureCollectionUniform, FString::Printf(TEXT("Could not resolve referenced texture collection '%s'."), *Collection->GetName()));
			return;
		}

		FMaterialTextureCollectionParameterInfo Info;
		Info.ParameterInfo = FMemoryImageMaterialParameterInfo(FName(TextureCollectionUniform->ParameterName), TextureCollectionUniform->Association, TextureCollectionUniform->LayerIndex);
		Info.TextureCollectionIndex = TextureCollectionIndex;
		Info.bIsVirtualCollection = TextureCollectionUniform->bIsVirtualCollection;
	#if WITH_EDITORONLY_DATA
		Info.ShaderFrequencyMask = static_cast<EShaderFrequencyMask>(0);
	#endif

		FUniformExpressionSet& UES = Module->GetCompilationOutput().UniformExpressionSet;
		TextureCollectionUniform->Analysis_UniformIndex = UES.FindOrAddTextureCollectionParameter(Info);
		int32& TypePrefixCounter = TextureCollectionUniform->bIsVirtualCollection ? NextVirtualCollectionTypePrefix : NextNonVirtualCollectionTypePrefix;
		TextureCollectionUniform->Analysis_TypePrefixIndex = TypePrefixCounter++;

		if (TextureCollectionUniform->bIsVirtualCollection)
		{
			// The Material UB layout for virtual collections includes a packed-uniforms block whose presence is
			// gated by this define. See IndirectVirtualTextureCommon.ush.
			Module->AddIntegerEnvironmentDefine(FName(TEXT("TEXTURE_COLLECTION_PACKED_UNIFORMS")), 1);
		}
	}

	void PreshaderParameter_Analyze(MIR::FPreshaderParameter* Parameter)
	{
		FUniformExpressionSet& UniformExpressionSet = Module->GetCompilationOutput().UniformExpressionSet;

		// Get parameter name from source parameter
		FName SourceParameterName;
		EMaterialParameterAssociation SourceAssociation = EMaterialParameterAssociation::GlobalParameter;
		int32 SourceLayerIndex = INDEX_NONE;
		if (MIR::FTextureUniform* TextureUniform = Parameter->SourceParameter->As<MIR::FTextureUniform>())
		{
			SourceParameterName = FName{ TextureUniform->Name };
			SourceAssociation = TextureUniform->Association;
			SourceLayerIndex = TextureUniform->LayerIndex;
		}
		else
		{
			SourceParameterName = NAME_None;
		}

		// Make sure the parameter type is primitive
		MIR::FPrimitive PrimitiveType = Parameter->Type.GetPrimitive();

		// Only int, float and LWC parameters supported for now
		check(PrimitiveType.IsInteger() || PrimitiveType.IsAnyFloat());

		// Get Preshader2 type, and if it's an RVT double parameter, convert its type as LWC.  These are never read by
		// other non-uniforms, and so are directly stored as LWC by the op.
		EPreshader2Type Preshader2Type = FPreshaderEmitter::ToPreshader2Type(PrimitiveType.ScalarKind);

		if (Parameter->Opcode == EPreshader2Opcode::RuntimeVirtualTextureUniform && Preshader2Type == EPreshader2Type::Double)
		{
			Preshader2Type = EPreshader2Type::LWC;
		}

		int32 PreshaderIndex = Preshader.AddValueInfo(Parameter);

		const FHashedMaterialParameterInfo HashedSourceParameterInfo{ SourceParameterName, SourceAssociation, SourceLayerIndex };

		// UniformIndex argument only applies for RuntimeVirtualTextureUniform, but it's harmless to pass it in regardless.
		UE::Preshader2::EmitTextureOp(Preshader.Data, Parameter->Opcode,
			Preshader2Type, (uint8)PrimitiveType.NumComponents(), (uint16)PreshaderIndex,
			HashedSourceParameterInfo, Parameter->TextureIndex, Parameter->Payload.UniformIndex);
	}

	void SetMaterialOutput_Analyze(MIR::FSetMaterialOutput* SetMaterialOutput)
	{
		// If this output is evaluated in the vertex stage, ensure its input is also valid there.
		// Inputs marked "PixelStageOnly" cannot be used when generating vertex-stage code.
		if (SetMaterialOutput->Frequency == MIR::EMaterialOutputFrequency::PerVertex && SetMaterialOutput->Arg &&
			SetMaterialOutput->Arg->HasAccumulatedGraphProperties(MIR::EGraphProperties::PixelStageOnly, CurrentEntryPointIndex))
		{
			ReportError(SetMaterialOutput->Arg, FString::Printf(TEXT("Input to output '%s' is not available during the vertex stage."), *SetMaterialOutput->Name));
			return;
		}

		// Normal output cannot read the pixel normal.
		if (SetMaterialOutput->Property == EMaterialProperty::MP_Normal && SetMaterialOutput->Arg &&
			SetMaterialOutput->Arg->HasAccumulatedGraphProperties(MIR::EGraphProperties::ReadsPixelNormal, CurrentEntryPointIndex))
		{
			ReportError(SetMaterialOutput->Arg, TEXT("Normal depends on, or is evaluated together with, a value that reads the PixelNormal, which is only available after the Normal is applied."));
			return;
		}

		// Register the material output argument into the module. This "declares" the final output value of a material property.
		if (SetMaterialOutput->Property < MP_MaterialAttributes)
		{
			Module->SetPropertyValue(SetMaterialOutput->Property, SetMaterialOutput->Arg);
		}
	}

	void Extern_Analyze(MIR::FExtern* Extern)
	{
		MIR::FExternAnalysisContext Context = {
			.MaterialInterface = Params.MaterialInterface,
			.Module = Module,
			.BuildUserData = Params.BuildUserData,
			.MetadataBuilder = Params.MetadataBuilder,
			.Extern_Internal = Extern,
		};
		Extern->Analyze(Context);
	}

	void GetVertexInterpolator_Analyze(MIR::FGetVertexInterpolator* GetVertexInterpolator)
	{
		// Record in the compilation output that the material is using vertex interpolators
		Module->GetCompilationOutput().bUsesVertexInterpolator = true;

		// Since this value is being analyzed it means it is actually used by the material to compute some output.
		// Push its paired set instruction to the list of vertex stage entry points to make it enabled and visible, so that it gets analyzed too.
		Module->GetEntryPoint(MIR::EStage::Stage_Vertex).Outputs.AddUnique(GetVertexInterpolator->SetInstr);
	}

	void SetVertexInterpolator_Analyze(MIR::FSetVertexInterpolator* SetVertexInterpolator)
	{
		const int32 NumComponents = SetVertexInterpolator->Arg->Type.GetPrimitive().NumComponents();
		check(NumComponents <= MIR::FSetVertexInterpolator::MaxNumComponents);
		Module->GetStatistics().NumUsedVertexInterpolatorScalars += NumComponents;

		// Allocate one component at a time because a value can cross page boundaries.
		for (int32 ComponentIndex = 0; ComponentIndex < NumComponents; ++ComponentIndex)
		{
			if (CurrentVertexInterpolatorPageIndex != INDEX_NONE && CurrentVertexInterpolatorSlotIndex < Params.NumVertexInterpolatorSlotsPerPage)
			{
				SetVertexInterpolator->Analysis_ComponentAllocations[ComponentIndex] = { IntCastChecked<uint8>(CurrentVertexInterpolatorPageIndex), IntCastChecked<uint8>(CurrentVertexInterpolatorSlotIndex++) };
				continue;
			}

			++CurrentVertexInterpolatorPageIndex;

			// TexCoords and custom interpolators share pages, so skip occupied TexCoord pages.
			while (CurrentVertexInterpolatorPageIndex < Params.MaxNumVertexInterpolatorPages
				&& (Module->GetStatistics().InterpolatedTexCoordsMask & (1u << CurrentVertexInterpolatorPageIndex)) != 0)
			{
				++CurrentVertexInterpolatorPageIndex;
			}

			if (CurrentVertexInterpolatorPageIndex >= Params.MaxNumVertexInterpolatorPages)
			{
				ReportError(SetVertexInterpolator, FString::Printf(TEXT("Maximum number of vertex interpolator pages exceeded (%d / %d pages)."), CurrentVertexInterpolatorPageIndex + 1, Params.MaxNumVertexInterpolatorPages));
				return;
			}

			CurrentVertexInterpolatorSlotIndex = 0;
			SetVertexInterpolator->Analysis_ComponentAllocations[ComponentIndex] = { IntCastChecked<uint8>(CurrentVertexInterpolatorPageIndex), IntCastChecked<uint8>(CurrentVertexInterpolatorSlotIndex++) };
		}
	}

	void Call_Analyze(MIR::FCall* Call)
	{
		if (Call->Function->UniqueId == 0)
		{
			const MIR::FFunctionHLSL* FunctionHLSL = static_cast<const MIR::FFunctionHLSL*>(Call->Function);
			Module->AddFunctionHLSL(FunctionHLSL);
			uint32 UniqueId = Module->GetFunctionHLSLs().Num();
			check(UniqueId <= UINT16_MAX);
			Call->Function->UniqueId = UniqueId;
		}
	}

	void Extern_AnalyzeInStage(MIR::FExtern* Extern, MIR::EStage Stage)
	{
		MIR::FExternAnalysisContext Context = {
			.MaterialInterface = Params.MaterialInterface,
			.Module = Module,
			.BuildUserData = Params.BuildUserData,
			.MetadataBuilder = Params.MetadataBuilder,
			.Extern_Internal = Extern,
		};
		Extern->AnalyzeInStage(Context, Stage);

		Module->AddEstimatedTextureSamples(Stage, Extern->GetInfo().EstimatedTextureSamples);
	}

	void PartialDerivative_AnalyzeInStage(MIR::FPartialDerivative* PartialDerivative, MIR::EStage Stage)
	{
		if (Stage == MIR::Stage_Vertex)
		{
			ReportError(PartialDerivative, FString::Printf(TEXT("Screen-space partial derivative DD%c cannot be computed in the vertex stage."), 'X' + (int32)PartialDerivative->Axis));
		}
	}

	void Call_AnalyzeInStage(MIR::FCall* Call, MIR::EStage Stage)
	{
		Call->Function->Analysis_CallStageMask |= MIR::StageToMask(Stage);
	}

	void TextureUniform_AnalyzeInStage(MIR::FTextureUniform* TextureUniform, MIR::EStage Stage)
	{
		if (TextureUniform->Type.IsMaterialCacheVirtualTexture())
		{
			// There is no UB texture parameter slot, so we do not call AddTextureShaderFrequencyMask. Only the vertex-stage
			// usage matters -- it drives whether the tag's page-table uniform is included in the compact VS uniform buffer
			// (ports the legacy VS frequency fixup). Pixel/compute leave the mask at 0 for byte parity of the serialized mask.
			// The index is INDEX_NONE for a uniform whose tag stack was never registered at emit time, which must not index
			// MaterialCacheTagStacks. Note the asset-backed path below does not guard its own Analysis_UniformIndex: an
			// asset-backed uniform always has a UB parameter slot by the time it is analyzed, whereas an unregistered tag
			// stack is reachable here because MaterialCacheGetUniformTagStackIndex is documented to return INDEX_NONE.
			const int32 TagStackIndex = TextureUniform->GetMaterialCacheTagStackIndex();
			if (Stage == MIR::Stage_Vertex && TagStackIndex != INDEX_NONE)
			{
				Module->GetCompilationOutput().UniformExpressionSet.AddMaterialCacheTagStackShaderFrequencyMask(
					TagStackIndex,
					StageToShaderFrequencyMask(Stage)
				);
			}
			return;
		}

		if (TextureUniform->Analysis_UniformIndex < 0)
		{
			// TextureUniform_Analyze reported an error and never registered this uniform.
			return;
		}

		EMaterialTextureParameterType ParamType;
		switch (TextureUniform->Type.GetKind())
		{
			case MIR::ETypeKind::Texture2D:			    ParamType = EMaterialTextureParameterType::Standard2D;   break;
			case MIR::ETypeKind::TextureCube:		    ParamType = EMaterialTextureParameterType::Cube;         break;
			case MIR::ETypeKind::Texture2DArray:	    ParamType = EMaterialTextureParameterType::Array2D;      break;
			case MIR::ETypeKind::TextureCubeArray:	    ParamType = EMaterialTextureParameterType::ArrayCube;    break;
			case MIR::ETypeKind::Texture3D:			    ParamType = EMaterialTextureParameterType::Volume;       break;
			case MIR::ETypeKind::SparseVolumeTexture:   ParamType = EMaterialTextureParameterType::SparseVolume; break;
			case MIR::ETypeKind::VirtualTexture:	    ParamType = EMaterialTextureParameterType::Virtual;      break;
			case MIR::ETypeKind::RuntimeVirtualTexture: ParamType = EMaterialTextureParameterType::Virtual;      break;
			default:
				return;
		}

		Module->GetCompilationOutput().UniformExpressionSet.AddTextureShaderFrequencyMask(
			ParamType,
			TextureUniform->Analysis_UniformIndex,
			StageToShaderFrequencyMask(Stage)
		);
	}

	void TextureCollectionUniform_AnalyzeInStage(MIR::FTextureCollectionUniform* TextureCollectionUniform, MIR::EStage Stage)
	{
		if (TextureCollectionUniform->Analysis_UniformIndex < 0)
		{
			return;
		}
		Module->GetCompilationOutput().UniformExpressionSet.AddTextureCollectionShaderFrequencyMask(
			TextureCollectionUniform->Analysis_UniformIndex,
			StageToShaderFrequencyMask(Stage)
		);
	}

	void VTPageTableRead_AnalyzeInStage(MIR::FVTPageTableRead* VTPageTableRead, MIR::EStage Stage)
	{
		check(VTPageTableRead->TextureUniform);

		// Only support GPU feedback from pixel shader
		const bool bGenerateFeedback = VTPageTableRead->bEnableFeedback && Stage == MIR::Stage_Pixel;

		const int32 PreallocatedStackTextureIndex = GetPreallocatedVTStackTextureIndex(VTPageTableRead->TextureUniform);
		const int32 VTStackIndex = AcquireVTStackIndex(*VTPageTableRead, bGenerateFeedback, PreallocatedStackTextureIndex);
		VTPageTableRead->VTStackIndex = VTStackIndex;

		// Mark the VT stack as used in this stage. The per-layer texture parameter bindings and frequency masks
		// are pushed by the texture reads that consume this page table result (see TextureRead_AnalyzeInStage),
		// since multiple reads with different textures may share this one page table read.
		EShaderFrequencyMask const FrequencyMask = StageToShaderFrequencyMask(Stage);
		Module->GetCompilationOutput().UniformExpressionSet.AddVTStackShaderFrequencyMask(VTStackIndex, FrequencyMask);
	}

	void TextureRead_AnalyzeInStage(MIR::FTextureRead* TextureRead, MIR::EStage Stage)
	{
		Module->AddEstimatedTextureSamples(Stage, 1);

		// Only virtual texture reads need per-stage analysis: they bind their physical texture parameter and
		// claim a layer on the VT stack acquired by their page table read operand.
		if (!TextureRead->VTPageTable)
		{
			return;
		}

		MIR::FVTPageTableRead const* VTPageTableRead = TextureRead->VTPageTable->As<MIR::FVTPageTableRead>();
		check(VTPageTableRead);

		// Binding info comes from this read's own texture, which may differ from the page table read's texture
		// when multiple reads share one canonical page table read.
		FVTSourceBindingInfo BindingInfo;
		PopulateVTSourceBindingInfo(TextureRead->TextureUniform, BindingInfo);

		// Operands are analyzed before the instructions using them, so the page table read's stack index is valid here.
		const int32 VTStackIndex = VTPageTableRead->VTStackIndex;

		FUniformExpressionSet& UniformExpressionSet = Module->GetCompilationOutput().UniformExpressionSet;

		EShaderFrequencyMask const FrequencyMask = StageToShaderFrequencyMask(Stage);
		if (BindingInfo.TextureUniformIndex != INDEX_NONE)
		{
			UniformExpressionSet.AddTextureShaderFrequencyMask(EMaterialTextureParameterType::Virtual, BindingInfo.TextureUniformIndex, FrequencyMask);
		}

		if (BindingInfo.PreknownLayerIndex != INDEX_NONE && BindingInfo.TextureUniformIndex != INDEX_NONE)
		{
			// RVT case: the layer index in the VT stack is pre-baked by the asset.
			TextureRead->VTPageTableIndex = BindingInfo.PreknownPageTableIndex;
			UniformExpressionSet.SetVTLayer(VTStackIndex, BindingInfo.PreknownLayerIndex, BindingInfo.TextureUniformIndex);
		}
		else if (BindingInfo.TextureUniformIndex != INDEX_NONE)
		{
			// Asset virtual texture case: assign or reuse a layer for this texture parameter.
			int32 AcquiredVTLayerIndex = UniformExpressionSet.GetVTStack(VTStackIndex).FindLayer(BindingInfo.TextureUniformIndex);
			if (AcquiredVTLayerIndex == INDEX_NONE)
			{
				AcquiredVTLayerIndex = UniformExpressionSet.AddVTLayer(VTStackIndex, BindingInfo.TextureUniformIndex);
			}
			TextureRead->VTPageTableIndex = AcquiredVTLayerIndex;
		}
		else
		{
			TextureRead->VTPageTableIndex = 0;
		}
	}

		// Performs stage-agnostic analysis on the given value.
	void Analyze(MIR::FValue* Value)
	{
		#define EXPAND_CASE(ValueType) \
			case MIR::VK_##ValueType: \
			{ \
				ValueType##_Analyze(static_cast<MIR::F##ValueType*>(Value)); \
				break; \
			}

		// IMPORTANT: Before adding a case here, read the FModuleAnalyzer documentation.
		switch (Value->Kind)
		{
			EXPAND_CASE(AnalysisError);
			EXPAND_CASE(MaterialParameterCollection);
			EXPAND_CASE(PrimitiveUniform);
			EXPAND_CASE(TextureUniform);
			EXPAND_CASE(TextureCollectionUniform);
			EXPAND_CASE(PreshaderParameter);
			EXPAND_CASE(SetMaterialOutput);
			EXPAND_CASE(Extern);
			EXPAND_CASE(GetVertexInterpolator);
			EXPAND_CASE(SetVertexInterpolator);
			EXPAND_CASE(Call);
			default: break;
		}

		#undef EXPAND_CASE

		// Precision resolution must run before AnalyzeForPreshader so that the preshader fixup pass downstream
		// (FPreshaderEmitter::PreshaderFixup) can see Analysis_Half on PreshaderOut values to split the buffer
		// into full and half regions.
		ResolveAnalysisPrecision(Value, Params.bDefaultParametersHalf);

		AnalyzeForPreshader(&Preshader, Value);
	}

		// Performs stage-specific analysis on the given value, if the value kind requires some.
	void AnalyzeInStage(MIR::FValue* Value, MIR::EStage Stage)
	{
		#define EXPAND_CASE(ValueType) \
		case MIR::VK_##ValueType: \
		{ \
			ValueType##_AnalyzeInStage(static_cast<MIR::F##ValueType*>(Value), Stage); \
			break; \
		}

		// IMPORTANT: Before adding a case here, read the FModuleAnalyzer documentation.
		switch (Value->Kind)
		{
			EXPAND_CASE(Extern);
			EXPAND_CASE(PartialDerivative);
			EXPAND_CASE(Call);
			EXPAND_CASE(TextureUniform);
			EXPAND_CASE(TextureCollectionUniform);
			EXPAND_CASE(VTPageTableRead);
			EXPAND_CASE(TextureRead);
			default: break;
		}

		#undef EXPAND_CASE
	}

		// Re-runs the preshader "fringe" marking (the operand walk in AnalyzeForPreshader that materializes uniform
		// operands of non-uniform values as PreshaderOut).  The graph crawl calls this on each iteration that adds
		// new live components to an aggregate or other value types with HasPerComponentUses.  Idempotent (harmless to
		// call multiple times on the same Value).
	void MarkLivePreshaderFringe(MIR::FValue* Value)
	{
		MarkPreshaderOutFringe(&Preshader, Value);
	}

	// Starting from the output instructions of each entry point, crawl the IR graph backwards in order
	// to let each value analyze itself. A value is analyzed only after all its dependencies (its uses)
	// have been analyzed first, so that when a value is analyzed it is guaranteed to have all the information
	// to properly analyze itself.
	// In this step is performed semantic analysis, where a value can potentially throw new errors depending
	// on the semantic context it is placed in (for instance, an instruction can be executed only in
	// specific stages will throw an error if it finds itself being executed in an incorrect stage.
	//
	// Single iteration of the analysis pass driven by Step_AnalyzeLiveGraphValues: process the (value, requested-component-mask)
	// pair currently on top of DependencyStack and either defer it (if it has uncovered deps) or finalize it.
	//
	// Defer path: any use whose requested components aren't yet live in this entry point gets pushed onto the stack
	// with the missing component mask, and we leave the original entry on the stack to be re-processed later.
	// Per-entry-point storage is allocated lazily for those uses.
	//
	// Commit path (all deps resolved): pops the entry, then for the components newly added in this iteration:
	//   - propagates dependency graph properties into the consumer's Linkage[EntryPoint].GraphProperties.
	//   - bumps each dependency's Linkage[EntryPoint].NumUsers by one per emitted use edge.
	//   - runs Analyze() once per value and AnalyzeInStage() once per (value, stage).
	//   - folds the visited components into this value's live mask in this entry point.
	//
	// Per-iteration accounting: aggregate Composite (and other HasPerComponentUses kinds) re-contributes uses on
	// every iteration that adds new components, while fixed-arity kinds contribute exactly once on their first
	// iteration, so the sum across iterations equals one full walk over the consumer's final LiveComponentMask,
	// which is what the link step replays.
	void AnalyzeTopDependency(TArray<TPair<MIR::FValue*, MIR::FComponentMask>>& DependencyStack, int32 EntryPointIndex)
	{
		// Returns the components of Value that the analysis pass has already covered, accounting for non-instructions
		// that don't have per-entry-point linkage. Instructions report their accumulated LiveComponentMask; non-instructions are
		// atomic and use IsAnalyzed(Stage) as the marker (per-stage so a value reached from multiple entry points is
		// popped in each one).
		auto GetVisitedComponents = +[](const MIR::FValue* Value, int32 EntryPointIndex, MIR::EStage Stage) -> MIR::FComponentMask
		{
			return MIR::AsInstruction(Value)
				? Value->GetLiveComponents(EntryPointIndex)
				: Value->IsAnalyzed(Stage) ? MIR::AllComponentsMask : 0;
		};

		MIR::FModule::FEntryPoint& EntryPoint = Module->GetEntryPoint(EntryPointIndex);
		const MIR::EStage Stage = EntryPoint.Stage;
		const MIR::EValueFlags StageFlag = MIR::EValueFlags(1 << (int32)Stage);

		// Refer to the stack top value/component mask.
		MIR::FValue* TopValue = DependencyStack.Last().Key;
		MIR::FComponentMask TopMask = DependencyStack.Last().Value;

		if (TopValue->IsInvalid())
		{
			Module->AddError(nullptr, TEXT("Internal translator error: FInvalid reached IR-graph analysis. The material could not be translated."));
			DependencyStack.Reset();
			return;
		}

		// Retrieve the mask of components currently visited for current value in this stage.
		// Note: these were made live in previous iterations on this value.
		const MIR::FComponentMask AllComponentsVisited = GetVisitedComponents(TopValue, EntryPointIndex, Stage);

		// Compute the mask of components to analyze in this iteration.
		const MIR::FComponentMask NewComponentsToVisit = TopMask & ~AllComponentsVisited;

		// If mask is empty, components have already been processed due to this value having multiple users.
		if (NewComponentsToVisit == 0)
		{
			DependencyStack.Pop();
			return;
		}

		// Virtual texture reads repoint their page table operand onto the owning VT stack's canonical read
		// before the operand is pushed and counted, so duplicate page table loads for the same stack are
		// never traversed, linked, or lowered.
		if (MIR::FTextureRead* TextureRead = MIR::As<MIR::FTextureRead>(TopValue))
		{
			TryMergeVTPageTableRead(TextureRead, Stage);
		}

		// For each use this value has in current stage, make sure the use components we're interested in
		// have been analyzed, otherwise push the dependency on the stack and bail out.
		TConstArrayView<MIR::FValue*> Uses = TopValue->GetUsesInStage(Stage);
		for (int32 UseIndex = 0; UseIndex < Uses.Num(); ++UseIndex)
		{
			// Some uses may be null. Ignore them.
			MIR::FValue* UseValue = Uses[UseIndex];
			if (!UseValue)
			{
				continue;
			}

			// Get the mask of the new components we need from this use, early out if no components are needed.
			const MIR::FComponentMask UseComponentsNeeded = TopValue->GetMaskReadFromUse(UseIndex, NewComponentsToVisit);
			if (UseComponentsNeeded == 0)
			{
				continue;
			}

			// Make sure the use, if it's an instruction, has a chance to allocate its per-entry-point linkage data.
			if (MIR::FInstruction* UseInstr = MIR::AsInstruction(UseValue))
			{
				UseInstr->AllocatePerEntryPointStorage(Module->GetNumEntryPoints(), Module->GetAllocator());
			}

			// Compute the components that we need from this use but haven't been analyzed yet.
			const MIR::FComponentMask UseComponentsNeededAndMissing = UseComponentsNeeded & ~GetVisitedComponents(UseValue, EntryPointIndex, Stage);
			if (UseComponentsNeededAndMissing != 0)
			{
				// Some component needs analysis. Push the dependency.
				DependencyStack.Push({ UseValue, UseComponentsNeededAndMissing });
			}
		}

		// If some new dependency were pushed, defer this entry until they all return.
		if (DependencyStack.Last().Key != TopValue)
		{
			return;
		}

		// All dependencies are resolved; we're ready to process the requested components for this value.
		DependencyStack.Pop();

		MIR::FInstruction* TopInstr = MIR::AsInstruction(TopValue);

		// In some cases (e.g. Aggregate composites) the set of uses the value has depends on its component mask, which
		// in turn depends on its uses. This is so that we can accurately identify what components of the composites are
		// truly needed and dead code the rest. For example, an aggregate branch will tell its true/false values to not
		// compile the attributes that aren't really requested downstream. This is done for performance, but more importantly
		// to accurately propagate the graph properties through the graph and avoid cases where the translator rejects
		// a graph that would have otherwise been valid with more granular analysis.
		if (AllComponentsVisited == 0 || TopValue->HasPerComponentUses())
		{
			// A Nop's uses are analyzed but never evaluated, so its edges must not be counted here.
			// Analyze the subgraph, but don't count the edge.
			const bool bTopIsNop = TopValue->As<MIR::FNop>() != nullptr;

			// Propagate the graph properties from the use components we haven't seen yet and
			// increment each use users counter (necessary for accurate instruction linking).
			MIR::EGraphProperties Properties = MIR::EGraphProperties::None;
			for (int32 UseIndex = 0; UseIndex < Uses.Num(); ++UseIndex)
			{
				// Some uses may be null. Ignore them.
				MIR::FValue* UseValue = Uses[UseIndex];
				if (!UseValue)
				{
					continue;
				}

				// Get the mask of the new components we need from this use, early out if no components are needed.
				const MIR::FComponentMask UseComponentsNeeded = TopValue->GetMaskReadFromUse(UseIndex, NewComponentsToVisit);
				if (UseComponentsNeeded == 0)
				{
					continue;
				}

				// Propagate the graph properties from the use.
				Properties |= UseValue->GetAccumulatedGraphProperties(EntryPointIndex);

				// Update the number of users the use has, if it's an instruction.
				if (!bTopIsNop)
				{
					if (MIR::FInstruction* UseInstr = MIR::AsInstruction(UseValue))
					{
						UseInstr->Linkage[EntryPointIndex].NumUsers += 1;
					}
				}
			}
			if (TopInstr)
			{
				TopInstr->Linkage[EntryPointIndex].GraphProperties |= Properties;
			}
		}

		// Some instructions (e.g. SetMaterialOutput) need to have this information.
		CurrentEntryPointIndex = EntryPointIndex;

		// If value hasn't been analyzed in any stage yet, do so.
		if ((TopValue->Flags & MIR::EValueFlags::AnalyzedInAllStagesMask) == MIR::EValueFlags::None)
		{
			Analyze(TopValue);
		}
		else if (TopValue->HasPerComponentUses() || TopValue->IsA(MIR::VK_StageSwitch))
		{
			// Need to re-run preshader fringe analysis logic when a value accrues new live operands, as the Analyze call
			// only runs the first time the value is encountered, and PreshaderOut markup will have been skipped for operands
			// that appeared to have been pruned at the time of the initial Analyze call. Two kinds accrue operands that way:
			// an aggregate (or any value with HasPerComponentUses), as new components become live, and a StageSwitch, whose
			// dep set is per-stage (see GetUsesInStage) so the arms of the stages not yet walked had not been analyzed yet.
			MarkLivePreshaderFringe(TopValue);
		}

		// If value hasn't been analyzed in this stage yet, do so.
		if (!TopValue->HasFlags(StageFlag))
		{
			AnalyzeInStage(TopValue, Stage);
		}

		// Mark the value as being analyzed in this stage.
		TopValue->SetFlags(StageFlag);

		// New components visited. Update the live component mask on this value (if an instruction).
		if (TopInstr)
		{
			TopInstr->Linkage[EntryPointIndex].LiveComponentMask |= NewComponentsToVisit;
		}
	}

	// Semantic analysis pass over the live IR graph.
	//
	// Per entry point, walks back from the entry-point outputs through use edges at component-mask granularity:
	// mask-aware kinds (aggregate Composite, Subscript, Branch) drag in only the components their consumers
	// actually read, so dead lanes never reach the analyzer or the codegen.
	//
	// Entry points are processed in reverse execution order (vertex last) because some vertex-stage values
	// depend on what pixel/compute analysis decided (e.g. a CustomizedUV becomes dead in vertex if it's not
	// interpolated to any pixel-stage consumer).
	//
	// Per (instruction, entry point) it records:
	//   - LiveComponentMask  : the union of bits any consumer demanded.
	//   - NumUsers           : edge count the link step will tick down via NumProcessedUsers.
	//   - GraphProperties    : OR-merge of dependency-side graph properties (PixelStageOnly, ReadsPixelNormal, ...).
	//
	// It also runs the per-kind analyzer hooks: Analyze() once per value (across all entry points) and
	// AnalyzeInStage() once per (value, stage). Hooks are responsible for any sidecar state needed by later
	// phases: uniform parameter registration, preshader emission, virtual-texture stack setup, etc.
	//
	// Returns whether the module is still valid (no fatal errors were raised by the analysis).
	bool Step_AnalyzeLiveGraphValues()
	{
		// Several vertex-stage values (interpolators, customized UVs) depend on the analysis results of pixel/compute
		// stages, so process stages in reverse execution order (vertex last).
		MIR::TTemporaryArray<int32> SortedEntryPointIndices { Module->GetNumEntryPoints() };
		for (int32 i = 0; i < Module->GetNumEntryPoints(); ++i)
		{
			SortedEntryPointIndices[i] = i;
		}
		SortedEntryPointIndices.StableSort([this](int32 A, int32 B)
		{
			return Module->GetEntryPoint(A).Stage > Module->GetEntryPoint(B).Stage;
		});

		TArray<TPair<MIR::FValue*, MIR::FComponentMask>> DependencyStack{};

		for (int32 EntryPointIndex : SortedEntryPointIndices)
		{
			// Stop crawling further entry points once analysis has failed.
			if (!Module->IsValid())
			{
				break;
			}

			MIR::FModule::FEntryPoint& EntryPoint = Module->GetEntryPoint(EntryPointIndex);

			FMemMark MemMark { FMemStack::Get() };
			DependencyStack.Reset();

			// Remove instructions from the given entry point outputs that, due to semantic analysis of previous other, are found not to contribute to the end result.
			// @massimo.tristano hoist this logic out of the analyzer into the translator driver or generalize the condition that decides which outputs are removed
			if (EntryPoint.Stage == MIR::Stage_Vertex)
			{
				EntryPoint.Outputs.RemoveAllSwap([this](const MIR::FInstruction* Instr)
				 {
					 const MIR::FSetMaterialOutput* SetMaterialOutput = MIR::As<MIR::FSetMaterialOutput>(Instr);
					 return SetMaterialOutput
						 && IsMaterialPropertyCustomizedUV(SetMaterialOutput->Property)
						 && (Module->GetStatistics().InterpolatedTexCoordsMask & (1u << (SetMaterialOutput->Property - MP_CustomizedUVs0))) == 0;
				 });
			}

			// Some final-stage outputs must be ordered (e.g. Normal before properties that may read it back); a stable
			// sort by output priority then name preserves authored order otherwise.
			Algo::StableSort(EntryPoint.Outputs, [](const MIR::FInstruction* A, const MIR::FInstruction* B)
			{
				int32 PriorityA = A->GetOutputPriority();
				int32 PriorityB = B->GetOutputPriority();
				return PriorityA != PriorityB ? PriorityA < PriorityB : A->GetName() < B->GetName();
			});

			// Push the entry point outputs as the roots from which to start the IR graph crawling.
			for (MIR::FInstruction* Output : EntryPoint.Outputs)
			{
				Output->AllocatePerEntryPointStorage(Module->GetNumEntryPoints(), Module->GetAllocator());
				DependencyStack.Push({ Output, MIR::AllComponentsMask });
			}

			// Crawl and analyze each live value in the IR graph by draining the dependency stack. When a value is considered
			// for analysis, first all its uses must have been processed. If not, they're pushed onto the dependency stack
			// and the cycle repets.
			while (!DependencyStack.IsEmpty())
			{
				AnalyzeTopDependency(DependencyStack, EntryPointIndex);
			}
		}

		return Module->IsValid();
	}

	// Collects every value reachable from the entry-point outputs in forward dependency order (operands before
	// the values that use them). The result is shared by the backward precision pass (which walks it in reverse)
	// and the texture-read reconcile pass (which walks it forward). This way the traversal is only built once
	// TODO:  Could potentially build this array in the original analysis pass, to save a bit of perf.
	void CollectForwardDependencies(TArray<MIR::FValue*>& OutOrder) const
	{
		OutOrder.Reset();

		if (!Module)
		{
			return;
		}

		TSet<const MIR::FValue*> Visited;

		struct FStackFrame
		{
			MIR::FValue* Value;
			int32 NextChildIndex;
		};
		TArray<FStackFrame> Stack;

		auto VisitRoot = [&](MIR::FValue* Root)
		{
			if (!Root || Visited.Contains(Root))
			{
				return;
			}
			Visited.Add(Root);
			Stack.Push({ Root, 0 });
			while (!Stack.IsEmpty())
			{
				FStackFrame& Top = Stack.Last();
				const TConstArrayView<MIR::FValue*> Uses = Top.Value->GetUses();
				if (Top.NextChildIndex < Uses.Num())
				{
					MIR::FValue* Child = Uses[Top.NextChildIndex++];
					if (Child && !Visited.Contains(Child))
					{
						Visited.Add(Child);
						Stack.Push({ Child, 0 });
					}
				}
				else
				{
					OutOrder.Add(Top.Value);
					Stack.Pop();
				}
			}
		};

		for (int32 EntryPointIndex = 0; EntryPointIndex < Module->GetNumEntryPoints(); ++EntryPointIndex)
		{
			const MIR::FModule::FEntryPoint& EntryPoint = Module->GetEntryPoint(EntryPointIndex);
			for (MIR::FInstruction* Output : EntryPoint.Outputs)
			{
				VisitRoot(Output);
			}
		}
	}

	// Module-wide backward precision propagation pass. Walks the IR in reverse order from entry-point outputs
	// (and potentially texture coordinate sinks if r.Material.Translator.PrecisionTexCoordFull is set)
	// and lets each consumer's resolved precision pull its operands' precision in the same direction: a Half
	// consumer demotes still-unconstrained operands to Half, a Full consumer promotes them.  Acts as a no-op
	// on values with explicit user precision markup, Time-dependent values (forced Full), "leaf" kinds whose
	// precision is implicitly determined, and uniform expressions.  Currently gated by CVar
	// r.Material.Translator.PrecisionBackwardProp for tech art evaluation purposes, with three modes -- disabled,
	// full only, and full plus half propagation.  TODO:  finalize on one mode, for consistency!
	// OrderedValues is the forward dependency ordering from CollectForwardDependencies, walked in reverse here
	void PerformBackwardPrecisionPropagation(const TArray<MIR::FValue*>& OrderedValues)
	{
		const int32 Mode = CVarMaterialPrecisionBackwardProp.GetValueOnAnyThread();
		const bool bTexCoordFull = CVarMaterialPrecisionTexCoordFull.GetValueOnAnyThread() != 0;
		if (!Module || (Mode <= 0 && !bTexCoordFull))
		{
			return;
		}

		// Mode 0: consumer-driven propagation off entirely.  The walk still runs when the texture coordinate seed
		//         is enabled, in which case texture fetches are the only vote sources in the module.
		// Mode 1: Full consumers promote their operands, Half consumers leave operands alone.
		// Mode 2: Full promotes AND Half demotes (full bidirectional propagation).
		const bool bConsumerPropagation = (Mode > 0);
		const bool bAllowHalfDemotion = (Mode >= 2);

		// Walk sinks-first, leaves-last. OrderedValues is in forward dependency order, so iterate it in reverse
		// Each step has three phases:
		//    (a) If this value is adjustable, look at the vote flags stamped onto its PrecisionFlags
		//        by already-processed consumers and update Analysis_Half.  Full wins on conflict,
		//        matching the forward pass's bias.
		//    (b) If this value is a texture fetch, stamp BackwardVotedFull on its coordinate operands.
		//    (c) Stamp a BackwardVotedHalf / BackwardVotedFull bit (based on this value's current/just-
		//        updated Analysis_Half) onto each of its float operands. Operands already processed
		//        won't re-decide; only operands further down the dependency order will read the bit.
		//
		// Propagation only originates at nodes carrying user intent (explicit precision markup or material
		// outputs) or at a texture fetch's coordinate operands, and cascades from there.
		constexpr MIR::EPrecisionFlags VotedHalf = MIR::EPrecisionFlags::BackwardVotedHalf;
		constexpr MIR::EPrecisionFlags VotedFull = MIR::EPrecisionFlags::BackwardVotedFull;

		// Precision seed mask consulted by the seed gate inside the loop. A value participates as a vote source
		// only if any of these bits is set on its PrecisionFlags:
		//   - FullRequested: explicit Full markup (and the Full half of mixed Half+Full markup).
		//   - HalfRequested: explicit Half markup, only honored in Mode 2 (Half demotion enabled).
		//   - MaterialOutput: this value is the Arg of an FSetMaterialOutput, stamped at emit time.
		//   - BackwardVotedFull / BackwardVotedHalf (the latter only honored in Mode 2): an upstream
		//     seed touched this value during this pass, so it cascades the propagation one more level.
		// The first three are consumer-driven and drop out in Mode 0.  BackwardVotedFull handles texture coordinates.
		const MIR::EPrecisionFlags SeedOrVoteMask =
			VotedFull
			| (bConsumerPropagation ? (MIR::EPrecisionFlags::FullRequested | MIR::EPrecisionFlags::MaterialOutput) : MIR::EPrecisionFlags::None)
			| (bAllowHalfDemotion ? (MIR::EPrecisionFlags::HalfRequested | VotedHalf) : MIR::EPrecisionFlags::None);

		for (int32 OrderIndex = OrderedValues.Num() - 1; OrderIndex >= 0; --OrderIndex)
		{
			MIR::FValue* Value = OrderedValues[OrderIndex];

			if (BackwardPass_CanAdjust(Value))
			{
				if (EnumHasAnyFlags(Value->PrecisionFlags, VotedFull))
				{
					Value->Flags &= ~MIR::EValueFlags::Analysis_Half;
				}
				else if (bAllowHalfDemotion && EnumHasAnyFlags(Value->PrecisionFlags, VotedHalf))
				{
					Value->Flags |= MIR::EValueFlags::Analysis_Half;
				}
				// If neither bit is set (or VotedHalf is set but Mode 1 ignores it), Value had no live
				// float consumer asking for a different precision -- leave the forward decision in place.
			}

			if (bTexCoordFull)
			{
				// Texture fetches seed a Full vote onto their coordinate operands when r.Material.Translator.PrecisionTexCoordFull=1,
				// not gated by BackwardPass_VotesOnOperands.  The operands are further down the dependency order, so they're visited
				// later in this same reverse walk and will both consume the vote and cascade it.
				BackwardPass_SeedTexCoordFull(Value);
			}

			if (!BackwardPass_VotesOnOperands(Value))
			{
				continue;
			}

			// In Full-only mode, Half consumers don't stamp votes (no one would ever read them).
			const bool bThisIsHalf = Value->HasFlags(MIR::EValueFlags::Analysis_Half);
			if (bThisIsHalf && !bAllowHalfDemotion)
			{
				continue;
			}

			// Precision seed gate.
			if (!EnumHasAnyFlags(Value->PrecisionFlags, SeedOrVoteMask))
			{
				continue;
			}

			const MIR::EPrecisionFlags VoteBit = bThisIsHalf ? VotedHalf : VotedFull;
			TConstArrayView<MIR::FValue*> Operands = Value->GetUses();
			for (int32 OperandIndex = 0; OperandIndex < Operands.Num(); ++OperandIndex)
			{
				MIR::FValue* Operand = Operands[OperandIndex];
				if (!Operand || !Operand->Type.IsFloat())
				{
					continue;
				}

				if (IsPrecisionIrrelevantOperand(Value, OperandIndex))
				{
					// Operand is a structural input (e.g. TO_Select's boolean condition) whose precision
					// is unrelated to the math.  While the IsFloat filter above already catches TO_Select's
					// bool first arg, this may be extended to other operands in the future.
					continue;
				}

				// Constants adopt precision from the types they are used with, and don't have implicit precision.
				if (Operand->IsConstant())
				{
					continue;
				}

				// Texture-resource operands are handled only by FTextureRead, during forward propagation.
				if (Operand->Type.IsTexture() || Operand->Type.IsRuntimeVirtualTexture() || Operand->Type.IsSparseVolumeTexture())
				{
					continue;
				}

				Operand->PrecisionFlags |= VoteBit;
			}
		}
	}

	// Stamps EValueFlags::Analysis_HalfOperand on every value whose operand list carries half precision, and sums the
	// resolved precision of the material's math into the compilation output, for the editor's stats grid.
	//
	// The counts are in scalar components (a float3 multiply counts three, a scalar add one) rather than in instructions,
	// so the ratio approximates the share of the material's ALU width that runs at half precision instead of just how
	// many nodes did.  Only counts operators on float or double, and ignores preshaders that run on the CPU.  This is a
	// very rough estimate, as it doesn't count math outside what MIR generates, such as framework, custom HLSL, or
	// utility functions called by expressions.  However, most of that is stuff the user can't influence, so it could
	// be seen as a "feature" that it only measures generated code the user can affect.
	void CountPrecisionUsage(const TArray<MIR::FValue*>& OrderedValues)
	{
		uint32 NumHalfComponents = 0;
		uint32 NumFullComponents = 0;

		for (MIR::FValue* Value : OrderedValues)
		{
			// Resolve whether any operand already carries half precision.  Done for every value, not just the operators
			// counted below, because the flag's consumers query it on any kind of instruction they emit.
			for (const MIR::FValue* Use : Value->GetUses())
			{
				// Non-float operands (bools, ints, doubles, textures, samplers, ...) carry no half precision, and
				// constants adopt the precision of the expression they land in rather than contributing one of their own.
				if (!Use || !Use->Type.IsFloat() || Use->IsConstant())
				{
					continue;
				}

				if (Use->HasFlags(MIR::EValueFlags::Analysis_Half))
				{
					Value->SetFlags(MIR::EValueFlags::Analysis_HalfOperand);
					break;
				}
			}

			if (!Value->IsA(MIR::VK_Operator) || !Value->Type.IsAnyFloat() || Value->HasFlags(MIR::EValueFlags::Preshader))
			{
				continue;
			}

			// An operator runs at half only when Analysis_Half is set AND one of its operands already resolved half.
			const bool bRunsAtHalfPrecision = Value->HasFlags(MIR::EValueFlags::Analysis_Half | MIR::EValueFlags::Analysis_HalfOperand);

			const uint32 NumComponents = (uint32)Value->Type.GetPrimitive().NumComponents();
			if (bRunsAtHalfPrecision)
			{
				NumHalfComponents += NumComponents;
			}
			else
			{
				NumFullComponents += NumComponents;
			}
		}

		Module->GetCompilationOutput().NumHalfPrecisionMathComponents = NumHalfComponents;
		Module->GetCompilationOutput().NumFullPrecisionMathComponents = NumFullComponents;
	}

		// Reconciles each LDR-classified texture binding's declared element-type precision (Texture2D<min16float4> vs Texture2D)
		// with the resolved precision of its sample sites, after the forward and backward precision passes.
		// A binding is declared mediump iff every one of its reads resolved half; if ANY read is full precision the binding
		// is declared full and all of its reads are promoted to full. This guarantees the generated _Prec/non-_Prec sample
		// call always matches the binding's declared element type. OrderedValues is the forward dependency ordering from CollectForwardDependencies
	void ReconcileTextureReadPrecision(const TArray<MIR::FValue*>& OrderedValues)
	{
		// Packs (param type, uniform index) into a single map key. 
		auto MakeBindingKey = [](EMaterialTextureParameterType ParamType, int32 UniformIndex) -> uint32
		{
			return ((uint32)ParamType << 24) | ((uint32)UniformIndex & 0xFFFFFFu);
		};

		auto GetStandardBinding = [](const MIR::FTextureRead* Read, EMaterialTextureParameterType& OutParamType, int32& OutIndex) -> bool
		{
			if (!EnumHasAnyFlags(Read->Flags, MIR::EValueFlags::AnalyzedInAllStagesMask) || !Read->Type.IsFloat())
			{
				return false;
			}

			const MIR::FTextureUniform* Uniform = Read->TextureUniform ? Read->TextureUniform->As<MIR::FTextureUniform>() : nullptr;
			if (!Uniform || Uniform->Analysis_UniformIndex < 0)
			{
				return false;
			}

			switch (Uniform->Type.GetKind())
			{
				case MIR::ETypeKind::Texture2D:        OutParamType = EMaterialTextureParameterType::Standard2D;  break;
				case MIR::ETypeKind::TextureCube:      OutParamType = EMaterialTextureParameterType::Cube;        break;
				case MIR::ETypeKind::Texture2DArray:   OutParamType = EMaterialTextureParameterType::Array2D;     break;
				case MIR::ETypeKind::TextureCubeArray: OutParamType = EMaterialTextureParameterType::ArrayCube;    break;
				case MIR::ETypeKind::Texture3D:        OutParamType = EMaterialTextureParameterType::Volume;      break;
				default:                               return false;
			}

			OutIndex = Uniform->Analysis_UniformIndex;
			return true;
		};

		// Phase 1: a binding stays half only if every one of its reachable reads resolved half (conservative approach to minimise potential precision issues)
		// Important: any full read makes the binding full precision
		TMap<uint32, bool> Bindings;
		for (MIR::FValue* Value : OrderedValues)
		{
			const MIR::FTextureRead* Read = Value->As<MIR::FTextureRead>();
			EMaterialTextureParameterType ParamType;
			int32 UniformIndex;
			if (!Read || !GetStandardBinding(Read, ParamType, UniformIndex))
			{
				continue;
			}

			const bool bReadHalf = Value->HasFlags(MIR::EValueFlags::Analysis_Half);
			Bindings.FindOrAdd(MakeBindingKey(ParamType, UniformIndex), true) &= bReadHalf;
		}

		// MIR_TODO: replace these whole-graph passes with a keyed reduction accumulated in the per-value Analyze callbacks, resolved once per group.
		// Force every texture passed in custom HLSL nodes to a user-function call to full precision so its uniform-buffer member matches the authored plain-Texture2D type-check. 
		// Conservative override: for a texture shared with a regular sample, full precision wins here (runs after read-derived Phase 1)
		for (MIR::FValue* Value : OrderedValues)
		{
			const MIR::FCall* Call = Value->As<MIR::FCall>();
			if (!Call)
			{
				continue;
			}

			for (int32 ArgIndex = 0; ArgIndex < Call->NumArguments; ++ArgIndex)
			{
				const MIR::FValue* Arg = Call->Arguments[ArgIndex];
				const MIR::FTextureUniform* Uniform = Arg ? Arg->GetTextureUniform() : nullptr;
				if (!Uniform || Uniform->Analysis_UniformIndex < 0)
				{
					continue;
				}

				EMaterialTextureParameterType ParamType;
				switch (Uniform->Type.GetKind())
				{
					case MIR::ETypeKind::Texture2D:        ParamType = EMaterialTextureParameterType::Standard2D; break;
					case MIR::ETypeKind::TextureCube:      ParamType = EMaterialTextureParameterType::Cube;       break;
					case MIR::ETypeKind::Texture2DArray:   ParamType = EMaterialTextureParameterType::Array2D;    break;
					case MIR::ETypeKind::TextureCubeArray: ParamType = EMaterialTextureParameterType::ArrayCube;  break;
					case MIR::ETypeKind::Texture3D:        ParamType = EMaterialTextureParameterType::Volume;     break;
					default:                               continue;
				}

				Bindings.Add(MakeBindingKey(ParamType, Uniform->Analysis_UniformIndex), false); // false = full precision
			}
		}

		if (Bindings.IsEmpty())
		{
			return;
		}

		// Write the resolved decision onto each binding so GetLDRTextureType() declares the matching element type
		FUniformExpressionSet& UniformExpressionSet = Module->GetCompilationOutput().UniformExpressionSet;
		for (const TPair<uint32, bool>& Pair : Bindings)
		{
			const EMaterialTextureParameterType ParamType = (EMaterialTextureParameterType)(Pair.Key >> 24);
			const int32 UniformIndex = (int32)(Pair.Key & 0xFFFFFFu);
			UniformExpressionSet.SetTextureResolvedHalfPrecision(ParamType, UniformIndex, Pair.Value);
		}

		// Phase 2: force each read to its binding's resolved precision so the local declaration and the _Prec/non-_Prec selection match the declared element type
		// This only ever promotes a half read to full (a binding is full iff some read was already full), never the reverse (conservative approach)
		for (MIR::FValue* Value : OrderedValues)
		{
			const MIR::FTextureRead* Read = Value->As<MIR::FTextureRead>();
			EMaterialTextureParameterType ParamType;
			int32 UniformIndex;
			if (!Read || !GetStandardBinding(Read, ParamType, UniformIndex))
			{
				continue;
			}
			// Phase 1 inserted an entry for every read passing this same GetStandardBinding gate, so the key always exists
			const bool bAllHalf = Bindings.FindChecked(MakeBindingKey(ParamType, UniformIndex));
			if (!bAllHalf)
			{
				Value->Flags &= ~MIR::EValueFlags::Analysis_Half;
			}
		}
	}

	// Catches environment defines that conflict with the material's blend mode or feature set.
	void ValidateEnvironmentDefines()
	{
		// Match various defines against the material configuration
		if (Module->EnvironmentDefines.Contains(TEXT("MIR.SceneDepth")))
		{
			Module->SetUsesSceneDepth();

			// @todo-jason.hoerner - Support for material instance blend mode overrides needed.
			if (Params.MaterialInterface->GetMaterial()->MaterialDomain != MD_PostProcess && !IsTranslucentBlendMode(Params.MaterialInterface->GetMaterial()->BlendMode))
			{
				Module->AddError(nullptr, TEXT("Only transparent or postprocess materials can read from scene depth."));
			}
		}

		// Remove all environment defines that have the "MIR." prefix as they are not meant to propagate into the set of compiler environment defines.
		TCHAR DefineMIRPrefix[5] = {};
		for (auto Iter = Module->EnvironmentDefines.CreateIterator(); Iter; ++Iter)
		{
			Iter->ToStringTruncate(DefineMIRPrefix, UE_ARRAY_COUNT(DefineMIRPrefix));
			if (FCString::Strncmp(DefineMIRPrefix, TEXT("MIR."), UE_ARRAY_COUNT(DefineMIRPrefix)) == 0)
			{
				Iter.RemoveCurrent();
			}
		}
	}

	// Records Substrate tree metadata so the shader compiler knows what BSDFs and features are in play.
	void GenerateSubstrateMaterialCompilationOutputAndDefines()
	{
		// Write substrate tree specific code.
		if (Params.SubstrateTranslatorData->bSubstrateEnabled)
		{
			const bool bSubstrateFrontMaterialProvided = Module->IsMaterialPropertyUsed(MP_FrontMaterial);
			const bool bValid = Params.SubstrateTranslatorData->GenerateSubstrateTreeHLSLCode(bSubstrateFrontMaterialProvided);
			Module->SubstrateData.TreeHLSL = Params.SubstrateTranslatorData->SubstrateTreeHLSL;

			// TODO add that back
			// if (!bValid)
			// {
			// 	TranslationResult = EHLSLMaterialTranslatorResult::Failure;
			// 	return;
			// }
		}

		// SUBSTRATE_TODO export context
		// Node previews display through the material-preview export, which makes the base pass output the
		// emissive channel the preview value flows through (see PreviewInput in the module builder).
		ESubstrateMaterialExport SubstrateMaterialExportType = Params.bIsMaterialGraphNodePreview ? ESubstrateMaterialExport::SME_MaterialPreview : ESubstrateMaterialExport::SME_None;
		ESubstrateMaterialExportContext SubstrateMaterialExportContext = ESubstrateMaterialExportContext::SMEC_Opaque;
		uint8 SubstrateMaterialExportLegacyBlendMode = BLEND_Opaque;

		const bool bOpacityPropertyIsUsed = Module->IsMaterialPropertyUsed(MP_Opacity);
		FString DescriptionStringCommentForDebug;
		Substrate::FSubstrateDefines OutSubstrateDefines;
		Params.SubstrateTranslatorData->GenerateMaterialCompilationOutputAndDefines(
			bOpacityPropertyIsUsed,
			(int32)SubstrateMaterialExportType, (int32)SubstrateMaterialExportContext, (int32)SubstrateMaterialExportLegacyBlendMode,
			DescriptionStringCommentForDebug,
			&OutSubstrateDefines);

		if (Params.SubstrateTranslatorData->bSubstrateEnabled)
		{
			FString HLSLSubstrateTypeString = TEXT("FSubstrateData");	// TODO we would need to abstract that away only when lowering the IR
			Params.SubstrateTranslatorData->GeneratePixelMemberDeclarationHLSLCode(Module->SubstrateData.PixelMembersDeclarationHLSL, HLSLSubstrateTypeString);
			Params.SubstrateTranslatorData->GeneratePixelInputInitializerHLSLCode(Module->SubstrateData.PixelInputInitializerValuesHLSL);
			Params.SubstrateTranslatorData->GeneratePixelNormalInitializerHLSLCode(Module->SubstrateData.PixelInputInitializerValuesHLSL);
		}

		// Copie Substrate defines
		// SUBSTRATE_TODO: have SubstrateTranslatorData and both translator use the same define format to just add to the existing array one
		for (auto& Define : OutSubstrateDefines)
		{
			Module->AddIntegerEnvironmentDefine(*Define.Key, Define.Value);
		}
	}

	// Returns whether a material property (e.g. MP_BaseColor) has a value assigned that isn't a constant zero.
	// Used to determine if a property is being used.
	bool MaterialPropertyHasNonZeroValue(EMaterialProperty InProperty)
	{
		return Module->GetPropertyValue(InProperty) && !Module->GetPropertyValue(InProperty)->AreAllExactlyZero();
	}

	// Returns whether a material property (e.g. MP_Roughness) has a value assigned that is a constant one.
	bool MaterialPropertyHasConstantOneValue(EMaterialProperty InProperty)
	{
		return Module->GetPropertyValue(InProperty) && Module->GetPropertyValue(InProperty)->AreAllExactlyOne();
	}

	// Fills in the compilation output that downstream systems (shader compiler, renderer) depend on.
	void FinishSetupMaterialCompilationOutput()
	{
		FMaterialCompilationOutput& CompilationOutput = Module->CompilationOutput;

		// UniformExpressionSet
		CompilationOutput.UniformExpressionSet.SetParameterCollections(Module->ParameterCollections);

		// Create CompactUniformsVS so the MaterialVS uniform buffer struct gets declared in the shader.
		// VS-frequency preshader outputs were allocated first in PreshaderFixup, so the compact VS buffer
		// can reference the contiguous prefix of the PreshaderBuffer.
		if (UseMaterialVSUniformBuffer())
		{
			FCompactUniformExpressionSet* CompactUniformsVS = CompilationOutput.UniformExpressionSet.CreateCompactUniformsVS();
			check(CompactUniformsVS);
			CompactUniformsVS->UniformPreshaderBufferSize = Preshader.VSPreshaderFloat4s;
		}
		else
		{
			CompilationOutput.UniformExpressionSet.EmptyCompactUniformsVS();
		}

		// Number of preshader outputs, counted by PreshaderFixup while allocating output buffer locations.  Unlike the
		// op count, this can't be recomputed later, so it has to be carried in the compilation output.
		check(Preshader.OutputCount <= (int32)MAX_uint16);
		CompilationOutput.NumPreshaderOutputs = (uint16)Preshader.OutputCount;

		// NumUsedUVScalars
		const int32 NumInterpolatedTexCoords = 32 - static_cast<int32>(FMath::CountLeadingZeros(Module->Statistics.InterpolatedTexCoordsMask));
		CompilationOutput.NumUsedUVScalars = NumInterpolatedTexCoords * Params.NumVertexInterpolatorSlotsPerPage;

		CompilationOutput.NumUsedCustomInterpolatorScalars = Module->Statistics.NumUsedVertexInterpolatorScalars;

		// Decal response DBuffer samples, one per enabled response channel.
		if (UMaterial const* ResponseMaterial = Params.MaterialInterface->GetMaterial())
		{
			int32 NumDecalResponseChannels = 0;
			switch ((EMaterialDecalResponse)ResponseMaterial->GetMaterialDecalResponse())
			{
				case MDR_None:			NumDecalResponseChannels = 0; break;
				case MDR_Color:			NumDecalResponseChannels = 1; break;
				case MDR_Normal:		NumDecalResponseChannels = 1; break;
				case MDR_Roughness:		NumDecalResponseChannels = 1; break;
				case MDR_ColorNormal:		NumDecalResponseChannels = 2; break;
				case MDR_ColorRoughness:	NumDecalResponseChannels = 2; break;
				case MDR_NormalRoughness:	NumDecalResponseChannels = 2; break;
				case MDR_ColorNormalRoughness:	NumDecalResponseChannels = 3; break;
				case MDR_MAX:			break;
			}
			Module->AddEstimatedTextureSamples(MIR::Stage_Pixel, NumDecalResponseChannels);
		}

		// EstimatedNumTextureSamplesVS/PS are uint16 so clamp for pathological case.
		CompilationOutput.EstimatedNumTextureSamplesVS = (uint16)FMath::Clamp(Module->Statistics.EstimatedTextureSamplesVS, 0, (int32)MAX_uint16);
		CompilationOutput.EstimatedNumTextureSamplesPS = (uint16)FMath::Clamp(Module->Statistics.EstimatedTextureSamplesPS, 0, (int32)MAX_uint16);

		// NumVirtualTextureFeedbackRequests / EstimatedNumVirtualTextureLookups
		int32 NumVirtualTextureFeedbackRequests = 0;
		for (const FVTStackEntry& VTStack : VTStacks)
		{
			NumVirtualTextureFeedbackRequests += VTStack.bGenerateFeedback ? 1 : 0;
		}
		CompilationOutput.NumVirtualTextureFeedbackRequests = NumVirtualTextureFeedbackRequests;
		CompilationOutput.EstimatedNumVirtualTextureLookups = VTStacks.Num();

		// Simple on/off flags depending on whether a non-default value is set to some material property
		CompilationOutput.bUsesWorldPositionOffset  = MaterialPropertyHasNonZeroValue(MP_WorldPositionOffset);
		CompilationOutput.bUsesAnisotropy           = MaterialPropertyHasNonZeroValue(MP_Anisotropy);
		CompilationOutput.bUsesOpacityMask          = Module->IsMaterialPropertyUsed(MP_OpacityMask);
		CompilationOutput.bUsesOpacity              = Module->IsMaterialPropertyUsed(MP_Opacity);

		// Set fully rough fast path if roughness is 1.
		if (MaterialPropertyHasConstantOneValue(MP_Roughness))
		{
			Module->SetIsFullyRough();
		}

		// Pixel depth offset is additionally disabled per platform (usually mobile) and per material resource (for material baking export proxies).
		const bool bPixelDepthOffsetAllowed = AllowPixelDepthOffset(Module->GetShaderPlatform()) && Params.bAllowPixelDepthOffset;
		CompilationOutput.bUsesPixelDepthOffset = bPixelDepthOffsetAllowed && MaterialPropertyHasNonZeroValue(MP_PixelDepthOffset);

		Params.SubstrateTranslatorData->EnableAnisotropy(CompilationOutput.bUsesAnisotropy);

		// Check if displacement is actually used (disable if it was left at the default, out-of-range negative sentinel).
		// An unconnected pin resolves to the negative sentinel emitted by EmitMaterialAttributeDefaultValue, while any
		// authored value is non-negative (in [0,1]) or a dynamic expression.
		const MIR::FValue* DisplacementValue = Module->GetPropertyValue(MP_Displacement);
		const bool bDisplacementConnected = DisplacementValue && !DisplacementValue->AreAllNegative();
		CompilationOutput.bUsesDisplacement 	 |= DoesPlatformSupportNanite(Module->GetShaderPlatform()) && Params.MaterialInterface->IsTessellationEnabled() && bDisplacementConnected;
		CompilationOutput.bModifiesMeshPosition  |= CompilationOutput.bUsesPixelDepthOffset || CompilationOutput.bUsesWorldPositionOffset || CompilationOutput.bUsesDisplacement;

		// A material is atlas-compatible if it doesn't sample vertex position, scene depth, scene textures, or manipulate UVs, OR if the artist forced compatibility.
		UMaterial const* const BaseMaterial = Params.MaterialInterface->GetMaterial();
		const bool bForceAtlasCompatible = BaseMaterial && BaseMaterial->bForceCompatibleWithLightFunctionAtlas;
		CompilationOutput.bIsLightFunctionAtlasCompatible = (!Module->UsesVertexPosition() && !Module->UsesSceneDepth() && !CompilationOutput.bNeedsSceneTextures && !Module->PotentiallyManipulateTexCoords()) || bForceAtlasCompatible;

		// Run a final material compilation output validation and report any error reported.
		TArray<FString> ValidationErrors;
		UE::MaterialTranslatorUtils::FinalCompileValidation(
			Params.MaterialInterface->GetBaseMaterial(),
			CompilationOutput,
			Module->GetCompiledShadingModels(),
			Module->GetBlendMode(),
			Params.MaterialInterface->GetTranslucencyLightingMode(),
			Module->IsMaterialPropertyUsed(MP_FrontMaterial),
			Module->GetShaderPlatform(),
			ValidationErrors);

		for (const FString& ValidationError : ValidationErrors)
		{
			Module->AddError(nullptr, *ValidationError);
		}
	}

	// Post-analysis fixups that require the full IR graph to be finalized (buffer layout, preshader codegen).
	// Once the module individual IR values have been fully analyzed succesfully, we can do module-wide
	// analysis and validation, for instance checking that max limits haven't exceeded, or that an
	// incompatible set of material features are turned on all at once.
	bool Step_PerformModuleWideAnalysis()
	{
		TArray<MIR::FValue*> OrderedValues;
		CollectForwardDependencies(OrderedValues);

		// Pass-2 backward precision propagation, gated by r.Material.Translator.PrecisionBackwardProp.
		// Runs before PreshaderFixup so any Analysis_Half changes are visible to the half/full preshader
		// buffer split. The pass is currently a no-op on preshader values themselves (backward propagation
		// doesn't run on uniforms), but this might change in the future.
		PerformBackwardPrecisionPropagation(OrderedValues);

		// Initialize precision flag on values that were never analyzed, such as folded operations that never ended
		// up in the output graph.  Needed before FinalizeConnectionInsightPrecision.
		//
		// TODO: this should not work this way. ConnectionInsightOutputValues is debug-only editor insight data, so a
		// translation pass has no business reading it, and the const_cast below is a symptom of that. The set of
		// never-analyzed values should come from the module itself (FModule owns every emitted value in Values), or
		// the precision should be resolved when the value is emitted instead of being patched up here.
		for (const MIR::FMetadataBuilder::FConnectionInsightData& InsightData : Params.MetadataBuilder->ConnectionInsightsData)
		{
			MIR::FValue* Value = const_cast<MIR::FValue*>(InsightData.Output);
			if (!(Value->Flags & MIR::EValueFlags::AnalyzedInAllStagesMask))
			{
				ResolveAnalysisPrecision(Value, Params.bDefaultParametersHalf);
			}
		}

		// Reconcile each LDR texture binding's declared element-type precision with the resolved precision of its sample sites, so the emitted _Prec/non-_Prec call always agrees with the Texture2D<...> element type
		ReconcileTextureReadPrecision(OrderedValues);

		// Precision is final here (forward pass, backward propagation and texture read reconciliation are all done), so
		// the per-value Analysis_HalfOperand flag can be resolved and the half/full math mix summed for the editor's
		// stats grid.  Must stay after every pass that can move Analysis_Half, and before the flag's consumers
		// (FinalizeConnectionInsightPrecision below, and the HLSL translator).
		CountPrecisionUsage(OrderedValues);

		// With precision analysis done, update bIsHalf from each producing value's Analysis_Half flag,
		// so the graph editor can color half-precision wires.
		Params.MetadataBuilder->FinalizeConnectionInsightPrecision();

		// After the entire tree has been analyzed, we can run fixup, which allocates output buffer offsets and fixes up
		// parameter evaluations and preshader bytecode with those.
		UE::Shader::FPreshaderData& PreshaderData = Module->GetCompilationOutput().UniformExpressionSet.GetPreshaderData();
		Preshader.PreshaderFixup(PreshaderData, Module, Params.TargetInsights);

		// If the material doesn't use expression shading models, or they aren't valid, initialize the shading models to the ones from the material.
		if (!Params.MaterialInterface->IsShadingModelFromMaterialExpression() || !Module->ShadingModelsFromCompilation.IsValid())
		{
			Module->ShadingModelsFromCompilation = Params.MaterialInterface->GetShadingModels();
			UMaterialInterface::FilterOutPlatformShadingModels(Module->GetShaderPlatform(), Module->ShadingModelsFromCompilation);
		}

		// Check the number of post process input is not too large
		int32 NumPostProcessInputs = Module->CompilationOutput.GetNumPostProcessInputsUsed();
		if (NumPostProcessInputs > kPostProcessMaterialInputCountMax)
		{
			Module->AddError(nullptr, FString::Printf(TEXT("Maximum Scene Texture post process inputs exceeded (%d > %d), between SceneTexture nodes with PostProcessInputs or UserSceneTexture nodes."), NumPostProcessInputs, kPostProcessMaterialInputCountMax));
		}

		// Generate specific code and define.
		GenerateSubstrateMaterialCompilationOutputAndDefines();

		// Validate environment defines
		ValidateEnvironmentDefines();

		// If the layers expression resolved an instance override during Build, feed it back to the material
		// resource so the editor topology widget can display the instanced layer stack.
		if (FMaterialLayersFunctions* InstancedLayers = Params.BuildUserData->Get<FMaterialLayersFunctions>())
		{
			if (FMaterialResource* Resource = Params.MaterialInterface->GetMaterialResource(Module->ShaderPlatform))
			{
				Resource->FeedbackMaterialLayersInstancedGraphFromCompilation(InstancedLayers);
			}
		}

		// Complete the setup of the MaterialCompilationOutput instance
		FinishSetupMaterialCompilationOutput();

		return Module->IsValid();
	}

	// The IR graph has now been been fully produced and is valid. Proceed to link instructions together,
	// placing each instruction into its own parent block. This is done in a way to put instructions in the
	// narrowest possible scope that still puts them in an execution order that will occur after its dependencies
	// have occurred.
	//
	// Linearizes the IR graph into ordered instruction lists, one per entry point.
	void Step_LinkInstructions()
	{
		TArray<MIR::FInstruction*> InstructionStack{};

		for (int32 EntryPointIndex = 0; EntryPointIndex < Module->GetNumEntryPoints(); ++EntryPointIndex)
		{
			FMemMark MemMark { FMemStack::Get() };

			// This function walks the instruction graph and puts each instruction into the inner most possible block.
			InstructionStack.Reset();

			MIR::FModule::FEntryPoint& EntryPoint = Module->GetEntryPoint(EntryPointIndex);

			// Push all entry point final outputs onto the instruction stack to begin.
			// Note: the first output on the stack will be the first to be evaluated in the entry point root block.
			for (MIR::FValue* Output : EntryPoint.Outputs)
			{
				if (Output->Kind != MIR::EValueKind::VK_Nop)
				{
					if (MIR::FInstruction* Instr = MIR::AsInstruction(Output))
					{
						Instr->Linkage[EntryPointIndex].Block = &EntryPoint.RootBlock;
						InstructionStack.Push(Instr);
					}
				}
			}

			while (!InstructionStack.IsEmpty())
			{
				MIR::FInstruction* Instr = InstructionStack.Pop();
				MIR::FBlock* InstrBlock = Instr->Linkage[EntryPointIndex].Block;

				// Push the instruction to its block in reverse order (push front)
				Instr->Linkage[EntryPointIndex].Next = InstrBlock->Instructions;
				InstrBlock->Instructions = Instr;

				// NOP instructions uses are only analyzed but not evaluated. Ignore them.
				if (Instr->As<MIR::FNop>())
				{
					continue;
				}

				// Walk the actual uses for this instruction's live components. The analyzer bumped NumUsers across
				// iterations using the same component-mask filter, so the totals match and NumProcessedUsers reaches
				// NumUsers exactly when the dep is fully consumed.
				const MIR::FComponentMask LiveMask = Instr->Linkage[EntryPointIndex].LiveComponentMask;
				TConstArrayView<MIR::FValue*> Uses = Instr->GetUsesInStage(EntryPoint.Stage);
				for (int32 UseIndex = 0; UseIndex < Uses.Num(); ++UseIndex)
				{
					MIR::FInstruction* UseInstr = MIR::AsInstruction(Uses[UseIndex]);
					if (!UseInstr || Instr->GetMaskReadFromUse(UseIndex, LiveMask) == 0)
					{
						continue;
					}

					MIR::FBlock* TargetBlock = Instr->GetTargetBlockForUse(EntryPointIndex, UseIndex);

					// Update dependency's block to be a child of current instruction's block.
					if (TargetBlock != InstrBlock)
					{
						TargetBlock->Parent = InstrBlock;
						TargetBlock->Level = InstrBlock->Level + 1;
					}

					// Set the dependency's block to the common block between its current block and this one.
					MIR::FInstructionLinkage& UseLinkage = UseInstr->Linkage[EntryPointIndex];

					UseLinkage.Block = UseLinkage.Block
						? UseLinkage.Block->FindCommonParentWith(TargetBlock)
						: TargetBlock;

					// Increase the number of times this dependency instruction has been considered.
					++UseLinkage.NumProcessedUsers;
					check(UseLinkage.NumProcessedUsers <= UseLinkage.NumUsers);

					// If all dependants have been processed, we can carry the processing from this dependency.
					if (UseLinkage.NumProcessedUsers == UseLinkage.NumUsers)
					{
						InstructionStack.Push(UseInstr);
					}
				}
			}
		}
	}

	// Produces the debug insight payload consumed by the material editor for diagnostics display.
	void GenerateDebugInsights()
	{
		if (!Params.TargetInsights)
		{
			return;
		}

		// Dump the module IR to string and store it inside the material insights.
		Params.TargetInsights->IRString = MIR::DebugDumpIR(Params.MaterialInterface->GetFullName(), *Module, Params.TargetInsights);

		// Dump the requested debugging information
		if (CVarMaterialIRDebugDumpLevel.GetValueOnGameThread() >= 1)
		{
			FString FilePath = FPaths::Combine(FPaths::ProjectSavedDir(), "Materials", TEXT("IRDump.txt"));
			FFileHelper::SaveStringToFile(Params.TargetInsights->IRString, *FilePath);
		}
	}

	// Populate all other non IR-graph artifacts such as the CompilationOutput and the EnvironmentDefines
	// data structures.
	//
	// Last step, produces debug/editor artifacts from the completed module.
	void Step_FinalizeArtifacts()
	{
		// Finalize the material insights debug information
		GenerateDebugInsights();
	}

	// Runs the analysis steps in order over the graph already built into InModule. Returns whether the
	// module is still valid.
	bool Run()
	{
		if (!Step_AnalyzeLiveGraphValues())
		{
			return false;
		}

		if (!Step_PerformModuleWideAnalysis())
		{
			return false;
		}

		Step_LinkInstructions();

		Step_FinalizeArtifacts();

		return true;
	}
};

bool AnalyzeModule(const FAnalyzeModuleParams& Params, FModule& Module)
{
	if (Params.NumVertexInterpolatorSlotsPerPage <= 0 || Params.MaxNumVertexInterpolatorPages <= 0 || Params.MaxNumVertexInterpolatorPages > 32)
	{
		Module.AddError(nullptr, TEXT("Invalid vertex interpolator layout: slot and page counts must be positive, and the page count must fit the TexCoord occupancy mask."));
		return false;
	}

	FMemMark MemMark { FMemStack::Get() };
	return Internal::FModuleAnalyzer{ Params, Module }.Run();
}

} // namespace MIR

#endif // #if WITH_EDITOR
