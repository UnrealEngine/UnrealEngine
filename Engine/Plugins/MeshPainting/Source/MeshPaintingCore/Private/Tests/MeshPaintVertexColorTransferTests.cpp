// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "MeshPaintVertexColorTransfer.h"
#include "MeshPaintVertexColors.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MeshPaintingCore::Tests
{
	/** Transient static mesh actors in the editor world, destroyed with the scene. */
	class FVertexColorTransferScene
	{
	public:
		FVertexColorTransferScene()
		{
			World = (GEditor != nullptr) ? GEditor->GetEditorWorldContext().World() : nullptr;
			if (World != nullptr)
			{
				bLevelWasDirty = World->GetOutermost()->IsDirty();
			}
		}

		~FVertexColorTransferScene()
		{
			if (World == nullptr)
			{
				return;
			}
			for (AStaticMeshActor* Actor : Actors)
			{
				if (IsValid(Actor))
				{
					World->DestroyActor(Actor);
				}
			}
			World->GetOutermost()->SetDirtyFlag(bLevelWasDirty);
		}

		UStaticMeshComponent* AddComponent(UStaticMesh* InMesh)
		{
			if (World == nullptr || InMesh == nullptr)
			{
				return nullptr;
			}
			FActorSpawnParameters SpawnParameters;
			SpawnParameters.ObjectFlags = RF_Transient;
			AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform(FVector(1000.0 * Actors.Num(), 0.0, 0.0)), SpawnParameters);
			if (Actor == nullptr)
			{
				return nullptr;
			}
			Actors.Add(Actor);
			UStaticMeshComponent* Component = Actor->GetStaticMeshComponent();
			Component->SetMobility(EComponentMobility::Movable);
			Component->SetStaticMesh(InMesh);
			return Component;
		}

		UWorld* World = nullptr;

	private:
		TArray<AStaticMeshActor*> Actors;
		bool bLevelWasDirty = false;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintVertexColorTransferCanPropagateTest, "Editor.MeshPainting.Core.VertexColorTransfer.CanPropagateCountsEveryComponent", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintVertexColorTransferCanPropagateTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingCore;

	UStaticMesh* CubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UStaticMesh* SphereMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	Tests::FVertexColorTransferScene Scene;
	UStaticMeshComponent* Painted = Scene.AddComponent(CubeMesh);
	UStaticMeshComponent* Unpainted = Scene.AddComponent(SphereMesh);
	if (Painted == nullptr || Unpainted == nullptr)
	{
		AddInfo(TEXT("Skipped, there is no editor world or no basic shape mesh."));
		return true;
	}

	TestFalse(TEXT("Nothing painted, nothing to propagate"), CanPropagateVertexColorsToAsset({ Painted, Unpainted }, 0));

	FillInstanceColorDataForLOD(*Painted, 0, FColor::Red, FColor::White);
	TestTrue(TEXT("A painted component first counts"), CanPropagateVertexColorsToAsset({ Painted, Unpainted }, 0));
	TestTrue(TEXT("A painted component last counts"), CanPropagateVertexColorsToAsset({ Unpainted, Painted }, 0));

	RemoveComponentInstanceVertexColors(*Painted);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintVertexColorTransferMeshlessTest, "Editor.MeshPainting.Core.VertexColorTransfer.PropagateSkipsMeshlessComponents", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintVertexColorTransferMeshlessTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingCore;

	UStaticMesh* CubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	Tests::FVertexColorTransferScene Scene;
	UStaticMeshComponent* Meshless = Scene.AddComponent(CubeMesh);
	if (Meshless == nullptr)
	{
		AddInfo(TEXT("Skipped, there is no editor world or no cube mesh."));
		return true;
	}

	// Only the meshless component is propagated, so no engine asset is written.
	Meshless->SetStaticMesh(nullptr);
	PropagateVertexColorsToAsset({ Meshless });
	TestNull(TEXT("A component without a mesh is skipped"), Meshless->GetStaticMesh());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintVertexColorTransferClipboardTest, "Editor.MeshPainting.Core.VertexColorTransfer.ClipboardRoundTrip", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintVertexColorTransferClipboardTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingCore;

	UStaticMesh* CubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	Tests::FVertexColorTransferScene Scene;
	UStaticMeshComponent* Source = Scene.AddComponent(CubeMesh);
	UStaticMeshComponent* Target = Scene.AddComponent(CubeMesh);
	if (Source == nullptr || Target == nullptr)
	{
		AddInfo(TEXT("Skipped, there is no editor world or no cube mesh."));
		return true;
	}

	FillInstanceColorDataForLOD(*Source, 0, FColor::Green, FColor::White);

	FMeshPaintClipboard& Clipboard = GetMeshPaintClipboard();
	const TArray<FPerComponentVertexColorData> SavedColors = Clipboard.VertexColors;
	Clipboard.VertexColors.Reset();
	CopyVertexColors({ Source }, Clipboard.VertexColors);
	TestEqual(TEXT("One component was copied"), Clipboard.VertexColors.Num(), 1);
	TestTrue(TEXT("CanPaste finds the copied mesh"), CanPasteInstanceVertexColors({ Target }, Clipboard.VertexColors));

	PasteVertexColors({ Target }, Clipboard.VertexColors);
	const TArray<FColor> SourceColors = GetInstanceColorDataForLOD(*Source, 0);
	const TArray<FColor> TargetColors = GetInstanceColorDataForLOD(*Target, 0);
	TestTrue(TEXT("The source has colors"), SourceColors.Num() > 0);
	TestTrue(TEXT("The pasted colors equal the copied ones"), SourceColors == TargetColors);

	Clipboard.VertexColors = SavedColors;
	RemoveComponentInstanceVertexColors(*Source);
	RemoveComponentInstanceVertexColors(*Target);
	return true;
}

#endif
