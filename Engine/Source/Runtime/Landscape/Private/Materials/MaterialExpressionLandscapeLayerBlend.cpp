// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MaterialExpressionLandscapeLayerBlend.h"
#include "Engine/Engine.h"
#include "Engine/Texture.h"
#include "EngineGlobals.h"
#include "MaterialCompiler.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "LandscapeUtilsPrivate.h"
#include "Materials/MaterialAttributeDefinitionMap.h"
#include "Materials/MaterialAggregate.h"
#include "Materials/MaterialExpressionShadingModel.h"
#include "Materials/MaterialIREmitter.h"
#include "Materials/MaterialIRTypes.h"

#if WITH_EDITOR
#include "MaterialGraph/MaterialGraphNode.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MaterialExpressionLandscapeLayerBlend)

#define LOCTEXT_NAMESPACE "Landscape"

// TODO [jonathan.bard]: Hook up GLayerBlendLegacyBehavior to a cvar and have the cvar modify translator DDC keys.
static bool GLayerBlendLegacyBehavior = true;

///////////////////////////////////////////////////////////////////////////////
// UMaterialExpressionLandscapeLayerBlend
///////////////////////////////////////////////////////////////////////////////
UMaterialExpressionLandscapeLayerBlend::UMaterialExpressionLandscapeLayerBlend(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Structure to hold one-time initialization
	struct FConstructorStatics
	{
		FText NAME_Landscape;
		FConstructorStatics()
			: NAME_Landscape(LOCTEXT("Landscape", "Landscape"))
		{
		}
	};
	static FConstructorStatics ConstructorStatics;

#if WITH_EDITORONLY_DATA
	MenuCategories.Add(ConstructorStatics.NAME_Landscape);
#endif
}

void UMaterialExpressionLandscapeLayerBlend::Serialize(FStructuredArchive::FRecord Record)
{
	Super::Serialize(Record);
	FArchive& UnderlyingArchive = Record.GetUnderlyingArchive();

	if (UnderlyingArchive.IsLoading() && UnderlyingArchive.UEVer() < VER_UE4_ADD_LB_WEIGHTBLEND)
	{
		// convert any LB_AlphaBlend entries to LB_WeightBlend
		for (FLayerBlendInput& LayerInput : Layers)
		{
			if (LayerInput.BlendType == LB_AlphaBlend)
			{
				LayerInput.BlendType = LB_WeightBlend;
			}
		}
	}
}

#if WITH_EDITOR

TArrayView<FExpressionInput*> UMaterialExpressionLandscapeLayerBlend::GetInputsView()
{
	CachedInputs.Empty();
	CachedInputs.Reserve(Layers.Num() * 2);
	for (int32 LayerIdx = 0; LayerIdx<Layers.Num(); LayerIdx++)
	{
		CachedInputs.Add(&Layers[LayerIdx].LayerInput);
		if (Layers[LayerIdx].BlendType == LB_HeightBlend)
		{
			CachedInputs.Add(&Layers[LayerIdx].HeightInput);
		}
	}
	return CachedInputs;
}


FExpressionInput* UMaterialExpressionLandscapeLayerBlend::GetInput(int32 InputIndex)
{
	int32 Idx = 0;
	for (int32 LayerIdx = 0; LayerIdx<Layers.Num(); LayerIdx++)
	{
		if (InputIndex == Idx++)
		{
			return &Layers[LayerIdx].LayerInput;
		}
		if (Layers[LayerIdx].BlendType == LB_HeightBlend)
		{
			if (InputIndex == Idx++)
			{
				return &Layers[LayerIdx].HeightInput;
			}
		}
	}
	return nullptr;
}


FName UMaterialExpressionLandscapeLayerBlend::GetInputName(int32 InputIndex) const
{
	int32 Idx = 0;
	for (int32 LayerIdx = 0; LayerIdx<Layers.Num(); LayerIdx++)
	{
		if (InputIndex == Idx++)
		{
			return *FString::Printf(TEXT("Layer %s"), *Layers[LayerIdx].LayerName.ToString());
		}
		if (Layers[LayerIdx].BlendType == LB_HeightBlend)
		{
			if (InputIndex == Idx++)
			{
				return *FString::Printf(TEXT("Height %s"), *Layers[LayerIdx].LayerName.ToString());
			}
		}
	}
	return NAME_None;
}

