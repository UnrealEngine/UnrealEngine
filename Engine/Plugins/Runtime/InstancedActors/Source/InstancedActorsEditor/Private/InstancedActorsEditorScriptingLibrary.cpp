// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InstancedActorsEditorScriptingLibrary.h"
#include "ActorFactories/ActorFactory.h"
#include "ActorPartition/ActorPartitionSubsystem.h"
#include "AssetScriptingUtils.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Editor.h"
#include "Elements/Framework/EngineElementsLibrary.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Elements/SMInstance/SMInstanceElementData.h"
#include "Elements/SMInstance/SMInstanceManager.h"
#include "Engine/Level.h"
#include "Engine/LevelScriptActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/IConsoleManager.h"
#include "InstancedActorsData.h"
#include "InstancedActorsIteration.h"
#include "InstancedActorsManager.h"
#include "InstancedActorsSettings.h"
#include "InstancedActorsSettingsTypes.h"
#include "InstancedActorsSubsystem.h"
#include "InstancedActorsTypes.h"
#include "Kismet/KismetSystemLibrary.h"
#include "LevelUtils.h"
#include "Misc/ArchiveMD5.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/StringOutputDevice.h"
#include "ScopedTransaction.h"
#include "Selection.h"
#include "Templates/TypeHash.h"
#include "Templates/ValueOrError.h"
#include <initializer_list>
#include "UObject/Package.h"
#include "VisualLogger/VisualLogger.h"

namespace UE::InstancedActors::Private
{
	/** Index as the refusals name an array entry, without the culture's digit grouping: "Actors[1500]", not "Actors[1,500]". */
	FText IndexText(int32 Index)
	{
		return FText::AsNumber(Index, &FNumberFormattingOptions::DefaultNoGrouping());
	}

