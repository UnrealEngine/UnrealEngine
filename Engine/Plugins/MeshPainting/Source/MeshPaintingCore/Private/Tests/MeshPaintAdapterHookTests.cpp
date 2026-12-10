// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Editor.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "MeshPaintSkeletalMeshAdapter.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MeshPaintingCore::Tests
{
	/** Lets the test fire the callback the component's skeletal mesh change runs. */
	class FSkeletalAdapterWithChangeCallback final : public FMeshPaintSkeletalMeshComponentAdapter
	{
	public:
		void FireSkeletalMeshChanged()
		{
			OnSkeletalMeshChanged();
		}
	};
}

// An adapter only changes its component between OnAdded and OnRemoved, including when the component's mesh changes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintAdapterHookPairingTest, "Editor.MeshPainting.Core.AdapterHooks.SkeletalChangeOnlyReaddsAnAddedAdapter", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMeshPaintAdapterHookPairingTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingCore;

	UWorld* World = (GEditor != nullptr) ? GEditor->GetEditorWorldContext().World() : nullptr;
	USkeletalMesh* SkeletalMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	if (World == nullptr || SkeletalMesh == nullptr)
	{
		AddInfo(TEXT("Skipped, there is no editor world or no skeletal cube."));
		return true;
	}

	// The engine skeletal cube must not stay dirty, later save-all steps fail on the read-only engine package.
	UPackage* const SkeletalMeshPackage = SkeletalMesh->GetPackage();
	const bool bSkeletalMeshWasDirty = SkeletalMeshPackage->IsDirty();
	ON_SCOPE_EXIT
	{
		SkeletalMeshPackage->SetDirtyFlag(bSkeletalMeshWasDirty);
	};

	const bool bLevelWasDirty = World->GetOutermost()->IsDirty();
	FActorSpawnParameters SpawnParameters;
	SpawnParameters.ObjectFlags = RF_Transient;
	ASkeletalMeshActor* Actor = World->SpawnActor<ASkeletalMeshActor>(ASkeletalMeshActor::StaticClass(), FTransform::Identity, SpawnParameters);
	if (!TestNotNull(TEXT("Test actor spawned"), Actor))
	{
		World->GetOutermost()->SetDirtyFlag(bLevelWasDirty);
		return false;
	}
	USkeletalMeshComponent* Component = Actor->GetSkeletalMeshComponent();
	Component->SetSkeletalMesh(SkeletalMesh);
	Component->bUseRefPoseOnInitAnim = false;

	{
		const TSharedRef<Tests::FSkeletalAdapterWithChangeCallback> Adapter = MakeShared<Tests::FSkeletalAdapterWithChangeCallback>();
		if (TestTrue(TEXT("The adapter is built"), Adapter->Construct(Component, 0)))
		{
			Adapter->FireSkeletalMeshChanged();
			TestFalse(TEXT("A mesh change doesn't add an adapter that was never added"), Component->bUseRefPoseOnInitAnim);

			Adapter->OnAdded();
			TestTrue(TEXT("OnAdded poses the component"), Component->bUseRefPoseOnInitAnim);
			Adapter->FireSkeletalMeshChanged();
			TestTrue(TEXT("A mesh change keeps an added adapter added"), Component->bUseRefPoseOnInitAnim);
			Adapter->OnRemoved();
			TestFalse(TEXT("OnRemoved gives the pose back"), Component->bUseRefPoseOnInitAnim);
			Adapter->FireSkeletalMeshChanged();
			TestFalse(TEXT("A mesh change doesn't add a removed adapter"), Component->bUseRefPoseOnInitAnim);
		}
	}

	World->DestroyActor(Actor);
	World->GetOutermost()->SetDirtyFlag(bLevelWasDirty);
	return true;
}

#endif
