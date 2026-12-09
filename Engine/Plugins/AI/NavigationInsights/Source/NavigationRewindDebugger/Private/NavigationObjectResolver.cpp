// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationObjectResolver.h"

#include "ActorFolderTreeItem.h"
#include "ActorTreeItem.h"
#include "Camera/CameraActor.h"
#include "Components/ActorComponent.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "EditorViewportClient.h"
#include "Elements/Framework/EngineElementsLibrary.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/NetDriver.h"
#include "Engine/PackageMapClient.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "ILevelEditor.h"
#include "IRewindDebugger.h"
#include "IRewindDebuggerModule.h"
#include "ISceneOutliner.h"
#include "ISceneOutlinerMode.h"
#include "ISceneOutlinerTreeItem.h"
#include "LevelEditor.h"
#include "LevelEditorSubsystem.h"
#include "LevelEditorViewport.h"
#include "Misc/CoreDelegates.h"
#include "Modules/ModuleManager.h"
#include "NavigationRewindLog.h"
#include "SLevelViewport.h"
#include "SceneOutlinerHelpers.h"
#include "ToolMenu.h"
#include "ToolMenus.h"
#include "Framework/MultiBox/MultiBox.h"
#include "UObject/Class.h"
#include "UObject/EnumProperty.h"
#include "UObject/ObjectKey.h"
#include "UObject/UObjectGlobals.h"
#include "WorldPartition/ActorDescContainerInstance.h"
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/WorldPartitionActorDescInstance.h"
#include "WorldPartition/WorldPartitionActorContainerID.h"
#include "VerseVM/VVMNames.h"
#include "ViewportCameraTransform.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Views/STreeView.h"
#include "WorldTreeItem.h"

#if UE_WITH_IRIS
#include "Iris/ReplicationSystem/ObjectReplicationBridge.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#endif

#define LOCTEXT_NAMESPACE "NavigationObjectResolver"

UWorld* FNavigationObjectResolver::GetOutlinerWorld(ISceneOutliner& Outliner)
{
	if (!GEditor)
	{
		return nullptr;
	}
	for (const FWorldContext& Context : GEditor->GetWorldContexts())
	{
		UWorld* const World = Context.World();
		if (World && Outliner.GetTreeItem(FObjectKey(World), true))
		{
			return World;
		}
	}

	// Data-backed Outliner modes do not use the actor hierarchy's tree-item types or object keys.
	const ISceneOutlinerMode* const Mode = Outliner.GetMode();
	UObject* const RootObject = Mode ? Mode->GetRootObject().ResolveObjectPtr() : nullptr;
	UWorld* const ModeWorld = RootObject ? RootObject->GetWorld() : nullptr;
	if (ModeWorld && !Outliner.GetTree().GetRootItems().IsEmpty()
		&& GEditor->GetWorldContextFromWorld(ModeWorld))
	{
		return ModeWorld;
	}

	// FActorHierarchy::CreateItems keeps the chosen world's actor/folder roots when a filter omits its world item.
	constexpr int32 MaxItems = 4096;
	TArray<FSceneOutlinerTreeItemPtr> Pending;
	for (const FSceneOutlinerTreeItemPtr& Root : Outliner.GetTree().GetRootItems())
	{
		if (Pending.Num() == MaxItems)
		{
			break;
		}
		Pending.Add(Root);
	}
	for (int32 Index = 0; Index < Pending.Num(); ++Index)
	{
		const FSceneOutlinerTreeItemPtr Item = Pending[Index];
		if (!Item)
		{
			continue;
		}
		UWorld* World = nullptr;
		if (const FWorldTreeItem* const WorldItem = Item->CastTo<FWorldTreeItem>())
		{
			World = WorldItem->World.Get();
		}
		else if (const FActorFolderTreeItem* const FolderItem = Item->CastTo<FActorFolderTreeItem>())
		{
			World = FolderItem->World.Get();
		}
		else if (const FActorTreeItem* const ActorItem = Item->CastTo<FActorTreeItem>())
		{
			const AActor* const Actor = ActorItem->Actor.Get();
			World = Actor ? Actor->GetWorld() : nullptr;
		}
		if (World && GEditor->GetWorldContextFromWorld(World))
		{
			return World;
		}
		for (const TWeakPtr<ISceneOutlinerTreeItem>& Child : Item->GetChildren())
		{
			if (Pending.Num() == MaxItems)
			{
				break;
			}
			Pending.Add(Child.Pin());
		}
	}
	return nullptr;
}

namespace UE::Navigation::Rewind
{
	static UWorld* GetSelectionWorld()
	{
		if (!GEditor)
		{
			return nullptr;
		}

		FLevelEditorModule* const Module = FModuleManager::GetModulePtr<FLevelEditorModule>("LevelEditor");
		const TSharedPtr<ILevelEditor> LevelEditor = Module ? Module->GetFirstLevelEditor() : nullptr;
		const TSharedPtr<ISceneOutliner> Outliner = LevelEditor ? LevelEditor->GetMostRecentlyUsedSceneOutliner() : nullptr;
		if (Outliner)
		{
			return FNavigationObjectResolver::GetOutlinerWorld(*Outliner);
		}

		TWeakObjectPtr<UWorld> World;
		SceneOutliner::FSceneOutlinerHelpers::ChooseRepresentingWorld(World);
		return World.Get();
	}

