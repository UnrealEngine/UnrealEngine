// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS

#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FoliageType_InstancedStaticMesh.h"
#include "InstancedFoliage.h"
#include "InstancedFoliageActor.h"
#include "Tests/AutomationEditorCommon.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "EditorCopyPasteFoliageTests"

namespace UE::Editor::CopyPasteFoliageTests::Private
{
	int32 CountFoliageInstancesBasedOn(UWorld* World, UActorComponent* BaseComponent)
	{
		int32 InstanceCount = 0;
		for (TActorIterator<AInstancedFoliageActor> It(World); It; ++It)
		{
			for (const TPair<UFoliageType*, TArray<const FFoliageInstancePlacementInfo*>>& Pair : It->GetInstancesForComponent(BaseComponent))
			{
				InstanceCount += Pair.Value.Num();
			}
		}
		return InstanceCount;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCopyPasteActorWithBasedFoliageTest, "System.Editor.UnrealEd.CopyPaste.ActorWithBasedFoliage", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FCopyPasteActorWithBasedFoliageTest::RunTest(const FString& Parameters)
{
	using namespace UE::Editor::CopyPasteFoliageTests::Private;

	UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
	UTEST_NOT_NULL(TEXT("CreateNewMap returned a world"), World);

	UStaticMesh* CubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UTEST_NOT_NULL(TEXT("Loaded cube mesh"), CubeMesh);

	AStaticMeshActor* BaseActor = World->SpawnActor<AStaticMeshActor>();
	UTEST_NOT_NULL(TEXT("Spawned base actor"), BaseActor);
	UStaticMeshComponent* BaseComponent = BaseActor->GetStaticMeshComponent();
	BaseComponent->SetStaticMesh(CubeMesh);

	UFoliageType_InstancedStaticMesh* FoliageType = NewObject<UFoliageType_InstancedStaticMesh>(GetTransientPackage());
	FoliageType->SetStaticMesh(CubeMesh);

	AInstancedFoliageActor* IFA = AInstancedFoliageActor::Get(World, /*bCreateIfNone=*/true, World->GetCurrentLevel());
	UTEST_NOT_NULL(TEXT("Got foliage actor"), IFA);

	FFoliageInfo* FoliageInfo = nullptr;
	UFoliageType* LocalFoliageType = IFA->AddFoliageType(FoliageType, &FoliageInfo);
	UTEST_NOT_NULL(TEXT("Added foliage type"), FoliageInfo);

	FFoliageInstance Instance;
	Instance.Location = FVector(0.0, 0.0, 50.0);
	Instance.BaseComponent = BaseComponent;
	FoliageInfo->AddInstance(LocalFoliageType, Instance);
	UTEST_EQUAL(TEXT("Foliage instance is based on the source actor"), CountFoliageInstancesBasedOn(World, BaseComponent), 1);

	GEditor->SelectNone(/*bNoteSelectionChange=*/false, /*bDeselectBSPSurfs=*/true, /*WarnAboutManyActors=*/false);
	GEditor->SelectActor(BaseActor, /*bInSelected=*/true, /*bNotify=*/false, /*bSelectEvenIfHidden=*/true);

	FString T3DText;
	GEditor->CopySelectedActorsToClipboard(World, /*bShouldCut=*/false, /*bIsMove=*/false, /*bWarnAboutReferences=*/false, &T3DText);
	UTEST_TRUE(TEXT("Copied T3D contains a foliage block"), T3DText.Contains(TEXT("Begin Foliage")));

	GEditor->edactPasteSelected(World, /*bDuplicate=*/false, /*bOffsetLocations=*/false, /*bWarnIfHidden=*/false, &T3DText);

	AStaticMeshActor* PastedActor = nullptr;
	for (TActorIterator<AStaticMeshActor> It(World); It; ++It)
	{
		if (*It != BaseActor)
		{
			PastedActor = *It;
		}
	}

	UTEST_NOT_NULL(TEXT("Pasted actor survived the foliage block"), PastedActor);
	TestEqual(TEXT("Foliage instance was duplicated onto the pasted actor"), CountFoliageInstancesBasedOn(World, PastedActor->GetStaticMeshComponent()), 1);
	TestEqual(TEXT("Source actor kept its foliage instance"), CountFoliageInstancesBasedOn(World, BaseComponent), 1);

	return true;
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_AUTOMATION_TESTS