	/** World's Instanced Actors subsystem; null after raising a script error when World has none. */
	UInstancedActorsSubsystem* GetSubsystemOrRaise(UWorld& World)
	{
		UInstancedActorsSubsystem* Subsystem = World.GetSubsystem<UInstancedActorsSubsystem>();
		if (Subsystem == nullptr)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s has no Instanced Actors subsystem"), *World.GetPathName()));
		}
		return Subsystem;
	}

	/** The refusal for the editor's level lock, which the editor's own AddActor and the viewport honor; unset when the level is unlocked. */
	TOptional<FText> FindLevelLockRefusal(const ULevel& Level)
	{
		// IsLevelLocked takes a non-const pointer it only reads through
		if (FLevelUtils::IsLevelLocked(const_cast<ULevel*>(&Level)))
		{
			return FText::Format(NSLOCTEXT("InstancedActors", "CantEdit_LockedLevel", "{0} is locked"), FText::FromString(Level.GetPathName()));
		}
		return TOptional<FText>();
	}

	/**
	 * The refusal for a map asset a script may not write; unset when the package is transient, flagged transient or never saved (nothing
	 * to protect), or when AssetScriptingUtils::GetAssetAccess allows writing it.
	 */
	TOptional<FText> FindWorldAssetRefusal(const UWorld& World)
	{
		const UPackage* Package = World.GetPackage();
		if (Package == nullptr || Package == GetTransientPackage() || Package->HasAnyFlags(RF_Transient)
			|| !FPackageName::DoesPackageExist(Package->GetName()))
		{
			return TOptional<FText>();
		}
		switch (AssetScriptingUtils::GetAssetAccess(World, /*bRequireWritable*/true))
		{
		case AssetScriptingUtils::EAssetAccess::Allowed:
			return TOptional<FText>();
		case AssetScriptingUtils::EAssetAccess::ReadOnly:
			return FText::Format(NSLOCTEXT("InstancedActors", "WorldAssetReadOnly", "{0} is read-only in this project")
				, FText::FromString(Package->GetName()));
		default:
			return FText::Format(NSLOCTEXT("InstancedActors", "WorldAssetNotVisible", "{0} is not visible to this project")
				, FText::FromString(Package->GetName()));
		}
	}

	/** The first of several refusals, or unset when none is set. */
	TOptional<FText> FirstRefusal(std::initializer_list<TOptional<FText>> Refusals)
	{
		for (const TOptional<FText>& Refusal : Refusals)
		{
			if (Refusal.IsSet())
			{
				return Refusal;
			}
		}
		return TOptional<FText>();
	}

	/** The viewport's lock gate: CanEditSMInstance reads bLockInstanceLocation and nothing else, so the instance id does not matter. */
	bool IsInstanceLocationLocked(const AInstancedActorsManager& Manager)
	{
		return !static_cast<const ISMInstanceManager&>(Manager).CanEditSMInstance(FSMInstanceId());
	}

	FText DescribeLockedInstances(const AInstancedActorsManager& Manager)
	{
		return FText::Format(NSLOCTEXT("InstancedActors", "CantEdit_Locked"
			, "{0} locks instance locations; set lock_instance_location to False on the manager first"), FText::FromString(Manager.GetPathName()));
	}

	int32 GetConsoleVariableInt(const TCHAR* Name, int32 Default)
	{
		const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
		return Variable ? Variable->GetInt() : Default;
	}

	/** True while AddInstance can take another instance: room below the index limit, or a removed slot while IA.RecycleInvalidInstances is on. */
	bool CanAddInstance(const UInstancedActorsData& InstanceData)
	{
		return InstanceData.GetNumInstances() < FInstancedActorsInstanceIndex::INSTANCED_INDEX_MAX
			|| (InstanceData.GetNumFreeInstances() > 0 && GetConsoleVariableInt(TEXT("IA.RecycleInvalidInstances"), 0) != 0);
	}

	FText DescribeFullDataObject(const AInstancedActorsManager& Manager, const UInstancedActorsData& InstanceData)
	{
		const int32 NumFreeInstances = InstanceData.GetNumFreeInstances();
		if (NumFreeInstances > 0)
		{
			return FText::Format(NSLOCTEXT("InstancedActors", "CantAdd_FullWithRemovedSlots"
				, "{0} holds {1} instances of {2}, {3} of them removed slots; "
				"enable IA.RecycleInvalidInstances to reuse them or use a smaller IA grid")
				, FText::FromString(Manager.GetPathName()), FText::AsNumber(InstanceData.GetNumInstances())
				, FText::FromString(GetNameSafe(InstanceData.ActorClass)), FText::AsNumber(NumFreeInstances));
		}
		return FText::Format(NSLOCTEXT("InstancedActors", "CantAdd_Full", "{0} holds {1} instances of {2}; use a smaller IA grid")
			, FText::FromString(Manager.GetPathName()), FText::AsNumber(InstanceData.GetNumInstances())
			, FText::FromString(GetNameSafe(InstanceData.ActorClass)));
	}

	/**
	 * The inputs of an add's manager lookup within one world and editing context (content bundle, data layer context); the key of a
	 * FindManagerForAdd memo. A memo holds only while no manager is added to, spawned or loaded: an add spawns the manager a cached miss
	 * denies.
	 */
	struct FAddTargetCell
	{
		UActorPartitionSubsystem::FCellCoord CellCoord = UActorPartitionSubsystem::FCellCoord(0, 0, 0, nullptr);
		TSubclassOf<AInstancedActorsManager> ManagerClass;
		FGuid ManagerGuid;
		uint32 ManagerGridSize = 0;

		bool operator==(const FAddTargetCell& Other) const
		{
			return CellCoord == Other.CellCoord && ManagerClass == Other.ManagerClass && ManagerGuid == Other.ManagerGuid
				&& ManagerGridSize == Other.ManagerGridSize;
		}

		friend uint32 GetTypeHash(const FAddTargetCell& Cell)
		{
			return HashCombine(HashCombine(GetTypeHash(Cell.CellCoord), GetTypeHash(Cell.ManagerClass.Get())), GetTypeHash(Cell.ManagerGuid));
		}
	};

	using FAddTargetMemo = TMap<FAddTargetCell, AInstancedActorsManager*>;

	/**
	 * The lookup inputs for an add of ActorClass at Location in Level, the way UInstancedActorsSubsystem::InstanceActor derives them: the
	 * manager class's grid size, the location's cell, the grid guid hashed from the class settings' World Partition grid (unset outside
	 * World Partition). ManagerClass as given to InstanceActor; None means the subsystem's default, which CheckInstanceActor has found set.
	 */
	FAddTargetCell MakeAddTargetCell(UInstancedActorsSubsystem& Subsystem, TSubclassOf<AActor> ActorClass, const FVector& Location, ULevel& Level
		, TSubclassOf<AInstancedActorsManager> ManagerClass)
	{
		FAddTargetCell Cell;
		Cell.ManagerClass = ManagerClass ? ManagerClass : Subsystem.GetInstancedActorsManagerClass();
		checkSlow(Cell.ManagerClass);
		UWorld* World = Level.GetWorld();
		Cell.ManagerGridSize = Cell.ManagerClass.GetDefaultObject()->GetDefaultGridSize(World);
		Cell.CellCoord = UActorPartitionSubsystem::FCellCoord::GetCellCoord(Location, &Level, Cell.ManagerGridSize);
		const bool bIsPartitionedWorld = Level.GetWorldPartitionRuntimeCell() != nullptr || World->IsPartitionedWorld();
		const FSharedStruct SharedSettings = Subsystem.GetOrCompileSettingsForActorClass(ActorClass);
		const FInstancedActorsSettings& Settings = SharedSettings.Get<const FInstancedActorsSettings>();
		FName ManagerGrid = Settings.bOverride_OverrideWorldPartitionGrid ? Settings.OverrideWorldPartitionGrid : NAME_None;
		FArchiveMD5 ArMD5;
		ArMD5 << ManagerGrid;
		Cell.ManagerGuid = bIsPartitionedWorld ? ArMD5.GetGuidFromHash() : FGuid();
		return Cell;
	}

	/**
	 * The refusal for a level the partition subsystem cannot place a manager for: in a World Partition world its lookup requires the
	 * level's own world partition, which a non-partitioned level there does not have (a non-partitioned level instance being edited, a
	 * non-partitioned sublevel). Unset outside World Partition and for a partitioned level.
	 */
	TOptional<FText> FindLevelPartitionRefusal(const UActorPartitionSubsystem& ActorPartitionSubsystem, const ULevel& Level)
	{
		if (!ActorPartitionSubsystem.IsLevelPartition() && Level.GetWorldPartition() == nullptr)
		{
			return FText::Format(NSLOCTEXT("InstancedActors", "CantInstance_LevelNotPartitioned"
				, "{0} has no World Partition of its own; in a World Partition world Instanced Actors can only be added to a partitioned level, "
				"not to a non-partitioned level instance being edited or a non-partitioned sublevel"), FText::FromString(Level.GetPathName()));
		}
		return TOptional<FText>();
	}

	/** World's actor partition subsystem, which UInstancedActorsSubsystem initializes after, so a world with the latter has it. */
	UActorPartitionSubsystem& GetActorPartitionSubsystemChecked(UWorld& World)
	{
		UActorPartitionSubsystem* ActorPartitionSubsystem = World.GetSubsystem<UActorPartitionSubsystem>();
		checkf(ActorPartitionSubsystem, TEXT("%s has the Instanced Actors subsystem, whose InitializeDependency is UActorPartitionSubsystem")
			, *World.GetPathName());
		return *ActorPartitionSubsystem;
	}

	/**
	 * The loaded manager UInstancedActorsSubsystem::InstanceActor would add to for Cell. Null when the cell has no loaded manager of the
	 * class: the plugin then spawns one, or fails its add when the cell's manager exists on disk but is not loaded (a partially loaded
	 * World Partition map). With MakeAddTargetCell, a deliberate copy of the plugin's manager lookup (the bounds-searching partition query
	 * with no create), kept out of the InstancedActors runtime module, which exposes no such lookup; it drifts when the plugin's lookup
	 * changes. Memo, when given, holds the results of earlier calls, valid while FAddTargetCell's conditions hold: the partition subsystem
	 * caches hits only, so a miss rescans the level or the cell's actor descriptors every time. Outside World Partition the subsystem
	 * ignores the cell and returns the level's one manager of the class.
	 */
	AInstancedActorsManager* FindManagerForAdd(UActorPartitionSubsystem& ActorPartitionSubsystem, const FAddTargetCell& Cell, FAddTargetMemo* Memo)
	{
		if (Memo)
		{
			if (AInstancedActorsManager* const* Known = Memo->Find(Cell))
			{
				return *Known;
			}
		}
		AInstancedActorsManager* Manager = Cast<AInstancedActorsManager>(ActorPartitionSubsystem.GetActor(Cell.ManagerClass, Cell.CellCoord
			, /*bInCreate*/false, Cell.ManagerGuid, Cell.ManagerGridSize, /*bInBoundsSearch*/true));
		if (Memo)
		{
			Memo->Add(Cell, Manager);
		}
		return Manager;
	}

	/** Manager's data object an add of ActorClass with AdditionalInstanceTags lands in, the first match as the plugin picks it; null when none. */
	const UInstancedActorsData* FindInstanceDataForAdd(const AInstancedActorsManager& Manager, TSubclassOf<AActor> ActorClass
		, const FInstancedActorsTagSet& AdditionalInstanceTags)
	{
		const TObjectPtr<UInstancedActorsData>* InstanceData = Manager.GetAllInstanceData().FindByPredicate(
			[ActorClass, &AdditionalInstanceTags](const TObjectPtr<UInstancedActorsData>& Candidate)
			{
				return Candidate && Candidate->ActorClass == ActorClass && Candidate->GetAdditionalTags() == AdditionalInstanceTags;
			});
		return InstanceData ? InstanceData->Get() : nullptr;
	}

	/** True while IA.RecycleInvalidInstances makes AddInstance reuse removed slots. */
	bool IsRecyclingRemovedSlots()
	{
		return GetConsoleVariableInt(TEXT("IA.RecycleInvalidInstances"), 0) != 0;
	}

	/**
	 * Instances AddInstance can still take in InstanceData: the index limit less the slots in use, plus the removed slots while recycling
	 * is on; the whole limit for null, an add that creates its data object.
	 */
	int32 CountRoomForAdd(const UInstancedActorsData* InstanceData)
	{
		if (InstanceData == nullptr)
		{
			return FInstancedActorsInstanceIndex::INSTANCED_INDEX_MAX;
		}
		return FInstancedActorsInstanceIndex::INSTANCED_INDEX_MAX - InstanceData->GetNumInstances()
			+ (IsRecyclingRemovedSlots() ? InstanceData->GetNumFreeInstances() : 0);
	}

	/**
	 * The refusal for Manager, the one an add of ActorClass with AdditionalInstanceTags would land in: it has begun play, or its data
	 * object for that class and tag set has no room (AddInstance ensures on it). Unset for null (the cell has no loaded manager) or a
	 * manager with room. Decided on the state before the add; ConvertActorsToInstancedActors counts its batch on top.
	 */
	TOptional<FText> FindTargetManagerRefusal(const AInstancedActorsManager* Manager, TSubclassOf<AActor> ActorClass
		, const FInstancedActorsTagSet& AdditionalInstanceTags)
	{
		if (Manager == nullptr)
		{
			return TOptional<FText>();
		}
		if (Manager->HasActorBegunPlay())
		{
			return FText::Format(NSLOCTEXT("InstancedActors", "CantInstance_BegunPlay"
				, "{0} has begun play; Instanced Actors cannot be added to a manager once it has begun play")
				, FText::FromString(Manager->GetPathName()));
		}
		const UInstancedActorsData* InstanceData = FindInstanceDataForAdd(*Manager, ActorClass, AdditionalInstanceTags);
		if (InstanceData && !CanAddInstance(*InstanceData))
		{
			return DescribeFullDataObject(*Manager, *InstanceData);
		}
		return TOptional<FText>();
	}

	/** Cell with its coordinate dropped: outside World Partition the plugin's lookup ignores it, so every cell of the level maps to one manager. */
	FAddTargetCell WithoutCellCoordinate(const FAddTargetCell& Cell)
	{
		FAddTargetCell Normalized = Cell;
		Normalized.CellCoord = UActorPartitionSubsystem::FCellCoord(0, 0, 0, Cell.CellCoord.Level);
		return Normalized;
	}

	/**
	 * The data object a batch add lands in, as far as it can be told before the add: the loaded manager and the class (ForManager), or,
	 * with no loaded manager, the cell the plugin would spawn one for and the class (ForCell, with the cell as given; the convert loop
	 * passes it through WithoutCellCoordinate outside World Partition).
	 */
	struct FBatchTarget
	{
		const AInstancedActorsManager* Manager = nullptr;
		FAddTargetCell Cell;
		UClass* ActorClass = nullptr;

		static FBatchTarget ForManager(const AInstancedActorsManager& InManager, UClass* InActorClass)
		{
			FBatchTarget Target;
			Target.Manager = &InManager;
			Target.ActorClass = InActorClass;
			return Target;
		}

		static FBatchTarget ForCell(const FAddTargetCell& InCell, UClass* InActorClass)
		{
			FBatchTarget Target;
			Target.Cell = InCell;
			Target.ActorClass = InActorClass;
			return Target;
		}

		bool operator==(const FBatchTarget& Other) const
		{
			return Manager == Other.Manager && Cell == Other.Cell && ActorClass == Other.ActorClass;
		}

		friend uint32 GetTypeHash(const FBatchTarget& Target)
		{
			return HashCombine(HashCombine(PointerHash(Target.Manager), GetTypeHash(Target.Cell)), PointerHash(Target.ActorClass));
		}
	};

	/** The refusal for the actor at Index whose add would overflow InstanceData once the batch's earlier adds are counted. */
	FText DescribeBatchOverflow(int32 Index, const AActor& Actor, const AInstancedActorsManager* Manager, const UInstancedActorsData* InstanceData)
	{
		const FText ManagerName = Manager ? FText::FromString(Manager->GetPathName())
			: NSLOCTEXT("InstancedActors", "CantConvert_BatchManagerToSpawn", "the manager its cell would get");
		const int32 RemovedSlots = InstanceData ? InstanceData->GetNumFreeInstances() : 0;
		if (RemovedSlots > 0 && !IsRecyclingRemovedSlots())
		{
			return FText::Format(NSLOCTEXT("InstancedActors", "CantConvert_BatchFullWithRemovedSlots"
				, "Actors[{0}] ({1}): the batch fills the data object for {2} in {3}, {4} of its slots removed; "
				"enable IA.RecycleInvalidInstances to reuse them or use a smaller IA grid"), IndexText(Index)
				, FText::FromString(Actor.GetActorNameOrLabel()), FText::FromString(GetNameSafe(Actor.GetClass())), ManagerName
				, FText::AsNumber(RemovedSlots));
		}
		return FText::Format(NSLOCTEXT("InstancedActors", "CantConvert_BatchFull"
			, "Actors[{0}] ({1}): the batch fills the data object for {2} in {3}; use a smaller IA grid"), IndexText(Index)
			, FText::FromString(Actor.GetActorNameOrLabel()), FText::FromString(GetNameSafe(Actor.GetClass())), ManagerName);
	}

	/** The slot InstanceId addresses, removed or live; invalid for a component that is none of Manager's previews or an index out of range. */
	FInstancedActorsInstanceHandle FindSlotForSMInstance(const AInstancedActorsManager& Manager, const FSMInstanceId& InstanceId)
	{
		if (!InstanceId)
		{
			return FInstancedActorsInstanceHandle();
		}
		for (UInstancedActorsData* InstanceData : Manager.GetAllInstanceData())
		{
			bool bOwnsComponent = false;
			InstanceData->ForEachEditorPreviewISMC([&bOwnsComponent, &InstanceId](UInstancedStaticMeshComponent& Component)
			{
				bOwnsComponent = (&Component == InstanceId.ISMComponent);
				return !bOwnsComponent;
			});
			if (bOwnsComponent)
			{
				return InstanceData->InstanceTransforms.IsValidIndex(InstanceId.InstanceIndex)
					? FInstancedActorsInstanceHandle(*InstanceData, FInstancedActorsInstanceIndex(InstanceId.InstanceIndex))
					: FInstancedActorsInstanceHandle();
			}
		}
		return FInstancedActorsInstanceHandle();
	}

	/** The live instance InstanceId stands for; invalid when it is not one of Manager's preview instances or that instance was removed. */
	FInstancedActorsInstanceHandle FindInstanceHandleForSMInstance(const AInstancedActorsManager& Manager, const FSMInstanceId& InstanceId)
	{
		const FInstancedActorsInstanceHandle Handle = FindSlotForSMInstance(Manager, InstanceId);
		return Manager.IsValidInstance(Handle) ? Handle : FInstancedActorsInstanceHandle();
	}

	/** A preview component and index the viewport uses for InstanceHandle; invalid when the instance is not live or has no preview mesh. */
	FSMInstanceId FindSMInstanceForInstanceHandle(const AInstancedActorsManager& Manager, const FInstancedActorsInstanceHandle& InstanceHandle)
	{
		if (!Manager.IsValidInstance(InstanceHandle))
		{
			return FSMInstanceId();
		}
		// every preview component of the data object carries the instance at the same index; any one of them stands for it
		UInstancedStaticMeshComponent* Preview = nullptr;
		InstanceHandle.GetInstanceActorDataChecked().ForEachEditorPreviewISMC([&Preview](UInstancedStaticMeshComponent& Component)
		{
			Preview = &Component;
			return false;
		});
		return Preview ? FSMInstanceId{ Preview, InstanceHandle.GetIndex() } : FSMInstanceId();
	}

	/** Why the scripted add refuses before calling UInstancedActorsSubsystem::InstanceActor, in the order tested; None when it proceeds. */
	enum class EInstanceActorRefusal : uint8
	{
		None,
		GameWorld,
		NoClass,
		AbstractOrDeprecatedClass,
		NoManagerClass,
		AbstractOrDeprecatedManagerClass,
		NoClassSettings,
		NaN,
		NotNormalizedRotation,
		ZeroScale
	};

	/**
	 * The input conditions UInstancedActorsSubsystem::InstanceActor ensures on or refuses with a message log entry (game world, null
	 * class, no manager class, class settings), plus input checks the plugin does not make or only ensures on (an abstract or deprecated
	 * class, NaN, zero scale), so a script gets a raise. The target manager's state is FindTargetManagerRefusal's. Not pre-checked, so
	 * still fails in the plugin: a cell manager that exists on disk but is not loaded, which the plugin neither finds nor spawns (ensure), and
	 * a failed exemplar spawn (check). Level is the caller's, non-null and in a world.
	 */
	EInstanceActorRefusal CheckInstanceActor(UInstancedActorsSubsystem& Subsystem, TSubclassOf<AActor> ActorClass
		, const FTransform& InstanceTransform, const ULevel& Level, TSubclassOf<AInstancedActorsManager> ManagerClass)
	{
		checkSlow(Level.GetWorld());
		if (Level.GetWorld()->IsGameWorld())
		{
			return EInstanceActorRefusal::GameWorld;
		}
		if (ActorClass == nullptr)
		{
			return EInstanceActorRefusal::NoClass;
		}
		if (ActorClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated))
		{
			return EInstanceActorRefusal::AbstractOrDeprecatedClass;
		}
		const TSubclassOf<AInstancedActorsManager> ResolvedManagerClass = ManagerClass ? ManagerClass : Subsystem.GetInstancedActorsManagerClass();
		if (ResolvedManagerClass == nullptr)
		{
			return EInstanceActorRefusal::NoManagerClass;
		}
		if (ResolvedManagerClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated))
		{
			return EInstanceActorRefusal::AbstractOrDeprecatedManagerClass;
		}
		// 2 and 3 refuse in the plugin, 1 only warns
		if (GetConsoleVariableInt(TEXT("IA.EditorEnforceActorClassSettingsPresence"), 1) >= 2
			&& !Subsystem.DoesActorClassHaveRegisteredSettings(ActorClass))
		{
			return EInstanceActorRefusal::NoClassSettings;
		}
		if (InstanceTransform.ContainsNaN())
		{
			return EInstanceActorRefusal::NaN;
		}
		if (!InstanceTransform.IsRotationNormalized())
		{
			return EInstanceActorRefusal::NotNormalizedRotation;
		}
		if (!UE::InstancedActors::Utils::IsValidInstanceTransform(InstanceTransform))
		{
			return EInstanceActorRefusal::ZeroScale;
		}
		return EInstanceActorRefusal::None;
	}

	FText DescribeInstanceActorRefusal(const UInstancedActorsSubsystem& Subsystem, EInstanceActorRefusal Refusal, TSubclassOf<AActor> ActorClass
		, TSubclassOf<AInstancedActorsManager> ManagerClass)
	{
		switch (Refusal)
		{
		case EInstanceActorRefusal::None:
			return FText::GetEmpty();
		case EInstanceActorRefusal::GameWorld:
			return NSLOCTEXT("InstancedActors", "CantInstance_GameWorld", "Instanced Actors cannot be added in a game world");
		case EInstanceActorRefusal::NoClass:
			return NSLOCTEXT("InstancedActors", "CantInstance_NoClass", "ActorClass is None");
		case EInstanceActorRefusal::AbstractOrDeprecatedClass:
			return FText::Format(NSLOCTEXT("InstancedActors", "CantInstance_AbstractClass", "{0} is abstract or deprecated and cannot be spawned")
				, FText::FromString(GetPathNameSafe(ActorClass)));
		case EInstanceActorRefusal::NoManagerClass:
			return NSLOCTEXT("InstancedActors", "CantInstance_NoManagerClass"
				, "ManagerClass is None and the project has no default InstancedActorsManagerClass");
		case EInstanceActorRefusal::AbstractOrDeprecatedManagerClass:
			return FText::Format(NSLOCTEXT("InstancedActors", "CantInstance_AbstractManagerClass"
				, "Manager class {0} is abstract or deprecated and cannot be spawned")
				, FText::FromString(GetPathNameSafe(ManagerClass ? ManagerClass : Subsystem.GetInstancedActorsManagerClass())));
		case EInstanceActorRefusal::NoClassSettings:
			return FText::Format(NSLOCTEXT("InstancedActors", "CantInstance_NoClassSettings"
				, "{0} has no entry in the ActorClassSettingsRegistry; register it or set IA.EditorEnforceActorClassSettingsPresence below 2")
				, FText::FromString(GetPathNameSafe(ActorClass)));
		case EInstanceActorRefusal::NaN:
			return NSLOCTEXT("InstancedActors", "CantInstance_NaN", "Transform contains NaN or infinity");
		case EInstanceActorRefusal::NotNormalizedRotation:
			return NSLOCTEXT("InstancedActors", "CantInstance_NotNormalized", "Transform rotation is not a normalized quaternion");
		case EInstanceActorRefusal::ZeroScale:
			return NSLOCTEXT("InstancedActors", "CantInstance_ZeroScale"
				, "Scale must be non-zero; Instanced Actors mark removed instances with a zero scale");
		default:
			ensureMsgf(false, TEXT("Unhandled EInstanceActorRefusal %d"), static_cast<int32>(Refusal));
			return FText::GetEmpty();
		}
	}

	/**
	 * The refusal for a handle whose manager is not live, as a predicate on the handle ("does not name a live instance", with the
	 * destroyed manager named); unset while the manager is live. Does not look at the slot.
	 */
	TOptional<FText> FindDeadManagerRefusal(const FInstancedActorsInstanceHandle& InstanceHandle)
	{
		const AInstancedActorsManager* Manager = InstanceHandle.GetManager();
		if (Manager == nullptr)
		{
			return NSLOCTEXT("InstancedActors", "CantEdit_NotLive", "does not name a live instance");
		}
		if (!IsValid(Manager) || Manager->GetWorld() == nullptr)
		{
			return NSLOCTEXT("InstancedActors", "CantEdit_NoManager", "does not name a live instance: its manager is gone");
		}
		return TOptional<FText>();
	}

	/** The refusal for a handle that is not live by IsLiveInstance (no data object, a dead manager or a removed slot); unset otherwise. */
	TOptional<FText> FindNotLiveRefusal(const FInstancedActorsInstanceHandle& InstanceHandle)
	{
		return UInstancedActorsEditorScriptingLibrary::IsLiveInstance(InstanceHandle)
			? TOptional<FText>() : TOptional<FText>(NSLOCTEXT("InstancedActors", "CantEdit_NotLive", "does not name a live instance"));
	}

	/**
	 * The refusal for editing through the instance's manager: the handle resolves to a live manager, neither in a game world nor begun
	 * play, its level's map asset is writable and the level is not locked. Does not look at the slot or the lock. Unset when the edit
	 * may proceed.
	 */
	TOptional<FText> FindEditRefusal(const FInstancedActorsInstanceHandle& InstanceHandle)
	{
		if (const TOptional<FText> DeadManager = FindDeadManagerRefusal(InstanceHandle))
		{
			return FText::Format(NSLOCTEXT("InstancedActors", "CantEdit_Handle", "Handle {0}"), DeadManager.GetValue());
		}
		const AInstancedActorsManager& Manager = InstanceHandle.GetManagerChecked();
		if (Manager.GetWorld()->IsGameWorld() || Manager.HasActorBegunPlay())
		{
			return NSLOCTEXT("InstancedActors", "CantEdit_GameWorld"
				, "Instanced Actors cannot be edited in a game world or once their manager has begun play");
		}
		const UWorld* OwningWorld = Manager.GetLevel() ? Manager.GetLevel()->GetTypedOuter<UWorld>() : nullptr;
		if (OwningWorld == nullptr)
		{
			return FText::Format(NSLOCTEXT("InstancedActors", "CantEdit_NoWorld", "{0} is in no level"), FText::FromString(Manager.GetPathName()));
		}
		return FirstRefusal({ FindWorldAssetRefusal(*OwningWorld), FindLevelLockRefusal(*Manager.GetLevel()) });
	}

	/**
	 * FindEditRefusal, then the slot's liveness, then the manager's lock: the gate behind RemoveActorInstance and DuplicateActorInstance.
	 * Unset when the edit may proceed.
	 */
	TOptional<FText> FindInstanceEditRefusal(const FInstancedActorsInstanceHandle& InstanceHandle)
	{
		// the manager first, so a destroyed one is named rather than reported as a dead instance
		if (const TOptional<FText> Refusal = FindEditRefusal(InstanceHandle))
		{
			return Refusal;
		}
		if (const TOptional<FText> NotLive = FindNotLiveRefusal(InstanceHandle))
		{
			return FText::Format(NSLOCTEXT("InstancedActors", "CantEdit_Handle", "Handle {0}"), NotLive.GetValue());
		}
		const AInstancedActorsManager& Manager = InstanceHandle.GetManagerChecked();
		return IsInstanceLocationLocked(Manager) ? TOptional<FText>(DescribeLockedInstances(Manager)) : TOptional<FText>();
	}

	/** The world a conversion runs in and the level that receives what it creates. */
	struct FConversionWorld
	{
		UWorld* World = nullptr;
		ULevel* Level = nullptr;
	};

	/**
	 * The input checks both conversions share: every entry live, unrepeated, in one editor world, neither a world settings nor a level
	 * script actor nor otherwise refused by the editor's delete rule (the builder brush), Level in that world (the current level when
	 * null), the map assets of Level and of every entry's level writable, those levels unlocked. The refusal names the entry as
	 * ArrayName[i].
	 */
	TValueOrError<FConversionWorld, FText> ResolveConversionWorld(TConstArrayView<AActor*> Actors, const TCHAR* ArrayName, ULevel* InLevel)
	{
		FConversionWorld Result;
		UWorld*& World = Result.World;
		ULevel*& Level = Result.Level;
		Level = InLevel;
		TSet<const ULevel*> Levels;
		TMap<const AActor*, int32> FirstIndices;
		FirstIndices.Reserve(Actors.Num());
		for (int32 Index = 0; Index < Actors.Num(); ++Index)
		{
			const AActor* Actor = Actors[Index];
			if (Actor == nullptr)
			{
				return MakeError(FText::Format(NSLOCTEXT("InstancedActors", "CantConvert_None", "{0}[{1}] is None"), FText::FromString(ArrayName)
					, IndexText(Index)));
			}
			if (!IsValid(Actor))
			{
				return MakeError(FText::Format(NSLOCTEXT("InstancedActors", "CantConvert_Destroyed", "{0}[{1}] is being destroyed")
					, FText::FromString(ArrayName), IndexText(Index)));
			}
			if (const int32* FirstIndex = FirstIndices.Find(Actor))
			{
				return MakeError(FText::Format(NSLOCTEXT("InstancedActors", "CantConvert_Repeated", "{0}[{1}] repeats {0}[{2}]")
					, FText::FromString(ArrayName), IndexText(Index), IndexText(*FirstIndex)));
			}
			FirstIndices.Add(Actor, Index);
			UWorld* ActorWorld = Actor->GetWorld();
			if (ActorWorld == nullptr)
			{
				return MakeError(FText::Format(NSLOCTEXT("InstancedActors", "CantConvert_NoWorld", "{0}[{1}] is in no world")
					, FText::FromString(ArrayName), IndexText(Index)));
			}
			if (World == nullptr)
			{
				World = ActorWorld;
			}
			else if (World != ActorWorld)
			{
				return MakeError(FText::Format(NSLOCTEXT("InstancedActors", "CantConvert_OtherWorld", "{0}[{1}] is in another world than {0}[0]")
					, FText::FromString(ArrayName), IndexText(Index)));
			}
			// a sublevel's world settings too, not only the persistent level's
			if (Actor->IsA<AWorldSettings>())
			{
				return MakeError(FText::Format(NSLOCTEXT("InstancedActors", "CantConvert_WorldSettings", "{0}[{1}] is the world settings")
					, FText::FromString(ArrayName), IndexText(Index)));
			}
			// the editor's delete gate has no override for the level script actor
			if (Actor->IsA<ALevelScriptActor>())
			{
				return MakeError(FText::Format(NSLOCTEXT("InstancedActors", "CantConvert_LevelScript", "{0}[{1}] is the level script actor")
					, FText::FromString(ArrayName), IndexText(Index)));
			}
			// the editor's own delete gate, which stops the builder brush
			FText DeleteRefusal;
			if (!Actor->CanDeleteSelectedActor(DeleteRefusal))
			{
				return MakeError(FText::Format(NSLOCTEXT("InstancedActors", "CantConvert_Undeletable", "{0}[{1}] cannot be deleted: {2}")
					, FText::FromString(ArrayName), IndexText(Index), DeleteRefusal));
			}
			if (Actor->GetLevel())
			{
				Levels.Add(Actor->GetLevel());
			}
		}
		if (World->IsGameWorld())
		{
			return MakeError(NSLOCTEXT("InstancedActors", "CantConvert_GameWorld", "Instanced Actors cannot be converted in a game world"));
		}
		if (Level == nullptr)
		{
			Level = World->GetCurrentLevel();
			if (Level == nullptr)
			{
				return MakeError(FText::Format(NSLOCTEXT("InstancedActors", "CantConvert_NoCurrentLevel", "{0} has no current level")
					, FText::FromString(World->GetPathName())));
			}
		}
		else if (Level->OwningWorld != World)
		{
			return MakeError(FText::Format(NSLOCTEXT("InstancedActors", "CantConvert_OtherLevel", "Level is in another world than {0}")
				, FText::FromString(ArrayName)));
		}
		Levels.Add(Level);
		for (const ULevel* EntryLevel : Levels)
		{
			const UWorld* LevelAsset = EntryLevel->GetTypedOuter<UWorld>();
			const TOptional<FText> Refusal = FirstRefusal({ LevelAsset ? FindWorldAssetRefusal(*LevelAsset) : TOptional<FText>()
				, FindLevelLockRefusal(*EntryLevel) });
			if (Refusal.IsSet())
			{
				return MakeError(Refusal.GetValue());
			}
		}
		return MakeValue(Result);
	}

	UTypedElementSelectionSet* GetLevelEditorSelectionSet()
	{
		return GEditor ? GEditor->GetSelectedActors()->GetElementSelectionSet() : nullptr;
	}

	/** The selected preview elements of InstanceHandle's slot: one per preview component of a multi-mesh class. */
	TArray<FTypedElementHandle> FindSelectedPreviewElements(const UTypedElementSelectionSet& SelectionSet
		, const FInstancedActorsInstanceHandle& InstanceHandle)
	{
		TArray<FTypedElementHandle> Selected;
		InstanceHandle.GetInstanceActorDataChecked().ForEachEditorPreviewISMC([&SelectionSet, &InstanceHandle, &Selected]
			(UInstancedStaticMeshComponent& Component)
		{
			FTypedElementHandle Element = UEngineElementsLibrary::AcquireEditorSMInstanceElementHandle(&Component, InstanceHandle.GetIndex()
				, /*bAllowCreate*/false);
			if (Element && SelectionSet.IsElementSelected(Element, FTypedElementIsSelectedOptions()))
			{
				Selected.Add(MoveTemp(Element));
			}
			return true;
		});
		return Selected;
	}

	/** The manager whose static mesh instance element this is, with the instance id; null for any other element. */
	const AInstancedActorsManager* ManagerFromElement(const FTypedElementHandle& Element, FSMInstanceId& OutInstanceId)
	{
		const FSMInstanceManager SMInstance = SMInstanceElementDataUtil::GetSMInstanceFromHandle(Element, /*bSilent*/true);
		const AInstancedActorsManager* Manager = SMInstance ? Cast<AInstancedActorsManager>(SMInstance.GetInstanceManager()) : nullptr;
		OutInstanceId = Manager ? SMInstance.GetInstanceId() : FSMInstanceId();
		return Manager;
	}

	/** Deselects Actor without notifying; true when it was selected. The caller notes one selection change for the whole batch. */
	bool Deselect(AActor& Actor)
	{
		if (GEditor && Actor.IsSelected())
		{
			GEditor->SelectActor(&Actor, /*bInSelected*/false, /*bNotify*/false);
			return true;
		}
		return false;
	}

	/** Every manager of World, in hidden levels too: a script may convert into any level of the world. */
	TSet<AInstancedActorsManager*> CollectManagers(UWorld& World)
	{
		TSet<AInstancedActorsManager*> Managers;
		for (TActorIterator<AInstancedActorsManager> It(&World, AInstancedActorsManager::StaticClass(), EActorIteratorFlags::SkipPendingKill)
			; It; ++It)
		{
			Managers.Add(*It);
		}
		return Managers;
	}

	/** The C++ core of the scripted ConvertActorsToInstancedActors: the managers that received instances, or the refusal. */
	TValueOrError<TArray<AInstancedActorsManager*>, FText> ConvertActorsToInstancedActors(TConstArrayView<AActor*> Actors, ULevel* Level)
	{
		TArray<AInstancedActorsManager*> Managers;
		if (Actors.IsEmpty())
		{
			return MakeValue(MoveTemp(Managers));
		}

		TValueOrError<FConversionWorld, FText> Resolved = ResolveConversionWorld(Actors, TEXT("Actors"), Level);
		if (Resolved.HasError())
		{
			return MakeError(Resolved.StealError());
		}
		UWorld* World = Resolved.GetValue().World;
		Level = Resolved.GetValue().Level;
		for (int32 Index = 0; Index < Actors.Num(); ++Index)
		{
			if (Actors[Index]->IsA<AInstancedActorsManager>())
			{
				return MakeError(FText::Format(NSLOCTEXT("InstancedActors", "CantConvert_ManagerInput"
					, "Actors[{0}] is an InstancedActorsManager; use convert_instanced_actors_to_actors"), IndexText(Index)));
			}
		}
		UInstancedActorsSubsystem* Subsystem = World->GetSubsystem<UInstancedActorsSubsystem>();
		if (Subsystem == nullptr)
		{
			return MakeError(FText::Format(NSLOCTEXT("InstancedActors", "CantConvert_NoSubsystem", "{0} has no Instanced Actors subsystem")
				, FText::FromString(World->GetPathName())));
		}
		UActorPartitionSubsystem& ActorPartitionSubsystem = GetActorPartitionSubsystemChecked(*World);
		const TOptional<FText> PartitionRefusal = FindLevelPartitionRefusal(ActorPartitionSubsystem, *Level);
		if (PartitionRefusal.IsSet())
		{
			return MakeError(PartitionRefusal.GetValue());
		}
		const bool bLevelPartition = ActorPartitionSubsystem.IsLevelPartition();
		FAddTargetMemo TargetMemo;
		// the plugin checks each add's room alone: the batch's own adds are counted here per target data object, so the actor that would
		// overflow one is refused before any add
		TMap<FBatchTarget, int32> BatchRoom;
		const FInstancedActorsTagSet NoTags;
		for (int32 Index = 0; Index < Actors.Num(); ++Index)
		{
			AActor& Actor = *Actors[Index];
			const EInstanceActorRefusal Refusal = CheckInstanceActor(*Subsystem, Actor.GetClass(), Actor.GetActorTransform(), *Level
				, TSubclassOf<AInstancedActorsManager>());
			if (Refusal != EInstanceActorRefusal::None)
			{
				return MakeError(FText::Format(NSLOCTEXT("InstancedActors", "CantConvert_Actor", "Actors[{0}] ({1}): {2}"), IndexText(Index)
					, FText::FromString(Actor.GetActorNameOrLabel())
					, DescribeInstanceActorRefusal(*Subsystem, Refusal, Actor.GetClass(), TSubclassOf<AInstancedActorsManager>())));
			}
			const FAddTargetCell TargetCell = MakeAddTargetCell(*Subsystem, Actor.GetClass(), Actor.GetActorLocation(), *Level
				, TSubclassOf<AInstancedActorsManager>());
			const AInstancedActorsManager* TargetManager = FindManagerForAdd(ActorPartitionSubsystem, TargetCell, &TargetMemo);
			const TOptional<FText> TargetRefusal = FindTargetManagerRefusal(TargetManager, Actor.GetClass(), NoTags);
			if (TargetRefusal.IsSet())
			{
				return MakeError(FText::Format(NSLOCTEXT("InstancedActors", "CantConvert_Actor", "Actors[{0}] ({1}): {2}"), IndexText(Index)
					, FText::FromString(Actor.GetActorNameOrLabel()), TargetRefusal.GetValue()));
			}
			const FBatchTarget Target = TargetManager ? FBatchTarget::ForManager(*TargetManager, Actor.GetClass())
				: FBatchTarget::ForCell(bLevelPartition ? WithoutCellCoordinate(TargetCell) : TargetCell, Actor.GetClass());
			const UInstancedActorsData* TargetData = TargetManager ? FindInstanceDataForAdd(*TargetManager, Actor.GetClass(), NoTags) : nullptr;
			int32* Room = BatchRoom.Find(Target);
			if (Room == nullptr)
			{
				Room = &BatchRoom.Add(Target, CountRoomForAdd(TargetData));
			}
			if (*Room <= 0)
			{
				return MakeError(DescribeBatchOverflow(Index, Actor, TargetManager, TargetData));
			}
			--*Room;
		}

		// instances first, actors destroyed only once every add succeeded
		// after the checks above the plugin's add fails only for a cell manager on disk but not loaded
		// a failed batch is rolled back by hand: the plugin's add records nothing a transaction could undo
		// its own record is dropped
		// a caller's record is kept: cancelling a nested transaction cancels the caller's whole one
		const bool bOwnsTransaction = GEditor && !GEditor->IsTransactionActive();
		FScopedTransaction Transaction(NSLOCTEXT("InstancedActors", "ConvertActorsToInstancedActorsTransaction"
			, "Convert Actors to Instanced Actors"));
		const TSet<AInstancedActorsManager*> ManagersBefore = CollectManagers(*World);
		TArray<FInstancedActorsInstanceHandle> Added;
		Added.Reserve(Actors.Num());
		int32 FailedIndex = INDEX_NONE;
		for (int32 Index = 0; Index < Actors.Num(); ++Index)
		{
			const FInstancedActorsInstanceHandle Handle = Subsystem->InstanceActor(Actors[Index]->GetClass(), Actors[Index]->GetActorTransform()
				, Level);
			if (!Handle.IsValid())
			{
				FailedIndex = Index;
				break;
			}
			Added.Add(Handle);
			AInstancedActorsManager& Manager = Handle.GetManagerChecked();
			// after the add, as the editor's own conversion does: the plugin picks the manager
			Manager.Modify();
			Managers.AddUnique(&Manager);
		}
		if (FailedIndex != INDEX_NONE)
		{
			for (const FInstancedActorsInstanceHandle& Handle : Added)
			{
				Handle.GetManagerChecked().RemoveActorInstance(Handle);
			}
			// including a manager the failed add spawned before its add was refused
			for (AInstancedActorsManager* Manager : CollectManagers(*World))
			{
				if (!ManagersBefore.Contains(Manager))
				{
					Manager->Destroy();
				}
			}
			if (bOwnsTransaction)
			{
				Transaction.Cancel();
			}
			return MakeError(FText::Format(NSLOCTEXT("InstancedActors", "CantConvert_AddFailed", "Could not add an instance of {0} for Actors[{1}]")
				, FText::FromString(GetNameSafe(Actors[FailedIndex]->GetClass())), IndexText(FailedIndex)));
		}
		bool bDeselected = false;
		for (AActor* Actor : Actors)
		{
			bDeselected |= Deselect(*Actor);
			Actor->Destroy();
		}
		if (bDeselected)
		{
			GEditor->NoteSelectionChange();
		}
		return MakeValue(MoveTemp(Managers));
	}

	/** The C++ core of the scripted ConvertInstancedActorsToActors: the spawned actors, or the refusal. */
	TValueOrError<TArray<AActor*>, FText> ConvertInstancedActorsToActors(TConstArrayView<AInstancedActorsManager*> Managers, ULevel* Level)
	{
		TArray<AActor*> Actors;
		if (Managers.IsEmpty())
		{
			return MakeValue(MoveTemp(Actors));
		}
		if (GEditor == nullptr)
		{
			return MakeError(NSLOCTEXT("InstancedActors", "CantConvert_NoEditor", "Instanced Actors can only be converted to actors in the editor"));
		}

		TArray<AActor*> AsActors;
		AsActors.Reserve(Managers.Num());
		for (AInstancedActorsManager* Manager : Managers)
		{
			AsActors.Add(Manager);
		}
		TValueOrError<FConversionWorld, FText> Resolved = ResolveConversionWorld(AsActors, TEXT("Managers"), Level);
		if (Resolved.HasError())
		{
			return MakeError(Resolved.StealError());
		}
		Level = Resolved.GetValue().Level;
		for (int32 Index = 0; Index < Managers.Num(); ++Index)
		{
			if (Managers[Index]->HasActorBegunPlay())
			{
				return MakeError(FText::Format(NSLOCTEXT("InstancedActors", "CantConvert_BegunPlay", "Managers[{0}] has begun play")
					, IndexText(Index)));
			}
		}

		struct FSpawnRequest
		{
			TSubclassOf<AActor> ActorClass;
			FTransform WorldTransform;
		};
		TArray<FSpawnRequest> Requests;
		for (int32 Index = 0; Index < Managers.Num(); ++Index)
		{
			const int32 FirstRequest = Requests.Num();
			Managers[Index]->ForEachInstance([&Requests](const FInstancedActorsInstanceHandle& Handle, const FTransform& WorldTransform
				, FInstancedActorsIterationContext&)
			{
				Requests.Add({ Handle.GetInstanceActorDataChecked().ActorClass, WorldTransform });
				return true;
			});
			for (int32 RequestIndex = FirstRequest; RequestIndex < Requests.Num(); ++RequestIndex)
			{
				// the editor's AddActor refuses these; checked here so the batch fails before anything is spawned
				const UClass* ActorClass = Requests[RequestIndex].ActorClass;
				if (ActorClass == nullptr || ActorClass->HasAnyClassFlags(CLASS_NotPlaceable | CLASS_Abstract | CLASS_Transient))
				{
					return MakeError(FText::Format(NSLOCTEXT("InstancedActors", "CantConvert_NotPlaceable"
						, "Managers[{0}] holds instances of {1}, which is not placeable"), IndexText(Index)
						, FText::FromString(GetNameSafe(ActorClass))));
				}
			}
		}

		// actors first, managers destroyed only once every spawn succeeded
		// a failed batch destroys its actors and drops its own record
		const bool bOwnsTransaction = !GEditor->IsTransactionActive();
		FScopedTransaction Transaction(NSLOCTEXT("InstancedActors", "ConvertInstancedActorsToActorsTransaction"
			, "Convert Instanced Actors to Actors"));
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		SpawnParams.OverrideLevel = Level;
		Actors.Reserve(Requests.Num());
		const UClass* FailedClass = nullptr;
		for (const FSpawnRequest& Request : Requests)
		{
			AActor* SpawnedActor = nullptr;
			if (UActorFactory* ActorFactory = GEditor->FindActorFactoryForActorClass(Request.ActorClass))
			{
				SpawnedActor = ActorFactory->CreateActor(Request.ActorClass, Level, Request.WorldTransform, SpawnParams);
			}
			else
			{
				SpawnedActor = GEditor->AddActor(Level, Request.ActorClass, Request.WorldTransform, /*bSilent*/true, RF_Transactional
					, /*bSelectActor*/false);
			}
			if (SpawnedActor == nullptr)
			{
				FailedClass = Request.ActorClass;
				break;
			}
			// the factories spawn at unit scale
			const FVector Scale3D = Request.WorldTransform.GetScale3D();
			if (!Scale3D.Equals(FVector::OneVector))
			{
				SpawnedActor->SetActorScale3D(Scale3D);
			}
			Actors.Add(SpawnedActor);
		}
		if (FailedClass != nullptr)
		{
			for (AActor* Spawned : Actors)
			{
				Spawned->Destroy();
			}
			if (bOwnsTransaction)
			{
				Transaction.Cancel();
			}
			return MakeError(FText::Format(NSLOCTEXT("InstancedActors", "CantConvert_SpawnFailed", "Could not spawn an actor of {0} for an instance")
				, FText::FromString(GetNameSafe(FailedClass))));
		}
		bool bDeselected = false;
		for (AInstancedActorsManager* Manager : Managers)
		{
			bDeselected |= Deselect(*Manager);
			Manager->Destroy();
		}
		if (bDeselected)
		{
			GEditor->NoteSelectionChange();
		}
		return MakeValue(MoveTemp(Actors));
	}
}