	/** The editor runs one play session at a time, and the server assigns every replication ID its play worlds share. */
	static bool AreNetworkedPIEWorlds(UWorld* SourceWorld, UWorld* TargetWorld, UNetDriver* SourceDriver, UNetDriver* TargetDriver)
	{
		return GEditor && SourceWorld && TargetWorld && SourceWorld != TargetWorld && SourceWorld->WorldType == EWorldType::PIE
			&& TargetWorld->WorldType == EWorldType::PIE && GEditor->GetWorldContextFromWorld(SourceWorld)
			&& GEditor->GetWorldContextFromWorld(TargetWorld) && SourceDriver && TargetDriver;
	}

	static FString GetLogName(const UObject* Object)
	{
		return Object ? Object->GetPathName() : FString(TEXT("none"));
	}

	/** True once per path and world, and only while Verbose is on, so a per-frame caller logs a change and not every call. */
	static bool ShouldLogResolution(const FString& Path, const UWorld* World)
	{
		if (!UE_LOG_ACTIVE(LogNavigationRewind, Verbose))
		{
			return false;
		}

		static TSet<FString> Logged;
		constexpr int32 LoggedLimit = 512;
		if (Logged.Num() >= LoggedLimit)
		{
			Logged.Reset();
		}

		bool bAlreadyLogged = false;
		Logged.Add(FString::Printf(TEXT("%s|%p"), *Path, World), &bAlreadyLogged);
		return !bAlreadyLogged;
	}

	static UObject* FindReplicatedCopy(UObject* Source, UWorld* TargetWorld, bool bLog = false)
	{
		UWorld* const SourceWorld = Source ? Source->GetWorld() : nullptr;
		UNetDriver* const SourceDriver = SourceWorld ? SourceWorld->GetNetDriver() : nullptr;
		UNetDriver* const TargetDriver = TargetWorld ? TargetWorld->GetNetDriver() : nullptr;
		const bool bNetworked = AreNetworkedPIEWorlds(SourceWorld, TargetWorld, SourceDriver, TargetDriver);
		const bool bSameReplication = bNetworked && SourceDriver && TargetDriver
			&& SourceDriver->IsUsingIrisReplication() == TargetDriver->IsUsingIrisReplication();
		if (bLog)
		{
			UE_LOGF(LogNavigationRewind, Verbose,
				"NavigationResolve replicated_copy source=%ls source_world=%ls target_world=%ls source_world_type=%d target_world_type=%d "
				"source_driver=%ls target_driver=%ls networked_pie=%d same_replication=%d iris_source=%d iris_target=%d",
				*GetLogName(Source), *GetLogName(SourceWorld), *GetLogName(TargetWorld),
				SourceWorld ? static_cast<int32>(SourceWorld->WorldType) : -1, TargetWorld ? static_cast<int32>(TargetWorld->WorldType) : -1,
				SourceDriver ? *SourceDriver->NetDriverName.ToString() : TEXT("none"),
				TargetDriver ? *TargetDriver->NetDriverName.ToString() : TEXT("none"), bNetworked, bSameReplication,
				SourceDriver && SourceDriver->IsUsingIrisReplication(), TargetDriver && TargetDriver->IsUsingIrisReplication());
		}
		if (!bSameReplication || !SourceDriver || !TargetDriver)
		{
			return nullptr;
		}

		UObject* Copy = nullptr;
#if UE_WITH_IRIS
		if (SourceDriver->IsUsingIrisReplication())
		{
			const UReplicationSystem* const SourceSystem = SourceDriver->GetReplicationSystem();
			const UReplicationSystem* const TargetSystem = TargetDriver->GetReplicationSystem();
			const UObjectReplicationBridge* const SourceBridge = SourceSystem ? Cast<UObjectReplicationBridge>(SourceSystem->GetReplicationBridge()) : nullptr;
			const UObjectReplicationBridge* const TargetBridge = TargetSystem ? Cast<UObjectReplicationBridge>(TargetSystem->GetReplicationBridge()) : nullptr;
			UE::Net::FNetRefHandle Handle;
			if (SourceBridge && TargetBridge)
			{
				Handle = SourceBridge->GetReplicatedRefHandle(Source);
				Copy = Handle.IsValid() ? TargetBridge->GetReplicatedObject(Handle) : nullptr;
			}
			if (bLog)
			{
				UE_LOGF(LogNavigationRewind, Verbose,
					"NavigationResolve iris source_bridge=%d target_bridge=%d handle=%ls handle_valid=%d target_found=%ls",
					SourceBridge != nullptr, TargetBridge != nullptr, *Handle.ToString(), Handle.IsValid(), *GetLogName(Copy));
			}
		}
		else
#endif
		{
			const TSharedPtr<FNetGUIDCache> SourceCache = SourceDriver->GetNetGuidCache();
			const TSharedPtr<FNetGUIDCache> TargetCache = TargetDriver->GetNetGuidCache();
			FNetworkGUID Guid;
			if (SourceCache && TargetCache)
			{
				Guid = SourceCache->GetNetGUID(Source);
				Copy = Guid.IsValid() ? TargetCache->GetObjectFromNetGUID(Guid, true) : nullptr;
			}
			if (bLog)
			{
				UE_LOGF(LogNavigationRewind, Verbose, "NavigationResolve legacy source_cache=%d target_cache=%d guid=%ls guid_valid=%d target_found=%ls",
					SourceCache.IsValid(), TargetCache.IsValid(), *Guid.ToString(), Guid.IsValid(), *GetLogName(Copy));
			}
		}

		if (Copy && Copy->GetWorld() == TargetWorld)
		{
			return Copy;
		}

		if (!Source || !Source->IsNameStableForNetworking())
		{
			return nullptr;
		}

		AActor* const SourceOwner = Source->GetTypedOuter<AActor>();
		UObject* const OwnerCopy = SourceOwner ? FindReplicatedCopy(SourceOwner, TargetWorld, bLog) : nullptr;
		return OwnerCopy ? FindObject<UObject>(OwnerCopy, *Source->GetPathName(SourceOwner)) : nullptr;
	}

