// Copyright Epic Games, Inc. All Rights Reserved.

#include "LevelToolset.h"

#include "DataLayer/DataLayerEditorSubsystem.h"
#include "DataLayer/DataLayerFactory.h"
#include "Editor.h"
#include "EditorToolsetHelpers.h"
#include "Engine/Blueprint.h"
#include "Engine/CollisionProfile.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/Level.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Components/SceneComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "FileHelpers.h"
#include "GameFramework/Actor.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetMathLibrary.h"
#include "Kismet/KismetSystemLibrary.h"
#include "LevelEditorSubsystem.h"
#include "LevelInstance/LevelInstanceActor.h"
#include "LevelInstance/LevelInstanceInterface.h"
#include "LevelInstance/LevelInstanceSubsystem.h"
#include "Misc/PackageName.h"
#include "StaticMeshEditorSubsystem.h"
#include "StaticMeshEditorSubsystemHelpers.h"
#include "Subsystems/EditorActorSubsystem.h"
#include "Subsystems/UnrealEditorSubsystem.h"
#include "ToolsetRegistry/AssetHelpers.h"
#include "ToolsetRegistry/ToolsetLibrary.h"
#include "UObject/Interface.h"
#include "UObject/SoftObjectPath.h"
#include "WorldPartition/ActorDescContainerInstanceCollection.h"
#include "WorldPartition/DataLayer/DataLayerAsset.h"
#include "WorldPartition/DataLayer/DataLayerInstance.h"
#include "WorldPartition/LoaderAdapter/LoaderAdapterActorList.h"
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/WorldPartitionActorDescInstance.h"

namespace
{
	// Trace geometry constants for SnapToGround. The trace starts just above the actor and runs
	// down. The start offset scales with actor height but stays tight so it can't catch a
	// ceiling; the trace length is a world distance so it doesn't shrink to nothing for small
	// actors. Both have a floor so zero-extent actors still produce a trace.
	constexpr float SnapStartOffsetFraction = 0.1f;
	constexpr float SnapMinStartOffset = 10.0f;
	constexpr float SnapTraceLengthFactor = 10.0f;
	constexpr float SnapMinTraceLength = 100000.0f;

	// Loads AssetPath (accepting either a full object path or a package path) without requiring
	// a specific class. Returns nullptr without raising; callers raise with their own context.
	UObject* LoadAssetAtPathImpl(const FString& AssetPath)
	{
		FSoftObjectPath ObjectPath(AssetPath);
		if (!ObjectPath.IsNull() && ObjectPath.GetAssetFName().IsNone())
		{
			const FString AssetName = FPackageName::GetLongPackageAssetName(AssetPath);
			if (!AssetName.IsEmpty())
			{
				ObjectPath = FSoftObjectPath(AssetPath + TEXT(".") + AssetName);
			}
		}
		return ObjectPath.IsValid() ? ObjectPath.TryLoad() : nullptr;
	}

	// The environmental actor classes a level is expected to contain at most one of. A second
	// instance of any of these triggers "MapCheck: Multiple X actors active" warnings and visual
	// artifacts (double-bright sun, fighting fog), so AddActor refuses to create a duplicate
	// unless bAllowSingletonDuplicate is set. PostProcessVolume is intentionally excluded: only an
	// unbounded PPV is a singleton, and a freshly spawned PPV is bounded, so the class alone can't
	// identify the duplicate case here.
	const TArray<UClass*>& SingletonActorClasses()
	{
		static const TArray<UClass*> Classes = {
			ADirectionalLight::StaticClass(),
			ASkyLight::StaticClass(),
			ASkyAtmosphere::StaticClass(),
			AExponentialHeightFog::StaticClass(),
			AVolumetricCloud::StaticClass(),
		};
		return Classes;
	}

	// UWorldPartitionBlueprintLibrary::GetActorDescs/LoadActors/UnloadActors are UFUNCTIONs on a
	// UCLASS(MinimalAPI) library with no per-function export macro, so calling them directly from
	// another module is a link error (LNK2019) even though Blueprint/Python reach them fine via
	// reflection. Reimplemented below against the exported building blocks it itself uses
	// internally (UWorld::GetWorldPartition, FLoaderAdapterActorList, and FActorDesc's own exported
	// FWorldPartitionActorDescInstance constructor), including the same OnWorldPartitionUninitialized
	// cleanup the original registers: ILoaderAdapter::RegisterDelegates subscribes each adapter to a
	// global, cross-world refresh broadcast, so an entry left in this map after its WorldPartition is
	// destroyed (e.g. a map change) would still be reachable from a later data layer refresh through
	// its now-dangling UWorld pointer.
	TMap<UWorldPartition*, TUniquePtr<FLoaderAdapterActorList>>& LoaderAdapterMap()
	{
		static TMap<UWorldPartition*, TUniquePtr<FLoaderAdapterActorList>> Map;
		return Map;
	}

	FDelegateHandle& OnWorldPartitionUninitializedHandle()
	{
		static FDelegateHandle Handle;
		return Handle;
	}

	void OnWorldPartitionUninitialized(UWorldPartition* WorldPartition)
	{
		if (LoaderAdapterMap().Remove(WorldPartition) && LoaderAdapterMap().IsEmpty())
		{
			WorldPartition->GetWorld()->OnWorldPartitionUninitialized().Remove(OnWorldPartitionUninitializedHandle());
		}
	}

	UWorld* ResolveEditorWorld()
	{
		UUnrealEditorSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UUnrealEditorSubsystem>() : nullptr;
		return Subsystem ? Subsystem->GetEditorWorld() : nullptr;
	}

	// Recurses into a matched actor's own child-container instance too (e.g. a level instance
	// actor's nested sub-level), mirroring UWorldPartitionBlueprintLibrary::GetActorDescs's
	// per-actor recursion. SeenGuids dedupes by actor guid, since the outer
	// ForEachActorDescContainerInstance(bRecursive=true) call below and this recursion can both
	// reach the same child container.
	bool GetContainerInstanceActorDescs(
		UActorDescContainerInstance* ContainerInstance, TArray<FActorDesc>& OutDescs, TSet<FGuid>& SeenGuids)
	{
		bool bResult = true;
		for (UActorDescContainerInstance::TConstIterator<> Iterator(ContainerInstance); Iterator; ++Iterator)
		{
			if (!SeenGuids.Contains(Iterator->GetGuid()))
			{
				SeenGuids.Add(Iterator->GetGuid());
				OutDescs.Emplace(**Iterator);
			}
			if (Iterator->IsChildContainerInstance())
			{
				FWorldPartitionActorDesc::FContainerInstance ChildContainerInstance;
				if (Iterator->GetChildContainerInstance(ChildContainerInstance))
				{
					bResult &= GetContainerInstanceActorDescs(ChildContainerInstance.ContainerInstance, OutDescs, SeenGuids);
				}
				else
				{
					bResult = false;
				}
			}
		}
		return bResult;
	}