FInstancedActorsInstanceHandle UInstancedActorsEditorScriptingLibrary::InstanceActor(TSubclassOf<AActor> ActorClass
	, const FTransform& InstanceTransform, ULevel* Level, const FGameplayTagContainer& AdditionalInstanceTags
	, TSubclassOf<AInstancedActorsManager> ManagerClass)
{
	using namespace UE::InstancedActors::Private;
	if (Level == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(NSLOCTEXT("InstancedActors", "CantInstance_NoLevel", "Level is None").ToString());
		return FInstancedActorsInstanceHandle();
	}
	// the level's own world asset is the one written; a streamed level's owning world holds the subsystem
	UWorld* World = Level->GetWorld();
	const UWorld* LevelAsset = Level->GetTypedOuter<UWorld>();
	if (World == nullptr || LevelAsset == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Level %s has no world"), *Level->GetPathName()));
		return FInstancedActorsInstanceHandle();
	}
	if (const TOptional<FText> Refusal = FirstRefusal({ FindWorldAssetRefusal(*LevelAsset), FindLevelLockRefusal(*Level) }))
	{
		UKismetSystemLibrary::RaiseScriptError(Refusal.GetValue().ToString());
		return FInstancedActorsInstanceHandle();
	}
	UInstancedActorsSubsystem* Subsystem = GetSubsystemOrRaise(*World);
	if (Subsystem == nullptr)
	{
		return FInstancedActorsInstanceHandle();
	}
	const EInstanceActorRefusal Refusal = CheckInstanceActor(*Subsystem, ActorClass, InstanceTransform, *Level, ManagerClass);
	if (Refusal != EInstanceActorRefusal::None)
	{
		UKismetSystemLibrary::RaiseScriptError(DescribeInstanceActorRefusal(*Subsystem, Refusal, ActorClass, ManagerClass).ToString());
		return FInstancedActorsInstanceHandle();
	}
	// before the transaction: the plugin's add asserts on a begun-play manager and ensures on a full data object, and a refusal here
	// spawns no manager and leaves the undo stack and a caller's transaction as they are
	UActorPartitionSubsystem& ActorPartitionSubsystem = GetActorPartitionSubsystemChecked(*World);
	const TOptional<FText> PartitionRefusal = FindLevelPartitionRefusal(ActorPartitionSubsystem, *Level);
	if (PartitionRefusal.IsSet())
	{
		UKismetSystemLibrary::RaiseScriptError(PartitionRefusal.GetValue().ToString());
		return FInstancedActorsInstanceHandle();
	}
	const FAddTargetCell TargetCell = MakeAddTargetCell(*Subsystem, ActorClass, InstanceTransform.GetTranslation(), *Level, ManagerClass);
	const AInstancedActorsManager* TargetManager = FindManagerForAdd(ActorPartitionSubsystem, TargetCell, /*Memo*/nullptr);
	const TOptional<FText> TargetRefusal = FindTargetManagerRefusal(TargetManager, ActorClass, FInstancedActorsTagSet(AdditionalInstanceTags));
	if (TargetRefusal.IsSet())
	{
		UKismetSystemLibrary::RaiseScriptError(TargetRefusal.GetValue().ToString());
		return FInstancedActorsInstanceHandle();
	}

	// a refused add drops this call's own record
	// a caller's transaction is left as it is: cancelling a nested one cancels it whole
	const bool bOwnsTransaction = GEditor && !GEditor->IsTransactionActive();
	FScopedTransaction Transaction(NSLOCTEXT("InstancedActors", "InstanceActorTransaction", "Add Instanced Actor Instance"));
	const FInstancedActorsInstanceHandle InstanceHandle = Subsystem->InstanceActor(ActorClass, InstanceTransform, Level, AdditionalInstanceTags
		, ManagerClass);
	if (!InstanceHandle.IsValid())
	{
		if (bOwnsTransaction)
		{
			Transaction.Cancel();
		}
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Could not add an instance of %s at %s"), *GetNameSafe(ActorClass)
			, *InstanceTransform.GetTranslation().ToString()));
		return InstanceHandle;
	}
	// after the add, as the editor's own conversion does: the plugin picks the manager
	InstanceHandle.GetManagerChecked().Modify();
	return InstanceHandle;
}