	static FString RemovePlayPrefix(FString Path)
	{
		const int32 SubobjectSeparator = Path.Find(TEXT(":"));
		const int32 WorldPathLength = SubobjectSeparator == INDEX_NONE ? Path.Len() : SubobjectSeparator;
		const FString WorldPath = Path.Left(WorldPathLength);
		int32 PackageSeparator = INDEX_NONE;
		WorldPath.FindLastChar(TEXT('/'), PackageSeparator);
		const int32 PackageStart = PackageSeparator + 1;
		FString PackageName;
		FString WorldName;
		if (WorldPath.Mid(PackageStart).Split(TEXT("."), &PackageName, &WorldName))
		{
			return Path.Left(PackageStart) + UWorld::RemovePIEPrefix(PackageName) + TEXT(".")
				+ UWorld::RemovePIEPrefix(WorldName) + Path.Mid(WorldPathLength);
		}
		return Path.Left(PackageStart) + UWorld::RemovePIEPrefix(WorldPath.Mid(PackageStart)) + Path.Mid(WorldPathLength);
	}

	static bool IsGeneratedCellPackage(const FString& RecordedPackage, const FString& EditorPackage)
	{
		return RecordedPackage.StartsWith(EditorPackage + TEXT("/_Generated_/"));
	}

	/** Finds "Package.World:Level.Actor[.Subobject...]" by the exact actor name when only one level of World has it. */
	static UObject* FindByActorName(const FString& Path, UWorld* World)
	{
		FString RecordedWorld;
		FString InnerPath;
		if (!RemovePlayPrefix(Path).Split(TEXT(":"), &RecordedWorld, &InnerPath))
		{
			return nullptr;
		}
		FString RecordedPackage;
		if (!RecordedWorld.Split(TEXT("."), &RecordedPackage, nullptr))
		{
			return nullptr;
		}

		TArray<FString> Names;
		InnerPath.ParseIntoArray(Names, TEXT("."));
		if (Names.Num() < 2)
		{
			return nullptr;
		}

		const FString SubobjectPath = FString::Join(TArrayView<const FString>(Names).RightChop(2), TEXT("."));
		AActor* Found = nullptr;
		for (ULevel* const Level : World->GetLevels())
		{
			if (!Level || Names[0] != Level->GetName())
			{
				continue;
			}
			const FString LevelPackage = RemovePlayPrefix(Level->GetOutermost()->GetName());
			if (RecordedPackage != LevelPackage)
			{
				continue;
			}
			AActor* const Actor = FindObject<AActor>(Level, *Names[1]);
			if (Actor)
			{
				if (Found)
				{
					return nullptr;
				}
				Found = Actor;
			}
		}

		if (!Found && World->PersistentLevel && Names[0] == World->PersistentLevel->GetName()
			&& IsGeneratedCellPackage(RecordedPackage, RemovePlayPrefix(World->PersistentLevel->GetOutermost()->GetName())))
		{
			if (UWorldPartition* const WorldPartition = World->GetWorldPartition())
			{
				bool bAmbiguous = false;
				bool bFoundDescriptor = false;
				WorldPartition->ForEachActorDescContainerInstanceBreakable(
					[&Found, &bAmbiguous, &bFoundDescriptor, &Names](UActorDescContainerInstance* Container)
					{
						const FActorContainerID& ContainerID = Container->GetContainerID();
						const FName RuntimeName(*Names[1]);
						FString ActorPlainName = RuntimeName.GetPlainNameString();
						if (!ContainerID.IsMainContainer())
						{
							const FString Suffix = TEXT("_") + ContainerID.ToShortString();
							if (!ActorPlainName.EndsWith(Suffix))
							{
								return true;
							}
							ActorPlainName.LeftChopInline(Suffix.Len());
						}
						const FWorldPartitionActorDescInstance* const Desc = Container->GetActorDescInstanceByName(
							FName(*ActorPlainName, RuntimeName.GetNumber()));
						if (Desc && bFoundDescriptor)
						{
							bAmbiguous = true;
							return false;
						}
						bFoundDescriptor |= Desc != nullptr;
						AActor* const Actor = Desc ? Cast<AActor>(Desc->GetActorSoftPath().ResolveObject()) : nullptr;
						if (IsValid(Actor))
						{
							if (Found && Found != Actor)
							{
								bAmbiguous = true;
								return false;
							}
							Found = Actor;
						}
						return true;
					}, true);
				if (bAmbiguous)
				{
					return nullptr;
				}
			}
		}
		return !Found || SubobjectPath.IsEmpty() ? Found : FindObject<UObject>(Found, *SubobjectPath);
	}