	bool GetWorldPartitionActorDescs(TArray<FActorDesc>& OutDescs)
	{
		UWorld* World = ResolveEditorWorld();
		UWorldPartition* WorldPartition = World ? World->GetWorldPartition() : nullptr;
		if (!WorldPartition)
		{
			return false;
		}
		bool bResult = true;
		TSet<FGuid> SeenGuids;
		WorldPartition->ForEachActorDescContainerInstance(
			[&OutDescs, &SeenGuids, &bResult](UActorDescContainerInstance* ContainerInstance)
			{
				bResult &= GetContainerInstanceActorDescs(ContainerInstance, OutDescs, SeenGuids);
			},
			/*bRecursive=*/true);
		return bResult;
	}

	void LoadWorldPartitionActors(const TArray<FGuid>& Guids)
	{
		UWorld* World = ResolveEditorWorld();
		UWorldPartition* WorldPartition = World ? World->GetWorldPartition() : nullptr;
		if (!WorldPartition)
		{
			return;
		}
		if (LoaderAdapterMap().IsEmpty())
		{
			OnWorldPartitionUninitializedHandle() =
				World->OnWorldPartitionUninitialized().AddStatic(&OnWorldPartitionUninitialized);
		}
		TUniquePtr<FLoaderAdapterActorList>& Adapter = LoaderAdapterMap().FindOrAdd(WorldPartition);
		if (!Adapter)
		{
			Adapter = MakeUnique<FLoaderAdapterActorList>(World);
		}
		Adapter->AddActors(Guids);
	}

	void UnloadWorldPartitionActors(const TArray<FGuid>& Guids)
	{
		UWorld* World = ResolveEditorWorld();
		UWorldPartition* WorldPartition = World ? World->GetWorldPartition() : nullptr;
		TUniquePtr<FLoaderAdapterActorList>* Adapter = WorldPartition ? LoaderAdapterMap().Find(WorldPartition) : nullptr;
		if (Adapter && *Adapter)
		{
			(*Adapter)->RemoveActors(Guids);
		}
	}
}

TArray<FName> ULevelToolset::GetToolsToHide_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const
{
	if (Provider->IsRestricted())
	{
		return {
			// Unconfined new-asset write path, and destroys the source actors.
			GET_FUNCTION_NAME_CHECKED(ULevelToolset, MergeActors),
			// Level instances are an internal-only workflow, not a creator-facing feature.
			GET_FUNCTION_NAME_CHECKED(ULevelToolset, CreateLevelInstance),
			GET_FUNCTION_NAME_CHECKED(ULevelToolset, EditLevelInstance),
			GET_FUNCTION_NAME_CHECKED(ULevelToolset, CommitLevelInstance),
		};
	}
	return {};
}

void ULevelToolset::LoadLevel(const FString& LevelPath)
{
	if (!UE::ToolsetRegistry::AssetExists(LevelPath))
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Cannot load %s: level does not exist."), *LevelPath));
		return;
	}
	if (UE::ToolsetRegistry::AssetIsDirty(LevelPath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Cannot load %s: the level has unsaved changes. Save the level before loading it."), *LevelPath));
		return;
	}
	Les()->LoadLevel(LevelPath);
}

void ULevelToolset::CreateLevel(const FString& LevelPath, bool bWorldPartition)
{
	if (UE::ToolsetRegistry::AssetExists(LevelPath))
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Cannot create %s: an asset already exists at that path."), *LevelPath));
		return;
	}
	// NewLevel below calls GEditor->NewMap() before it ever checks whether LevelPath is writable,
	// replacing/closing the currently-open level unconditionally. If the write-access check then
	// fails, NewLevel returns false without undoing that replacement, leaving the editor on a fresh
	// unsaved /Temp/Untitled_N level with whatever was previously open now gone. Pre-validate here
	// so a doomed request never reaches NewMap() in the first place.
	if (!UToolsetLibrary::IsPathWritable(LevelPath))
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Cannot create %s: the path is not writable."), *LevelPath));
		return;
	}
	if (!Les()->NewLevel(LevelPath, bWorldPartition))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to create level %s."), *LevelPath));
	}
}

FString ULevelToolset::GetCurrentLevel()
{
	if (IsPie())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Cannot get the current level while PIE is active."));
		return FString();
	}
	ULevel* CurrentLevel = Les()->GetCurrentLevel();
	return CurrentLevel ? CurrentLevel->GetOutermost()->GetName() : FString();
}

TArray<TEnumAsByte<EObjectTypeQuery>> ULevelToolset::GetCollisionChannels()
{
	TArray<TEnumAsByte<EObjectTypeQuery>> Result;
	UCollisionProfile* Profile = UCollisionProfile::Get();
	for (int32 ChannelIndex = 0; ChannelIndex < ECC_MAX; ++ChannelIndex)
	{
		const EObjectTypeQuery ObjectType = Profile->ConvertToObjectType((ECollisionChannel)ChannelIndex);
		if (ObjectType != EObjectTypeQuery::ObjectTypeQuery_MAX)
		{
			Result.AddUnique(ObjectType);
		}
	}
	return Result;
}

TArray<FActorDesc> ULevelToolset::FindActors(const FActorSearchFilter& Filter)
{
	AActor* Root = Filter.Root;
	UClass* ActorType = Filter.ActorType;

	// Stored data layer references are canonical object paths (e.g. "/Game/DL/Audio.Audio"), so
	// resolve the content path to one for comparison.
	FString DataLayerPath;
	if (!Filter.DataLayer.IsEmpty())
	{
		UDataLayerAsset* Asset = ResolveDataLayerAsset(Filter.DataLayer);
		if (!Asset)
		{
			return {};
		}
		DataLayerPath = Asset->GetPathName();
	}

	TArray<FActorDesc> Descs = QueryLoadedActors(
		Root, Filter.Name, ActorType, Filter.Tag, Filter.Bounds, Filter.CollisionChannels, DataLayerPath);
	// Unloaded actors can only be filtered on descriptor-available fields, so the filters that
	// need a live actor (Root, Tag, CollisionChannels) restrict the result to loaded actors when
	// any is set. The descriptors belong to the editor world, which is not queryable during PIE.
	if (!IsPie() && !Root && Filter.Tag.IsEmpty() && Filter.CollisionChannels.IsEmpty())
	{
		Descs.Append(QueryUnloadedActors(Filter.Name, ActorType, Filter.Bounds, DataLayerPath));
	}
	return Descs;
}