bool UInstancedActorsEditorScriptingLibrary::RemoveActorInstance(const FInstancedActorsInstanceHandle& InstanceHandle, bool bDestroyManagerIfEmpty)
{
	using namespace UE::InstancedActors::Private;
	if (const TOptional<FText> Refusal = FindInstanceEditRefusal(InstanceHandle))
	{
		UKismetSystemLibrary::RaiseScriptError(Refusal.GetValue().ToString());
		return false;
	}
	AInstancedActorsManager& Manager = InstanceHandle.GetManagerChecked();
	UInstancedActorsSubsystem* Subsystem = GetSubsystemOrRaise(*Manager.GetWorld());
	if (Subsystem == nullptr)
	{
		return false;
	}

	// a refused edit drops this call's own record; a caller's transaction is left as it is
	const bool bOwnsTransaction = GEditor && !GEditor->IsTransactionActive();
	FScopedTransaction Transaction(NSLOCTEXT("InstancedActors", "RemoveActorInstanceTransaction", "Remove Instanced Actor Instance"));
	// deselected first, as the viewport's delete does: the removed slot keeps its preview elements, and viewport edits do not check liveness
	if (UTypedElementSelectionSet* SelectionSet = GetLevelEditorSelectionSet())
	{
		SelectionSet->DeselectElements(FindSelectedPreviewElements(*SelectionSet, InstanceHandle), FTypedElementSelectionOptions());
	}
	Manager.Modify();
	InstanceHandle.GetInstanceActorDataChecked().Modify();
	if (!Subsystem->RemoveActorInstance(InstanceHandle, bDestroyManagerIfEmpty))
	{
		if (bOwnsTransaction)
		{
			Transaction.Cancel();
		}
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Could not remove instance %s"), *InstanceHandle.GetDebugName()));
		return false;
	}
	return true;
}

