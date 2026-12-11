// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AIAssistantActorLink.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "Components/SceneComponent.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Model.h"
#include "UObject/SoftObjectPath.h"

#include "AIAssistantHostServices.h"
#include "AIAssistantTestFlags.h"

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FAIAssistantActorLinkTest, "AIAssistant.Assistant.ActorLink", AIAssistantTest::Flags)
	AStaticMeshActor* Actor = nullptr;
END_DEFINE_SPEC(FAIAssistantActorLinkTest)

void FAIAssistantActorLinkTest::Define()
{
	using namespace UE::AIAssistant;

	BeforeEach([this]
	{
		UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		Actor = World ? World->SpawnActor<AStaticMeshActor>() : nullptr;
		TestNotNull(TEXT("Actor"), Actor);
	});

	AfterEach([this]
	{
		if (Actor)
		{
			Actor->GetWorld()->EditorDestroyActor(Actor, /*bShouldModifyLevel=*/false);
			Actor = nullptr;
		}
	});

	Describe(TEXT("FindLinkedActor"), [this]
	{
		It(TEXT("finds the actor a path names"), [this]
		{
			if (!TestNotNull(TEXT("Actor"), Actor))
			{
				return;
			}
			TestEqual(TEXT("Actor"), FindLinkedActor(FSoftObjectPath(Actor)), static_cast<AActor*>(Actor));
		});

		It(TEXT("finds the actor that owns the component a path names"), [this]
		{
			if (!TestNotNull(TEXT("Actor"), Actor))
			{
				return;
			}
			TestEqual(TEXT("Actor"), FindLinkedActor(FSoftObjectPath(Actor->GetRootComponent())), static_cast<AActor*>(Actor));
		});

		It(TEXT("finds nothing for an asset"), [this]
		{
			TestNull(TEXT("Actor"), FindLinkedActor(FSoftObjectPath(TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial"))));
		});

		It(TEXT("finds nothing for an actor that was destroyed"), [this]
		{
			if (!TestNotNull(TEXT("Actor"), Actor))
			{
				return;
			}
			const FSoftObjectPath Path(Actor);
			Actor->GetWorld()->EditorDestroyActor(Actor, /*bShouldModifyLevel=*/false);
			Actor = nullptr;
			TestNull(TEXT("Actor"), FindLinkedActor(Path));
		});
	});

	Describe(TEXT("NamesActorInLevel"), [this]
	{
		It(TEXT("is true for an actor in a level that isn't open"), [this]
		{
			if (!TestTrue(TEXT("MapInRegistry"), IAssetRegistry::GetChecked().GetAssetByObjectPath(FSoftObjectPath(TEXT("/Engine/Maps/Entry.Entry"))).IsValid()))
			{
				return;
			}
			TestTrue(TEXT("Actor"), NamesActorInLevel(FSoftObjectPath(TEXT("/Engine/Maps/Entry.Entry:PersistentLevel.Torch_3"))));
		});

		It(TEXT("is true for an actor in the open level"), [this]
		{
			if (!TestNotNull(TEXT("Actor"), Actor))
			{
				return;
			}
			TestTrue(TEXT("Actor"), NamesActorInLevel(FSoftObjectPath(Actor)));
		});

		It(TEXT("is false for loaded level contents that are not actors"), [this]
		{
			if (!TestNotNull(TEXT("Actor"), Actor))
			{
				return;
			}
			const UObject* Model = Actor->GetLevel()->Model;
			if (!TestNotNull(TEXT("Model"), Model))
			{
				return;
			}
			TestFalse(TEXT("Actor"), NamesActorInLevel(FSoftObjectPath(Model)));
		});

		It(TEXT("is false for the level itself"), [this]
		{
			TestFalse(TEXT("Actor"), NamesActorInLevel(FSoftObjectPath(TEXT("/Engine/Maps/Entry.Entry:PersistentLevel"))));
		});

		It(TEXT("is false for a path inside an asset other than a level"), [this]
		{
			TestFalse(TEXT("Actor"), NamesActorInLevel(FSoftObjectPath(TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial:Expression_0.Input"))));
		});
	});

	Describe(TEXT("GetAssetInfo"), [this]
	{
		It(TEXT("reports an actor's type under the link the page sent"), [this]
		{
			if (!TestNotNull(TEXT("Actor"), Actor))
			{
				return;
			}
			const FString Link = FSoftObjectPath(Actor).ToString();
			const TOptional<FAssistantAssetInfo> Info = CreateEditorWebApplicationHostServices().GetAssetInfo(Link);
			if (!TestTrue(TEXT("Found"), Info.IsSet()))
			{
				return;
			}
			TestEqual(TEXT("FullPath"), Info->FullPath, Link);
			TestEqual(TEXT("AssetType"), Info->AssetType, TEXT("Static Mesh Actor"));
		});

		It(TEXT("reports an empty type for an actor in a level that isn't open, rather than its map's"), [this]
		{
			if (!TestTrue(TEXT("MapInRegistry"), IAssetRegistry::GetChecked().GetAssetByObjectPath(FSoftObjectPath(TEXT("/Engine/Maps/Entry.Entry"))).IsValid()))
			{
				return;
			}
			const FString Link = TEXT("/Engine/Maps/Entry.Entry:PersistentLevel.Torch_3");
			const TOptional<FAssistantAssetInfo> Info = CreateEditorWebApplicationHostServices().GetAssetInfo(Link);
			if (!TestTrue(TEXT("Found"), Info.IsSet()))
			{
				return;
			}
			TestEqual(TEXT("FullPath"), Info->FullPath, Link);
			TestTrue(TEXT("AssetType"), Info->AssetType.IsEmpty());
			TestTrue(TEXT("Thumbnail"), Info->Thumbnail.IsEmpty());
		});
	});
}

#endif