TArray<AActor*> ULevelToolset::LoadActors(const TArray<FActorDesc>& Actors)
{
	// Only load descriptors that aren't already resident; FindObject resolves a path without
	// loading, and loading by guid would needlessly churn already-loaded actors (e.g. the
	// contents of a committed level instance).
	TArray<FGuid> Guids;
	for (const FActorDesc& Desc : Actors)
	{
		if (!FindObject<AActor>(nullptr, *Desc.ActorPath.ToString()))
		{
			Guids.Add(Desc.Guid);
		}
	}
	if (!Guids.IsEmpty())
	{
		LoadWorldPartitionActors(Guids);
	}
	TArray<AActor*> Loaded;
	Loaded.Reserve(Actors.Num());
	for (const FActorDesc& Desc : Actors)
	{
		AActor* Actor = FindObject<AActor>(nullptr, *Desc.ActorPath.ToString());
		if (!Actor)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("Failed to load actor %s (%s)."), *Desc.Label.ToString(), *Desc.ActorPath.ToString()));
			return {};
		}
		Loaded.Add(Actor);
	}
	return Loaded;
}

void ULevelToolset::UnloadActors(const TArray<FActorDesc>& Actors)
{
	TArray<FGuid> Guids;
	Guids.Reserve(Actors.Num());
	for (const FActorDesc& Desc : Actors)
	{
		Guids.Add(Desc.Guid);
	}
	UnloadWorldPartitionActors(Guids);
}

AActor* ULevelToolset::AddToSceneFromClass(
	UClass* ActorType, const FString& Name, const FTransform& Xform,
	AActor* Parent, bool bSnapToGround, bool bAllowSingletonDuplicate)
{
	AActor* NewActor = AddActor(Name, ActorType, nullptr, Xform, Parent, bAllowSingletonDuplicate);
	if (NewActor && bSnapToGround)
	{
		SnapToGround(NewActor);
	}
	return NewActor;
}

AActor* ULevelToolset::AddToSceneFromAsset(
	const FString& AssetPath, const FString& Name, const FTransform& Xform,
	AActor* Parent, bool bSnapToGround, bool bAllowSingletonDuplicate)
{
	UObject* Obj = LoadAssetAtPath(AssetPath);
	if (!Obj)
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Could not load asset at path: %s"), *AssetPath));
		return nullptr;
	}
	AActor* NewActor = AddActor(Name, nullptr, Obj, Xform, Parent, bAllowSingletonDuplicate);
	if (NewActor && bSnapToGround)
	{
		SnapToGround(NewActor);
	}
	return NewActor;
}

TArray<AActor*> ULevelToolset::ReplaceActorsWithClass(const TArray<AActor*>& Actors, UClass* ActorType)
{
	if (IsPie())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Cannot replace actors while PIE is active."));
		return {};
	}
	for (AActor* Actor : Actors)
	{
		if (!UE::EditorToolset::RequireEditable(Actor))
		{
			return {};
		}
	}
	TArray<AActor*> NewActors = Eas()->ReplaceActorsWithClass(Actors, ActorType);
	if (NewActors.Num() != Actors.Num())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Failed to replace %d actor(s) with %s; see the log for details."),
			Actors.Num(), ActorType ? *ActorType->GetName() : TEXT("null")));
		return {};
	}
	return NewActors;
}

TArray<AActor*> ULevelToolset::ReplaceActorsWithAsset(
	const TArray<AActor*>& Actors, const FString& AssetPath, bool bCopySourceProperties)
{
	if (IsPie())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Cannot replace actors while PIE is active."));
		return {};
	}
	for (AActor* Actor : Actors)
	{
		if (!UE::EditorToolset::RequireEditable(Actor))
		{
			return {};
		}
	}
	UObject* Obj = LoadAssetAtPath(AssetPath);
	if (!Obj)
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Could not load asset at path: %s"), *AssetPath));
		return {};
	}
	TArray<AActor*> NewActors = Eas()->ReplaceActorsWithAsset(Actors, Obj, bCopySourceProperties);
	if (NewActors.Num() != Actors.Num())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Failed to replace %d actor(s) with %s; see the log for details."), Actors.Num(), *AssetPath));
		return {};
	}
	return NewActors;
}

bool ULevelToolset::RemoveFromScene(AActor* Actor)
{
	if (IsPie())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Cannot remove actors while PIE is active."));
		return false;
	}
	if (!UE::EditorToolset::RequireEditable(Actor))
	{
		return false;
	}
	return Eas()->DestroyActor(Actor);
}

TArray<FString> ULevelToolset::GetFolders()
{
	TSet<FString> Folders;
	auto AddPath = [&Folders](const FString& Path)
	{
		if (Path.IsEmpty())
		{
			return;
		}
		TArray<FString> Parts;
		Path.ParseIntoArray(Parts, TEXT("/"), false);
		FString Accum;
		for (int32 Index = 0; Index < Parts.Num(); ++Index)
		{
			Accum = (Index == 0) ? Parts[0] : (Accum + TEXT("/") + Parts[Index]);
			Folders.Add(Accum);
		}
	};
	for (AActor* Actor : Eas()->GetAllLevelActors())
	{
		AddPath(GetActorFolder(Actor));
	}
	TArray<FActorDesc> Descs;
	GetWorldPartitionActorDescs(Descs);
	for (const FActorDesc& Desc : Descs)
	{
		if (!Desc.FolderPath.IsNone())
		{
			AddPath(Desc.FolderPath.ToString());
		}
	}
	TArray<FString> Result = Folders.Array();
	Result.Sort();
	return Result;
}