bool UInstancedActorsEditorScriptingLibrary::SetInstanceTransform(const FInstancedActorsInstanceHandle& InstanceHandle, const FTransform& Transform
	, bool bWorldSpace)
{
	using namespace UE::InstancedActors::Private;
	if (const TOptional<FText> Refusal = FindEditRefusal(InstanceHandle))
	{
		UKismetSystemLibrary::RaiseScriptError(Refusal.GetValue().ToString());
		return false;
	}
	AInstancedActorsManager& Manager = InstanceHandle.GetManagerChecked();
	// the viewport's rules (AInstancedActorsManager::SetSMInstanceTransform) in its order, each with a reason instead of a silent false
	if (IsInstanceLocationLocked(Manager))
	{
		UKismetSystemLibrary::RaiseScriptError(DescribeLockedInstances(Manager).ToString());
		return false;
	}
	// the bounds test below is not defined on NaN
	if (Transform.ContainsNaN())
	{
		UKismetSystemLibrary::RaiseScriptError(NSLOCTEXT("InstancedActors", "CantMove_NaN", "Transform contains NaN").ToString());
		return false;
	}
	if (!Transform.IsRotationNormalized())
	{
		UKismetSystemLibrary::RaiseScriptError(NSLOCTEXT("InstancedActors", "CantMove_NotNormalized"
			, "Transform rotation is not a normalized quaternion").ToString());
		return false;
	}
	const FTransform WorldTransform = bWorldSpace ? Transform : Transform * Manager.GetActorTransform();
	FBox RuntimeBounds;
	FBox EditorBounds;
	// the manager's override is protected; the actor's declaration is the public one
	static_cast<const AActor&>(Manager).GetStreamingBounds(RuntimeBounds, EditorBounds);
	if (!RuntimeBounds.IsInside(WorldTransform.GetLocation()))
	{
		UKismetSystemLibrary::RaiseScriptError(FText::Format(NSLOCTEXT("InstancedActors", "CantMove_OutOfCell"
			, "Location {0} is outside the manager's streaming bounds {1}; Instanced Actors cannot leave their World Partition cell")
			, FText::FromString(WorldTransform.GetLocation().ToString()), FText::FromString(RuntimeBounds.ToString())).ToString());
		return false;
	}
	// the data object's SetInstanceTransform ensures on the input transform's scale
	if (!UE::InstancedActors::Utils::IsValidInstanceTransform(Transform))
	{
		UKismetSystemLibrary::RaiseScriptError(NSLOCTEXT("InstancedActors", "CantMove_ZeroScale"
			, "Scale must be non-zero; Instanced Actors mark removed instances with a zero scale").ToString());
		return false;
	}
	if (!Manager.IsValidInstance(InstanceHandle))
	{
		UKismetSystemLibrary::RaiseScriptError(FText::Format(NSLOCTEXT("InstancedActors", "CantMove_NotLive"
			, "Instance {0} is not a live instance of {1}")
			, FText::FromString(InstanceHandle.GetDebugName()), FText::FromString(Manager.GetPathName())).ToString());
		return false;
	}

	FScopedTransaction Transaction(NSLOCTEXT("InstancedActors", "SetInstanceTransformTransaction", "Set Instanced Actor Instance Transform"));
	UInstancedActorsData& InstanceData = InstanceHandle.GetInstanceActorDataChecked();
	Manager.Modify();
	InstanceData.Modify();
	return InstanceData.SetInstanceTransform(InstanceHandle, Transform, bWorldSpace);
}