	/** The camera move of the last Focus, held by UpdatePendingFocus while the cursor stays at the time Focus left. */
	struct FPendingFocus
	{
		TOptional<FBox> Bounds;
		double ScrubTime = 0.;
		bool bMoved = false;
		TWeakObjectPtr<AActor> ReleasedReplayActor;
		TWeakPtr<SLevelViewport> Viewport;
		FViewportCameraTransform CameraTransform;
		float ViewFOV = 0.f;
		float AspectRatio = 0.f;
	};

	static FPendingFocus PendingFocus;
	static FDelegateHandle FocusFrameHandle;

	/** What the last Focus did to the camera. */
	struct FFocusResult
	{
		FBox Bounds = FBox(ForceInit);
		const TCHAR* Result = TEXT("none");
		bool bCurrentEditingClient = false;
		int32 ReleasedLocks = 0;
		FVector CameraLocation = FVector::ZeroVector;
	};

	static FFocusResult LastFocus;

	static void ApplyPendingFocus(FLevelEditorViewportClient& Client)
	{
		if (!Client.Viewport)
		{
			LastFocus.Result = TEXT("viewport_not_ready");
			return;
		}

		if (Client.GetCinematicActorLock().HasValidLockedElement())
		{
			if (PendingFocus.bMoved)
			{
				PendingFocus.Bounds.Reset();
			}

			LastFocus.Result = TEXT("cinematic_lock_active");
			return;
		}

		const TWeakObjectPtr<AActor> LockedActor = Client.GetActiveActorLock();
		const bool bReleasedLock = LockedActor.IsValid();
		if (bReleasedLock)
		{
			const AActor* const Actor = LockedActor.Get();
			const bool bRewindCamera = Actor && Actor->IsA<ACameraActor>() && Actor->HasAnyFlags(RF_Transient)
				&& Actor->GetActorLabel() == TEXT("RewindDebuggerCamera");
			if (PendingFocus.bMoved && !bRewindCamera)
			{
				PendingFocus.Bounds.Reset();
				LastFocus.Result = TEXT("actor_lock_changed");
				return;
			}
			PendingFocus.ReleasedReplayActor = LockedActor;
			Client.SetActorLock(nullptr);
			Client.UpdateViewForLockedActor();
			++LastFocus.ReleasedLocks;
		}

		if (!PendingFocus.bMoved)
		{
			Client.FocusViewportOnBox(PendingFocus.Bounds.GetValue(), true);
			PendingFocus.CameraTransform = Client.GetViewTransform();
			PendingFocus.ViewFOV = Client.ViewFOV;
			PendingFocus.AspectRatio = Client.AspectRatio;
			PendingFocus.bMoved = true;
			LastFocus.Result = TEXT("moved");
			LastFocus.bCurrentEditingClient = &Client == GCurrentLevelEditingViewportClient;
		}
		else if (bReleasedLock)
		{
			// The viewport can apply a newly sought replay lock before this end-frame callback.
			Client.GetViewTransform() = PendingFocus.CameraTransform;
			Client.ViewFOV = PendingFocus.ViewFOV;
			Client.AspectRatio = PendingFocus.AspectRatio;
			LastFocus.Result = TEXT("restored_after_replay");
		}

		LastFocus.CameraLocation = Client.GetViewLocation();
	}

	/** The viewport that Rewind Debugger's replay camera locks. */
	static FLevelEditorViewportClient* GetFocusClient(TSharedPtr<SLevelViewport>* OutViewport = nullptr)
	{
		FLevelEditorModule* const LevelEditor = FModuleManager::GetModulePtr<FLevelEditorModule>("LevelEditor");
		const TSharedPtr<SLevelViewport> Viewport = LevelEditor ? LevelEditor->GetFirstActiveLevelViewport() : nullptr;
		if (OutViewport)
		{
			*OutViewport = Viewport;
		}

		return Viewport ? &Viewport->GetLevelViewportClient() : nullptr;
	}

