// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EngineUtils.h"
#include "Engine/World.h"

#include "Editor.h"

#include "PCGVolume.h"
#include "PCGVolumeLite.h"
#include "PCGVolumeFactory.h"
#include "PCGComponent.h"
#include "PCGComponentLite.h"
#include "PCGEngineSettings.h"
#include "PCGGraph.h"
#include "PCGModule.h"
#include "Tests/PCGTestsCommon.h"
#include "Misc/ScopeExit.h"
#include "Templates/UnrealTemplate.h"


#if WITH_AUTOMATION_TESTS

IMPLEMENT_CUSTOM_COMPLEX_AUTOMATION_TEST(FPCGComponentInNewPCGVolumes, FPCGTestBaseClass, "Plugins.PCG.Display.PCGComponentInNewPCGVolumes", PCGTestsCommon::TestFlags)

void FPCGComponentInNewPCGVolumes::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	OutBeautifiedNames.Add(TEXT("Legacy"));
	OutTestCommands.Add(TEXT("Legacy"));
	OutBeautifiedNames.Add(TEXT("Lite"));
	OutTestCommands.Add(TEXT("Lite"));
}

bool FPCGComponentInNewPCGVolumes::RunTest(const FString& Parameters)
{
	UTEST_NOT_NULL(TEXT("Failed to get editor!"), GEditor);
	// Condition for static analysis.
	check(GEditor);

	// Get current world
	UWorld* World = GEditor->GetEditorWorldContext().World();
	UTEST_NOT_NULL(TEXT("Failed to get editor world context!"), World);

	// Condition for static analysis.
	check(World);

	const bool bUseLite = Parameters == TEXT("Lite");
	const bool bPreviousUseLite = FPCGModule::ShouldUsePCGVolumeLite();
	ON_SCOPE_EXIT
	{
		FPCGModule::SetUsePCGVolumeLite(bPreviousUseLite);
	};
	FPCGModule::SetUsePCGVolumeLite(bUseLite);
	UPCGEngineSettings* Settings = GetMutableDefault<UPCGEngineSettings>();
	TGuardValue<bool> RestoreGenerateOnDrop(Settings->bGenerateOnDrop, false);
	UClass* ExpectedVolumeClass = bUseLite ? APCGVolumeLite::StaticClass() : APCGVolume::StaticClass();
	UClass* ExpectedComponentClass = bUseLite ? UPCGComponentLite::StaticClass() : UPCGComponent::StaticClass();
	UActorFactory* PCGVolumeFactory = GEditor->FindActorFactoryByClass(UPCGVolumeFactory::StaticClass());

	UTEST_NOT_NULL(TEXT("Failed to find PCGVolume actor factory."), PCGVolumeFactory);
	check(PCGVolumeFactory);
	UPCGGraph* Graph = NewObject<UPCGGraph>();
	bool bTestedLegacyFactory = false;
	bool bTestedLiteFactory = false;
	for (UActorFactory* Factory : GEditor->ActorFactories)
	{
		if (!Factory->IsA<UPCGVolumeFactory>())
		{
			continue;
		}

		UClass* RegisteredVolumeClass = Factory->NewActorClass;
		bTestedLegacyFactory |= RegisteredVolumeClass == APCGVolume::StaticClass();
		bTestedLiteFactory |= RegisteredVolumeClass == APCGVolumeLite::StaticClass();
		UTEST_EQUAL(TEXT("Empty asset data preserves the registered factory default"), Factory->GetDefaultActorClass(FAssetData()), RegisteredVolumeClass);
		UTEST_EQUAL(TEXT("Explicit legacy volume requests stay legacy for every factory"), Factory->GetDefaultActorClass(FAssetData(APCGVolume::StaticClass())), APCGVolume::StaticClass());
		UTEST_EQUAL(TEXT("Explicit Lite volume requests stay Lite for every factory"), Factory->GetDefaultActorClass(FAssetData(APCGVolumeLite::StaticClass())), APCGVolumeLite::StaticClass());
		UTEST_EQUAL(TEXT("Graph placement uses the module option for every factory"), Factory->GetDefaultActorClass(FAssetData(Graph)), ExpectedVolumeClass);
	}
	UTEST_TRUE(TEXT("Tested the registered legacy volume factory"), bTestedLegacyFactory);
	UTEST_TRUE(TEXT("Tested the registered Lite volume factory"), bTestedLiteFactory);
	const APCGVolume* DefaultVolume = ExpectedVolumeClass->GetDefaultObject<APCGVolume>();
	UTEST_NOT_NULL(TEXT("CDO has a PCG component"), DefaultVolume->GetPCGComponentBase());
	UTEST_EQUAL(TEXT("CDO uses the selected component class"), DefaultVolume->GetPCGComponentBase()->GetClass(), ExpectedComponentClass);

	APCGVolume* VolumeActor = nullptr;

	if (GCurrentLevelEditingViewportClient)
	{
		FTransform ActorTransform;
		VolumeActor = Cast<APCGVolume>(GEditor->UseActorFactory(PCGVolumeFactory, FAssetData(ExpectedVolumeClass), &ActorTransform));
	}

	UTEST_NOT_NULL(TEXT("Failed to add PCGVolume actor."), VolumeActor);
	// Condition for static analysis.
	check(VolumeActor);

	VolumeActor->SetFlags(RF_Transient);
	ON_SCOPE_EXIT
	{
		GEditor->SelectNone(/*bNoteSelectionChange=*/false, /*bDeselectBSPSurfs=*/true);
		World->DestroyActor(VolumeActor);
	};
	UTEST_EQUAL(TEXT("Placed actor has the selected volume class"), VolumeActor->GetClass(), ExpectedVolumeClass);

	UPCGComponentBase* PCGComponent = VolumeActor->FindComponentByClass<UPCGComponentBase>();
	UTEST_NOT_NULL(TEXT("PCGVolume actor does not contain a PCGComponent!"), PCGComponent);
	// Condition for static analysis.
	check(PCGComponent);
	UTEST_EQUAL(TEXT("Placed component has the selected class"), PCGComponent->GetClass(), ExpectedComponentClass);
	UTEST_TRUE(TEXT("Placed component is registered"), PCGComponent->IsRegistered());
	UTEST_EQUAL(TEXT("Volume getter returns its owned component"), VolumeActor->GetPCGComponentBase(), PCGComponent);
	UTEST_EQUAL(TEXT("Legacy pointer is populated only for legacy volumes"), VolumeActor->PCGComponent.Get(), Cast<UPCGComponent>(PCGComponent));
	TInlineComponentArray<UPCGComponentBase*> Components(VolumeActor);
	UTEST_EQUAL(TEXT("Exactly one PCG component is attached"), Components.Num(), 1);

	UTEST_EQUAL(TEXT("Graph placement uses the module option"), PCGVolumeFactory->GetDefaultActorClass(FAssetData(Graph)), ExpectedVolumeClass);
	FTransform GraphActorTransform = FTransform::Identity;
	APCGVolume* GraphVolume = Cast<APCGVolume>(GEditor->UseActorFactory(PCGVolumeFactory, FAssetData(Graph), &GraphActorTransform));
	UTEST_NOT_NULL(TEXT("Graph drop creates a PCG volume"), GraphVolume);
	GraphVolume->SetFlags(RF_Transient);
	ON_SCOPE_EXIT
	{
		GEditor->SelectNone(/*bNoteSelectionChange=*/false, /*bDeselectBSPSurfs=*/true);
		World->DestroyActor(GraphVolume);
	};
	UTEST_EQUAL(TEXT("Graph drop uses the selected volume class"), GraphVolume->GetClass(), ExpectedVolumeClass);
	UTEST_NOT_NULL(TEXT("Graph drop creates a PCG component"), GraphVolume->GetPCGComponentBase());
	UTEST_EQUAL(TEXT("Graph drop assigns the graph"), GraphVolume->GetPCGComponentBase()->GetGraph(), Graph);
	TArray<UObject*> ReferencedObjects;
	GraphVolume->GetReferencedContentObjects(ReferencedObjects);
	UTEST_TRUE(TEXT("Volume reports the graph as referenced content"), ReferencedObjects.Contains(Graph));

	FPCGModule::SetUsePCGVolumeLite(!bUseLite);
	UTEST_EQUAL(TEXT("Changing the placement option leaves the CDO unchanged"), DefaultVolume->GetPCGComponentBase()->GetClass(), ExpectedComponentClass);
	FActorSpawnParameters SpawnParams;
	SpawnParams.ObjectFlags = RF_Transient;
	SpawnParams.Template = VolumeActor;
	APCGVolume* TemplateCopy = World->SpawnActor<APCGVolume>(ExpectedVolumeClass, SpawnParams);
	UTEST_NOT_NULL(TEXT("Volume can be spawned from a template"), TemplateCopy);
	ON_SCOPE_EXIT
	{
		World->DestroyActor(TemplateCopy);
	};
	UTEST_NOT_NULL(TEXT("Template copy has a PCG component"), TemplateCopy->GetPCGComponentBase());
	UTEST_EQUAL(TEXT("Template copy retains the component class"), TemplateCopy->GetPCGComponentBase()->GetClass(), ExpectedComponentClass);
	UTEST_TRUE(TEXT("Template copy owns a separate component"), TemplateCopy->GetPCGComponentBase() != PCGComponent && TemplateCopy->GetPCGComponentBase()->GetOwner() == TemplateCopy);
	
	FPCGMoveResourceParams Params
	{
		.TemplateTargetClass = APCGVolume::StaticClass()
	};

	PCGComponent->ClearPCGLink(Params);

	return true;
}

#endif
