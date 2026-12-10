// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "Engine/Selection.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "MeshPaintMode.h"
#include "MeshPaintSelection.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

// Opening the mode creates its selection, closing it destroys the selection and gives back the forced LODs.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintModeLifecycleTest, "Editor.MeshPainting.Mode.EnterExitSelection", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintModeLifecycleTest::RunTest(const FString& Parameters)
{
	UWorld* World = (GEditor != nullptr) ? GEditor->GetEditorWorldContext().World() : nullptr;
	UStaticMesh* CubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (World == nullptr || CubeMesh == nullptr)
	{
		AddInfo(TEXT("Skipped, there is no editor world or no cube mesh."));
		return true;
	}
	if (UMeshPaintMode::GetMeshPaintMode() != nullptr)
	{
		AddInfo(TEXT("Skipped, the mesh paint mode is already open."));
		return true;
	}

	const bool bLevelWasDirty = World->GetOutermost()->IsDirty();
	AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform::Identity);
	if (!TestNotNull(TEXT("Test actor spawned"), Actor))
	{
		return false;
	}
	UStaticMeshComponent* Component = Actor->GetStaticMeshComponent();
	Component->SetMobility(EComponentMobility::Movable);
	Component->SetStaticMesh(CubeMesh);
	const int32 OriginalSetting = 3;
	Component->SetForcedLodModel(OriginalSetting);

	GEditor->SelectNone(false, true);
	GEditor->SelectActor(Actor, true, true);

	GLevelEditorModeTools().ActivateMode(FName(TEXT("MeshPaintMode")));
	UMeshPaintMode* Mode = UMeshPaintMode::GetMeshPaintMode();
	if (TestNotNull(TEXT("The mode opened"), Mode) && Mode != nullptr)
	{
		UE::MeshPaintingToolset::FMeshPaintSelection* Selection = Mode->GetSelection();
		TestNotNull(TEXT("The open mode has a selection"), Selection);
		TestTrue(TEXT("The open mode's selection is the active one"), Selection != nullptr && UE::MeshPaintingToolset::FMeshPaintSelection::GetActive() == Selection);
		if (Selection != nullptr)
		{
			Selection->CacheSelectionData(0);
			TestEqual(TEXT("The selection forces the paint LOD"), Component->ForcedLodModel, 1);
		}
	}

	// DeactivateMode only exits the mode on the next mode manager tick, which a headless editor may never run. DestroyMode exits it now.
	GLevelEditorModeTools().DestroyMode(FName(TEXT("MeshPaintMode")));
	TestNull(TEXT("The mode closed"), UMeshPaintMode::GetMeshPaintMode());
	TestNull(TEXT("No active selection after the mode closed"), UE::MeshPaintingToolset::FMeshPaintSelection::GetActive());
	TestEqual(TEXT("Closing the mode gives back the forced LOD"), Component->ForcedLodModel, OriginalSetting);

	GEditor->SelectNone(false, true);
	World->DestroyActor(Actor);
	World->GetOutermost()->SetDirtyFlag(bLevelWasDirty);
	return true;
}

#endif
