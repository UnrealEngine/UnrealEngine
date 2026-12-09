// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Components/SkeletalMeshComponent.h"
#include "Converters/GLTFMeshData.h"
#include "Editor.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/ScopeExit.h"
#include "StaticMeshAttributes.h"

/**
 * The mesh data of a component is baked with the component's primitive data, for which material baking expects the mesh
 * description to be in world space. A mesh description left in component space bakes wrong World Position values.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FGLTFMeshDataSkeletalMeshComponentTest,
	"GLTFExporter.MeshData.SkeletalMeshComponentIsInWorldSpace",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)

bool FGLTFMeshDataSkeletalMeshComponentTest::RunTest(const FString& Parameters)
{
	USkeletalMesh* SkeletalMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!TestNotNull(TEXT("Skeletal cube"), SkeletalMesh) || !TestNotNull(TEXT("Editor world"), World))
	{
		return false;
	}

	FActorSpawnParameters SpawnParameters;
	SpawnParameters.ObjectFlags |= RF_Transient;
	AActor* Actor = World->SpawnActor<AActor>(SpawnParameters);
	if (!TestNotNull(TEXT("Actor"), Actor))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		World->DestroyActor(Actor, false, false);
	};

	const FTransform ComponentTransform(FRotator(0.0, 90.0, 0.0), FVector(1000.0, 2000.0, 300.0), FVector(2.0));
	USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(Actor, NAME_None, RF_Transient);
	Component->SetSkeletalMesh(SkeletalMesh);
	Component->SetWorldTransform(ComponentTransform);
	Component->RegisterComponent();

	const FGLTFMeshData MeshData(SkeletalMesh, Component, 0);

	FBox MeshBox(ForceInit);
	for (const FVector3f& VertexPosition : FStaticMeshConstAttributes(MeshData.Description).GetVertexPositions().GetRawArray())
	{
		MeshBox += FVector(VertexPosition);
	}

	if (TestTrue(TEXT("The mesh description has vertices"), MeshBox.IsValid != 0))
	{
		const FVector ExpectedCenter = ComponentTransform.TransformPosition(SkeletalMesh->GetBounds().Origin);
		const FVector Center = MeshBox.GetCenter();
		if (!Center.Equals(ExpectedCenter, 1.0))
		{
			AddError(FString::Printf(TEXT("The mesh description is centered on %s, expected the world space center %s"), *Center.ToCompactString(), *ExpectedCenter.ToCompactString()));
		}
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
