// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "UObject/ObjectMacros.h"
#include "UObject/UObjectGlobals.h"
#include "WorldPartition/DataLayer/DataLayerType.h"
#include "WorldPartition/DataLayer/DataLayerAsset.h"
#include "WorldPartition/DataLayer/DataLayerInstance.h"
#include "WorldPartition/DataLayer/DataLayerInstanceNames.h"
#include "WorldPartition/WorldPartitionStreamingGeneration.h"

class UDataLayerManager;
class FDataLayerInstanceDesc;
class FWorldDataLayersActorDesc;
class FWorldPartitionActorDesc;
class UActorDescContainer;
class AWorldDataLayers;

class FDataLayerUtils
{
public:
#if WITH_EDITOR
	static const TCHAR* GetDataLayerIconName(EDataLayerType DataLayerType)
	{
		static constexpr const TCHAR* IconNameByType[static_cast<int>(EDataLayerType::Size)] = { TEXT("DataLayer.Runtime") , TEXT("DataLayer.Editor"), TEXT("") };
		return IconNameByType[static_cast<uint32>(DataLayerType)];
	}

	UE_DEPRECATED(5.4, "Use ResolveDataLayerInstanceNames instead")
	static TArray<FName> ResolvedDataLayerInstanceNames(const UDataLayerManager* InDataLayerManager, const FWorldPartitionActorDesc* InActorDesc, const TArray<const FWorldDataLayersActorDesc*>& InWorldDataLayersActorDescs = TArray<const FWorldDataLayersActorDesc*>())
	{
		return ResolveDataLayerInstanceNames(InDataLayerManager, InActorDesc, InWorldDataLayersActorDescs).ToArray();
	}

	PRAGMA_DISABLE_DEPRECATION_WARNINGS

	UE_DEPRECATED(5.4, "Use IWorldPartitionActorDescInstanceView version instead")
	static bool ResolveRuntimeDataLayerInstanceNames(const UDataLayerManager* InDataLayerManager, const class FWorldPartitionActorDescView& InActorDescView, const FStreamingGenerationActorDescViewMap& ActorDescViewMap, TArray<FName>& OutRuntimeDataLayerInstanceNames) { return false; }

	UE_DEPRECATED(5.4, "This function is no longer used")
	static TArray<const FWorldDataLayersActorDesc*> FindWorldDataLayerActorDescs(const FStreamingGenerationActorDescViewMap& ActorDescViewMap) { return TArray<const FWorldDataLayersActorDesc*>(); }

	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	/**
	 * Calls Callback for each data layer instance that an actor belongs to.
	 *
	 * @param InDataLayerManager If provided, we'll try to fetch the data layer instances for the current world
	 * @param InActorDesc The actor for which we check the assigned instances
	 * @param InWorldDataLayersActorDescs List of Data Layers to consider when Data Layer Manager is not available
	 * @param Callback The function to call for each instance; only one of the two pointers will be valid
	 * @return false if we failed to resolve data layer instances
	 */
	static ENGINE_API bool ForEachDataLayerInstance(const UDataLayerManager* InDataLayerManager, const FWorldPartitionActorDesc* InActorDesc, const TArray<const FWorldDataLayersActorDesc*>& InWorldDataLayersActorDescs, TFunctionRef<void(const UDataLayerInstance*, const FDataLayerInstanceDesc*, bool /** bExternal */)> Callback);

	static ENGINE_API FDataLayerInstanceNames ResolveDataLayerInstanceNames(const UDataLayerManager* InDataLayerManager, const FWorldPartitionActorDesc* InActorDesc, const TArray<const FWorldDataLayersActorDesc*>& InWorldDataLayersActorDescs = TArray<const FWorldDataLayersActorDesc*>());

	static ENGINE_API bool ResolveRuntimeDataLayerInstanceNames(const UDataLayerManager* InDataLayerManager, const IWorldPartitionActorDescInstanceView& InActorDescView, const TArray<const FWorldDataLayersActorDesc*>& InWorldDataLayersActorDescs, FDataLayerInstanceNames& OutRuntimeDataLayerInstanceNames);

	static ENGINE_API const FDataLayerInstanceDesc* GetDataLayerInstanceDescFromInstanceName(const TArray<const FWorldDataLayersActorDesc*>& InWorldDataLayersActorDescs, const FName& DataLayerInstanceName);

	static ENGINE_API const FDataLayerInstanceDesc* GetDataLayerInstanceDescFromAssetPath(const TArray<const FWorldDataLayersActorDesc*>& InWorldDataLayersActorDescs, const FName& DataLayerAssetPath);

