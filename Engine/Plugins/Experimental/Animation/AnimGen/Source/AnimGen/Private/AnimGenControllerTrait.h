// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "TraitCore/Trait.h"
#include "TraitInterfaces/IEvaluate.h"
#include "TraitInterfaces/IGarbageCollection.h"
#include "TraitInterfaces/IUpdate.h"
#include "TraitInterfaces/INotifySource.h"

#include "AnimGenController.h"

#include "AnimGenControllerTrait.generated.h"

namespace UE::Learning
{
	struct FNeuralNetworkInference;
}

/** Trait shared data for  the AnimGenController. */
USTRUCT(meta = (DisplayName = "Anim Gen Controller", ShowTooltip = true))
struct FAnimNextAnimGenControllerTraitSharedData : public FAnimNextTraitSharedData
{
	GENERATED_BODY()

public:

	/** Controller asset used by the trait */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (PinShownByDefault))
	TObjectPtr<UAnimGenController> Controller;

	/** Control Object taken as input */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (PinShownByDefault))
	FAnimGenControlObject ControlObject;

	/** Control Object Element from Control Object to use as input */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (PinShownByDefault))
	FAnimGenControlObjectElement ControlObjectElement;

	/** The world-space transform of the mesh (pre-movement). */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (PinShownByDefault))
	FTransform MeshTransform = FTransform::Identity;

	/** Minimum Smoothing time to use - mixes the predicted pose with an integration of the predicted velocity. */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (PinShownByDefault, ClampMin = "0.0", UIMin = "0.0"))
	float MinPoseSmoothingTime = 0.05f;

	/** Maximum Smoothing time to use - mixes the predicted pose with an integration of the predicted velocity. */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (PinShownByDefault, ClampMin = "0.0", UIMin = "0.0"))
	float MaxPoseSmoothingTime = 0.25f;

	/** Which LOD level to use **/
	UPROPERTY(EditAnywhere, Category = Settings, meta = (PinShownByDefault, ClampMin = "0", UIMin = "0", ClampMax = "2", UIMax = "2"))
	int32 LODLevel = 0;

	/** If to draw debug the pose state */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (PinShownByDefault))
	bool bDrawDebugPoseState = true;

public:

	/** If to get the root bone from the pose history */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (Inline))
	bool bRootFromPoseHistory = true;

	/** Frame Attributes to output as curves */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (Inline))
	TArray<FName> CurveAttributes;

	/** Attribute names to anim notify states to produce */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (Inline))
	TArray<FName> AnimNotifyStateAttributeNames;

	/** Classes of anim notify states to produce */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (Inline))
	TArray<TSubclassOf<UAnimNotifyState>> AnimNotifyStateClasses;

	/** Attribute names to anim notifies to produce */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (Inline))
	TArray<FName> AnimNotifyAttributeNames;

	/** Classes of anim notifies to produce */
	UPROPERTY(EditAnywhere, Category = Settings, meta = (Inline))
	TArray<TSubclassOf<UAnimNotify>> AnimNotifyClasses;

public:

	// Latent pin support boilerplate
#define TRAIT_LATENT_PROPERTIES_ENUMERATOR(GeneratorMacro) \
		GeneratorMacro(Controller) \
		GeneratorMacro(ControlObject) \
		GeneratorMacro(ControlObjectElement) \
		GeneratorMacro(MeshTransform) \
		GeneratorMacro(MinPoseSmoothingTime) \
		GeneratorMacro(MaxPoseSmoothingTime) \
		GeneratorMacro(LODLevel) \
		GeneratorMacro(bDrawDebugPoseState)

	GENERATE_TRAIT_LATENT_PROPERTIES(FAnimNextAnimGenControllerTraitSharedData, TRAIT_LATENT_PROPERTIES_ENUMERATOR)
#undef TRAIT_LATENT_PROPERTIES_ENUMERATOR
};

namespace UE::UAF
{
	/**
	 * FAnimGenControllerTrait
	 * 
	 * A trait for generating animation via the AnimGenController
	 */
	struct FAnimGenControllerTrait : FBaseTrait, IEvaluate, IUpdate, INotifySource, IGarbageCollection
	{
		DECLARE_ANIM_TRAIT(FAnimGenControllerTrait, FBaseTrait)

		using FSharedData = FAnimNextAnimGenControllerTraitSharedData;

		struct FInstanceData : FTrait::FInstanceData
		{
			// Random State for Noise
			
			uint32 RandomState = 1234;

			// Active Controller Instance

			TObjectPtr<UAnimGenController> ActiveController;

			// Control Variables

			bool bControlsValid = false;
			int32 ControlVectorSize = 0;
			int32 EncodedControlVectorSize = 0;
			int32 ControlDistributionVectorSize = 0;
			TLearningArray<2, float> ControlVector;
			TLearningArray<2, float> EncodedControlVector;

			// Pose Variables

			bool bPoseStateRequiresReset = true;
			FAnimDatabasePoseState PoseState;
			int32 EncodedPoseVectorSize = 0;
			int32 PoseVectorSize = 0;
			TLearningArray<2, float> EncodedPoseVector;
			TLearningArray<2, float> NextEncodedPoseVector;
			TLearningArray<2, float> UnnormalizedEncodedPoseVector;
			TLearningArray<2, float> PoseVector;
			UE::AnimDatabase::FPoseData OutputPoseData;

			// Network Instances

			TLearningArray<2, float> DenoiserInputVector;
			TLearningArray<2, float> DenoiserOutputVector;
			TSharedPtr<UE::Learning::FNeuralNetworkInference> ControlEncoderInference;
			TSharedPtr<UE::Learning::FNeuralNetworkInference> LOD0Inference;
			TSharedPtr<UE::Learning::FNeuralNetworkInference> LOD1Inference;
			TSharedPtr<UE::Learning::FNeuralNetworkInference> LOD2Inference;
			TSharedPtr<UE::Learning::FNeuralNetworkInference> EncoderInference;
			TSharedPtr<UE::Learning::FNeuralNetworkInference> DecoderInference;

			/** Internal buffer of AnimNotifyEvents */
			TArray<FAnimNotifyEvent> AnimNotifyEvents;

			/** Internal buffer of AnimNotifyEventReferences */
			TArray<FAnimNotifyEventReference> AnimNotifyEventReferences;
		};

		// IEvaluate impl
		virtual void PostEvaluate(FEvaluateTraversalContext& Context, const TTraitBinding<IEvaluate>& Binding) const override;

		// IUpdate impl
		virtual void PostUpdate(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const override;
		virtual void OnBecomeRelevant(FUpdateTraversalContext& Context, const TTraitBinding<IUpdate>& Binding, const FTraitUpdateState& TraitState) const override;

		// IGarbageCollection impl
		virtual void AddReferencedObjects(const FExecutionContext& Context, const TTraitBinding<IGarbageCollection>& Binding, FReferenceCollector& Collector) const override;

		// INotifySource impl
		virtual void GetNotifies(FExecutionContext& Context, const TTraitBinding<INotifySource>& Binding, float StartPosition, float Duration, bool bLooping, TArray<FAnimNotifyEventReference>& OutNotifies) const override;
	};
}
