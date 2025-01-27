// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "TraitCore/Trait.h"
#include "TraitCore/TraitSharedData.h"
#include "TraitInterfaces/IUpdate.h"
#include "TraitInterfaces/IEvaluate.h"
#include "Animation/InputScaleBias.h"
// --- ---
#include "AlphaBlendTrait.generated.h"

USTRUCT(meta = (DisplayName = "Alpha Blend"))
struct FAlphaBlendTraitSharedData : public FAnimNextTraitSharedData
{
	GENERATED_BODY()

	// alpha value handler
	UPROPERTY(EditAnywhere, Category = Settings, meta = (EditConditionHides, EditCondition = "AlphaInputType == EAnimAlphaInputType::Float"))
	float Alpha = 1.f;

	UPROPERTY(EditAnywhere, Category=Settings, meta = (Hidden, EditConditionHides, EditCondition = "AlphaInputType == EAnimAlphaInputType::Float"))
	FInputScaleBias AlphaScaleBias;

	UPROPERTY(EditAnywhere, Category = Settings, meta = (Hidden, DisplayAfter = "AlphaCurveName", EditConditionHides, EditCondition = "AlphaInputType == EAnimAlphaInputType::Float || AlphaInputType == EAnimAlphaInputType::Curve"))
	FInputScaleBiasClamp AlphaScaleBiasClamp;

	UPROPERTY(EditAnywhere, Category = Settings, meta = (DisplayName = "bEnabled", EditConditionHides, EditCondition = "AlphaInputType == EAnimAlphaInputType::Bool"))
	bool bAlphaBoolEnabled = true;

	UPROPERTY(EditAnywhere, Category = Settings, meta = (Hidden, DisplayName = "Blend Settings", EditConditionHides, EditCondition = "AlphaInputType == EAnimAlphaInputType::Bool"))
	FInputAlphaBoolBlend AlphaBoolBlend;

	UPROPERTY(EditAnywhere, Category = Settings, meta = (EditConditionHides, EditCondition = "AlphaInputType == EAnimAlphaInputType::Curve"))
	FName AlphaCurveName = NAME_None;

	UPROPERTY(EditAnywhere, Category = Settings)
	EAnimAlphaInputType AlphaInputType = EAnimAlphaInputType::Float;

	// Latent pin support boilerplate
#define TRAIT_LATENT_PROPERTIES_ENUMERATOR(GeneratorMacro) \
		GeneratorMacro(Alpha) \
		GeneratorMacro(bAlphaBoolEnabled) \
		GeneratorMacro(AlphaBoolBlend) \
		GeneratorMacro(AlphaCurveName) \
		GeneratorMacro(AlphaInputType) \

	GENERATE_TRAIT_LATENT_PROPERTIES(FAlphaBlendTraitSharedData, TRAIT_LATENT_PROPERTIES_ENUMERATOR)
#undef TRAIT_LATENT_PROPERTIES_ENUMERATOR
};

namespace UE::AnimNext
{

USTRUCT(meta = (DisplayName = "Alpha Blend"))
struct FAlphaBlendTrait : FAdditiveTrait, IUpdate, IEvaluate
{
	typedef FBaseTrait Super;

	DECLARE_ANIM_TRAIT(FAlphaBlendTrait, 0xa7c496ca, FAdditiveTrait)

	using FSharedData = FAlphaBlendTraitSharedData;
		
	struct FInstanceData : FTrait::FInstanceData
	{
		FInputAlphaBoolBlend AlphaBoolBlend;
		FInputScaleBiasClamp AlphaScaleBiasClamp;

		float DeltaTime = 0.f;
		float InternalAlpha = 1.f;
		float ComputedAlphaValue = 0.f;

		void Construct(const FExecutionContext& Context, const FTraitBinding& Binding);
	};

	// IUpdate
	virtual void OnBecomeRelevant(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const override;
	virtual void PreUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const override;

	// IEvaluate impl
	virtual void PostEvaluate(FEvaluateTraversalContext& Context, const TTraitBinding<IEvaluate>& Binding) const override;

	static float ComputeAlphaValue(const EAnimAlphaInputType AlphaInputType, const FAlphaBlendTraitSharedData* SharedData, FInstanceData* InstanceData, float DeltaTime);
};

} // namespace UE::AnimNext