EMaterialValueType UMaterialExpressionLandscapeLayerBlend::GetInputValueType(int32 InputIndex)
{
	int32 Idx = 0;
	for (int32 LayerIdx = 0; LayerIdx<Layers.Num(); LayerIdx++)
	{
		if (InputIndex == Idx++)
		{
			return static_cast<EMaterialValueType>(MCT_Float | MCT_MaterialAttributes); // can accept pretty much anything including MaterialAttributes
		}
		if (Layers[LayerIdx].BlendType == LB_HeightBlend)
		{
			if (InputIndex == Idx++)
			{
				return MCT_Float1; // the height input must be float1
			}
		}
	}

	return MCT_Unknown;
}

bool UMaterialExpressionLandscapeLayerBlend::IsResultMaterialAttributes(int32 OutputIndex)
{
	for (int32 LayerIdx = 0; LayerIdx < Layers.Num(); LayerIdx++)
	{
		if (Layers[LayerIdx].LayerInput.Expression && Layers[LayerIdx].LayerInput.Expression->IsResultMaterialAttributes(Layers[LayerIdx].LayerInput.OutputIndex))
		{
			return true;
		}
	}
	return false;
}

int32 UMaterialExpressionLandscapeLayerBlend::Compile(class FMaterialCompiler* Compiler, int32 OutputIndex)
{
	int32 WeightSumCode = Compiler->Constant(0);
	// Temporary store for each layer's weight
	TArray<int32> WeightCodes;
	WeightCodes.Empty(Layers.Num());

	const bool bTextureArrayEnabled = UE::Landscape::Private::UseWeightmapTextureArray(Compiler->GetShaderPlatform());
	
	for (int32 LayerIdx = 0; LayerIdx<Layers.Num(); LayerIdx++)
	{
		WeightCodes.Add(INDEX_NONE);

		FLayerBlendInput& Layer = Layers[LayerIdx];

		// LB_AlphaBlend layers are blended last
		if (Layer.BlendType != LB_AlphaBlend)
		{
			// Height input
			const int32 HeightCode = Layer.HeightInput.Expression ? Layer.HeightInput.Compile(Compiler) : Compiler->Constant(Layer.ConstHeightInput);

			const int32 DefaultWeightCode = Layer.PreviewWeight > 0.0f ? Compiler->Constant(Layer.PreviewWeight) : INDEX_NONE;
			const int32 WeightCode = Compiler->StaticTerrainLayerWeight(Layer.LayerName, DefaultWeightCode, bTextureArrayEnabled);
			if (WeightCode != INDEX_NONE)
			{
				switch (Layer.BlendType)
				{
				case LB_WeightBlend:
				{
					// Store the weight plus accumulate the sum of all weights so far
					WeightCodes[LayerIdx] = WeightCode;
					WeightSumCode = Compiler->Add(WeightSumCode, WeightCode);
				}
					break;
				case LB_HeightBlend:
				{
					// Modify weight with height
					int32 ModifiedWeightCode = Compiler->Clamp(
						Compiler->Add(Compiler->Lerp(Compiler->Constant(-1.f), Compiler->Constant(1.f), WeightCode), HeightCode),
						Compiler->Constant(0.0001f), Compiler->Constant(1.f));

					// Store the final weight plus accumulate the sum of all weights so far
					WeightCodes[LayerIdx] = ModifiedWeightCode;
					WeightSumCode = Compiler->Add(WeightSumCode, ModifiedWeightCode);
				}
					break;
				}
			}
		}
	}

	// Legacy behavior always normalizes weight sum.
	// New behavior is to normalize only when the weight sum is above 1.
	// Then: FinalWeight = Weight / max(WeightSum, 1) so that the added weights are in the [0, 1] range
	const int32 MinValueCode = GLayerBlendLegacyBehavior ? Compiler->Constant(UE_KINDA_SMALL_NUMBER) : Compiler->Constant(1.f);
	const int32 DividerCode = Compiler->Max(WeightSumCode, MinValueCode);
	const int32 InvWeightSumCode = Compiler->Div(Compiler->Constant(1.f), DividerCode);

	// If the output has a ShadingModel type, regular arithmetic nodes (weight/blend) needs to be handled differently
	int32 OutputCode = INDEX_NONE;
	bool bIsShadingModel = false;
	const EMaterialProperty Property = FMaterialAttributeDefinitionMap::GetProperty(Compiler->GetMaterialAttribute());
	if (Property == MP_ShadingModel)
	{
		OutputCode = Compiler->ShadingModel(EMaterialShadingModel::MSM_DefaultLit);
		bIsShadingModel = true;
	}
	else
	{
		// Ensure all MA properties have proper default values compiled
		if (IsResultMaterialAttributes(OutputIndex) && Property != MP_MAX)
		{
			OutputCode = FMaterialAttributeDefinitionMap::CompileDefaultExpression(Compiler, Compiler->GetMaterialAttribute());
		}
		else
		{
			OutputCode = Compiler->Constant(0);
		}
	}

	// When blending MA, accumulate deltas from the default (LayerCode - DefaultCode) so that the formula Default + Sum(delta * W * InvSum) gives the correct weighted average.
	const int32 DefaultCode = (!bIsShadingModel && IsResultMaterialAttributes(OutputIndex) && Property != MP_MAX) ? OutputCode : INDEX_NONE;

	for (int32 LayerIdx = 0; LayerIdx<Layers.Num(); LayerIdx++)
	{
		FLayerBlendInput& Layer = Layers[LayerIdx];

		if (WeightCodes[LayerIdx] != INDEX_NONE)
		{
			// Layer input
			const int32 LayerCode = Layer.LayerInput.Expression
				                        ? Layer.LayerInput.Compile(Compiler)
				                        : Compiler->Constant3(static_cast<float>(Layer.ConstLayerInput.X),
															  static_cast<float>(Layer.ConstLayerInput.Y),
				                                              static_cast<float>(Layer.ConstLayerInput.Z));

			if (bIsShadingModel && Compiler->GetType(LayerCode) == EMaterialValueType::MCT_ShadingModel)
			{
				OutputCode = CompileShadingModelBlendFunction(Compiler, OutputCode, LayerCode, WeightCodes[LayerIdx]);
			}
			else
			{
				// Renormalize the weights.
				const int32 ContributionCode = (DefaultCode != INDEX_NONE) ? Compiler->Sub(LayerCode, DefaultCode) : LayerCode;
				OutputCode = Compiler->Add(OutputCode, Compiler->Mul(ContributionCode, Compiler->Mul(InvWeightSumCode, WeightCodes[LayerIdx])));
			}
		}
	}

	// Blend in LB_AlphaBlend layers
	for (FLayerBlendInput& Layer : Layers)
	{
		if (Layer.BlendType == LB_AlphaBlend)
		{
			const int32 DefaultWeightCode = Layer.PreviewWeight > 0.0f ? Compiler->Constant(Layer.PreviewWeight) : INDEX_NONE;
			const int32 WeightCode = Compiler->StaticTerrainLayerWeight(Layer.LayerName, DefaultWeightCode, bTextureArrayEnabled);
			if (WeightCode != INDEX_NONE)
			{
				const int32 LayerCode = Layer.LayerInput.Expression
					                        ? Layer.LayerInput.Compile(Compiler)
					                        : Compiler->Constant3(static_cast<float>(Layer.ConstLayerInput.X),
					                                              static_cast<float>(Layer.ConstLayerInput.Y),
					                                              static_cast<float>(Layer.ConstLayerInput.Z));
				
				// Blend in the layer using the alpha value
				if (bIsShadingModel && Compiler->GetType(LayerCode) == EMaterialValueType::MCT_ShadingModel)
				{
					OutputCode = CompileShadingModelBlendFunction(Compiler, OutputCode, LayerCode, WeightCode);
				}
				else
				{
					OutputCode = Compiler->Lerp(OutputCode, LayerCode, WeightCode);
				}
			}
		}
	}

	if (OutputCode != INDEX_NONE)
	{
		// We've definitely passed the reentrant check here so we're good to call IsResultMaterialAttributes().
		bool bFoundExpression = false;
		bool bIsResultMaterialAttributes = false;
		for (int32 LayerIdx = 0; LayerIdx < Layers.Num(); LayerIdx++)
		{
			if (Layers[LayerIdx].HeightInput.Expression)
			{
				bool bHeightIsMaterialAttributes = Layers[LayerIdx].HeightInput.Expression->IsResultMaterialAttributes(Layers[LayerIdx].HeightInput.OutputIndex);
				if (bHeightIsMaterialAttributes)
				{
					Compiler->Errorf(TEXT("Height input (%s) does not accept MaterialAttributes"), *(Layers[LayerIdx].LayerName.ToString()));
				}
			}
			if (Layers[LayerIdx].LayerInput.Expression)
			{
				bool bLayerIsMaterialAttributes = Layers[LayerIdx].LayerInput.Expression->IsResultMaterialAttributes(Layers[LayerIdx].LayerInput.OutputIndex);
				if (!bFoundExpression)
				{
					bFoundExpression = true;
					bIsResultMaterialAttributes = bLayerIsMaterialAttributes;
				}
				else if (bIsResultMaterialAttributes != bLayerIsMaterialAttributes)
				{
					Compiler->Error(TEXT("Cannot mix MaterialAttributes and non MaterialAttributes nodes"));
					break;
				}
			}
		}
	}

	return OutputCode;
}