	static bool IsRewindCameraReplaying()
	{
		// URewindDebuggerSettings is not exported from its module, so its user setting is read through reflection.
		const UClass* const Class = FindObject<UClass>(nullptr, TEXT("/Script/RewindDebugger.RewindDebuggerSettings"));
		const UObject* const Settings = Class ? Class->GetDefaultObject(false) : nullptr;
		const FEnumProperty* const Mode = Class ? FindFProperty<FEnumProperty>(Class, TEXT("CameraMode")) : nullptr;
		if (!Settings || !Mode || !Mode->GetEnum())
		{
			return false;
		}

		const int64 Value = Mode->GetUnderlyingProperty()->GetSignedIntPropertyValue(Mode->ContainerPtrToValuePtr<void>(Settings));
		return Value == Mode->GetEnum()->GetValueByName(TEXT("ERewindDebuggerCameraMode::Replay"));
	}
}

UObject* FNavigationObjectResolver::Resolve(const FString& Path)
{
	if (Path.IsEmpty() || !GEditor)
	{
		return nullptr;
	}
	return Resolve(Path, UE::Navigation::Rewind::GetSelectionWorld());
}

UObject* FNavigationObjectResolver::Resolve(const FString& Path, UWorld* EditorWorld, bool bAllowEditorFallback)
{
	if (Path.IsEmpty() || !EditorWorld)
	{
		return nullptr;
	}
	UObject* const Exact = FindObject<UObject>(nullptr, *Path);
	const UWorld* const ExactWorld = Exact ? Exact->GetWorld() : nullptr;
	AActor* const ExactActor = Cast<AActor>(Exact);
	AActor* const Actor = ExactActor ? ExactActor : Exact ? Exact->GetTypedOuter<AActor>() : nullptr;
	const bool bLog = UE::Navigation::Rewind::ShouldLogResolution(Path, EditorWorld);
	if (bLog)
	{
		UE_LOGF(LogNavigationRewind, Verbose,
			"NavigationResolve path=%ls selection_world=%ls world_type=%d exact=%ls exact_world=%ls name_stable=%d",
			*Path, *UE::Navigation::Rewind::GetLogName(EditorWorld), static_cast<int32>(EditorWorld->WorldType),
			*UE::Navigation::Rewind::GetLogName(Exact), *UE::Navigation::Rewind::GetLogName(ExactWorld),
			Exact && Exact->IsNameStableForNetworking());
	}
	if (Exact && ExactWorld == EditorWorld)
	{
		return Exact;
	}

	if (!Exact && EditorWorld->WorldType == EWorldType::PIE)
	{
		return nullptr;
	}

	if (Exact && EditorWorld->WorldType == EWorldType::PIE)
	{
		if (UObject* const Copy = UE::Navigation::Rewind::FindReplicatedCopy(Exact, EditorWorld, bLog))
		{
			if (bLog)
			{
				UE_LOGF(LogNavigationRewind, Verbose, "NavigationResolve path=%ls result=replicated_copy copy=%ls", *Path,
					*UE::Navigation::Rewind::GetLogName(Copy));
			}
			return Copy;
		}
		// Objects loaded with the map keep their names in every play world; runtime objects can only match by replication ID.
		if (!Exact->IsNameStableForNetworking() || (Actor && !Actor->IsNameStableForNetworking()))
		{
			if (bLog)
			{
				UE_LOGF(LogNavigationRewind, Verbose, "NavigationResolve path=%ls result=none reason=runtime_object_without_replicated_copy",
					*Path);
			}
			return nullptr;
		}
	}

	if (!bAllowEditorFallback)
	{
		return nullptr;
	}

	if (Exact && Actor && GEditor && GEditor->ObjectsThatExistInEditorWorld.Get(Actor))
	{
		AActor* const Counterpart = EditorUtilities::GetEditorWorldCounterpartActor(Actor);
		const ULevel* const SourceLevel = Actor->GetLevel();
		const ULevel* const TargetLevel = Counterpart ? Counterpart->GetLevel() : nullptr;
		if (Counterpart && SourceLevel && TargetLevel && Counterpart->GetWorld() == EditorWorld
			&& UE::Navigation::Rewind::RemovePlayPrefix(SourceLevel->GetPathName()) == TargetLevel->GetPathName())
		{
			if (Actor == Exact)
			{
				return Counterpart;
			}
			return FindObject<UObject>(Counterpart, *Exact->GetPathName(Actor));
		}
	}
	if (Exact && ExactWorld && ExactWorld->WorldType == EWorldType::PIE
		&& !Exact->IsNameStableForNetworking() && !(Actor && Actor->HasAnyFlags(RF_WasLoaded)))
	{
		return nullptr;
	}

	// Prefer the full map, level and outer identity; play cells of a partitioned world only exist while playing, so the
	// exact actor name, with any PIE prefix kept, is the last resort.
	const FString EditorPath = UE::Navigation::Rewind::RemovePlayPrefix(Path);
	UObject* const Candidate = EditorPath == Path ? Exact : FindObject<UObject>(nullptr, *EditorPath);
	if (Candidate && Candidate->GetWorld() == EditorWorld)
	{
		return Candidate;
	}

	// A different PIE prefix can miss without a replicated copy; stripping it risks the wrong actor.
	return UE::Navigation::Rewind::FindByActorName(Path, EditorWorld);
}

