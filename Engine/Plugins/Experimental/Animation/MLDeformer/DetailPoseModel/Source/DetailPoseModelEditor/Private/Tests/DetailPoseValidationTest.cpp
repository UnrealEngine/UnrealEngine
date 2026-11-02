// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DetailPoseEditorModel.h"
#include "DetailPoseModel.h"
#include "DetailPoseModelInputInfo.h"
#include "DetailPoseModelInstance.h"
#include "DetailPoseResidual.h"
#include "MLDeformerAsset.h"
#include "MLDeformerEditorToolkit.h"
#include "MLDeformerTestHelpers.h"
#include "NeuralMorphNetwork.h"
#include "Animation/MorphTarget.h"
#include "UObject/UnrealType.h"
#include "Components/ExternalMorphSet.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/FileManager.h"
#include "HAL/UnrealMemory.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Serialization/ObjectWriter.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::DetailPoseModel::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDetailPoseResidualTest, "MLDeformer.DetailPoseModel.ResidualCalculation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

	bool FDetailPoseResidualTest::RunTest(const FString& Parameters)
	{
		constexpr int32 NumVertices = 1003;
		constexpr int32 NumMorphTargets = 5;
		constexpr float LargeDelta = 16777216.0f;
		const float MorphWeights[] = {-0.5f, 0.25f, 0.0f, 1.5f};
		TArray<FVector3f> MorphDeltas;
		TArray<float> GroundTruthDeltas;
		TArray<FVector3f> ExpectedDeltas;
		TArray<FVector3f> ActualDeltas;
		MorphDeltas.SetNumUninitialized(NumVertices * NumMorphTargets);
		GroundTruthDeltas.SetNumUninitialized(NumVertices * 3);
		ExpectedDeltas.SetNumUninitialized(NumVertices);
		ActualDeltas.SetNumUninitialized(NumVertices);
		for (int32 VertexIndex = 0; VertexIndex < NumVertices; ++VertexIndex)
		{
			const float VertexValue = static_cast<float>(VertexIndex % 17 - 8);
			MorphDeltas[VertexIndex] = FVector3f(LargeDelta, VertexValue, -LargeDelta);
			MorphDeltas[NumVertices + VertexIndex] = FVector3f(LargeDelta * 2.0f, -4.0f, -LargeDelta * 2.0f);
			MorphDeltas[NumVertices * 2 + VertexIndex] = FVector3f(4.0f, 8.0f, -12.0f);
			MorphDeltas[NumVertices * 3 + VertexIndex] = FVector3f(LargeDelta, LargeDelta, LargeDelta);
			MorphDeltas[NumVertices * 4 + VertexIndex] = FVector3f(2.0f, -2.0f, 4.0f);
			GroundTruthDeltas[VertexIndex * 3] = VertexValue * 0.25f;
			GroundTruthDeltas[VertexIndex * 3 + 1] = VertexValue * 0.5f;
			GroundTruthDeltas[VertexIndex * 3 + 2] = -VertexValue;
			ExpectedDeltas[VertexIndex] = FVector3f(VertexValue * 0.25f - 4.0f, VertexValue * 0.5f - (VertexValue + 1.0f), -VertexValue - 3.0f);
		}
		Private::CalculateDetailPoseResiduals(MorphDeltas, MorphWeights, GroundTruthDeltas, ActualDeltas);
		TestTrue(TEXT("Residuals preserve morph accumulation order, signed weights and ground truth subtraction"),
			FMemory::Memcmp(ActualDeltas.GetData(), ExpectedDeltas.GetData(), NumVertices * sizeof(FVector3f)) == 0);

		const FVector3f MeanDeltas[] = {FVector3f(2.0f, -4.0f, 8.0f)};
		const float MeanGroundTruth[] = {3.0f, -2.0f, 5.0f};
		FVector3f MeanResidual[1];
		Private::CalculateDetailPoseResiduals(MeanDeltas, TConstArrayView<float>(), MeanGroundTruth, MeanResidual);
		TestEqual(TEXT("Mean morph uses unit weight without learned morphs"), MeanResidual[0], FVector3f(1.0f, 2.0f, -3.0f));
		return !HasAnyErrors();
	}

	bool LoadNetworkFixture(UNeuralMorphNetwork& Network)
	{
		// Version 1 global network with six inputs, two outputs and zero linear weights followed by ELU.
		TArray<uint8> Bytes;
		Bytes.SetNumZeroed(376);
		const auto SetScalar = [&Bytes](int32 Offset, uint32 Value)
		{
			FMemory::Memcpy(Bytes.GetData() + Offset, &Value, sizeof(Value));
		};
		const uint32 Header[] = {0x234A1304, 1, 1, 2, 0, 1, 0, 0, 0, 1};
		FMemory::Memcpy(Bytes.GetData(), Header, sizeof(Header));
		const float StandardDeviations[] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
		FMemory::Memcpy(Bytes.GetData() + 128, StandardDeviations, sizeof(StandardDeviations));
		const ANSICHAR RuntimeName[] = "NNERuntimeBasicCpu";
		SetScalar(152, sizeof(RuntimeName));
		FMemory::Memcpy(Bytes.GetData() + 156, RuntimeName, sizeof(RuntimeName));
		SetScalar(176, 184);
		const uint32 LayerHeader[] = {0x0BA51C01, 1, 1, 2, 4, 6, 2};
		FMemory::Memcpy(Bytes.GetData() + 192, LayerHeader, sizeof(LayerHeader));
		SetScalar(368, 8);
		SetScalar(372, 2);
		const FString Filename = FPaths::CreateTempFilename(*FPaths::ProjectSavedDir(), TEXT("DetailPoseNetwork"), TEXT(".nmn"));
		ON_SCOPE_EXIT
		{
			IFileManager::Get().Delete(*Filename);
		};
		return FFileHelper::SaveArrayToFile(Bytes, *Filename) && Network.Load(Filename);
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDetailPoseValidationTest, "MLDeformer.DetailPoseModel.BufferValidation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

	bool FDetailPoseValidationTest::RunTest(const FString& Parameters)
	{
		TStrongObjectPtr<UDetailPoseModel> Model(NewObject<UDetailPoseModel>());
		UDetailPoseModelInputInfo* InputInfo = NewObject<UDetailPoseModelInputInfo>(Model.Get());
		FObjectPropertyBase* InputProperty = FindFProperty<FObjectPropertyBase>(Model->GetClass(), FName("InputInfo"));
		FIntProperty* MorphCountProperty = FindFProperty<FIntProperty>(InputInfo->GetClass(), FName("NumGlobalMorphTargets"));
		if (!InputProperty || !MorphCountProperty)
		{
			AddError(TEXT("Required model properties were not found."));
			return false;
		}
		InputProperty->SetObjectPropertyValue_InContainer(Model.Get(), InputInfo);
		InputInfo->SetNumBaseVertices(MAX_int32);
		MorphCountProperty->SetPropertyValue_InContainer(InputInfo, 2);
		const TArray<FVector3f> IncompleteDeltas = {FVector3f(1.0f, 2.0f, 3.0f)};
		Model->SetMorphTargetDeltas(IncompleteDeltas);
		TArray<uint8> Serialized;
		FObjectWriter Writer(Model.Get(), Serialized);
		TestEqual(TEXT("Invalid delta counts preserve backing storage"), Model->GetMorphTargetDeltas(), IncompleteDeltas);
		InputInfo->SetNumBaseVertices(0);

		UNeuralMorphNetwork* Network = NewObject<UNeuralMorphNetwork>(Model.Get());
		if (!Network || !LoadNetworkFixture(*Network))
		{
			AddError(TEXT("Failed to load the valid Detail Pose network fixture."));
			return false;
		}
		Model->SetNeuralMorphNetwork(Network);
		Model->SetUseRBFBlending(false);
		Model->SetBlendSpeed(1.0f);
		Model->GetDetailPoses().SetNum(1);
		Model->GetDetailPoses()[0].PoseValues.SetNumZeroed(6);

		TStrongObjectPtr<USkeletalMesh> Mesh(NewObject<USkeletalMesh>());
		Mesh->AllocateResourceForRendering();
		FSkeletalMeshRenderData* RenderData = Mesh->GetResourceForRendering();
		if (!RenderData)
		{
			AddError(TEXT("Failed to allocate mesh fixture render data."));
			return false;
		}
		RenderData->LODRenderData.Add(new FSkeletalMeshLODRenderData(false));
		TStrongObjectPtr<USkeletalMeshComponent> Component(NewObject<USkeletalMeshComponent>());
		Component->SetSkeletalMesh(Mesh.Get());
		TStrongObjectPtr<UDetailPoseModelInstance> Instance(NewObject<UDetailPoseModelInstance>());
		Instance->SetModel(Model.Get());
		Instance->Init(Component.Get());
		Component->AddExternalMorphSet(0, Instance->GetExternalMorphSetID(), MakeShared<FExternalMorphSet>());
		Component->RefreshExternalMorphTargetWeights();
		FExternalMorphSetWeights* Weights = Instance->FindWeightData(0);
		if (!Weights)
		{
			AddError(TEXT("Failed to register fixture morph weights."));
			return false;
		}
		Weights->Weights.SetNumZeroed(4);
		Instance->Execute(1.0f);
		TestEqual(TEXT("Initial detail pose selected"), Instance->GetBestDetailPoseIndex(), 0);
		TestEqual(TEXT("Initial detail pose weight"), Weights->Weights[3], 1.0f);

		Model->GetDetailPoses().SetNum(2);
		Model->GetDetailPoses()[1].PoseValues.Init(1.0f, 6);
		Instance->Execute(1.0f);
		TestEqual(TEXT("Changed pose count invalidates preview"), Instance->GetBestDetailPoseIndex(), INDEX_NONE);
		TestEqual(TEXT("Changed pose count clears weights"), Weights->Weights[3], 0.0f);
		Weights->Weights.SetNumZeroed(5);
		Instance->Execute(1.0f);
		TestEqual(TEXT("Matching weight count restores evaluation"), Instance->GetBestDetailPoseIndex(), 0);

		Model->GetDetailPoses()[0].PoseValues.SetNum(5);
		Instance->Execute(1.0f);
		TestEqual(TEXT("Short pose values rejected"), Instance->GetBestDetailPoseIndex(), INDEX_NONE);
		TestEqual(TEXT("Short pose values clear weights"), Weights->Weights[3], 0.0f);
		Model->GetDetailPoses()[0].PoseValues.SetNumZeroed(6);
		Model->SetUseRBFBlending(true);
		Instance->Execute(1.0f);
		TestEqual(TEXT("RBF evaluation recovers"), Instance->GetBestDetailPoseIndex(), 0);
		Model->GetDetailPoses().Reset();
		Weights->Weights.SetNum(3);
		Instance->Execute(1.0f);
		TestEqual(TEXT("Empty pose list clears preview selection"), Instance->GetBestDetailPoseIndex(), INDEX_NONE);
		TestEqual(TEXT("Main network remains active"), Weights->Weights[0], 1.0f);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDetailPoseInvalidRebuildTest, "MLDeformer.DetailPoseModel.InvalidRebuildPreservesState", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

	bool FDetailPoseInvalidRebuildTest::RunTest(const FString& Parameters)
	{
		TStrongObjectPtr<UMLDeformerAsset> Asset(NewObject<UMLDeformerAsset>());
		UDetailPoseModel* Model = NewObject<UDetailPoseModel>(Asset.Get());
		if (!Model)
		{
			AddError(TEXT("Failed to create the Detail Pose model fixture."));
			return false;
		}
		Asset->SetModel(Model);
		Model->Init(Asset.Get());
		UE::MLDeformer::FMLDeformerScopedEditor ScopedEditor(Asset.Get());
		UE::MLDeformer::FMLDeformerEditorToolkit* Editor = ScopedEditor.Get();
		if (!Editor)
		{
			AddError(TEXT("Failed to open the Detail Pose editor."));
			return false;
		}
		FDetailPoseEditorModel* EditorModel = static_cast<FDetailPoseEditorModel*>(Editor->GetActiveModel());
		UDetailPoseModelInputInfo* InputInfo = Cast<UDetailPoseModelInputInfo>(Model->GetInputInfo());
		if (!EditorModel || EditorModel->GetModel() != Model || !InputInfo)
		{
			AddError(TEXT("Missing Detail Pose editor or input information."));
			return false;
		}
		FIntProperty* MorphCountProperty = FindFProperty<FIntProperty>(InputInfo->GetClass(), FName("NumGlobalMorphTargets"));
		if (!MorphCountProperty)
		{
			AddError(TEXT("Required morph count property was not found."));
			return false;
		}
		TStrongObjectPtr<UNeuralMorphNetwork> Network(NewObject<UNeuralMorphNetwork>(Model));
		UNeuralMorphNetwork* NetworkObject = Network.Get();
		if (!NetworkObject || !LoadNetworkFixture(*NetworkObject))
		{
			AddError(TEXT("Failed to load the valid Detail Pose network fixture."));
			return false;
		}
		Model->SetNeuralMorphNetwork(NetworkObject);
		InputInfo->SetNumBaseVertices(1);
		MorphCountProperty->SetPropertyValue_InContainer(InputInfo, 2);
		const TArray<FVector3f> PriorDeltas =
		{
			FVector3f(1.0f, 2.0f, 3.0f), FVector3f(2.0f, 3.0f, 4.0f),
			FVector3f(3.0f, 4.0f, 5.0f), FVector3f(4.0f, 5.0f, 6.0f)
		};
		const TArray<float> PriorPoseValues = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f};
		Model->SetMorphTargetDeltas(PriorDeltas);
		Model->GetDetailPoses().SetNum(1);
		Model->GetDetailPoses()[0].PoseValues = PriorPoseValues;
		Model->AddMorphSets(1);
		const TSharedPtr<FExternalMorphSet> PriorMorphSet = Model->GetMorphTargetSet(0);
		if (!PriorMorphSet)
		{
			AddError(TEXT("Failed to allocate the prior morph set."));
			return false;
		}
		TArray<FSkelMeshRenderSection> RenderSections;
		RenderSections.SetNum(1);
		RenderSections[0].NumVertices = 1;
		FMorphTargetLODModel MorphLODs[4];
		TArray<const FMorphTargetLODModel*> MorphLODViews;
		MorphLODViews.Reserve(UE_ARRAY_COUNT(MorphLODs));
		for (int32 MorphIndex = 0; MorphIndex < UE_ARRAY_COUNT(MorphLODs); ++MorphIndex)
		{
			FMorphTargetLODModel& MorphLOD = MorphLODs[MorphIndex];
			MorphLOD.NumBaseMeshVerts = 1;
			MorphLOD.NumVertices = 1;
			MorphLOD.SectionIndices.Add(0);
			FMorphTargetDelta& Delta = MorphLOD.Vertices.AddDefaulted_GetRef();
			Delta.SourceIdx = 0;
			Delta.PositionDelta = PriorDeltas[MorphIndex];
			Delta.TangentZDelta = FVector3f::ZeroVector;
			MorphLODViews.Add(&MorphLOD);
		}
		PriorMorphSet->MorphBuffers.InitMorphResourcesStreaming(SP_PCD3D_SM5, RenderSections, MorphLODViews, 1, 0.01f);
		const uint32* PriorBufferData = PriorMorphSet->MorphBuffers.GetData();
		const int32 NumBufferWords = static_cast<int32>(PriorMorphSet->MorphBuffers.GetMorphDataSizeInBytes() / sizeof(uint32));
		if (!PriorBufferData || NumBufferWords == 0 || PriorMorphSet->MorphBuffers.GetNumMorphs() != 4)
		{
			AddError(TEXT("Failed to initialize the prior compressed morph data."));
			return false;
		}
		const TArray<uint32> PriorCompressedData(TConstArrayView<uint32>(PriorBufferData, NumBufferWords));
		const auto CheckPriorState = [this, Model, &PriorDeltas, &PriorPoseValues, &PriorMorphSet, &PriorCompressedData]()
		{
			TestEqual(TEXT("Prior raw deltas preserved"), Model->GetMorphTargetDeltas(), PriorDeltas);
			TestEqual(TEXT("Prior detail pose count preserved"), Model->GetDetailPoses().Num(), 1);
			if (Model->GetDetailPoses().IsValidIndex(0))
			{
				TestEqual(TEXT("Prior detail pose values preserved"), Model->GetDetailPoses()[0].PoseValues, PriorPoseValues);
			}
			TestEqual(TEXT("Prior morph LOD count preserved"), Model->GetNumLODs(), 1);
			const TSharedPtr<FExternalMorphSet> CurrentMorphSet = Model->GetMorphTargetSet(0);
			if (!CurrentMorphSet)
			{
				AddError(TEXT("Prior morph set was removed."));
				return;
			}
			TestTrue(TEXT("Prior morph set ownership preserved"), CurrentMorphSet == PriorMorphSet);
			TestEqual(TEXT("Prior compressed morph count preserved"), CurrentMorphSet->MorphBuffers.GetNumMorphs(), uint32(4));
			const uint32* CurrentBufferData = CurrentMorphSet->MorphBuffers.GetData();
			if (!CurrentBufferData)
			{
				AddError(TEXT("Prior compressed morph data was removed."));
				return;
			}
			const uint64 NumBytes = uint64(PriorCompressedData.Num()) * sizeof(uint32);
			TestTrue(TEXT("Prior compressed morph data preserved"), CurrentMorphSet->MorphBuffers.GetMorphDataSizeInBytes() == NumBytes &&
				FMemory::Memcmp(CurrentBufferData, PriorCompressedData.GetData(), NumBytes) == 0);
		};

		const TArray<FVector3f> IncompleteDeltas = {FVector3f(9.0f, 8.0f, 7.0f)};
		EditorModel->InitEngineMorphTargets(IncompleteDeltas);
		CheckPriorState();
		EditorModel->InitEngineMorphTargets(TArray<FVector3f>());
		CheckPriorState();
		InputInfo->SetNumBaseVertices(0);
		EditorModel->InitEngineMorphTargets(PriorDeltas);
		CheckPriorState();
		InputInfo->SetNumBaseVertices(1);
		Model->SetNeuralMorphNetwork(nullptr);
		EditorModel->InitEngineMorphTargets(PriorDeltas);
		CheckPriorState();
		Model->SetNeuralMorphNetwork(NetworkObject);
		return !HasAnyErrors();
	}
}

#endif