namespace UE::Landscape::Private
{

MIR::FValueRef BlendMany(
	MIR::FEmitter& Em, 
	const MIR::FType& InCommonType,
	const TArrayView<MIR::FValueRef>& InWeightBlendedLayerWeightRefs, 
	const TArrayView<MIR::FValueRef>& InWeightBlendedLayerInputRefs, 
	const MIR::FValueRef& InInvWeightBlendedSumRef,
	const TArrayView<MIR::FValueRef>& InAlphaBlendedLayerWeightRefs, 
	const TArrayView<MIR::FValueRef>& InAlphaBlendedLayerInputRefs, 
	const MIR::FValueRef& InMaxWeightRef,
	const MIR::FValueRef& InOptionalDefaultValue = MIR::FValueRef(),
	TOptional<TFunctionRef<MIR::FValueRef(const MIR::FValueRef& /*InLayerInputRef*/)>> InOptionalGetLayerInputRef = {})
{
	check(InWeightBlendedLayerWeightRefs.Num() == InWeightBlendedLayerInputRefs.Num());
	check(InAlphaBlendedLayerWeightRefs.Num() == InAlphaBlendedLayerInputRefs.Num());

	auto GetLayerInputRef = [&InOptionalGetLayerInputRef](const MIR::FValueRef& InLayerInputRef) -> MIR::FValueRef
	{
		return InOptionalGetLayerInputRef.IsSet() ? (*InOptionalGetLayerInputRef)(InLayerInputRef) : InLayerInputRef;
	};

	if (InCommonType.IsAnyFloat())
	{
		MIR::FValueRef OutputRef = InOptionalDefaultValue.IsValid() ? InOptionalDefaultValue : Em.Cast(Em.ConstantZero(MIR::EScalarKind::Float), InCommonType);

		// First, blend/renormalize the weight-blended layers
		for (int32 LayerIndex = 0; LayerIndex < InWeightBlendedLayerWeightRefs.Num(); ++LayerIndex)
		{
			const MIR::FValueRef FinalLayerInputRef = GetLayerInputRef(InWeightBlendedLayerInputRefs[LayerIndex]);
			// When a default is provided, accumulate the delta from it (V - Default).
			const MIR::FValueRef ContributionRef = InOptionalDefaultValue.IsValid() ? Em.Subtract(FinalLayerInputRef, InOptionalDefaultValue) : FinalLayerInputRef;
			OutputRef = Em.Add(OutputRef, Em.Multiply(ContributionRef, Em.Multiply(InInvWeightBlendedSumRef, InWeightBlendedLayerWeightRefs[LayerIndex])));
		}

		// Then blend in the alpha blended layers by lerp
		for (int32 LayerIndex = 0; LayerIndex < InAlphaBlendedLayerWeightRefs.Num(); ++LayerIndex)
		{
			const MIR::FValueRef FinalLayerInputRef = GetLayerInputRef(InAlphaBlendedLayerInputRefs[LayerIndex]);
			OutputRef = Em.Lerp(OutputRef, FinalLayerInputRef, InAlphaBlendedLayerWeightRefs[LayerIndex]);
		}

		return OutputRef;
	}
	else if (InCommonType.IsInteger())
	{
		// For now we will assume Integer => ShadingModel.
		// For ShadingModel, the default value is non-zero: EMaterialShadingModel::MSM_DefaultLit=1.
		// TODO [jonathan.bard]: remove once massimo.tristano has implemented a proper ShadingModel type with default value.
		MIR::FValueRef OutputRef = Em.ConstantInt(static_cast<int32>(EMaterialShadingModel::MSM_DefaultLit));
		//MIR::FValueRef OutputRef = InOptionalDefaultValue.IsValid() ? InOptionalDefaultValue : Em.Cast(Em.ConstantZero(MIR::EScalarKind::Integer), InCommonType);

		auto SelectDominantLayer = [&](const TArrayView<MIR::FValueRef>& InLayerWeightRefs, const TArrayView<MIR::FValueRef>& InLayerInputRefs)
		{
			for (int32 LayerIndex = 0; LayerIndex < InLayerWeightRefs.Num(); ++LayerIndex)
			{
				const MIR::FValueRef FinalLayerInputRef = GetLayerInputRef(InLayerInputRefs[LayerIndex]);
				
				// TODO [jonathan.bard] : Legacy behavior isn't ideal. Keep that for NMT, but plan to move both legacy and NMT to better logic.
				//// Legacy behavior :
				OutputRef = Em.Select(Em.LessThan(InLayerWeightRefs[LayerIndex], Em.ConstantFloat(0.5f)), OutputRef, FinalLayerInputRef);
				//// Better new Behavior : only select if the weight is >= MaxWeight AND > 0.5
				//OutputRef = Em.Select(Em.LessThan(InLayerWeightRefs[LayerIndex], InMaxWeightRef), OutputRef, FinalLayerInputRef);
				//OutputRef = Em.Select(Em.LessThan(InLayerWeightRefs[LayerIndex], Em.ConstantFloat(0.5f)), OutputRef, FinalLayerInputRef);
			}
		};

		// Both weight-blended and alpha-blended react the same way when it comes to integer, so simply run the selection twice
		SelectDominantLayer(InWeightBlendedLayerWeightRefs, InWeightBlendedLayerInputRefs);
		SelectDominantLayer(InAlphaBlendedLayerWeightRefs, InAlphaBlendedLayerInputRefs);

		return OutputRef;
	}
	else if (InCommonType.AsAggregate())
	{
		const MIR::FValueRef DefaultAggregate = Em.Aggregate(MaterialAttributesAggregate::Get());

		// Arguments are aggregates, so recursively blend each attribute pair.
		const UMaterialAggregate* MaterialAggregate = InCommonType.AsAggregate();
		MIR::TTemporaryArray<MIR::FValueRef> AttributeValues{ MaterialAggregate->Attributes.Num() };

		for (int32 MaterialAggregateIndex = 0; MaterialAggregateIndex < MaterialAggregate->Attributes.Num(); ++MaterialAggregateIndex)
		{
			// Pass the per-attribute default so the float accumulator can use delta blending.
			const MIR::FValueRef DefaultValue = Em.Subscript(DefaultAggregate, MaterialAggregateIndex);

			AttributeValues[MaterialAggregateIndex] = BlendMany(
				Em, 
				MIR::FType::FromMaterialValueType(MaterialAggregate->Attributes[MaterialAggregateIndex].ToMaterialValueType()),
				InWeightBlendedLayerWeightRefs, 
				InWeightBlendedLayerInputRefs, 
				InInvWeightBlendedSumRef,
				InAlphaBlendedLayerWeightRefs, 
				InAlphaBlendedLayerInputRefs, 
				InMaxWeightRef,
				/*InOptionalDefaultValue = */DefaultValue,
				/*InOptionalGetLayerInputRef = */{ [SubscriptIndex = MaterialAggregateIndex, &Em](const MIR::FValueRef& InLayerInputRef) { return Em.Subscript(InLayerInputRef, SubscriptIndex); } });
		}

		return Em.Aggregate(MaterialAggregate, {}, AttributeValues);
	}
	else if (InCommonType.IsSubstrateData())
	{
		// Ignore this attribute for now. FrontMaterial should be removed from MaterialAttributes. @massimo.tristano, @charles.derousiers, @sebastien.hillaire
		return Em.SubstrateDefaultSlab();
	}
	else
	{
		Em.Errorf(TEXT("Cannot blend values of type '%s'."), *InCommonType.GetSpelling());
		return Em.Poison();
	}
}

} // namespace UE::Landscape::Private