bool UInstancedActorsEditorScriptingLibrary::IsLiveInstance(const FInstancedActorsInstanceHandle& Handle)
{
	if (!Handle.IsValid())
	{
		return false;
	}
	// a destroyed manager leaves its data objects reachable: until a garbage collection, and past it while an undo record holds them
	// a manager in no world is dead to every edit path too, as FindDeadManagerRefusal has it
	const AInstancedActorsManager* Manager = Handle.GetManager();
	return IsValid(Manager) && Manager->GetWorld() != nullptr && Handle.GetInstanceActorData()->IsValidInstance(Handle);
}

namespace UE::InstancedActors::Private
{
	/**
	 * InstanceData's manager when it holds InstanceData and is live and in a world, the conditions FindDeadManagerRefusal edits by; null
	 * after raising a script error otherwise.
	 */
	AInstancedActorsManager* GetLiveManagerOrRaise(UInstancedActorsData& InstanceData)
	{
		// tested before anything calls UInstancedActorsData::GetManager(), which asserts on an outer that is not a manager: script reaches
		// such data objects through the class default object and new_object
		AInstancedActorsManager* Manager = Cast<AInstancedActorsManager>(InstanceData.GetOuter());
		if (Manager == nullptr)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s is not owned by an Instanced Actors manager")
				, *InstanceData.GetPathName()));
			return nullptr;
		}
		if (!IsValid(Manager) || Manager->GetWorld() == nullptr)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s is destroyed or no longer in a world"), *Manager->GetPathName()));
			return nullptr;
		}
		// a data object made with the manager as outer, or one an undo took out of the manager, is not the manager's
		if (!Manager->GetAllInstanceData().Contains(&InstanceData))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s is not a data object of %s"), *InstanceData.GetPathName()
				, *Manager->GetPathName()));
			return nullptr;
		}
		return Manager;
	}
}

