// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "MeshDeformerTestTypes.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshDeformerObjectEntryPointsForwardTest, "System.Engine.MeshDeformer.Host.ObjectEntryPointsForward", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMeshDeformerObjectEntryPointsForwardTest::RunTest(const FString& Parameters)
{
	UMeshDeformerTestLegacyDeformer* Deformer = NewObject<UMeshDeformerTestLegacyDeformer>(GetTransientPackage(), NAME_None, RF_Transient);
	UStaticMeshComponent* MeshComponent = NewObject<UStaticMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	USceneComponent* SceneComponent = NewObject<USceneComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	UMeshDeformerTestSettings* OtherSettings = NewObject<UMeshDeformerTestSettings>(GetTransientPackage(), NAME_None, RF_Transient);

	// Hosts that are not mesh components cannot reach the component entry points, so the defaults return null.
	TestNull(TEXT("A null host gets no settings"), Deformer->CreateSettingsInstanceOnObject(nullptr));
	TestNull(TEXT("A component that is not a mesh component gets no settings"), Deformer->CreateSettingsInstanceOnObject(SceneComponent));
	TestNull(TEXT("An object that is not a component gets no settings"), Deformer->CreateSettingsInstanceOnObject(OtherSettings));
	TestNull(TEXT("A null host gets no instance"), Deformer->CreateInstanceOnObject(nullptr, OtherSettings));
	TestNull(TEXT("An object that is not a component gets no instance"), Deformer->CreateInstanceOnObject(OtherSettings, OtherSettings));
	TestEqual(TEXT("Non mesh component hosts never reach CreateSettingsInstance"), Deformer->NumCreateSettingsInstanceCalls, 0);
	TestEqual(TEXT("Non mesh component hosts never reach CreateInstance"), Deformer->NumCreateInstanceCalls, 0);

	// A mesh component host reaches the component entry points of a deformer that overrides only those.
	UMeshDeformerInstanceSettings* Settings = Deformer->CreateSettingsInstanceOnObject(MeshComponent);
	TestTrue(TEXT("A mesh component host gets the settings of CreateSettingsInstance"), Settings != nullptr && Settings->IsA<UMeshDeformerTestSettings>());
	TestEqual(TEXT("CreateSettingsInstance runs once"), Deformer->NumCreateSettingsInstanceCalls, 1);
	TestTrue(TEXT("CreateSettingsInstance gets the host component"), Deformer->LastMeshComponent == MeshComponent);

	Deformer->LastMeshComponent = nullptr;
	Deformer->CreateInstanceOnObject(MeshComponent, Settings);
	TestEqual(TEXT("CreateInstance runs once"), Deformer->NumCreateInstanceCalls, 1);
	TestTrue(TEXT("CreateInstance gets the host component"), Deformer->LastMeshComponent == MeshComponent);
	TestTrue(TEXT("CreateInstance gets the settings"), Deformer->LastSettings == Settings);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