FString FNavigationObjectResolver::GetDisplayName(const FString& Path, const FString& RecordedName)
{
	return GetDisplayName(Path, RecordedName, Resolve(Path));
}

FString FNavigationObjectResolver::GetDisplayName(
	const FString& Path, const FString& RecordedName, const UObject* Object)
{
	if (!Object)
	{
		FString Name = RecordedName;
		if (Name.IsEmpty())
		{
			int32 Separator = INDEX_NONE;
			Name = Path.FindLastChar(TEXT('.'), Separator) ? Path.Mid(Separator + 1) : Path;
		}
		return Name.IsEmpty() ? TEXT("Unknown source") : Name;
	}
	const AActor* const Actor = Cast<AActor>(Object);
	const AActor* const Owner = Actor ? Actor : Object->GetTypedOuter<AActor>();
	const FString Name = Owner ? Owner->GetActorLabel() : Verse::Names::UEPropToVerseName(Object->GetFName());
	return FString::Printf(TEXT("%s (%s)"), *Name, *Object->GetClass()->GetDisplayNameText().ToString());
}

bool FNavigationObjectResolver::Select(const FString& Path, bool bAllowEditorFallback)
{
	return Select(Resolve(Path, UE::Navigation::Rewind::GetSelectionWorld(), bAllowEditorFallback));
}

bool FNavigationObjectResolver::Select(UObject* Object)
{
	if (!Object || !GEditor)
	{
		return false;
	}
	AActor* const Actor = Cast<AActor>(Object);
	AActor* const Owner = Actor ? Actor : Object->GetTypedOuter<AActor>();
	if (Owner)
	{
		AActor* const SelectionParent = Owner->GetRootSelectionParent();
		AActor* const SelectionActor = SelectionParent ? SelectionParent : Owner;
		if (!GEditor->CanSelectActor(SelectionActor, true, true, false))
		{
			return false;
		}
		GEditor->SelectNone(false, true, false);
		GEditor->SelectActor(SelectionActor, true, true, true);
		return SelectionActor->IsSelected();
	}
	ULevelEditorSubsystem* const LevelEditor = GEditor->GetEditorSubsystem<ULevelEditorSubsystem>();
	UTypedElementSelectionSet* const Selection = LevelEditor ? LevelEditor->GetSelectionSet() : nullptr;
	const FTypedElementHandle Handle = UEngineElementsLibrary::AcquireEditorObjectElementHandle(Object);
	if (Selection && Handle)
	{
		return Selection->SetSelection(TArray<FTypedElementHandle>{Handle}, FTypedElementSelectionOptions());
	}
	return false;
}

bool FNavigationObjectResolver::CanSelect(const FString& Path)
{
	return Resolve(Path) != nullptr;
}

bool FNavigationObjectResolver::SelectRecordedWorld(uint64 RecordedWorldId)
{
	IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	if (!Debugger || !RecordedWorldId)
	{
		return false;
	}
	if (Debugger->ShouldDisplayWorld(RecordedWorldId))
	{
		return true;
	}
	const IRewindDebuggerModule& Rewind = FModuleManager::GetModuleChecked<IRewindDebuggerModule>("RewindDebugger");
	UToolMenus* const Menus = UToolMenus::Get();
	UToolMenu* const PreviewMenu = Menus->GenerateMenu(Rewind.GetPreviewMenuName(), FToolMenuContext());
	UToolMenu* const OtherWorlds = PreviewMenu ? Menus->GenerateSubMenu(PreviewMenu, FName("Other Worlds")) : nullptr;
	if (!PreviewMenu)
	{
		return false;
	}

	TArray<TSharedRef<SWidget>> Pending = {Menus->GenerateWidget(PreviewMenu)};
	if (OtherWorlds)
	{
		Pending.Add(Menus->GenerateWidget(OtherWorlds));
	}
	while (!Pending.IsEmpty())
	{
		const TSharedRef<SWidget> Widget = Pending.Pop();
		if (Widget->GetTypeAsString() == TEXT("SMultiBoxWidget"))
		{
			const TSharedRef<const FMultiBox> MultiBox = StaticCastSharedRef<SMultiBoxWidget>(Widget)->GetMultiBox();
			for (const TSharedRef<const FMultiBlock>& Block : MultiBox->GetBlocks())
			{
				if (Block->GetExtensionHook().GetNumber() == static_cast<uint32>(RecordedWorldId))
				{
					if (Block->GetDirectActions().Execute() && Debugger->ShouldDisplayWorld(RecordedWorldId))
					{
						return true;
					}
				}
			}
		}
		FChildren* const Children = Widget->GetChildren();
		for (int32 Index = 0; Index < Children->Num(); ++Index)
		{
			Pending.Add(Children->GetChildAt(Index));
		}
	}
	return false;
}