void UMaterialExpressionLandscapeLayerBlend::Build(MIR::FEmitter& Em)
{
	const bool bTextureArrayEnabled = UE::Landscape::Private::UseWeightmapTextureArray(Em.GetShaderPlatform());

	// For renormalization (weight/height-blended)
	MIR::FValueRef WeightBlendedSumRef = Em.ConstantZero(MIR::EScalarKind::Float);
	// For integer blending, keep track of the max weight
	MIR::FValueRef MaxWeightRef = Em.ConstantZero(MIR::EScalarKind::Float);

	// Temporary store for each layer's weight and input, each into 2 arrays.
	// One for weight-blended layers (LB_WeightBlend, LB_HeightBlend).
	// One for alpha-blended ones (LB_AlphaBlend).
	TArray<MIR::FValueRef> WeightBlendedLayerWeightRefs, WeightBlendedLayerInputRefs;
	TArray<MIR::FValueRef> AlphaBlendedLayerWeightRefs, AlphaBlendedLayerInputRefs;
	MIR::FType CommonType = MIR::FType::MakeVoid();
	for (int32 LayerIndex = 0; LayerIndex < Layers.Num(); ++LayerIndex)
	{
		const FLayerBlendInput& Layer = Layers[LayerIndex];
		const MIR::FValueRef LayerInputRef = Em.InputDefaultFloat3(&Layer.LayerInput, FVector3f(Layer.ConstLayerInput));
		const MIR::FValueRef DefaultWeightRef = (Layer.PreviewWeight > 0.0f) ? Em.ConstantFloat(Layer.PreviewWeight) : MIR::FValueRef{};
		const MIR::FValueRef TerrainLayerWeightRef = UE::Landscape::Private::BuildStaticTerrainLayerWeight(Em, Layer.LayerName, DefaultWeightRef, bTextureArrayEnabled);

		// Deal with input types.
		if (CommonType.IsVoid())
		{
			CommonType = LayerInputRef->Type;
		}
		// Try to find the common type between the blended inputs.
		else
		{
			if (MIR::FType LocalCommonType = Em.TryGetCommonType(LayerInputRef->Type, CommonType); !LocalCommonType.IsPoison())
			{
				CommonType = LocalCommonType;
			}
			else
			{
				Em.Errorf(TEXT("Incompatible input types for layer [%i] (%s) : %s vs. %s"), LayerIndex, *Layer.LayerName.ToString(), *LayerInputRef->Type.GetSpelling(), *CommonType.GetSpelling());
			}
		}

		if (TerrainLayerWeightRef.IsValid())
		{
			MIR::FValueRef FinalLayerWeightRef = TerrainLayerWeightRef;
			switch (Layer.BlendType)
			{
			case LB_WeightBlend:
			{
				WeightBlendedLayerWeightRefs.Add(TerrainLayerWeightRef);
				WeightBlendedLayerInputRefs.Add(LayerInputRef);
				WeightBlendedSumRef = Em.Add(WeightBlendedSumRef, TerrainLayerWeightRef);
			}
			break;
			case LB_HeightBlend:
			{
				// Height input
				const MIR::FValueRef HeightRef = Em.InputDefaultFloat(&Layer.HeightInput, Layer.ConstHeightInput);
				FinalLayerWeightRef = Em.Clamp(
					Em.Add(Em.Lerp(Em.ConstantFloat(-1.0f), Em.ConstantFloat(1.0f), TerrainLayerWeightRef), HeightRef),
					Em.ConstantFloat(0.0001f), Em.ConstantFloat(1.0f));

				// LB_HeightBlend is kind of a misnomer because it's actually weight-blended but with a weight that has been adjusted by another input.
				WeightBlendedLayerWeightRefs.Add(FinalLayerWeightRef);
				WeightBlendedLayerInputRefs.Add(LayerInputRef);
				WeightBlendedSumRef = Em.Add(WeightBlendedSumRef, FinalLayerWeightRef);
			}
			break;
			case LB_AlphaBlend:
			{
				AlphaBlendedLayerWeightRefs.Add(TerrainLayerWeightRef);
				AlphaBlendedLayerInputRefs.Add(LayerInputRef);
			}
			break;
			default:
				checkNoEntry();
			}
			MaxWeightRef = Em.Max(MaxWeightRef, FinalLayerWeightRef);
		}
	}

	// Return if there was any error prior to this (e.g. wrong types being blended).
	UE_MIR_CHECKPOINT(Em);

	// Early-out when nothing to blend
	if (WeightBlendedLayerWeightRefs.IsEmpty() && AlphaBlendedLayerWeightRefs.IsEmpty())
	{
		Em.Output(0, Em.ConstantDefault(CommonType));
		return;
	}
	check(!CommonType.IsVoid());

	// Cast all arguments to the common type if necessary:
	auto CastLayerInputRefsToCommonType = [&](TArray<MIR::FValueRef>& InLayerInputRefs)
	{
		for (MIR::FValueRef& LayerInputRef : InLayerInputRefs)
		{
			if (LayerInputRef->Type != CommonType)
			{
				LayerInputRef = Em.Cast(LayerInputRef, CommonType);
			}
		}
	};

	CastLayerInputRefsToCommonType(WeightBlendedLayerInputRefs);
	CastLayerInputRefsToCommonType(AlphaBlendedLayerInputRefs);

	// Legacy behavior always normalizes weight sum.
	// New behavior is to normalize only when the weight sum is above 1.
	// Then: FinalWeight = Weight / max(WeightSum, 1) so that the added weights are in the [0, 1] range
	const MIR::FValueRef MinValueRef = GLayerBlendLegacyBehavior ? Em.ConstantFloat(UE_KINDA_SMALL_NUMBER) : Em.ConstantFloat(1.f);
	const MIR::FValueRef DividerRef = Em.Max(WeightBlendedSumRef, MinValueRef);
	const MIR::FValueRef InvWeightBlendedSumRef = Em.Divide(Em.ConstantOne(MIR::EScalarKind::Float), DividerRef);

	const MIR::FValueRef OutputRef = UE::Landscape::Private::BlendMany(
		Em, 
		CommonType,
		WeightBlendedLayerWeightRefs, WeightBlendedLayerInputRefs, InvWeightBlendedSumRef,
		AlphaBlendedLayerWeightRefs, AlphaBlendedLayerInputRefs, MaxWeightRef);

	Em.Output(0, OutputRef);
}

