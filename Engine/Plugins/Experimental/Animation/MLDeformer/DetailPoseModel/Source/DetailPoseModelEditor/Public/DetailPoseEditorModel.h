// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "NeuralMorphEditorModel.h"
#include "DetailPoseModel.h"
#include "Templates/UniquePtr.h"

#define UE_API DETAILPOSEMODELEDITOR_API

class UDetailPoseModelInstance;
class UNeuralMorphNetworkInstance;

namespace UE::DetailPoseModel
{
	using namespace UE::MLDeformer;

	class FDetailPoseModelEditorActor;

	/**
	 * The editor model for the Detail Pose Model.
	 */
	class FDetailPoseEditorModel
		: public UE::NeuralMorphModel::FNeuralMorphEditorModel
	{
	public:
		// We need to implement this static MakeInstance method.
		static UE_API FMLDeformerEditorModel* MakeInstance();

		// FGCObject overrides.
		FString GetReferencerName() const override final						{ return TEXT("FDetailPoseEditorModel"); }
		// ~END FGCObject overrides.
	
		// FMLDeformerEditorModel overrides.
		UE_API FMLDeformerTrainingInputAnim* GetTrainingInputAnim(int32 Index) const override final;
		UE_API void UpdateTimelineTrainingAnimList() override final;
		UE_API void OnPropertyChanged(FPropertyChangedEvent& PropertyChangedEvent) override final;
		UE_API void OnPostTraining(ETrainingResult TrainingResult, bool bUsePartiallyTrainedWhenAborted) override final;
		UE_API void InitInputInfo(UMLDeformerInputInfo* InputInfo) override final;
		UE_API void CreateActors(const TSharedRef<IPersonaPreviewScene>& InPersonaPreviewScene) override final;
		UE_API void ClearWorld() override final;
		UE_API void Tick(FEditorViewportClient* ViewportClient, float DeltaTime) override final;
		UE_API void UpdateActorVisibility() override final;
		UE_API ETrainingResult Train() override final;
		// ~END FMLDeformerEditorModel overrides.

		// FMLDeformerMorphModelEditorModel overrides.
		UE_API void InitEngineMorphTargets(const TArray<FVector3f>& Deltas) override final;
		// ~END FMLDeformerMorphModelEditorModel overrides.

		/** Get a pointer to the runtime model. */
		UDetailPoseModel* GetDetailPoseModel() const							{ return Cast<UDetailPoseModel>(Model); }

	private:
		UE_API void CalculateDetailPoseDeltas(TArray<FVector3f>& OutDeltas, TArray<FDetailPoseModelDetailPose>& OutDetailPoses);
		UE_API void CalculateDetailPoseDeltas(int32 DetailPoseIndex, FMLDeformerGeomCacheSampler& Sampler, UDetailPoseModelInstance* ModelInstance, TArrayView<FVector3f> OutDeltas, FDetailPoseModelDetailPose& OutDetailPose);

		UE_API FDetailPoseModelEditorActor* CreateDetailPoseActor(UWorld* World) const;
		UE_API void UpdateDetailPoseActor(FDetailPoseModelEditorActor& Actor) const;

		UE_API UMLDeformerComponent* GetTestMLDeformerComponent() const;

	private:
		/** The training input anim object that holds the detail pose anim sequence and geom cache sequence. */
		mutable TUniquePtr<FMLDeformerGeomCacheTrainingInputAnim> DetailPosesAnim;

		/** The detail pose deltas, of size (NumDetailPoses * NumBaseMeshVerts). */
		TArray<FVector3f> DetailPosesDeltas;

		/** 
		 * The editor actor that represents the detail pose actor. It is used to show the currently used detail pose. 
		 * It's creation and destruction are managed internally.
		 * @see CreateActors.
		 */
		FDetailPoseModelEditorActor* DetailPoseActor = nullptr;
	};

}	// namespace UE::DetailPoseModel

#undef UE_API