void FNavigationObjectResolver::Focus(TOptional<double> Time, const FBox& Bounds, uint64 RecordedWorldId)
{
	IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	const bool bCanFrameRecordedWorld = !RecordedWorldId || SelectRecordedWorld(RecordedWorldId);
	if (Time.IsSet() && Debugger)
	{
		Debugger->SetScrubTime(Time.GetValue());
		Debugger->CenterViewOnTime(Time.GetValue());
	}
	if (bCanFrameRecordedWorld && Bounds.IsValid && (CanFocusCamera() || Time.IsSet()))
	{
		UE::Navigation::Rewind::FPendingFocus& Pending = UE::Navigation::Rewind::PendingFocus;
		Pending.Bounds = Bounds;
		Pending.ScrubTime = Debugger ? Debugger->GetScrubTime() : 0.;
		Pending.bMoved = false;
		UE::Navigation::Rewind::LastFocus = UE::Navigation::Rewind::FFocusResult();
		UE::Navigation::Rewind::LastFocus.Bounds = Bounds;
		UE::Navigation::Rewind::LastFocus.Result = TEXT("pending");
		if (!UE::Navigation::Rewind::FocusFrameHandle.IsValid())
		{
			// End-frame ordering lets this hold override the replay camera's core ticker lock.
			UE::Navigation::Rewind::FocusFrameHandle = FCoreDelegates::OnEndFrame.AddStatic(&UpdatePendingFocus);
		}
	}
	else
	{
		CancelPendingFocus();
	}
}

bool FNavigationObjectResolver::CanFocusCamera()
{
	if (!GEditor)
	{
		return false;
	}

	const UWorld* const PlayWorld = GEditor->PlayWorld.Get();
	FLevelEditorModule* const LevelEditor = FModuleManager::GetModulePtr<FLevelEditorModule>("LevelEditor");
	const TSharedPtr<SLevelViewport> Viewport = LevelEditor ? LevelEditor->GetFirstActiveLevelViewport() : nullptr;
	return !PlayWorld || GEditor->bIsSimulatingInEditor || PlayWorld->IsPaused()
		|| (Viewport && !Viewport->IsPlayInEditorViewportActive());
}

void FNavigationObjectResolver::UpdatePendingFocus()
{
	using namespace UE::Navigation::Rewind;
	if (!PendingFocus.Bounds.IsSet())
	{
		CancelPendingFocus();
		return;
	}
	const IRewindDebugger* const Debugger = IRewindDebugger::Instance();
	if (!Debugger || !FMath::IsNearlyEqual(Debugger->GetScrubTime(), PendingFocus.ScrubTime, 1.e-6))
	{
		LastFocus.Result = PendingFocus.bMoved ? LastFocus.Result : TEXT("cursor_moved_first");
		CancelPendingFocus();
		return;
	}

	if (!CanFocusCamera())
	{
		LastFocus.Result = TEXT("waiting_for_play_viewport");
		return;
	}

	TSharedPtr<SLevelViewport> Viewport;
	FLevelEditorViewportClient* const Client = GetFocusClient(&Viewport);
	if (!Client)
	{
		LastFocus.Result = TEXT("waiting_for_level_viewport");
		return;
	}

	if (PendingFocus.bMoved && PendingFocus.Viewport.Pin() != Viewport)
	{
		LastFocus.Result = TEXT("viewport_changed");
		CancelPendingFocus();
		return;
	}

	PendingFocus.Viewport = Viewport;

	// Without recorded camera data at the cursor, the replay camera locks the viewport again on every Rewind Debugger
	// tick. This runs after that tick, and the viewport applies a lock only when it ticks, so releasing it keeps the view.
	const bool bReplayCamera = IsRewindCameraReplaying();
	ApplyPendingFocus(*Client);
	if (PendingFocus.bMoved && !bReplayCamera)
	{
		CancelPendingFocus();
	}
}

void FNavigationObjectResolver::CancelPendingFocus()
{
	using namespace UE::Navigation::Rewind;
	PendingFocus = FPendingFocus();
	FCoreDelegates::OnEndFrame.Remove(FocusFrameHandle);
	FocusFrameHandle.Reset();
}

bool FNavigationObjectResolver::HasPendingFocus()
{
	return UE::Navigation::Rewind::PendingFocus.Bounds.IsSet();
}

void FNavigationObjectResolver::CollectDiagnostics(TArray<FString>& OutLines)
{
	using namespace UE::Navigation::Rewind;
	const FBox& Bounds = LastFocus.Bounds;
	OutLines.Add(FString::Printf(
		TEXT("NavigationFocus result=%s pending=%d bounds=%.0f,%.0f,%.0f..%.0f,%.0f,%.0f client=first_active_level_viewport ")
		TEXT("current_editing_client=%d released_locks=%d camera=%.0f,%.0f,%.0f"),
		LastFocus.Result, PendingFocus.Bounds.IsSet(), Bounds.Min.X, Bounds.Min.Y, Bounds.Min.Z, Bounds.Max.X, Bounds.Max.Y,
		Bounds.Max.Z, LastFocus.bCurrentEditingClient, LastFocus.ReleasedLocks, LastFocus.CameraLocation.X,
		LastFocus.CameraLocation.Y, LastFocus.CameraLocation.Z));
}

