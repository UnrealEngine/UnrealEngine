// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "NeuralMorphNetwork.h"
#include "NeuralMorphModel.h"
#include "MLDeformerComponent.h"
#include "NeuralMorphModelInstance.h"
#include "NeuralMorphInputInfo.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "UObject/UnrealType.h"
#include "NNERuntimeBasicCpuBuilder.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryReader.h"
#include "UObject/GCObjectScopeGuard.h"
#include "UObject/UObjectGlobals.h"

namespace UE::NeuralMorphModel::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNeuralMorphNetworkLoadTest, "MLDeformer.NeuralMorphModel.NetworkLoad", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

	bool FNeuralMorphNetworkLoadTest::RunTest(const FString& Parameters)
	{
		UE::NNE::RuntimeBasic::FModelBuilder Builder;
		const TArray<float> Weights = {1.0f, 2.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
		const TArray<float> Biases = {0.5f, 0.25f};
		const UE::NNE::RuntimeBasic::FModelBuilderElement Layers[] = {Builder.MakeLinear(6, 2, Weights, Biases), Builder.MakeELU(2)};
		TArray<uint8> ModelBytes;
		uint32 NumInputs = 0;
		uint32 NumOutputs = 0;
		Builder.WriteFileDataAndReset(ModelBytes, NumInputs, NumOutputs, Builder.MakeSequence(Layers));

		TArray<uint8> Bytes;
		const auto AppendScalar = [&Bytes](uint32 Value)
		{
			Bytes.SetNumZeroed(Align(Bytes.Num(), 4));
			Bytes.Append(reinterpret_cast<const uint8*>(&Value), sizeof(Value));
		};
		const uint32 Header[] = {0x234A1304, 1, 1, 2, 0, 1, 0, 0, 0, 1};
		for (uint32 Value : Header)
		{
			AppendScalar(Value);
		}
		Bytes.SetNumZeroed(64 + 6 * sizeof(float));
		Bytes.SetNumZeroed(128);
		const float StandardDeviations[] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
		Bytes.Append(reinterpret_cast<const uint8*>(StandardDeviations), sizeof(StandardDeviations));
		const int32 StringSizeOffset = Bytes.Num();
		const ANSICHAR RuntimeName[] = "NNERuntimeBasicCpu";
		AppendScalar(sizeof(RuntimeName));
		Bytes.Append(reinterpret_cast<const uint8*>(RuntimeName), sizeof(RuntimeName));
		const int32 ModelSizeOffset = Align(Bytes.Num(), 4);
		AppendScalar(ModelBytes.Num());
		Bytes.SetNumZeroed(Align(Bytes.Num(), 64));
		const int32 ModelOffset = Bytes.Num();
		Bytes.Append(ModelBytes);

		const FString Filename = FPaths::CreateTempFilename(*FPaths::ProjectSavedDir(), TEXT("NeuralMorphNetwork"), TEXT(".nmn"));
		ON_SCOPE_EXIT
		{
			IFileManager::Get().Delete(*Filename);
		};
		UNeuralMorphNetwork* Network = NewObject<UNeuralMorphNetwork>();
		FGCObjectScopeGuard NetworkGuard(Network);
		if (!FFileHelper::SaveArrayToFile(Bytes, *Filename) || !Network->Load(Filename))
		{
			AddError(TEXT("Failed to load the valid version 1 fixture."));
			return false;
		}
		UNeuralMorphNetworkInstance* Instance = Network->CreateInstance();
		if (!Instance)
		{
			AddError(TEXT("Failed to create the network instance."));
			return false;
		}
		FGCObjectScopeGuard InstanceGuard(Instance);
		Instance->GetInputs()[0] = 1.0f;
		Instance->Run();
		TestEqual(TEXT("Version 1 inference output 0"), Instance->GetOutputs()[0], 1.5f);
		TestEqual(TEXT("Version 1 inference output 1"), Instance->GetOutputs()[1], 2.25f);

		const auto Reject = [this, Network, &Filename](TConstArrayView<uint8> InvalidBytes)
		{
			if (!FFileHelper::SaveArrayToFile(InvalidBytes, *Filename))
			{
				AddError(TEXT("Failed to write malformed fixture."));
				return;
			}
			AddExpectedError(TEXT("Failed to load neural morph network"), EAutomationExpectedErrorFlags::Contains, 1);
			TestFalse(TEXT("Malformed file rejected"), Network->Load(Filename));
			TestTrue(TEXT("Failure leaves network empty"), Network->IsEmpty());
			TestEqual(TEXT("Failure clears dimensions"), Network->GetNumInputs(), 0);
			TestEqual(TEXT("Failure clears normalization"), Network->GetInputMeans().Num(), 0);
		};
		for (int32 PrefixLength = 0; PrefixLength < Bytes.Num(); ++PrefixLength)
		{
			Reject(MakeArrayView(Bytes).Left(PrefixLength));
		}
		for (int32 PrefixLength = ModelOffset; PrefixLength < Bytes.Num(); ++PrefixLength)
		{
			TArray<uint8> InvalidBytes = Bytes;
			InvalidBytes.SetNum(PrefixLength);
			const uint32 TruncatedModelSize = PrefixLength - ModelOffset;
			FMemory::Memcpy(InvalidBytes.GetData() + ModelSizeOffset, &TruncatedModelSize, sizeof(TruncatedModelSize));
			Reject(InvalidBytes);
		}
		const auto RejectScalar = [&Bytes, &Reject](int32 Offset, uint32 Value)
		{
			TArray<uint8> InvalidBytes = Bytes;
			FMemory::Memcpy(InvalidBytes.GetData() + Offset, &Value, sizeof(Value));
			Reject(InvalidBytes);
		};
		RejectScalar(8, 2);
		RejectScalar(20, MAX_uint32);
		RejectScalar(20, MAX_int32);
		RejectScalar(12, MAX_int32);
		RejectScalar(StringSizeOffset, MAX_uint32);
		RejectScalar(StringSizeOffset, 1);
		RejectScalar(ModelSizeOffset, MAX_uint32);
		RejectScalar(ModelOffset + 8, MAX_uint32);
		RejectScalar(ModelOffset + 12, MAX_uint32);
		RejectScalar(ModelOffset + 20, MAX_uint32);
		RejectScalar(ModelOffset + 24, 3);
		RejectScalar(128, 0);
		TArray<uint8> TrailingBytes = Bytes;
		TrailingBytes.Add(0);
		Reject(TrailingBytes);
		TestTrue(TEXT("Valid data can load after rejection"), FFileHelper::SaveArrayToFile(Bytes, *Filename) && Network->Load(Filename));


		UNeuralMorphModel* MorphModel = NewObject<UNeuralMorphModel>();
		FGCObjectScopeGuard MorphModelGuard(MorphModel);
		UNeuralMorphInputInfo* InputInfo = NewObject<UNeuralMorphInputInfo>(MorphModel);
		FObjectPropertyBase* InputProperty = FindFProperty<FObjectPropertyBase>(MorphModel->GetClass(), FName("InputInfo"));
		FArrayProperty* StandardDeviationProperty = FindFProperty<FArrayProperty>(Network->GetClass(), FName("InputStd"));
		FArrayProperty* MeansProperty = FindFProperty<FArrayProperty>(Network->GetClass(), FName("InputMeans"));
		if (!InputProperty || !StandardDeviationProperty || !MeansProperty)
		{
			AddError(TEXT("Required input properties were not found."));
			return false;
		}
		InputProperty->SetObjectPropertyValue_InContainer(MorphModel, InputInfo);
		const uint32 NoBones = 0;
		const uint32 SixCurves = 6;
		FMemory::Memcpy(Bytes.GetData() + 20, &NoBones, sizeof(NoBones));
		FMemory::Memcpy(Bytes.GetData() + 24, &SixCurves, sizeof(SixCurves));
		if (!FFileHelper::SaveArrayToFile(Bytes, *Filename) || !Network->Load(Filename))
		{
			AddError(TEXT("Failed to load curve input fixture."));
			return false;
		}
		InputInfo->GetCurveNames().Init(NAME_None, 6);
		MorphModel->SetNeuralMorphNetwork(Network);
		USkeletalMesh* Mesh = NewObject<USkeletalMesh>();
		FGCObjectScopeGuard MeshGuard(Mesh);
		USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>();
		FGCObjectScopeGuard ComponentGuard(Component);
		Component->SetSkeletalMesh(Mesh);
		UMLDeformerComponent* DeformerComponent = NewObject<UMLDeformerComponent>();
		FGCObjectScopeGuard DeformerComponentGuard(DeformerComponent);
		UNeuralMorphModelInstance* ModelInstance = NewObject<UNeuralMorphModelInstance>(DeformerComponent);
		FGCObjectScopeGuard ModelInstanceGuard(ModelInstance);
		ModelInstance->SetModel(MorphModel);
		ModelInstance->Init(Component);
		TestTrue(TEXT("Valid runtime inputs accepted"), ModelInstance->SetupInputs());
		UNeuralMorphNetworkInstance* RuntimeInstance = ModelInstance->GetNetworkInstance();
		if (!RuntimeInstance)
		{
			AddError(TEXT("Missing runtime instance."));
			return false;
		}
		RuntimeInstance->GetInputs()[0] = 123.0f;
		TArray<float>* RuntimeStds = StandardDeviationProperty->ContainerPtrToValuePtr<TArray<float>>(Network);
		TArray<float>* RuntimeMeans = MeansProperty->ContainerPtrToValuePtr<TArray<float>>(Network);
		if (!RuntimeStds || !RuntimeMeans)
		{
			AddError(TEXT("Missing normalization arrays."));
			return false;
		}
		RuntimeStds->SetNum(5);
		TestFalse(TEXT("Short serialized standard deviations rejected before writes"), ModelInstance->SetupInputs());
		TestEqual(TEXT("Rejected inputs preserve buffer"), RuntimeInstance->GetInputs()[0], 123.0f);
		RuntimeStds->Add(1.0f);
		RuntimeMeans->SetNum(5);
		TestFalse(TEXT("Short serialized means rejected before writes"), ModelInstance->SetupInputs());
		TestEqual(TEXT("Short means preserve buffer"), RuntimeInstance->GetInputs()[0], 123.0f);
		RuntimeMeans->Add(0.0f);
		TestTrue(TEXT("Restored normalization accepts inputs"), ModelInstance->SetupInputs());
		const uint32 SevenCurves = 7;
		FMemory::Memcpy(Bytes.GetData() + 24, &SevenCurves, sizeof(SevenCurves));
		const TArray<float> LargerWeights = {1.0f, 2.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
		const UE::NNE::RuntimeBasic::FModelBuilderElement LargerLayers[] = {Builder.MakeLinear(7, 2, LargerWeights, Biases), Builder.MakeELU(2)};
		Builder.WriteFileDataAndReset(ModelBytes, NumInputs, NumOutputs, Builder.MakeSequence(LargerLayers));
		Bytes.SetNum(ModelOffset);
		const float LastStandardDeviation = 1.0f;
		FMemory::Memcpy(Bytes.GetData() + 152, &LastStandardDeviation, sizeof(float));
		const uint32 RuntimeNameSize = sizeof(RuntimeName);
		FMemory::Memcpy(Bytes.GetData() + 156, &RuntimeNameSize, sizeof(RuntimeNameSize));
		FMemory::Memcpy(Bytes.GetData() + 160, RuntimeName, sizeof(RuntimeName));
		const uint32 LargerModelSize = ModelBytes.Num();
		FMemory::Memcpy(Bytes.GetData() + 180, &LargerModelSize, sizeof(LargerModelSize));
		Bytes.Append(ModelBytes);
		if (!FFileHelper::SaveArrayToFile(Bytes, *Filename) || !Network->Load(Filename))
		{
			AddError(TEXT("Failed to reload a larger curve network in place."));
			return false;
		}
		InputInfo->GetCurveNames().Add(NAME_None);
		TestFalse(TEXT("Reloaded network rejects stale input buffer"), ModelInstance->SetupInputs());
		ModelInstance->Init(Component);
		TestTrue(TEXT("Reinitialized instance accepts larger network"), ModelInstance->SetupInputs());

		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		UNeuralMorphMLP* LegacyNetwork = NewObject<UNeuralMorphMLP>();
		FGCObjectScopeGuard LegacyGuard(LegacyNetwork);
		const uint32 InvalidLegacyData[] = {0x504c4d4e, 1, 1, 0, 2, 1, 2};
		TArray<uint8> LegacyBytes;
		LegacyBytes.Append(reinterpret_cast<const uint8*>(InvalidLegacyData), sizeof(InvalidLegacyData));
		FMemoryReader LegacyReader(LegacyBytes);
		AddExpectedError(TEXT("Invalid layer dimensions"), EAutomationExpectedErrorFlags::Contains, 1);
		TestFalse(TEXT("Legacy zero input layer rejected without division"), LegacyNetwork->Load(LegacyReader));
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
		return !HasAnyErrors();
	}
}

#endif