FInstancedActorsInstanceInfo UInstancedActorsEditorScriptingLibrary::GetInstanceInfo(const FInstancedActorsInstanceHandle& Handle)
{
	using namespace UE::InstancedActors::Private;
	FInstancedActorsInstanceInfo Info;
	UInstancedActorsData* InstanceData = Handle.GetInstanceActorData();
	if (InstanceData == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Handle names no data object (it is unset, or its data object is gone)"));
		return Info;
	}
	AInstancedActorsManager* Manager = GetLiveManagerOrRaise(*InstanceData);
	if (Manager == nullptr)
	{
		return Info;
	}
	Info.Manager = Manager;
	Info.InstanceData = InstanceData;
	Info.ActorClass = InstanceData->ActorClass;
	Info.Index = Handle.GetIndex();
	return Info;
}

bool UInstancedActorsEditorScriptingLibrary::EqualEqual_InstanceHandle(const FInstancedActorsInstanceHandle& A
	, const FInstancedActorsInstanceHandle& B)
{
	return A == B;
}

bool UInstancedActorsEditorScriptingLibrary::NotEqual_InstanceHandle(const FInstancedActorsInstanceHandle& A
	, const FInstancedActorsInstanceHandle& B)
{
	return !(A == B);
}

FInstancedActorsInstanceHandle UInstancedActorsEditorScriptingLibrary::GetInstanceHandleByIndex(UInstancedActorsData* InstanceData, int32 Index)
{
	using namespace UE::InstancedActors::Private;
	if (InstanceData == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("InstanceData is None"));
		return FInstancedActorsInstanceHandle();
	}
	const AInstancedActorsManager* Manager = GetLiveManagerOrRaise(*InstanceData);
	if (Manager == nullptr)
	{
		return FInstancedActorsInstanceHandle();
	}
	// GetNumInstances counts the spawned entities once the manager spawned them, and InstanceTransforms is empty by then
	const int32 NumInstances = InstanceData->GetNumInstances();
	if (NumInstances == 0)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s has no instances"), *InstanceData->GetPathName()));
		return FInstancedActorsInstanceHandle();
	}
	// the clamp keeps the index constructor's check out of reach for a data object loaded with more slots than the add path allows
	const int32 LastIndex = FMath::Min(NumInstances - 1, static_cast<int32>(FInstancedActorsInstanceIndex::INSTANCED_INDEX_MAX));
	if (Index < 0 || Index > LastIndex)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Index %d is out of range; %s has instances 0 to %d"), Index
			, *InstanceData->GetPathName(), LastIndex));
		return FInstancedActorsInstanceHandle();
	}
	return FInstancedActorsInstanceHandle(*InstanceData, FInstancedActorsInstanceIndex(Index));
}

bool UInstancedActorsEditorScriptingLibrary::DoesActorClassHaveRegisteredSettings(TSubclassOf<AActor> ActorClass, bool bIncludeSuperClasses)
{
	using namespace UE::InstancedActors::Private;
	if (ActorClass == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("ActorClass is None"));
		return false;
	}
	// the registry lookup is process-wide, so any initialized subsystem answers for every world
	UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (EditorWorld == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("There is no editor world to ask"));
		return false;
	}
	UInstancedActorsSubsystem* Subsystem = GetSubsystemOrRaise(*EditorWorld);
	return Subsystem != nullptr && Subsystem->DoesActorClassHaveRegisteredSettings(ActorClass, bIncludeSuperClasses);
}

FInstancedActorsManagerAudit UInstancedActorsEditorScriptingLibrary::GetManagerAudit(const AInstancedActorsManager* Manager)
{
	FInstancedActorsManagerAudit Audit;
	if (!IsValid(Manager))
	{
		UKismetSystemLibrary::RaiseScriptError(Manager ? FString::Printf(TEXT("%s is destroyed"), *Manager->GetPathName()) : TEXT("Manager is None"));
		return Audit;
	}
	// the counts, local bounds and settings text of AuditInstances, read through the same accessors, plus the spawn state and the world
	// bounds; the settings text is empty where the data object has not compiled settings
	Audit.bHasSpawnedEntities = Manager->HasSpawnedEntities();
	Audit.InstanceBounds = Manager->GetInstanceBounds();
	Audit.PerClass.Reserve(Manager->GetAllInstanceData().Num());
	for (UInstancedActorsData* InstanceData : Manager->GetAllInstanceData())
	{
		FInstancedActorsInstanceDataAudit& DataAudit = Audit.PerClass.AddDefaulted_GetRef();
		DataAudit.InstanceData = InstanceData;
		DataAudit.ActorClass = InstanceData->ActorClass;
		DataAudit.NumValidInstances = InstanceData->NumValidInstances;
		DataAudit.NumFreeInstances = InstanceData->GetNumFreeInstances();
		DataAudit.LocalBounds = InstanceData->Bounds;
		if (const FInstancedActorsSettings* Settings = InstanceData->GetSettingsPtr<const FInstancedActorsSettings>())
		{
			DataAudit.CompiledSettings = Settings->DebugToString();
		}
		Audit.NumValidInstances += DataAudit.NumValidInstances;
		Audit.NumFreeInstances += DataAudit.NumFreeInstances;
	}
	return Audit;
}