#endif // WITH_EDITOR

UObject* UMaterialExpressionLandscapeLayerBlend::GetReferencedTexture() const
{
	return GEngine->WeightMapPlaceholderTexture;
}

UMaterialExpression::ReferencedTextureArray UMaterialExpressionLandscapeLayerBlend::GetReferencedTextures() const
{
	return { GEngine->WeightMapPlaceholderTexture, GEngine->WeightMapArrayPlaceholderTexture };
}

#if WITH_EDITOR
void UMaterialExpressionLandscapeLayerBlend::GetCaption(TArray<FString>& OutCaptions) const
{
	OutCaptions.Add(FString("Landscape Layer Blend"));
}

void UMaterialExpressionLandscapeLayerBlend::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	// Clear out any height expressions for layers not using height blending
	for (int32 LayerIdx = 0; LayerIdx<Layers.Num(); LayerIdx++)
	{
		if (Layers[LayerIdx].BlendType != LB_HeightBlend)
		{
			Layers[LayerIdx].HeightInput.Expression = nullptr;
		}
	}

	if (PropertyChangedEvent.MemberProperty)
	{
		const FName PropertyName = PropertyChangedEvent.MemberProperty->GetFName();
		if (PropertyName == GET_MEMBER_NAME_CHECKED(UMaterialExpressionLandscapeLayerBlend, Layers))
		{
			if (UMaterialGraphNode* MatGraphNode = Cast<UMaterialGraphNode>(GraphNode))
			{
				MatGraphNode->RecreateAndLinkNode();
			}
		}
	}
}

void UMaterialExpressionLandscapeLayerBlend::GetLandscapeLayerNames(TArray<FName>& OutLayers) const
{
	for (const FLayerBlendInput& Layer : Layers)
	{
		OutLayers.AddUnique(Layer.LayerName);
	}
}
#endif // WITH_EDITOR

#undef LOCTEXT_NAMESPACE