	static ENGINE_API bool AreWorldDataLayersActorDescsSane(const TArray<const FWorldDataLayersActorDesc*>& InWorldDataLayersActorDescs);

	static ENGINE_API FString GenerateUniqueDataLayerShortName(const UDataLayerManager* InDataLayerManager, const FString& InNewShortName);

	static ENGINE_API bool SetDataLayerShortName(UDataLayerInstance* InDataLayerInstance, const FString& InNewShortName);

	static ENGINE_API bool FindDataLayerByShortName(const UDataLayerManager* InDataLayerManager, const FString& InShortName, TSet<UDataLayerInstance*>& OutDataLayerInstances);

	static ENGINE_API bool AreDataLayerTypesCompatible(EDataLayerType ParentDataLayerType, EDataLayerType ChildDataLayerType, bool bIsParentExternalDataLayer, FText* OutReason = nullptr);

	/** Returns the load filter of a data layer instance or asset; non-runtime data layers have none. */
	template<typename T>
	static EDataLayerLoadFilter GetDataLayerLoadFilter(const T* InDataLayer)
	{
		return InDataLayer->IsClientOnly() ? EDataLayerLoadFilter::ClientOnly : InDataLayer->IsServerOnly() ? EDataLayerLoadFilter::ServerOnly : EDataLayerLoadFilter::None;
	}

	/**
	 * A client-only or server-only data layer can't be under a runtime data layer with the opposite load filter: that ancestor's state never reaches the side it loads on.
	 * An unfiltered data layer can't be under a client-only one: a server never loads a client-only data layer and clients follow the server for unfiltered ones, so it would never load in a networked game.
	 */
	static bool AreLoadFiltersCompatible(EDataLayerLoadFilter InAncestorLoadFilter, EDataLayerLoadFilter InLoadFilter)
	{
		if (InLoadFilter == EDataLayerLoadFilter::None)
		{
			return InAncestorLoadFilter != EDataLayerLoadFilter::ClientOnly;
		}
		return InAncestorLoadFilter == EDataLayerLoadFilter::None || InAncestorLoadFilter == InLoadFilter;
	}

	/**
	 * Finds the ancestor whose load filter conflicts with InDataLayer's. Non-runtime ancestors (or null entries) are skipped, as runtime state resolution skips them.
	 * An incompatible load filter anywhere up the chain is an error, nearest first, since every runtime ancestor caps the state. Otherwise an unfiltered data layer follows its nearest
	 * server-only runtime ancestor, which is a warning, since the server resolves and replicates the unfiltered state like any other.
	 */
	template<typename T>
	static const T* FindLoadFilterConflict(const T* InDataLayer, TConstArrayView<const T*> InAncestors, bool& bOutIsError)
	{
		bOutIsError = false;
		if (!InDataLayer->IsRuntime())
		{
			return nullptr;
		}
		const EDataLayerLoadFilter LoadFilter = GetDataLayerLoadFilter(InDataLayer);
		const T* FilteredAncestor = nullptr;
		for (const T* Ancestor : InAncestors)
		{
			if (!Ancestor || !Ancestor->IsRuntime())
			{
				continue;
			}
			const EDataLayerLoadFilter AncestorLoadFilter = GetDataLayerLoadFilter(Ancestor);
			if (!AreLoadFiltersCompatible(AncestorLoadFilter, LoadFilter))
			{
				bOutIsError = true;
				return Ancestor;
			}
			if (!FilteredAncestor && LoadFilter == EDataLayerLoadFilter::None && AncestorLoadFilter != EDataLayerLoadFilter::None)
			{
				FilteredAncestor = Ancestor;
			}
		}
		return FilteredAncestor;
	}

	/**
	 * Returns true if a cell should be considered client-only based on its data layer instances.
	 * When the list contains a mix of External Data Layer (EDL) and regular data layers,
	 * the EDL is skipped as long as it is not server-only (i.e. its load filter is None or ClientOnly).
	 * Only the regular data layers are tested via IsClientOnly().
	 * When the list contains a single entry (EDL or regular), its IsClientOnly() value is used directly.
	 * At most one EDL is expected in the list.
	 */
	static ENGINE_API bool IsClientOnlyFromDataLayers(const TArray<const UDataLayerInstance*>& InCellDataLayerInstances);
#endif

	static FString GetSanitizedDataLayerShortName(FString InShortName)
	{
		return InShortName.TrimStartAndEnd().Replace(TEXT("\""), TEXT(""));
	}
};