FInstancedActorsInstanceHandle UInstancedActorsEditorScriptingLibrary::DuplicateActorInstance(const FInstancedActorsInstanceHandle& Source)
{
	using namespace UE::InstancedActors::Private;
	if (const TOptional<FText> Refusal = FindInstanceEditRefusal(Source))
	{
		UKismetSystemLibrary::RaiseScriptError(Refusal.GetValue().ToString());
		return FInstancedActorsInstanceHandle();
	}
	AInstancedActorsManager& Manager = Source.GetManagerChecked();
	UInstancedActorsData& InstanceData = Source.GetInstanceActorDataChecked();
	if (!CanAddInstance(InstanceData))
	{
		UKismetSystemLibrary::RaiseScriptError(DescribeFullDataObject(Manager, InstanceData).ToString());
		return FInstancedActorsInstanceHandle();
	}

	// the viewport's Duplicate: the stored transform is manager-relative, so the add is not world space
	// a refused add drops this call's own record; a caller's transaction is left as it is
	const bool bOwnsTransaction = GEditor && !GEditor->IsTransactionActive();
	FScopedTransaction Transaction(NSLOCTEXT("InstancedActors", "DuplicateActorInstanceTransaction", "Duplicate Instanced Actor Instance"));
	Manager.Modify();
	InstanceData.Modify();
	// copied first: AddInstance appends to the array the reference would point into
	const FTransform SourceTransform = InstanceData.InstanceTransforms[Source.GetIndex()];
	const FInstancedActorsInstanceHandle Duplicate = InstanceData.AddInstance(SourceTransform, /*bWorldSpace*/false);
	if (!Duplicate.IsValid())
	{
		if (bOwnsTransaction)
		{
			Transaction.Cancel();
		}
		UKismetSystemLibrary::RaiseScriptError(FText::Format(NSLOCTEXT("InstancedActors", "CantDuplicate_AddFailed"
			, "Could not add a copy of instance {0} to {1}")
			, FText::FromString(Source.GetDebugName()), FText::FromString(Manager.GetPathName())).ToString());
	}
	return Duplicate;
}

TArray<AInstancedActorsManager*> UInstancedActorsEditorScriptingLibrary::ConvertActorsToInstancedActors(const TArray<AActor*>& Actors, ULevel* Level)
{
	TValueOrError<TArray<AInstancedActorsManager*>, FText> Result = UE::InstancedActors::Private::ConvertActorsToInstancedActors(Actors, Level);
	if (Result.HasError())
	{
		UKismetSystemLibrary::RaiseScriptError(Result.GetError().ToString());
		return TArray<AInstancedActorsManager*>();
	}
	return Result.StealValue();
}

TArray<AActor*> UInstancedActorsEditorScriptingLibrary::ConvertInstancedActorsToActors(const TArray<AInstancedActorsManager*>& Managers
	, ULevel* Level)
{
	TValueOrError<TArray<AActor*>, FText> Result = UE::InstancedActors::Private::ConvertInstancedActorsToActors(Managers, Level);
	if (Result.HasError())
	{
		UKismetSystemLibrary::RaiseScriptError(Result.GetError().ToString());
		return TArray<AActor*>();
	}
	return Result.StealValue();
}

TArray<FInstancedActorsInstanceHandle> UInstancedActorsEditorScriptingLibrary::GetSelectedInstances()
{
	using namespace UE::InstancedActors::Private;
	TArray<FInstancedActorsInstanceHandle> Instances;
	if (const UTypedElementSelectionSet* SelectionSet = GetLevelEditorSelectionSet())
	{
		TSet<FInstancedActorsInstanceHandle> Seen;
		for (const FTypedElementHandle& Element : SelectionSet->GetSelectedElementHandles())
		{
			FSMInstanceId InstanceId;
			const AInstancedActorsManager* Manager = ManagerFromElement(Element, InstanceId);
			// a multi-mesh class has one preview element per component for the same instance
			const FInstancedActorsInstanceHandle Handle = Manager ? FindInstanceHandleForSMInstance(*Manager, InstanceId)
				: FInstancedActorsInstanceHandle();
			if (Handle.IsValid())
			{
				bool bSeen = false;
				Seen.Add(Handle, &bSeen);
				if (!bSeen)
				{
					Instances.Add(Handle);
				}
			}
		}
	}
	return Instances;
}

FInstancedActorsInstanceHandle UInstancedActorsEditorScriptingLibrary::GetInstanceFromElementHandle(const FScriptTypedElementHandle& ElementHandle)
{
	using namespace UE::InstancedActors::Private;
	const FTypedElementHandle Element = ElementHandle.GetTypedElementHandle();
	if (!Element)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("ElementHandle is not set"));
		return FInstancedActorsInstanceHandle();
	}
	FSMInstanceId InstanceId;
	const AInstancedActorsManager* Manager = ManagerFromElement(Element, InstanceId);
	if (Manager == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("ElementHandle is not an Instanced Actors instance"));
		return FInstancedActorsInstanceHandle();
	}
	const FInstancedActorsInstanceHandle Handle = FindInstanceHandleForSMInstance(*Manager, InstanceId);
	if (!Handle.IsValid())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("ElementHandle names no live instance of %s"), *Manager->GetPathName()));
	}
	return Handle;
}

void UInstancedActorsEditorScriptingLibrary::SelectInstances(const TArray<FInstancedActorsInstanceHandle>& Instances, bool bAppend)
{
	using namespace UE::InstancedActors::Private;
	if (!SMInstanceElementDataUtil::SMInstanceElementsEnabled())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Static mesh instance selection is disabled; set TypedElements.EnableSMInstanceElements 1"));
		return;
	}
	UTypedElementSelectionSet* SelectionSet = GetLevelEditorSelectionSet();
	if (SelectionSet == nullptr)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("The level editor has no element selection set"));
		return;
	}
	TArray<FTypedElementHandle> Elements;
	Elements.Reserve(Instances.Num());
	for (int32 Index = 0; Index < Instances.Num(); ++Index)
	{
		const FInstancedActorsInstanceHandle& Handle = Instances[Index];
		// a destroyed manager is named before the liveness check reports its instances as dead
		if (const TOptional<FText> Refusal = FirstRefusal({ FindDeadManagerRefusal(Handle), FindNotLiveRefusal(Handle) }))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Instances[%d] %s"), Index, *Refusal.GetValue().ToString()));
			return;
		}
		const AInstancedActorsManager* Manager = Handle.GetManager();
		const UWorld* World = Manager->GetWorld();
		if (World->WorldType != EWorldType::Editor)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("Instances[%d] is not in an editor level; ")
				TEXT("only editor instances can be selected"), Index));
			return;
		}
		const FSMInstanceId SMInstance = FindSMInstanceForInstanceHandle(*Manager, Handle);
		if (!SMInstance)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s has no static mesh preview; ")
				TEXT("its instances cannot be selected in the viewport"), *GetNameSafe(Handle.GetInstanceActorDataChecked().ActorClass)));
			return;
		}
		// an instance already selected through any of its preview components would be selected twice
		if (!bAppend || FindSelectedPreviewElements(*SelectionSet, Handle).IsEmpty())
		{
			Elements.Add(UEngineElementsLibrary::AcquireEditorSMInstanceElementHandle(SMInstance));
		}
	}
	const FTypedElementSelectionOptions Options = FTypedElementSelectionOptions().SetAllowHidden(true).SetWarnIfLocked(false);
	if (bAppend)
	{
		SelectionSet->SelectElements(Elements, Options);
	}
	else
	{
		SelectionSet->SetSelection(Elements, Options);
	}
}

FString UInstancedActorsEditorScriptingLibrary::AuditPersistence(UWorld* World)
{
	if (!IsValid(World))
	{
		UKismetSystemLibrary::RaiseScriptError(World ? FString::Printf(TEXT("%s is destroyed"), *World->GetPathName()) : TEXT("World is None"));
		return FString();
	}
	// refused here so that the command's ensure on a non-game world is never reached from script; the entry repeats the command's text
	if (!World->IsGameWorld())
	{
		UE_VLOG(World, LogInstancedActors, Error, TEXT("IA.AuditPersistence called for non-game world"));
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("%s is not a game world; IA.AuditPersistence audits game worlds only")
			, *World->GetPathName()));
		return FString();
	}
	IConsoleObject* ConsoleObject = IConsoleManager::Get().FindConsoleObject(TEXT("IA.AuditPersistence"));
	IConsoleCommand* Command = ConsoleObject ? ConsoleObject->AsCommand() : nullptr;
	if (Command == nullptr)
	{
		UE_VLOG(World, LogInstancedActors, Error, TEXT("IA.AuditPersistence is not registered in this build"));
		UKismetSystemLibrary::RaiseScriptError(TEXT("IA.AuditPersistence is not registered in this build; ")
			TEXT("it needs text archive support and Instanced Actors debug"));
		return FString();
	}
	FStringOutputDevice Output;
	Command->Execute(TArray<FString>(), World, Output);
	// the command names its file only in its output, as "IAM Persistence Audit saved to:\n\t<path>"; it ensures on a file it could not create
	FString Path;
	if (Output.Split(TEXT("saved to:"), nullptr, &Path))
	{
		Path.TrimStartAndEndInline();
	}
	if (Path.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("IA.AuditPersistence wrote no file for %s"), *World->GetPathName()));
		return FString();
	}
	return FPaths::ConvertRelativePathToFull(Path);
}