TArray<FActorDesc> ULevelToolset::GetActorsInFolder(const FString& FolderPath, bool bRecursive)
{
	if (!RequireFolder(FolderPath))
	{
		return {};
	}
	auto InFolder = [&FolderPath, bRecursive](const FString& Path)
	{
		return Path == FolderPath || (bRecursive && Path.StartsWith(FolderPath + TEXT("/")));
	};

	TArray<FActorDesc> Result;
	for (AActor* Actor : Eas()->GetAllLevelActors())
	{
		if (InFolder(GetActorFolder(Actor)))
		{
			Result.Add(ActorToDesc(Actor));
		}
	}
	TArray<FActorDesc> Descs;
	GetWorldPartitionActorDescs(Descs);
	for (const FActorDesc& Desc : Descs)
	{
		if (Desc.FolderPath.IsNone() || !InFolder(Desc.FolderPath.ToString()))
		{
			continue;
		}
		// Skip currently-loaded actors; the loop above already returned them.
		if (FindObject<AActor>(nullptr, *Desc.ActorPath.ToString()))
		{
			continue;
		}
		Result.Add(Desc);
	}
	return Result;
}

void ULevelToolset::SetActorFolder(AActor* Actor, const FString& FolderPath)
{
	if (!Actor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Actor must not be null."));
		return;
	}
	Actor->SetFolderPath(FolderPath.IsEmpty() ? NAME_None : FName(*FolderPath));
}

bool ULevelToolset::IsActorHidden(AActor* Actor)
{
	if (!Actor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Actor must not be null."));
		return false;
	}
	return Actor->IsTemporarilyHiddenInEditor();
}

void ULevelToolset::SetActorHidden(AActor* Actor, bool bHidden)
{
	if (!Actor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Actor must not be null."));
		return;
	}
	if (!UE::EditorToolset::RequireEditable(Actor))
	{
		return;
	}
	Actor->SetIsTemporarilyHiddenInEditor(bHidden);
}

int32 ULevelToolset::RenameFolder(const FString& OldPath, const FString& NewPath)
{
	if (!RequireFolder(OldPath))
	{
		return 0;
	}
	if (NewPath.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("NewPath must not be empty."));
		return 0;
	}

	TArray<FString> OldFolders;
	for (const FString& Folder : GetFolders())
	{
		if (Folder == OldPath || Folder.StartsWith(OldPath + TEXT("/")))
		{
			OldFolders.Add(Folder);
		}
	}
	// Deepest first, so a parent folder isn't deleted (rerooting its remaining contents) before
	// its own sub-folders have been processed.
	OldFolders.Sort([](const FString& A, const FString& B) { return A > B; });

	int32 Count = 0;
	for (AActor* Actor : Eas()->GetAllLevelActors())
	{
		const FString Path = GetActorFolder(Actor);
		if (Path == OldPath || Path.StartsWith(OldPath + TEXT("/")))
		{
			const FString Updated = NewPath + Path.Mid(OldPath.Len());
			Actor->SetFolderPath(FName(*Updated));
			++Count;
		}
	}
	ULevelEditorSubsystem* LevelEditorSubsystem = Les();
	for (const FString& OldFolder : OldFolders)
	{
		LevelEditorSubsystem->DeleteActorFolder(FName(*OldFolder));
	}
	return Count;
}

int32 ULevelToolset::DeleteFolder(const FString& FolderPath)
{
	if (!RequireFolder(FolderPath))
	{
		return 0;
	}
	FString Parent;
	int32 SlashIndex;
	if (FolderPath.FindLastChar(TEXT('/'), SlashIndex))
	{
		Parent = FolderPath.Left(SlashIndex);
	}

	int32 Count = 0;
	for (AActor* Actor : Eas()->GetAllLevelActors())
	{
		const FString Path = GetActorFolder(Actor);
		if (Path == FolderPath)
		{
			Actor->SetFolderPath(Parent.IsEmpty() ? NAME_None : FName(*Parent));
			++Count;
		}
		else if (Path.StartsWith(FolderPath + TEXT("/")))
		{
			const FString SubPath = Path.Mid(FolderPath.Len() + 1);
			const FString NewPath = Parent.IsEmpty() ? SubPath : (Parent + TEXT("/") + SubPath);
			Actor->SetFolderPath(FName(*NewPath));
			++Count;
		}
	}
	Les()->DeleteActorFolder(FName(*FolderPath));
	return Count;
}

TOptional<float> ULevelToolset::TraceWorld(const FVector& Start, const FVector& End)
{
	const TOptional<FVector> HitLocation = TraceWorldInternal(GetActiveWorld(), Start, End, {});
	if (!HitLocation.IsSet())
	{
		return TOptional<float>();
	}
	return FVector::Dist(Start, *HitLocation);
}

AStaticMeshActor* ULevelToolset::MergeActors(
	const TArray<AStaticMeshActor*>& Actors, const FString& OutputPath, const FString& Name, bool bDestroySourceActors)
{
	if (IsPie())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Cannot merge actors while PIE is active."));
		return nullptr;
	}
	bool bHasMesh = false;
	for (AStaticMeshActor* Actor : Actors)
	{
		if (Actor && Actor->GetStaticMeshComponent() && Actor->GetStaticMeshComponent()->GetStaticMesh())
		{
			bHasMesh = true;
			break;
		}
	}
	if (!bHasMesh)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT(
			"MergeActors needs at least one actor with a static mesh assigned; merging actors that have no "
			"mesh produces no geometry and crashes the merge tool. Assign meshes or pass different actors."));
		return nullptr;
	}

	FMergeStaticMeshActorsOptions Options;
	Options.BasePackageName = OutputPath;
	if (!Name.IsEmpty())
	{
		Options.NewActorLabel = Name;
	}
	else
	{
		int32 SlashIndex;
		Options.NewActorLabel = OutputPath.FindLastChar(TEXT('/'), SlashIndex) ? OutputPath.Mid(SlashIndex + 1) : OutputPath;
	}
	Options.bDestroySourceActors = bDestroySourceActors;
	Options.bSpawnMergedActor = true;

	UStaticMeshEditorSubsystem* Smes = GEditor ? GEditor->GetEditorSubsystem<UStaticMeshEditorSubsystem>() : nullptr;
	AStaticMeshActor* Merged = nullptr;
	const bool bSuccess = Smes && Smes->MergeStaticMeshActors(Actors, Options, Merged);
	if (!bSuccess || !Merged)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("MergeActors failed to produce a merged actor."));
		return nullptr;
	}
	return Merged;
}