TSharedRef<SWidget> FNavigationObjectResolver::MakeSourceActions(TOptional<double> Time, const FBox& Bounds, const FString& Path,
	bool bSpawnedAtRuntime, bool bShowSelect, bool bShowFocus)
{
	return MakeSourceActions([Target = FNavigationFocusTarget{Time, Bounds}]()
	{
		return Target;
	}, Path, bSpawnedAtRuntime, bShowSelect, bShowFocus);
}

TSharedRef<SWidget> FNavigationObjectResolver::MakeSourceActions(TFunction<FNavigationFocusTarget()> GetTarget, const FString& Path,
	bool bSpawnedAtRuntime, bool bShowSelect, bool bShowFocus)
{
	TSharedRef<SHorizontalBox> Actions = SNew(SHorizontalBox);
	if (bShowFocus)
	{
		Actions->AddSlot().AutoWidth().Padding(2.f, 0.f)
		[
			SNew(SButton).Text(LOCTEXT("Focus", "Focus")).ContentPadding(FMargin(4.f, 0.f))
			.IsEnabled_Lambda([GetTarget]()
			{
				const FNavigationFocusTarget Target = GetTarget();
				return Target.Time.IsSet() || (Target.Bounds.IsValid != 0 && CanFocusCamera());
			})
			.ToolTipText_Lambda([GetTarget]()
			{
				const FNavigationFocusTarget Target = GetTarget();
				if (!Target.Time.IsSet() && !Target.Bounds.IsValid)
				{
					return LOCTEXT("NoFocus", "Nothing recorded to focus on.");
				}
				if (!Target.Bounds.IsValid)
				{
					return LOCTEXT("FocusTimeTip", "Move the Rewind cursor to the recorded time.");
				}
				if (!Target.Time.IsSet())
				{
					return CanFocusCamera() ? LOCTEXT("FocusBoundsTip", "Move the camera to the recorded bounds.") :
						LOCTEXT("FocusBoundsPlayingTip", "While the game runs, the viewport shows the player's camera. Pause or eject to move the camera.");
				}
				if (!CanFocusCamera())
				{
					return LOCTEXT("FocusPlayingTip", "While the game runs, only the Rewind cursor moves. Pause or eject to move the camera too.");
				}
				return LOCTEXT("FocusTip", "Move the Rewind cursor to the recorded time and the camera to the recorded bounds.");
			})
			.OnClicked_Lambda([GetTarget]()
			{
				const FNavigationFocusTarget Target = GetTarget();
				Focus(Target.Time, Target.Bounds, Target.WorldId);
				return FReply::Handled();
			})
		];
	}
	if (bShowSelect)
	{
		// The shown world changes when play starts or ends, so whether the source resolves is checked again now and then.
		struct FSelectState
		{
			TWeakObjectPtr<UObject> Object;
			TWeakObjectPtr<UWorld> World;
			double NextCheck = 0.;
		};
		const TSharedRef<FSelectState> State = MakeShared<FSelectState>();
		const auto CanSelectNow = [State, Path, bSpawnedAtRuntime]()
		{
			constexpr double CheckSeconds = 1.;
			const double Now = FPlatformTime::Seconds();
			UWorld* const World = UE::Navigation::Rewind::GetSelectionWorld();
			if (Now >= State->NextCheck || State->World.Get() != World)
			{
				State->World = World;
				State->Object = Resolve(Path, World, !bSpawnedAtRuntime);
				State->NextCheck = Now + CheckSeconds;
			}
			UObject* const Object = State->Object.Get();
			return World && Object && Object->GetWorld() == World;
		};
		Actions->AddSlot().AutoWidth().Padding(2.f, 0.f)
		[
			SNew(SButton).Text(LOCTEXT("Select", "Select")).ContentPadding(FMargin(4.f, 0.f)).IsEnabled_Lambda(CanSelectNow)
			.ToolTipText_Lambda([CanSelectNow, bSpawnedAtRuntime]()
			{
				return CanSelectNow() ? LOCTEXT("SelectTip", "Select it in the Outliner.") : bSpawnedAtRuntime ?
					LOCTEXT("SelectSpawned", "No live replicated copy of this runtime source exists in the Outliner's world.") :
					LOCTEXT("SelectMissing", "No matching source or replicated copy exists in the Outliner's world.");
			})
			.OnClicked_Lambda([State]()
			{
				UWorld* const World = State->World.Get();
				UObject* const Object = State->Object.Get();
				if (World && Object && Object->GetWorld() == World && World == UE::Navigation::Rewind::GetSelectionWorld())
				{
					Select(Object);
				}

				return FReply::Handled();
			})
		];
	}
	return Actions;
}

#undef LOCTEXT_NAMESPACE

#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/NavigationObjectResolverFocusTests.inl"
#endif
