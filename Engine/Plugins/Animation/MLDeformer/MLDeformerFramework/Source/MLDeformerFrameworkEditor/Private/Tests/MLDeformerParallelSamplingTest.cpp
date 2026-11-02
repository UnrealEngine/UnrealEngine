// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "BoneWeights.h"
#include "Engine/SkeletalMesh.h"
#include "Features/IModularFeatures.h"
#include "MLDeformerMaskHelpers.h"
#include "MLDeformerVertexMap.h"
#include "Async/ParallelFor.h"
#include "Misc/MemStack.h"
#include "ReferenceSkeleton.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkinWeightVertexBuffer.h"
#include "Tools/TrainingDataProcessor/TrainingDataProcessorSampling.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::MLDeformer::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMLDeformerVertexMapTest, "MLDeformer.ParallelSampling.VertexMapFirstMatch", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

	bool FMLDeformerVertexMapTest::RunTest(const FString& Parameters)
	{
		const TArray<int32> RenderVertexMap = { INDEX_NONE, 2, 2, 0, 7, -2 };
		TArray<int32> ImportedVertexMap;
		Private::BuildImportedVertexMap(RenderVertexMap, 4, ImportedVertexMap);
		TestEqual(TEXT("Missing, duplicate and invalid imported vertices"), ImportedVertexMap, TArray<int32>({ 3, INDEX_NONE, 1, INDEX_NONE }));
		Private::BuildImportedVertexMap(RenderVertexMap, 0, ImportedVertexMap);
		TestTrue(TEXT("An empty imported mesh has no mappings"), ImportedVertexMap.IsEmpty());
		Private::BuildImportedVertexMap(TConstArrayView<int32>(), 3, ImportedVertexMap);
		TestEqual(TEXT("An empty render mesh leaves every imported vertex unmapped"), ImportedVertexMap, TArray<int32>({ INDEX_NONE, INDEX_NONE, INDEX_NONE }));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMLDeformerMaskSeamTest, "MLDeformer.ParallelSampling.MaskSeamDuplicates", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

	bool FMLDeformerMaskSeamTest::RunTest(const FString& Parameters)
	{
		constexpr int32 NumRenderVertices = 32768;
		constexpr int32 NumImportedVertices = 258;
		FSkeletalMeshLODRenderData LODData(false);
		LODData.RenderSections.SetNum(2);
		LODData.RenderSections[0].NumVertices = NumRenderVertices / 2;
		LODData.RenderSections[0].BoneMap = { 0, 1, 0 };
		LODData.RenderSections[1].BaseVertexIndex = NumRenderVertices / 2;
		LODData.RenderSections[1].NumVertices = NumRenderVertices / 2;
		LODData.RenderSections[1].BoneMap = { 1, 0, 0 };

		TArray<FSkinWeightInfo> VertexWeights;
		VertexWeights.SetNumZeroed(NumRenderVertices);
		TArray<int32> ImportedVertexNumbers;
		ImportedVertexNumbers.SetNumUninitialized(NumRenderVertices);
		for (int32 VertexIndex = 0; VertexIndex < NumRenderVertices; ++VertexIndex)
		{
			ImportedVertexNumbers[VertexIndex] = VertexIndex % (NumImportedVertices - 2);
			VertexWeights[VertexIndex].InfluenceBones[0] = 0;
			VertexWeights[VertexIndex].InfluenceBones[1] = 1;
			VertexWeights[VertexIndex].InfluenceBones[2] = 2;
			VertexWeights[VertexIndex].InfluenceWeights[0] = 1 + VertexIndex % 10000;
			VertexWeights[VertexIndex].InfluenceWeights[1] = 32768;
			VertexWeights[VertexIndex].InfluenceWeights[2] = 65535 - VertexWeights[VertexIndex].InfluenceWeights[0] - 32768;
		}
		ImportedVertexNumbers[0] = INDEX_NONE;
		ImportedVertexNumbers[1] = NumImportedVertices;

		for (const int32 MaxInfluences : { 4, 12 })
		{
			for (const bool bUse16BitWeight : { false, true })
			{
				FSkinWeightVertexBuffer SkinWeights;
				SkinWeights.SetNeedsCPUAccess(true);
				SkinWeights.SetMaxBoneInfluences(MaxInfluences);
				SkinWeights.SetUse16BitBoneWeight(bUse16BitWeight);
				SkinWeights = VertexWeights;

				TArray<float> InitialMask;
				InitialMask.SetNumUninitialized(NumImportedVertices);
				for (int32 VertexIndex = 0; VertexIndex < NumImportedVertices; ++VertexIndex)
				{
					InitialMask[VertexIndex] = VertexIndex % 2 == 0 ? 0.125f : 1048576.0f;
				}
				TArray<float> ExpectedMask = InitialMask;
				for (int32 VertexIndex = 0; VertexIndex < NumRenderVertices; ++VertexIndex)
				{
					const int32 ImportedVertex = ImportedVertexNumbers[VertexIndex];
					if (!ExpectedMask.IsValidIndex(ImportedVertex))
					{
						continue;
					}
					const TArray<FBoneIndexType>& BoneMap = LODData.RenderSections[VertexIndex / (NumRenderVertices / 2)].BoneMap;
					for (int32 InfluenceIndex = 0; InfluenceIndex < MaxInfluences; ++InfluenceIndex)
					{
						const uint16 Weight = SkinWeights.GetBoneWeight(VertexIndex, InfluenceIndex);
						if (Weight > 0 && BoneMap[SkinWeights.GetBoneIndex(VertexIndex, InfluenceIndex)] == 0)
						{
							ExpectedMask[ImportedVertex] += static_cast<float>(Weight) * UE::AnimationCore::InvMaxRawBoneWeightFloat;
						}
					}
				}

				for (int32 RepeatIndex = 0; RepeatIndex < 8; ++RepeatIndex)
				{
					TArray<float> ActualMask = InitialMask;
					MaskHelpers::ApplyBoneToMask(0, LODData, SkinWeights, ImportedVertexNumbers, ActualMask);
					for (int32 VertexIndex = 0; VertexIndex < NumImportedVertices; ++VertexIndex)
					{
						if (!TestEqual(TEXT("Seam contributions retain serial floating point order"), ActualMask[VertexIndex], ExpectedMask[VertexIndex]))
						{
							return false;
						}
					}
				}
			}
		}
		return !HasAnyErrors();
	}

	class FScopedLegacySamplingModel
	{
	public:
		FScopedLegacySamplingModel()
		{
			IModularFeatures& Features = IModularFeatures::Get();
			const FName FeatureName = UE::Anim::DataModel::IAnimationDataModels::GetModularFeatureName();
			SuspendedFeatures = Features.GetModularFeatureImplementations<UE::Anim::DataModel::IAnimationDataModels>(FeatureName);
			for (UE::Anim::DataModel::IAnimationDataModels* Feature : SuspendedFeatures)
			{
				Features.UnregisterModularFeature(FeatureName, Feature);
			}
		}

		~FScopedLegacySamplingModel()
		{
			IModularFeatures& Features = IModularFeatures::Get();
			const FName FeatureName = UE::Anim::DataModel::IAnimationDataModels::GetModularFeatureName();
			for (UE::Anim::DataModel::IAnimationDataModels* Feature : SuspendedFeatures)
			{
				Features.RegisterModularFeature(FeatureName, Feature);
			}
		}

	private:
		TArray<UE::Anim::DataModel::IAnimationDataModels*> SuspendedFeatures;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMLDeformerRetargetSamplingTest, "MLDeformer.ParallelSampling.RetargetContexts", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

	bool FMLDeformerRetargetSamplingTest::RunTest(const FString& Parameters)
	{
		const TStrongObjectPtr<USkeleton> SkeletonOwner(NewObject<USkeleton>());
		const TStrongObjectPtr<USkeletalMesh> MeshOwner(NewObject<USkeletalMesh>());
		USkeleton* Skeleton = SkeletonOwner.Get();
		USkeletalMesh* Mesh = MeshOwner.Get();
		if (!Skeleton || !Mesh)
		{
			AddError(TEXT("Failed to create the sampling skeleton"));
			return false;
		}
		Mesh->SetSkeleton(Skeleton);
		{
			FReferenceSkeletonModifier Modifier(Mesh->GetRefSkeleton(), Skeleton);
			Modifier.Add(FMeshBoneInfo(FName("root"), TEXT("root"), INDEX_NONE), FTransform::Identity);
			Modifier.Add(FMeshBoneInfo(FName("child"), TEXT("child"), 0), FTransform(FVector(0.0, 10.0, 0.0)));
		}
		if (!Skeleton->MergeAllBonesToBoneTree(Mesh, false))
		{
			AddError(TEXT("Failed to populate the sampling skeleton"));
			return false;
		}
		Skeleton->SetBoneTranslationRetargetingMode(1, EBoneTranslationRetargetingMode::OrientAndScale);

		const FScopedLegacySamplingModel ScopedLegacyModel;
		const TStrongObjectPtr<UAnimSequence> SequenceOwner(NewObject<UAnimSequence>());
		UAnimSequence* Sequence = SequenceOwner.Get();
		if (!Sequence)
		{
			AddError(TEXT("Failed to create the sampling animation"));
			return false;
		}
		Sequence->SetSkeleton(Skeleton);
		constexpr int32 NumFrames = 2048;
		IAnimationDataController& Controller = Sequence->GetController();
		Controller.OpenBracket(NSLOCTEXT("MLDeformerParallelSamplingTest", "Initialize", "Initialize sampling animation"), false);
		Controller.InitializeModel();
		Controller.SetFrameRate(FFrameRate(30, 1), false);
		Controller.SetNumberOfFrames(NumFrames, false);
		for (int32 BoneIndex = 0; BoneIndex < 2; ++BoneIndex)
		{
			TArray<FVector3f> Positions;
			TArray<FQuat4f> Rotations;
			TArray<FVector3f> Scales;
			Positions.SetNumUninitialized(NumFrames + 1);
			Rotations.Init(FQuat4f::Identity, NumFrames + 1);
			Scales.Init(FVector3f::OneVector, NumFrames + 1);
			for (int32 FrameIndex = 0; FrameIndex <= NumFrames; ++FrameIndex)
			{
				Positions[FrameIndex] = FVector3f(FrameIndex * 0.001f, BoneIndex * 10.0f, FrameIndex * 0.002f);
			}
			const FName BoneName = BoneIndex == 0 ? FName("root") : FName("child");
			Controller.AddBoneCurve(BoneName, false);
			Controller.SetBoneTrackKeys(BoneName, Positions, Rotations, Scales, false);
		}
		Controller.NotifyPopulated();
		Controller.CloseBracket(false);
		Sequence->CacheDerivedDataForCurrentPlatform();
		Sequence->WaitOnExistingCompression();

		TArray<FTransform3f> ExpectedTransforms;
		ExpectedTransforms.SetNumUninitialized(NumFrames * 2);
		FMemMark TestMark(FMemStack::Get());
		const int32 InitialMemStackBytes = FMemStack::Get().GetByteCount();
		TrainingDataProcessor::SampleAnimationFrames(*Sequence, *Skeleton, ExpectedTransforms, EParallelForFlags::ForceSingleThread);
		TestEqual(TEXT("Frame scratch memory is reclaimed before the next batch"), FMemStack::Get().GetByteCount(), InitialMemStackBytes);
		TestTrue(TEXT("Animation sampling produces animated transforms"), !ExpectedTransforms[2].Equals(ExpectedTransforms[0], 0.0f));

		TArray<FTransform3f> ActualTransforms;
		ActualTransforms.SetNumUninitialized(ExpectedTransforms.Num());
		for (int32 RepeatIndex = 0; RepeatIndex < 8; ++RepeatIndex)
		{
			TrainingDataProcessor::SampleAnimationFrames(*Sequence, *Skeleton, ActualTransforms);
			for (int32 TransformIndex = 0; TransformIndex < ExpectedTransforms.Num(); ++TransformIndex)
			{
				if (!TestTrue(TEXT("Parallel retarget sampling matches serial output"), ActualTransforms[TransformIndex].Equals(ExpectedTransforms[TransformIndex], 0.0f)))
				{
					return false;
				}
			}
		}
		return !HasAnyErrors();
	}
}

#endif