ALevelInstance* ULevelToolset::CreateLevelInstance(
	const FString& LevelPath, const FString& Name, const FTransform& Xform, AActor* Parent)
{
	if (!UE::ToolsetRegistry::AssetExists(LevelPath))
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Cannot create level instance: %s does not exist."), *LevelPath));
		return nullptr;
	}
	UObject* WorldObject = LoadAssetAtPath(LevelPath);
	UWorld* WorldAsset = Cast<UWorld>(WorldObject);
	if (!WorldAsset)
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Could not load level asset at path: %s"), *LevelPath));
		return nullptr;
	}
	AActor* Actor = AddActor(Name, ALevelInstance::StaticClass(), nullptr, Xform, Parent, false);
	if (!Actor)
	{
		return nullptr;
	}
	ALevelInstance* LevelInstanceActor = CastChecked<ALevelInstance>(Actor);
	if (!LevelInstanceActor->SetWorldAsset(TSoftObjectPtr<UWorld>(WorldAsset)))
	{
		Eas()->DestroyActor(Actor);
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Failed to assign level %s to the level instance."), *LevelPath));
		return nullptr;
	}
	return LevelInstanceActor;
}

void ULevelToolset::EditLevelInstance(AActor* LevelInstance)
{
	ILevelInstanceInterface* Interface = Cast<ILevelInstanceInterface>(LevelInstance);
	if (!Interface)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("LevelInstance must be a non-null actor that implements LevelInstanceInterface."));
		return;
	}
	ULevelInstanceSubsystem* Subsystem = UWorld::GetSubsystem<ULevelInstanceSubsystem>(LevelInstance->GetWorld());
	bool bEntered = false;
	if (Subsystem)
	{
		if (Subsystem->IsEditingLevelInstance(Interface))
		{
			bEntered = true;
		}
		else if (Subsystem->CanEditLevelInstance(Interface))
		{
			Subsystem->EditLevelInstance(Interface);
			bEntered = true;
		}
	}
	if (!bEntered)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Failed to enter edit mode for level instance '%s'. Another level instance may already be in edit mode."),
			*LevelInstance->GetName()));
	}
}

void ULevelToolset::CommitLevelInstance(AActor* LevelInstance, bool bDiscard)
{
	ILevelInstanceInterface* Interface = Cast<ILevelInstanceInterface>(LevelInstance);
	if (!Interface)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("LevelInstance must be a non-null actor that implements LevelInstanceInterface."));
		return;
	}
	if (!bDiscard)
	{
		// Pre-save so the commit's save dialog isn't silently declined in unattended
		// environments, leaving edit mode active. Deliberately blanket (every dirty package in
		// the editor, not just this level instance's own): no safe way to narrow this to just the
		// level instance's own packages exists today.
		UEditorLoadingAndSavingUtils::SaveDirtyPackages(true, true);
	}

	ULevelInstanceSubsystem* Subsystem = UWorld::GetSubsystem<ULevelInstanceSubsystem>(LevelInstance->GetWorld());
	auto TryCommit = [Subsystem, Interface](bool bDiscardEdits)
	{
		return Subsystem && Subsystem->CanCommitLevelInstance(Interface)
			&& Subsystem->CommitLevelInstance(Interface, bDiscardEdits);
	};

	if (!TryCommit(bDiscard))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Failed to commit '%s'. The level instance may not be in edit mode."),
			*LevelInstance->GetActorLabel()));
		return;
	}
	// A save commit (bDiscard=false) does not always exit edit mode synchronously. If the level
	// instance is still in edit mode after saving, force-exit by discarding - safe because all
	// changes were already written to disk above.
	if (!bDiscard && Subsystem && Subsystem->IsEditingLevelInstance(Interface))
	{
		if (!TryCommit(true))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("Failed to exit edit mode for '%s' after saving."), *LevelInstance->GetActorLabel()));
		}
	}
}

FString ULevelToolset::GetActorAssetPath(AActor* Actor)
{
	if (!Actor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Actor must not be null."));
		return FString();
	}
	const FString PackagePath = Actor->GetPackage()->GetPathName();
	if (IsExternalActor(Actor))
	{
		return FString::Printf(TEXT("%s.%s"), *PackagePath, *Actor->GetName());
	}
	return PackagePath;
}

FString ULevelToolset::Diff(const FString& OldScenePath, const FString& NewScenePath)
{
	AActor* OldActor = LoadSceneActor(OldScenePath);
	if (!OldActor)
	{
		return FString();
	}
	AActor* NewActor = LoadSceneActor(NewScenePath);
	if (!NewActor)
	{
		return FString();
	}
	return UE::EditorToolset::DiffActors(OldActor, NewActor);
}

void ULevelToolset::SaveActor(AActor* Actor)
{
	if (!Actor)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Actor must not be null."));
		return;
	}
	if (!IsExternalActor(Actor))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("'%s' is not an external actor asset and cannot be saved individually. Save the level instead."),
			*Actor->GetActorLabel()));
		return;
	}
	// OFPA external actor packages live in __ExternalActors__/ and are not indexed by the
	// user-facing asset registry, so save the package directly.
	const TArray<UPackage*> Packages = {Actor->GetPackage()};
	if (!UEditorLoadingAndSavingUtils::SavePackages(Packages, false))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Failed to save '%s'."), *Actor->GetActorLabel()));
	}
}

UDataLayerAsset* ULevelToolset::CreateDataLayerAsset(const FString& AssetPath, bool bIsRuntime)
{
	if (UE::ToolsetRegistry::AssetExists(AssetPath))
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Cannot create %s: an asset already exists at that path."), *AssetPath));
		return nullptr;
	}
	FString Folder, Name;
	AssetPath.Split(TEXT("/"), &Folder, &Name, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	UObject* Asset = UE::ToolsetRegistry::CreateAsset(Folder, Name, UDataLayerAsset::StaticClass(), NewObject<UDataLayerFactory>());
	UDataLayerAsset* DataLayerAsset = Cast<UDataLayerAsset>(Asset);
	if (!DataLayerAsset)
	{
		return nullptr; // CreateAsset already raised.
	}
	DataLayerAsset->SetType(bIsRuntime ? EDataLayerType::Runtime : EDataLayerType::Editor);
	return DataLayerAsset;
}

TArray<UDataLayerInstance*> ULevelToolset::GetDataLayers()
{
	return Dls()->GetAllDataLayers();
}

TArray<FActorDesc> ULevelToolset::GetActorsInDataLayer(const FString& AssetPath)
{
	UDataLayerInstance* Instance = RequireDataLayerInstance(AssetPath);
	if (!Instance)
	{
		return {};
	}
	TArray<FActorDesc> Result;
	for (AActor* Actor : Dls()->GetActorsFromDataLayer(Instance))
	{
		if (Actor)
		{
			Result.Add(ActorToDesc(Actor));
		}
	}
	return Result;
}

void ULevelToolset::AddActorsToDataLayer(const TArray<AActor*>& Actors, const FString& AssetPath)
{
	UDataLayerInstance* Instance = ResolveOrCreateInstance(AssetPath);
	if (!Instance)
	{
		return;
	}
	Dls()->AddActorsToDataLayers(Actors, {Instance});
}

void ULevelToolset::RemoveActorsFromDataLayer(const TArray<AActor*>& Actors, const FString& AssetPath)
{
	UDataLayerInstance* Instance = RequireDataLayerInstance(AssetPath);
	if (!Instance)
	{
		return;
	}
	Dls()->RemoveActorsFromDataLayers(Actors, {Instance});
}

UDataLayerEditorSubsystem* ULevelToolset::Dls()
{
	return UDataLayerEditorSubsystem::Get();
}

UEditorActorSubsystem* ULevelToolset::Eas()
{
	return GEditor ? GEditor->GetEditorSubsystem<UEditorActorSubsystem>() : nullptr;
}

UUnrealEditorSubsystem* ULevelToolset::Ues()
{
	return GEditor ? GEditor->GetEditorSubsystem<UUnrealEditorSubsystem>() : nullptr;
}

ULevelEditorSubsystem* ULevelToolset::Les()
{
	return GEditor ? GEditor->GetEditorSubsystem<ULevelEditorSubsystem>() : nullptr;
}

bool ULevelToolset::IsPie()
{
	UUnrealEditorSubsystem* Subsystem = Ues();
	return Subsystem && Subsystem->GetGameWorld() != nullptr;
}

UWorld* ULevelToolset::GetActiveWorld()
{
	UUnrealEditorSubsystem* Subsystem = Ues();
	if (!Subsystem)
	{
		return nullptr;
	}
	UWorld* GameWorld = Subsystem->GetGameWorld();
	return GameWorld ? GameWorld : Subsystem->GetEditorWorld();
}

UObject* ULevelToolset::LoadAssetAtPath(const FString& AssetPath)
{
	return LoadAssetAtPathImpl(AssetPath);
}

UDataLayerAsset* ULevelToolset::ResolveDataLayerAsset(const FString& AssetPath)
{
	UDataLayerAsset* Asset = Cast<UDataLayerAsset>(LoadAssetAtPath(AssetPath));
	if (!Asset)
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("No data layer asset found at %s."), *AssetPath));
		return nullptr;
	}
	return Asset;
}

UDataLayerInstance* ULevelToolset::RequireDataLayerInstance(const FString& AssetPath)
{
	UDataLayerAsset* Asset = ResolveDataLayerAsset(AssetPath);
	if (!Asset)
	{
		return nullptr;
	}
	UDataLayerInstance* Instance = Dls()->GetDataLayerInstance(Asset);
	if (!Instance)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT(
			"Data layer %s has no instance in the current world. Assign it to an actor with "
			"AddActorsToDataLayer to create one."), *AssetPath));
		return nullptr;
	}
	return Instance;
}

UDataLayerInstance* ULevelToolset::ResolveOrCreateInstance(const FString& AssetPath)
{
	UDataLayerAsset* Asset = ResolveDataLayerAsset(AssetPath);
	if (!Asset)
	{
		return nullptr;
	}
	UDataLayerEditorSubsystem* Subsystem = Dls();
	UDataLayerInstance* Instance = Subsystem->GetDataLayerInstance(Asset);
	if (!Instance)
	{
		FDataLayerCreationParameters Params;
		Params.DataLayerAsset = Asset;
		Instance = Subsystem->CreateDataLayerInstance(Params);
		// A null asset on the parameters silently yields a private (asset-less) instance, so
		// confirm the asset bound rather than trusting the call.
		if (!Instance || Instance->GetAsset() != Asset)
		{
			UKismetSystemLibrary::RaiseScriptError(
				FString::Printf(TEXT("Failed to create a data layer instance for %s."), *AssetPath));
			return nullptr;
		}
	}
	return Instance;
}

TSet<FString> ULevelToolset::ActorDataLayerPaths(AActor* Actor)
{
	TSet<FString> Paths;
	for (const UDataLayerAsset* Asset : Actor->GetDataLayerAssets(false))
	{
		if (Asset)
		{
			Paths.Add(Asset->GetPathName());
		}
	}
	return Paths;
}

bool ULevelToolset::IsExternalActor(AActor* Actor)
{
	return Actor->GetPackage() != Actor->GetOuter()->GetOutermost();
}

bool ULevelToolset::RequireNoExistingSingleton(UClass* ActorClass)
{
	if (!ActorClass)
	{
		return true;
	}
	UClass* Base = nullptr;
	for (UClass* Singleton : SingletonActorClasses())
	{
		if (ActorClass->IsChildOf(Singleton))
		{
			Base = Singleton;
			break;
		}
	}
	if (!Base)
	{
		return true;
	}
	FActorSearchFilter Filter;
	Filter.ActorType = Base;
	const TArray<FActorDesc> Existing = FindActors(Filter);
	if (!Existing.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT(
			"%s is a singleton-by-convention actor and the level already has one ('%s'). A second instance "
			"triggers \"MapCheck: Multiple %s actors active\" warnings and visual artifacts. Get the existing "
			"actor with FindActors(ActorType=...) and configure it, or pass bAllowSingletonDuplicate=true to "
			"force another instance."),
			*Base->GetName(), *Existing[0].Label.ToString(), *Base->GetName()));
		return false;
	}
	return true;
}

AActor* ULevelToolset::AddActor(
	const FString& Name, UClass* ActorClass, UObject* SourceObject, const FTransform& Transform,
	AActor* Parent, bool bAllowSingletonDuplicate)
{
	if (IsPie())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Cannot create actors while PIE is active."));
		return nullptr;
	}

	// Guard against duplicating a singleton-by-convention actor, whether it is spawned from a
	// class or from an asset (e.g. a Blueprint) that derives from one. A non-actor asset resolves
	// to a class that matches no singleton, so the guard no-ops for it.
	if (!bAllowSingletonDuplicate)
	{
		UClass* CheckClass = ActorClass;
		if (!CheckClass && SourceObject)
		{
			// SourceObject can itself be a UClass (e.g. loaded from a native class path like
			// "/Script/Engine.DirectionalLight"), in which case it IS the class to check, not
			// SourceObject->GetClass() (which would return UClass's own metaclass).
			if (UClass* SourceClass = Cast<UClass>(SourceObject))
			{
				CheckClass = SourceClass;
			}
			else if (UBlueprint* Blueprint = Cast<UBlueprint>(SourceObject))
			{
				CheckClass = Blueprint->GeneratedClass.Get();
			}
			else
			{
				CheckClass = SourceObject->GetClass();
			}
		}
		if (!RequireNoExistingSingleton(CheckClass))
		{
			return nullptr;
		}
	}

	// Spawn functions take a world-space position. When a parent is provided, Transform is
	// relative, so convert its translation to world space.
	const FVector ActorPosition = Parent
		? Parent->GetActorTransform().TransformPosition(Transform.GetTranslation())
		: Transform.GetTranslation();

	AActor* NewActor = ActorClass
		? Eas()->SpawnActorFromClass(ActorClass, ActorPosition)
		: Eas()->SpawnActorFromObject(SourceObject, ActorPosition);
	if (!NewActor)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Cannot create Actor from %s."),
			ActorClass ? *ActorClass->GetPathName() : (SourceObject ? *SourceObject->GetPathName() : TEXT("null"))));
		return nullptr;
	}

	// When a parent is provided, attach first then set the transform as relative so Transform is
	// interpreted in the parent's local space. Without a parent, set world space.
	if (Parent)
	{
		NewActor->AttachToActor(Parent, FAttachmentTransformRules::KeepWorldTransform);
		UE::EditorToolset::SetActorTransform(NewActor, Transform, false);
	}
	else
	{
		UE::EditorToolset::SetActorTransform(NewActor, Transform, true);
	}

	// Sets the human-facing name.
	NewActor->SetActorLabel(Name);

	return NewActor;
}

TOptional<FVector> ULevelToolset::TraceWorldInternal(
	UWorld* World, const FVector& Start, const FVector& End, const TArray<AActor*>& ActorsToIgnore)
{
	FHitResult Hit;
	const bool bHit = UKismetSystemLibrary::LineTraceSingle(
		World, Start, End, UCollisionProfile::Get()->ConvertToTraceType(ECC_Visibility),
		true, ActorsToIgnore, EDrawDebugTrace::None, Hit, true);
	return bHit ? TOptional<FVector>(Hit.Location) : TOptional<FVector>();
}

bool ULevelToolset::RequireFolder(const FString& FolderPath)
{
	if (!GetFolders().Contains(FolderPath))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Folder does not exist: %s"), *FolderPath));
		return false;
	}
	return true;
}

FString ULevelToolset::GetActorFolder(AActor* Actor)
{
	const FName Folder = Actor->GetFolderPath();
	return Folder.IsNone() ? FString() : Folder.ToString();
}

bool ULevelToolset::IsInterfaceClass(UClass* ActorType)
{
	return ActorType && ActorType->IsChildOf(UInterface::StaticClass());
}

FActorDesc ULevelToolset::ActorToDesc(AActor* Actor)
{
	FVector Origin, Extent;
	Actor->GetActorBounds(false, Origin, Extent);
	FActorDesc Desc;
	Desc.Guid = Actor->GetActorGuid();
	Desc.NativeClass = Actor->GetClass();
	Desc.Class = FSoftObjectPath(Actor->GetClass()->GetPathName());
	Desc.Name = FName(*Actor->GetName());
	Desc.Label = FName(*Actor->GetActorLabel());
	Desc.Bounds = FBox(Origin - Extent, Origin + Extent);
	Desc.ActorPath = FName(*Actor->GetPathName());
	return Desc;
}

TArray<FActorDesc> ULevelToolset::QueryLoadedActors(
	AActor* Root, const FString& Name, UClass* ActorType, const FString& Tag,
	const FBox& Bounds, const TArray<TEnumAsByte<EObjectTypeQuery>>& CollisionChannels,
	const FString& DataLayer)
{
	// An interface class (e.g. LevelInstanceInterface) is not in any actor's parent chain, so
	// IsChildOf / GetAllActorsOfClass never match it. Route interface types through the
	// implements-interface checks instead.
	const bool bIsInterface = IsInterfaceClass(ActorType);

	auto MatchesClass = [ActorType, bIsInterface](AActor* Actor)
	{
		if (!ActorType)
		{
			return true;
		}
		if (bIsInterface)
		{
			return UKismetSystemLibrary::DoesClassImplementInterface(Actor->GetClass(), ActorType);
		}
		return UKismetMathLibrary::ClassIsChildOf(Actor->GetClass(), ActorType);
	};

	TOptional<TArray<AActor*>> Candidates;
	if (Root)
	{
		TArray<AActor*> Attached;
		Root->GetAttachedActors(Attached);
		Attached.Add(Root);
		Candidates = MoveTemp(Attached);
	}

	const bool bHasBounds = Bounds.IsValid != 0;
	TArray<AActor*> Actors;
	if (bHasBounds && !CollisionChannels.IsEmpty())
	{
		const FVector Center = (Bounds.Min + Bounds.Max) * 0.5;
		const FVector Extent = (Bounds.Max - Bounds.Min) * 0.5;
		// BoxOverlapActors filters by an IsA class test, which can't express an interface. For an
		// interface, overlap on all actors and post-filter with MatchesClass; otherwise the
		// overlap query already applied the class filter.
		UClass* ClassFilter = bIsInterface ? AActor::StaticClass() : (ActorType ? ActorType : AActor::StaticClass());
		TArray<AActor*> Overlapped;
		UKismetSystemLibrary::BoxOverlapActors(
			GetActiveWorld(), Center, Extent, CollisionChannels, ClassFilter, {}, Overlapped);
		const TSet<AActor*> OverlapSet(Overlapped);
		if (Candidates.IsSet())
		{
			for (AActor* Actor : *Candidates)
			{
				if (Actor && MatchesClass(Actor) && OverlapSet.Contains(Actor))
				{
					Actors.Add(Actor);
				}
			}
		}
		else if (bIsInterface)
		{
			for (AActor* Actor : Overlapped)
			{
				if (MatchesClass(Actor))
				{
					Actors.Add(Actor);
				}
			}
		}
		else
		{
			Actors = MoveTemp(Overlapped);
		}
	}
	else if (Candidates.IsSet())
	{
		for (AActor* Actor : *Candidates)
		{
			if (Actor && MatchesClass(Actor))
			{
				Actors.Add(Actor);
			}
		}
	}
	else if (bIsInterface)
	{
		UGameplayStatics::GetAllActorsWithInterface(GetActiveWorld(), ActorType, Actors);
	}
	else
	{
		UGameplayStatics::GetAllActorsOfClass(GetActiveWorld(), ActorType ? ActorType : AActor::StaticClass(), Actors);
	}

	// The physics overlap already enforced bounds; otherwise test each actor's box.
	const bool bCheckBounds = bHasBounds && CollisionChannels.IsEmpty();
	const FName TagName = Tag.IsEmpty() ? NAME_None : FName(*Tag);
	TArray<FActorDesc> Result;
	for (AActor* Actor : Actors)
	{
		if (!Actor)
		{
			continue;
		}
		if (!Name.IsEmpty() && !Actor->GetActorLabel().Contains(Name, ESearchCase::IgnoreCase))
		{
			continue;
		}
		if (!Tag.IsEmpty() && !Actor->ActorHasTag(TagName))
		{
			continue;
		}
		if (!DataLayer.IsEmpty() && !ActorDataLayerPaths(Actor).Contains(DataLayer))
		{
			continue;
		}
		const FActorDesc Desc = ActorToDesc(Actor);
		if (bCheckBounds && !Desc.Bounds.Intersect(Bounds))
		{
			continue;
		}
		Result.Add(Desc);
	}
	return Result;
}

TArray<FActorDesc> ULevelToolset::QueryUnloadedActors(
	const FString& Name, UClass* ActorType, const FBox& Bounds, const FString& DataLayer)
{
	TArray<FActorDesc> Descs;
	if (!GetWorldPartitionActorDescs(Descs) || Descs.IsEmpty())
	{
		return {};
	}

	const bool bIsInterface = IsInterfaceClass(ActorType);
	TSet<FTopLevelAssetPath> SubclassPaths;
	if (ActorType && !bIsInterface)
	{
		const FTopLevelAssetPath ClassPath = ActorType->GetClassPathName();
		SubclassPaths.Add(ClassPath);
		TSet<FTopLevelAssetPath> Derived;
		IAssetRegistry::GetChecked().GetDerivedClassNames({ClassPath}, {}, Derived);
		SubclassPaths.Append(Derived);
	}

	const bool bHasBounds = Bounds.IsValid != 0;
	TArray<FActorDesc> Result;
	for (const FActorDesc& Desc : Descs)
	{
		if (!Name.IsEmpty() && !Desc.Label.ToString().Contains(Name, ESearchCase::IgnoreCase))
		{
			continue;
		}
		// Skip currently-loaded actors; the loaded query already returns them. FindObject
		// resolves the path without loading.
		if (FindObject<AActor>(nullptr, *Desc.ActorPath.ToString()))
		{
			continue;
		}
		if (bHasBounds && !Desc.Bounds.Intersect(Bounds))
		{
			continue;
		}
		if (bIsInterface)
		{
			if (!Desc.NativeClass || !UKismetSystemLibrary::DoesClassImplementInterface(Desc.NativeClass, ActorType))
			{
				continue;
			}
		}
		else if (ActorType && !SubclassPaths.Contains(Desc.Class.GetAssetPath()))
		{
			continue;
		}
		if (!DataLayer.IsEmpty())
		{
			bool bFound = false;
			for (const FSoftObjectPath& Path : Desc.DataLayerAssets)
			{
				if (Path.ToString() == DataLayer)
				{
					bFound = true;
					break;
				}
			}
			if (!bFound)
			{
				continue;
			}
		}
		Result.Add(Desc);
	}
	return Result;
}

bool ULevelToolset::SnapToGround(AActor* Actor)
{
	FVector Origin, Extent;
	Actor->GetActorBounds(false, Origin, Extent);
	// Trace from just above the actor straight down; see the Snap* constants.
	const float StartOffset = FMath::Max(Extent.Z * SnapStartOffsetFraction, SnapMinStartOffset);
	const float TraceLength = FMath::Max(Extent.Z * SnapTraceLengthFactor, SnapMinTraceLength);
	const float Top = Origin.Z + Extent.Z;
	const FVector TraceStart(Origin.X, Origin.Y, Top + StartOffset);
	const FVector TraceEnd(Origin.X, Origin.Y, TraceStart.Z - TraceLength);
	const TOptional<FVector> HitLocation = TraceWorldInternal(GetActiveWorld(), TraceStart, TraceEnd, {Actor});
	if (!HitLocation.IsSet())
	{
		return false;
	}
	if (USceneComponent* Root = Actor->GetRootComponent())
	{
		Root->Modify();
	}
	const FVector Position = Actor->GetActorLocation();
	const FVector BoundsOffset = Position - Origin;
	// Land the box bottom on the hit: lift the origin extent.Z above it, then re-apply the
	// pivot's offset from the bounds center.
	const FVector VerticalExtent(0, 0, Extent.Z);
	Actor->SetActorLocation(*HitLocation + VerticalExtent + BoundsOffset, false, nullptr, ETeleportType::TeleportPhysics);
	return true;
}

AActor* ULevelToolset::LoadSceneActor(const FString& Path)
{
	UObject* Asset = LoadAssetAtPath(Path);
	if (!Asset)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Could not load scene asset: %s"), *Path));
		return nullptr;
	}
	if (Asset->IsA<UWorld>())
	{
		UKismetSystemLibrary::RaiseScriptError(
			FString::Printf(TEXT("Level (World) diff is not yet supported: %s"), *Path));
		return nullptr;
	}
	AActor* Actor = Cast<AActor>(Asset);
	if (!Actor)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("Expected a single-actor scene package, got %s: %s"), *Asset->GetClass()->GetName(), *Path));
		return nullptr;
	}
	return Actor;
}
