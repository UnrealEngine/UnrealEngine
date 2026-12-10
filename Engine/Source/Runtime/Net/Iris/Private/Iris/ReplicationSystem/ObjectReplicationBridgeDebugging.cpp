// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Iris/ReplicationSystem/ObjectReplicationBridge.h"

#include "Algo/Sort.h"
#include "HAL/IConsoleManager.h"

#include "Iris/Core/IrisLog.h"
#include "Iris/Core/IrisDebugging.h"

#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/ReplicationSystem/ReplicationSystemTypes.h"
#include "Iris/ReplicationSystem/ReplicationSystemInternal.h"
#include "Iris/ReplicationSystem/ReplicationOperations.h"
#include "Iris/ReplicationSystem/ReplicationReader.h"
#include "Iris/ReplicationSystem/ReplicationWriter.h"

#include "Iris/ReplicationSystem/DeltaCompression/DeltaCompressionBaselineManager.h"

#include "Iris/ReplicationSystem/Filtering/NetObjectFilterDefinitions.h"
#include "Iris/ReplicationSystem/Filtering/NetObjectGridFilter.h"
#include "Iris/ReplicationSystem/Filtering/ReplicationFiltering.h"

#include "Iris/ReplicationSystem/Prioritization/ReplicationPrioritization.h"

#include "Iris/ReplicationState/ReplicationStateDescriptor.h"
#include "Iris/ReplicationSystem/LegacyPushModel.h"
#include "Iris/ReplicationSystem/NetRefHandleManager.h"
#include "Iris/ReplicationSystem/ObjectPollFrequencyLimiter.h"
#include "Iris/ReplicationSystem/ObjectReplicationBridgeConfig.h"
#include "Iris/ReplicationSystem/Polling/ObjectPoller.h"
#include "Iris/ReplicationSystem/ReplicationProtocol.h"

#include "Net/Core/NetBitArrayPrinter.h"
#include "Net/Core/NetHandle/NetHandleManager.h"
#include "Net/Core/Trace/NetDebugName.h"

#include "Misc/PackageName.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/ClassTree.h"
#include "UObject/CoreNet.h"
#include "UObject/UnrealType.h"

/**
 * This class contains misc console commands that log the state of different Iris systems.
 * 
 * Most cmds support common optional parameters that are listed here:
 *		RepSystemId=X => Execute the cmd on a specific ReplicationSystem. Useful in PIE
 *		WithSubObjects => Print the subobjects attached to each RootObject
 *		SortByClass => Log the rootobjects alphabetically by ClassName (usually the default)
 *		SortByNetRefHandle => Log the rootobjects by their NetRefHandle Id starting with static objects (odd Id) then dynamic objects (even Id)
 */

namespace UE::Net::Private::ObjectBridgeDebugging
{

/** 
 * Generic traits to control what and how we log debug information
 */
enum class EPrintTraits : uint32
{
	Default					= 0x0000,
	LogSubObjects			= 0x0001, // log the subobjects of each rootobject
	LogTraits				= EPrintTraits::LogSubObjects,

	SortByClass				= 0x0100, // log objects sorted by their class name
	SortByNetRefHandle		= 0x0200, // log objects sorted by netrefhandle (odd (static) first, even (dynamic) second)
	SortTraits				= EPrintTraits::SortByNetRefHandle | EPrintTraits::SortByClass
};
ENUM_CLASS_FLAGS(EPrintTraits);

/** Extracts the print traits from console arguments */
EPrintTraits FindPrintTraitsFromArgs(const TArray<FString>& Args)
{
	EPrintTraits Traits = EPrintTraits::Default;

	if (Args.FindByPredicate([](const FString& Str) { return Str.Contains(TEXT("WithSubObjects")); }))
	{
		Traits = Traits | EPrintTraits::LogSubObjects;
	}

	if (Args.FindByPredicate([](const FString& Str) { return Str.Contains(TEXT("SortByClass")); }) )
	{
		Traits = Traits | EPrintTraits::SortByClass;
	}
	else if (Args.FindByPredicate([](const FString& Str) { return Str.Contains(TEXT("SortByNetRefHandle")); }))
	{
		Traits = Traits | EPrintTraits::SortByNetRefHandle;
	}

	return Traits;
}

/**
 * Print traits to control the dynamic filter debug commands
 */
enum class EDynamicFilterPrintTraits : uint32
{
	Default							= 0x0000,
	// Print classes and what filter they will set. Includes configured classes as well as all replicated classes that have been automatically assigned a filter so far. 
	Config							= 0x0001,
	// Detect issues like non-existing classes being configured or child classes not being configured and ending up with a different filter
	IssueDetection					= 0x0002,
	// Ignore blueprint classes if filter config IssueDetection is enabled.
	SkipBPIssueDetection			= 0x0004,
	// Ignore issues related to classes whose nearest configured super class is Actor
	SkipActorChildIssueDetection	= 0x0008,

};
ENUM_CLASS_FLAGS(EDynamicFilterPrintTraits);

/** Extract dynamic filter print traits from console arguments */
EDynamicFilterPrintTraits FindDynamicFilterPrintTraitsFromArgs(const TArray<FString>& Args)
{
	EDynamicFilterPrintTraits Traits = EDynamicFilterPrintTraits::Default;

	if (Args.FindByPredicate([](const FString& Str) { return Str.Contains(TEXT("Config")); }))
	{
		Traits = Traits | EDynamicFilterPrintTraits::Config;
	}

	if (Args.FindByPredicate([](const FString& Str) { return Str.Contains(TEXT("IssueDetection")); }))
	{
		Traits = Traits | EDynamicFilterPrintTraits::IssueDetection;
	}

	if (Args.FindByPredicate([](const FString& Str) { return Str.Contains(TEXT("SkipBPIssueDetection")); }) )
	{
		Traits = Traits | EDynamicFilterPrintTraits::SkipBPIssueDetection;
	}

	if (Args.FindByPredicate([](const FString& Str) { return Str.Contains(TEXT("SkipActorChildIssueDetection")); }) )
	{
		Traits = Traits | EDynamicFilterPrintTraits::SkipActorChildIssueDetection;
	}

	return Traits;
}

/** Holds information about root objects sortable by class name */
struct FRootObjectData
{
	FInternalNetRefIndex ObjectIndex = 0;
	FNetRefHandle NetHandle;
	UObject* Instance = nullptr;
	UClass* Class = nullptr;
};

// Transform a bit array of root object indexes into an array of RootObjectData struct
void FillRootObjectArrayFromBitArray(TArray<FRootObjectData>& OutRootObjects, const FNetBitArrayView RootObjectList, FNetRefHandleManager* NetRefHandleManager)
{
	RootObjectList.ForAllSetBits([&](uint32 RootObjectIndex)
	{
		FRootObjectData Data;
		Data.ObjectIndex = RootObjectIndex;
		Data.NetHandle = NetRefHandleManager->GetNetRefHandleFromInternalIndex(RootObjectIndex);
		Data.Instance = NetRefHandleManager->GetReplicatedObjectInstance(RootObjectIndex);
		Data.Class = Data.Instance ? Data.Instance->GetClass() : nullptr;

		OutRootObjects.Emplace(MoveTemp(Data));
	});
}

void SortByClassName(TArray<FRootObjectData>& OutArray)
{
	Algo::Sort(OutArray, [](const FRootObjectData& lhs, const FRootObjectData& rhs)
	{
		if (lhs.Class == rhs.Class) { return false; }
		if (!lhs.Class) { return false; }
		if (!rhs.Class) { return true; }
		return lhs.Class->GetName() < rhs.Class->GetName();
	});
}

void SortByNetRefHandle(TArray<FRootObjectData>& OutArray)
{
	// Sort static objects first (odds) then dynamic ones second (evens)
	Algo::Sort(OutArray, [](const FRootObjectData& lhs, const FRootObjectData& rhs)
	{
		if (lhs.NetHandle == rhs.NetHandle) { return false; }
		if (!lhs.NetHandle.IsValid()) { return false; }
		if (!rhs.NetHandle.IsValid()) { return true; }
		if (lhs.NetHandle.IsStatic() && rhs.NetHandle.IsDynamic()) { return false; }
		if (lhs.NetHandle.IsDynamic() && rhs.NetHandle.IsStatic()) { return true; }
		return lhs.NetHandle < rhs.NetHandle;
	});
}

/** Sort the array with the selected trait. If no traits were selected, sort via the default one */
void SortViaTrait(TArray<FRootObjectData>& OutArray, EPrintTraits ArgTraits, EPrintTraits DefaultTraits)
{
	EPrintTraits SelectedTrait = ArgTraits & EPrintTraits::SortTraits;
	if (SelectedTrait == EPrintTraits::Default)
	{
		SelectedTrait = DefaultTraits;
	}

	switch(SelectedTrait)
	{
		case EPrintTraits::SortByClass: SortByClassName(OutArray);  break;
		case EPrintTraits::SortByNetRefHandle: SortByNetRefHandle(OutArray); break;
	}
}

/** Print all the protocols of the default state of an object (so it's CDO/Archetype baseline) */
void PrintDefaultNetObjectState(UReplicationSystem* ReplicationSystem, uint32 ConnectionId, const FReplicationFragments& RegisteredFragments, FStringBuilderBase& StringBuilder)
{
	FReplicationSystemInternal* ReplicationSystemInternal = ReplicationSystem->GetReplicationSystemInternal();

	// Setup Context
	FInternalNetSerializationContext InternalContext;
	FInternalNetSerializationContext::FInitParameters InternalContextInitParams;
	InternalContextInitParams.ReplicationSystem = ReplicationSystem;
	InternalContextInitParams.PackageMap = ReplicationSystemInternal->GetIrisObjectReferencePackageMap();
	InternalContextInitParams.ObjectResolveContext.RemoteNetTokenStoreState = ReplicationSystem->GetNetTokenStore()->GetRemoteNetTokenStoreState(ConnectionId);
	InternalContextInitParams.ObjectResolveContext.ConnectionId = ConnectionId;
	InternalContext.Init(InternalContextInitParams);

	FNetSerializationContext NetSerializationContext;
	NetSerializationContext.SetInternalContext(&InternalContext);
	NetSerializationContext.SetLocalConnectionId(ConnectionId);

	FReplicationInstanceOperations::OutputInternalDefaultStateToString(NetSerializationContext, StringBuilder, RegisteredFragments);
	FReplicationInstanceOperations::OutputInternalDefaultStateMemberHashesToString(ReplicationSystem, StringBuilder, RegisteredFragments);
}

void RemoteProtocolMismatchDetected(TMap<FObjectKey, bool>& ArchetypesAlreadyPrinted, UReplicationSystem* ReplicationSystem, uint32 ConnectionId, const FReplicationFragments& RegisteredFragments, const UObject* ArchetypeOrCDOKey, const UObject* InstancePtr, FDebugCDOState* OutCDOState)
{
	if (UE_LOG_ACTIVE(LogIris, Error))
	{
		// Only print the CDO state once
		if (ArchetypesAlreadyPrinted.Find(FObjectKey(ArchetypeOrCDOKey)) == nullptr)
		{
			ArchetypesAlreadyPrinted.Add(FObjectKey(ArchetypeOrCDOKey), true);

			if (OutCDOState)
			{
				// Caller will diff the structured state
				FReplicationInstanceOperations::BuildInternalDefaultState(ReplicationSystem, RegisteredFragments, *OutCDOState);
			}
			else
			{
				TStringBuilder<4096> StringBuilder;
				PrintDefaultNetObjectState(ReplicationSystem, ConnectionId, RegisteredFragments, StringBuilder);
				UE_LOGF(LogIris, Error, "Printing replication state of CDO %ls used for %ls:\n%ls", *GetNameSafe(ArchetypeOrCDOKey), *GetNameSafe(InstancePtr), StringBuilder.ToString());
			}
		}
	}
}
/**
 * Find the replication system from console arguments: 'RepSystemId=0...'
 */
UReplicationSystem* FindReplicationSystemFromArg(const TArray<FString>& Args)
{
	uint32 RepSystemId = 0;

	// If the ReplicationSystemId was specified
	if (const FString* ArgRepSystemId = Args.FindByPredicate([](const FString& Str) { return Str.Contains(TEXT("RepSystemId=")); }))
	{
		FParse::Value(**ArgRepSystemId, TEXT("RepSystemId="), RepSystemId);
	}

	return UE::Net::GetReplicationSystem(RepSystemId);
}


FString PrintNetObject(FNetRefHandleManager* NetRefHandleManager, FInternalNetRefIndex ObjectIndex)
{
	using namespace UE::Net;
	using namespace UE::Net::Private;

	FNetRefHandle NetRefHandle = NetRefHandleManager->GetNetRefHandleFromInternalIndex(ObjectIndex);
	const FNetRefHandleManager::FReplicatedObjectData& NetObjectData = NetRefHandleManager->GetReplicatedObjectDataNoCheck(ObjectIndex);
	UObject* ObjectPtr = NetRefHandleManager->GetReplicatedObjectInstance(ObjectIndex);

	return FString::Printf(TEXT("%s %s (InternalIndex: %u) (%s)"), 
		(NetObjectData.SubObjectRootIndex == InvalidInternalNetRefIndex) ? TEXT("RootObject"):TEXT("SubObject"),
		*GetNameSafe(ObjectPtr), ObjectIndex, *NetRefHandle.ToString()
	);
}

struct FLogContext
{
	// Mandatory parameters
	FNetRefHandleManager* NetRefHandleManager = nullptr;
	const TArray<FRootObjectData>& RootObjectArray;

	// Optional parameters
	TFunction<FString(FInternalNetRefIndex ObjectIndex)> OptionalObjectPrint;

	// Stats
	uint32 NumRootObjects = 0;
	uint32 NumSubObjects = 0;
};

void LogRootObjectList(FLogContext& LogContext, bool bLogSubObjects)
{
	using namespace UE::Net;
	using namespace UE::Net::Private;

	FNetRefHandleManager* NetRefHandleManager = LogContext.NetRefHandleManager;

	for (const FRootObjectData& RootObject : LogContext.RootObjectArray)
	{
		UE_LOGF(LogIris, Display, "%ls %ls", *PrintNetObject(NetRefHandleManager, RootObject.ObjectIndex), LogContext.OptionalObjectPrint ? *LogContext.OptionalObjectPrint(RootObject.ObjectIndex) : TEXT(""));

		LogContext.NumRootObjects++;

		if (bLogSubObjects)
		{
			TArrayView<const FInternalNetRefIndex> SubObjects = NetRefHandleManager->GetSubObjects(RootObject.ObjectIndex);
			for (FInternalNetRefIndex SubObjectIndex : SubObjects)
			{
				UE_LOGF(LogIris, Display, "\t%ls %ls", *PrintNetObject(NetRefHandleManager, SubObjectIndex), LogContext.OptionalObjectPrint ? *LogContext.OptionalObjectPrint(SubObjectIndex) : TEXT(""));

				LogContext.NumSubObjects++;
			}
		}
	};
}

void LogViaTrait(FLogContext& LogContext, EPrintTraits ArgTraits, EPrintTraits DefaultTraits)
{
	EPrintTraits SelectedTrait = ArgTraits & EPrintTraits::LogTraits;
	if (SelectedTrait == EPrintTraits::Default)
	{
		SelectedTrait = DefaultTraits & EPrintTraits::LogTraits;
	}

	const bool bLogSubObjects = (SelectedTrait & EPrintTraits::LogSubObjects) != EPrintTraits::Default;
	LogRootObjectList(LogContext, bLogSubObjects);	
}

/** 
 * Returns a list of NetRefHandles of replicated objects from console arguments
 */
TArray<FNetRefHandle> FindNetRefHandlesFromArg(UReplicationSystem* RepSystem, const TArray<FString>& Args)
{
	//TODO: Add more ways to find objects FindByInternalIndex, FindByPtr, etc.

	TArray<FNetRefHandle> NetRefHandles;
	 
	const FNetRefHandleManager&  NetRefHandleManager = RepSystem->GetReplicationSystemInternal()->GetNetRefHandleManager();

	if (const FString* FindByClass = Args.FindByPredicate([](const FString& Str) { return Str.Contains(TEXT("FindByClass=")); }))
	{
		FString ClassNameToFind;
		FParse::Value(**FindByClass, TEXT("FindByClass="), ClassNameToFind);

		for (const auto& MapIt : NetRefHandleManager.GetReplicatedHandles())
		{
			const FInternalNetRefIndex InternalIndex = NetRefHandleManager.GetInternalIndex(MapIt.Key);
			UObject* ReplicatedObject = NetRefHandleManager.GetReplicatedObjectInstance(InternalIndex);
			if (IsValid(ReplicatedObject))
			{
				for (const UClass* Class = ReplicatedObject->GetClass(); Class; Class = Class->GetSuperClass())
				{
					const FString ClassName = Class->GetPathName();
					if (ClassName.Contains(ClassNameToFind))
					{
						// Found it
						NetRefHandles.Emplace(MapIt.Key);
						break;
					}
				}
			}
		}
	}

	if (const FString* FindByName = Args.FindByPredicate([](const FString& Str) { return Str.Contains(TEXT("FindByName=")); }))
	{
		FString ObjectNameToFind;
		FParse::Value(**FindByName, TEXT("FindByName="), ObjectNameToFind);

		TArray<UObject*> FoundObjects;

		for (FThreadSafeObjectIterator It; It; ++It)
		{
			UObject* Object = *It;

			if (!IsValid(Object) || Object->HasAnyFlags(RF_ArchetypeObject | RF_ClassDefaultObject))
			{
				continue;
			}

			const FString FullName = Object->GetName();
			if (FullName.Contains(ObjectNameToFind))
			{
				FoundObjects.Emplace(Object);
			}
		}

		// Add the NetRefHandles of replicated objects matching the name
		for (UObject* FoundObject : FoundObjects)
		{
			const FNetRefHandle NetHandle = RepSystem->GetReplicationBridge()->GetReplicatedRefHandle(FoundObject);
			if (NetHandle.IsValid())
			{
				NetRefHandles.Emplace(NetHandle);
			}
			else
			{
				// TODO: add a flag to export objects that are not replicated but name match
			}
		}
	}
	
	if (const FString* FindById = Args.FindByPredicate([](const FString& Str) { return Str.Contains(TEXT("FindById=")); }))
	{
		FString IdSubString;
		constexpr bool bShouldStopOnSeperator = false;
		FParse::Value(**FindById, TEXT("FindById="), IdSubString, bShouldStopOnSeperator);

		TArray<FString> StringIds;
		IdSubString.ParseIntoArray(StringIds, TEXT(","));

		for (FString& StringId : StringIds)
		{
			StringId.TrimStartAndEndInline();
			const int64 HandleId = FCString::Atoi64(*StringId);
			if (HandleId < 0 || static_cast<uint64>(HandleId) > FNetRefHandle::MaxId)
			{
				continue;
			}
			const FNetRefHandle Handle = FNetRefHandleManager::MakeNetRefHandle(HandleId, RepSystem->GetId());
			if (NetRefHandleManager.GetInternalIndex(Handle) != InvalidInternalNetRefIndex)
			{
				NetRefHandles.Emplace(Handle);
			}
		}
	}

	return NetRefHandles;
}

/**
 * Fills OutObjectsToPrint from the FindBy* console arguments; it stays empty when there are none.
 * Returns false when FindBy* arguments were given but matched no replicated object.
 */
bool FindObjectsToPrintFromArgs(UReplicationSystem* RepSystem, const TArray<FString>& Args, TArray<FNetRefHandle>& OutObjectsToPrint)
{
	const bool bHasFindByArg = Args.ContainsByPredicate([](const FString& Str) { return Str.Contains(TEXT("FindByClass=")) || Str.Contains(TEXT("FindByName=")) || Str.Contains(TEXT("FindById=")); });
	if (!bHasFindByArg)
	{
		return true;
	}

	OutObjectsToPrint = FindNetRefHandlesFromArg(RepSystem, Args);
	if (OutObjectsToPrint.IsEmpty())
	{
		UE_LOGF(LogIris, Display, "No replicated objects match the FindBy* params.");
		return false;
	}

	return true;
}

/** Keeps the root objects that are in ObjectsToKeep or own a subobject in it. Keeps all of them when ObjectsToKeep is empty. */
void FilterRootObjectArray(TArray<FRootObjectData>& RootObjects, TConstArrayView<FNetRefHandle> ObjectsToKeep, const FNetRefHandleManager* NetRefHandleManager)
{
	if (ObjectsToKeep.IsEmpty())
	{
		return;
	}

	TSet<FInternalNetRefIndex> RootIndicesToKeep;
	for (const FNetRefHandle Handle : ObjectsToKeep)
	{
		const FInternalNetRefIndex ObjectIndex = NetRefHandleManager->GetInternalIndex(Handle);
		if (ObjectIndex != InvalidInternalNetRefIndex)
		{
			const FInternalNetRefIndex RootIndex = NetRefHandleManager->GetReplicatedObjectDataNoCheck(ObjectIndex).SubObjectRootIndex;
			RootIndicesToKeep.Add(RootIndex != InvalidInternalNetRefIndex ? RootIndex : ObjectIndex);
		}
	}

	RootObjects.RemoveAll([&RootIndicesToKeep](const FRootObjectData& RootObject) { return !RootIndicesToKeep.Contains(RootObject.ObjectIndex); });
}

} // end namespace UE::Net::Private::ObjectBridgeDebugging

// --------------------------------------------------------------------------------------------------------------------------------------------
// Debug commands
// --------------------------------------------------------------------------------------------------------------------------------------------

//-----------------------------------------------
FAutoConsoleCommand ObjectBridgePrintDynamicFilterConfig(
	TEXT("Net.Iris.PrintDynamicFilterClassConfig"), 
	TEXT("Prints the dynamic filter config of each class to LogIrisFilterConfig. Classes with their own filter config come first, then classes that took their filter from a super class or the default spatial filter.")
	TEXT(" OptionalParams: RepSystemId=X IssueDetection SkipBPIssueDetection SkipActorChildIssueDetection"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray< FString >& Args)
{
	using namespace UE::Net::Private::ObjectBridgeDebugging;

	UReplicationSystem* RepSystem = FindReplicationSystemFromArg(Args);
	if (!RepSystem)
	{
		UE_LOGF(LogIris, Error, "Could not find ReplicationSystem.");
		return;
	}

	UObjectReplicationBridge* ObjectBridge = RepSystem->GetReplicationBridge();
	if (!ObjectBridge)
	{
		UE_LOGF(LogIris, Error, "Could not find ObjectReplicationBridge.");
		return;
	}

	const EDynamicFilterPrintTraits PrintTraits = EDynamicFilterPrintTraits::Config | FindDynamicFilterPrintTraitsFromArgs(Args);
	ObjectBridge->PrintDynamicFilterClassConfig(static_cast<uint32>(PrintTraits));
}));

FAutoConsoleCommand ObjectBridgePrintDynamicFilterConfigIssues(
	TEXT("Net.Iris.PrintDynamicFilterClassConfigIssues"), 
	TEXT("Prints potential issues with the class filter config, including unknown filter names and profiles. Optional argument SkipBPIssueDetection will ignore blueprint classes. Optional argument SkipActorChildIssueDetection will ignore issues related to classes whose nearest configured super class is Actor."), 
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray< FString >& Args)
{
	using namespace UE::Net::Private::ObjectBridgeDebugging;

	UReplicationSystem* RepSystem = FindReplicationSystemFromArg(Args);
	if (!RepSystem)
	{
		UE_LOGF(LogIris, Error, "Could not find ReplicationSystem.");
		return;
	}

	UObjectReplicationBridge* ObjectBridge = RepSystem->GetReplicationBridge();
	if (!ObjectBridge)
	{
		UE_LOGF(LogIris, Error, "Could not find ObjectReplicationBridge.");
		return;
	}

	const EDynamicFilterPrintTraits PrintTraits = EDynamicFilterPrintTraits::IssueDetection | FindDynamicFilterPrintTraitsFromArgs(Args);
	ObjectBridge->PrintDynamicFilterClassConfig(static_cast<uint32>(PrintTraits));
}));

void UObjectReplicationBridge::PrintDynamicFilterClassConfig(uint32 ArgTraits)
{
	using namespace UE::Net;
	using namespace UE::Net::Private::ObjectBridgeDebugging;

	const UReplicationSystem* RepSystem = GetReplicationSystem();

	UE_LOGF(LogIrisFilterConfig, Display, "");

	const EDynamicFilterPrintTraits PrintTraits = static_cast<EDynamicFilterPrintTraits>(ArgTraits);
	if (EnumHasAnyFlags(PrintTraits, EDynamicFilterPrintTraits::Config))
	{
		UE_LOGF(LogIrisFilterConfig, Display, "### Begin Default Dynamic Filter Class Config ###");
		{
			TMap<FName, FClassFilterInfo> SortedClassConfig = ClassesWithDynamicFilter;
			SortedClassConfig.KeyStableSort([](FName lhs, FName rhs) { return lhs.Compare(rhs) < 0; });

			UE_LOGF(LogIrisFilterConfig, Display, "Configured classes:");
			for (const TPair<FName, FClassFilterInfo>& Pair : SortedClassConfig)
			{
				if (Pair.Value.bIsConfigured)
				{
					UE_LOGF(LogIrisFilterConfig, Display, "\t%ls -> %ls FilterProfile=%ls ForceEnableOnAllInstances=%ls", *Pair.Key.ToString(), *RepSystem->GetFilterName(Pair.Value.FilterHandle).ToString(),
						*Pair.Value.FilterProfile.ToString(), Pair.Value.bForceEnable ? TEXT("true") : TEXT("false"));
				}
			}

			UE_LOGF(LogIrisFilterConfig, Display, "Classes resolved so far from a configured super class or the default spatial filter rules:");
			for (const TPair<FName, FClassFilterInfo>& Pair : SortedClassConfig)
			{
				if (!Pair.Value.bIsConfigured)
				{
					UE_LOGF(LogIrisFilterConfig, Display, "\t%ls -> %ls FilterProfile=%ls", *Pair.Key.ToString(), *RepSystem->GetFilterName(Pair.Value.FilterHandle).ToString(), *Pair.Value.FilterProfile.ToString());
				}
			}
		}
		UE_LOGF(LogIrisFilterConfig, Display, "### End Default Dynamic Filter Class Config ###");
	}

	if (EnumHasAnyFlags(PrintTraits, EDynamicFilterPrintTraits::IssueDetection))
	{
		UE_LOGF(LogIrisFilterConfig, Display, "### Begin Dynamic Filter Class Config Issue Detection ###");
		{
			const UObjectReplicationBridgeConfig* BridgeConfig = UObjectReplicationBridgeConfig::GetConfig();

			// Guard ClassesWithDynamicFilter. We want to use regular functions to validate the setup
			TGuardValue<TMap<FName, FClassFilterInfo>> GuardClassesWithDynamicFilter(ClassesWithDynamicFilter, TMap<FName, FClassFilterInfo>());

			const FName DefaultSpatialFilterNameFromConfig = BridgeConfig->GetDefaultSpatialFilterName();
			if (!DefaultSpatialFilterNameFromConfig.IsNone() && ReplicationSystem->GetFilterHandle(DefaultSpatialFilterNameFromConfig) == InvalidNetObjectFilterHandle)
			{
				UE_LOGF(LogIrisFilterConfig, Warning, "\tDefaultSpatialFilterName %ls is not a registered filter, so classes without a filter config get no spatial filter.", *DefaultSpatialFilterNameFromConfig.ToString());
			}

			// Populate ClassesWithDynamicFilter with the user config. A later entry for the same class replaces an earlier one.
			TConstArrayView<FObjectReplicationBridgeFilterConfig> FilterConfigs = BridgeConfig->GetFilterConfigs();
			TMap<FName, int32> LastFilterConfigIndexPerClass;
			for (int32 FilterConfigIndex = 0; FilterConfigIndex < FilterConfigs.Num(); ++FilterConfigIndex)
			{
				const FObjectReplicationBridgeFilterConfig& FilterConfig = FilterConfigs[FilterConfigIndex];
				ClassesWithDynamicFilter.Add(FilterConfig.ClassName, MakeClassFilterInfo(FilterConfig));
				LastFilterConfigIndexPerClass.Add(FilterConfig.ClassName, FilterConfigIndex);
			}

			for (const TPair<FName, int32>& Pair : LastFilterConfigIndexPerClass)
			{
				const FObjectReplicationBridgeFilterConfig& FilterConfig = FilterConfigs[Pair.Value];
				const FClassFilterInfo& FilterInfo = ClassesWithDynamicFilter.FindChecked(Pair.Key);
				if (!FilterConfig.DynamicFilterName.IsNone() && FilterInfo.FilterHandle == InvalidNetObjectFilterHandle)
				{
					UE_LOGF(LogIrisFilterConfig, Warning, "\tClass %ls uses DynamicFilterName %ls, which is not a registered filter, so the class gets no dynamic filter.", *FilterConfig.ClassName.ToString(), *FilterConfig.DynamicFilterName.ToString());
				}
				else if (!FilterConfig.FilterProfile.IsNone())
				{
					const UNetObjectGridFilter* GridFilter = Cast<UNetObjectGridFilter>(RepSystem->GetFilter(FilterConfig.DynamicFilterName));
					if (GridFilter && !GridFilter->HasFilterProfile(FilterConfig.FilterProfile))
					{
						UE_LOGF(LogIrisFilterConfig, Warning, "\tClass %ls uses FilterProfile %ls, which filter %ls does not define in its FilterProfiles.", *FilterConfig.ClassName.ToString(), *FilterConfig.FilterProfile.ToString(), *FilterConfig.DynamicFilterName.ToString());
					}
				}
			}

			// Populate a class tree in order to be able to more easily traverse classes top down and stop validating on subclasses with specific filter configs.
			FClassTree FilterConfigClassTree(UObject::StaticClass());
			if (!ClassesWithDynamicFilter.IsEmpty())
			{
				TArray<UObject*> Classes;
				Classes.Reserve(128*1024);
				constexpr bool bIncludeDerivedClasses = true;
				GetObjectsOfClass(UClass::StaticClass(), Classes, bIncludeDerivedClasses, RF_ClassDefaultObject, GetObjectIteratorDefaultInternalExclusionFlags(EInternalObjectFlags::None));
				if (EnumHasAnyFlags(PrintTraits, EDynamicFilterPrintTraits::SkipBPIssueDetection))
				{
					for (UObject* Object : Classes)
					{
						UClass* Class = static_cast<UClass*>(Object);
						if (Class->HasAnyClassFlags(CLASS_Native))
						{
							FilterConfigClassTree.AddClass(Class);
						}
					}
				}
				else
				{
					for (UObject* Object : Classes)
					{
						UClass* Class = static_cast<UClass*>(Object);
						FilterConfigClassTree.AddClass(Class);
					}
				}
			}

			// Iterate over class filter configs and see if we can find issues with it.
			TSet<UClass*> ClassesWithConfig;
			TSet<UClass*> ValidatedClasses;
			TArray<const FClassTree*> ClassesToValidate;
			TArray<const FClassTree*> ClassesToValidateNext;
			const bool bSkipActorChildIssues = EnumHasAnyFlags(PrintTraits, EDynamicFilterPrintTraits::SkipActorChildIssueDetection);

			// Store all classes with config for easy validation termination of subclass trees
			for (const FObjectReplicationBridgeFilterConfig& FilterConfig : BridgeConfig->GetFilterConfigs())
			{
				const FString& ClassName = FilterConfig.ClassName.ToString();

				constexpr UObject* ClassOuter = nullptr;
				// Filter configs can name Blueprint classes, which are UBlueprintGeneratedClass rather than exactly UClass, so don't use ExactClass.
				UClass* Class = Cast<UClass>(StaticFindObject(UClass::StaticClass(), ClassOuter, ToCStr(ClassName), EFindObjectFlags::None));
				if (Class)
				{
					ClassesWithConfig.Add(Class);
				}
				else if (const FString PackageName = FPackageName::ObjectPathToPackageName(ClassName); !FindPackage(nullptr, *PackageName) && FPackageName::DoesPackageExist(PackageName))
				{
					UE_LOGF(LogIrisFilterConfig, Display, "\tCan't find class %ls. Its package %ls exists but isn't loaded, so the class and its subclasses were not checked.", ToCStr(ClassName), *PackageName);
				}
				else
				{
					UE_LOGF(LogIrisFilterConfig, Warning, "\tCan't find class %ls.", ToCStr(ClassName));
				}
			}

			// Validate classes in top down order
			TArray<UClass*> RootClassProspects;
			bool bAlreadyValidated = false;
			for (UClass* Class : ClassesWithConfig)
			{
				if (ValidatedClasses.Find(Class))
				{
					continue;
				}

				// Iterate over super classes and see if any has an explicit filter config
				RootClassProspects.Reset();
				RootClassProspects.Add(Class);
				for (UClass* SuperClass = Class->GetSuperClass(); SuperClass; SuperClass = SuperClass->GetSuperClass())
				{
					if (ClassesWithConfig.Find(SuperClass))
					{
						RootClassProspects.Add(SuperClass);
					}
				}

				UClass* ClassToValidate = RootClassProspects.Last();
				ValidatedClasses.FindOrAdd(ClassToValidate, &bAlreadyValidated);
				if (bAlreadyValidated)
				{
					continue;
				}

				const FClassTree* ClassTreeToValidate = FilterConfigClassTree.FindNode(ClassToValidate);
				if (ClassTreeToValidate)
				{
					constexpr bool bRecurse = false;
					ClassTreeToValidate->GetChildClasses(ClassesToValidate, bRecurse);
				}

				while (!ClassesToValidate.IsEmpty())
				{
					for (const FClassTree* ChildClassTree : ClassesToValidate)
					{
						if (!ChildClassTree)
						{
							continue;
						}

						UClass* ChildClass = ChildClassTree->GetClass();

						ValidatedClasses.FindOrAdd(ChildClass, &bAlreadyValidated);
						if (bAlreadyValidated)
						{
							continue;
						}

						// Validate classes that are replicated by default
						bool bShouldValidateChildClasses = true;
						if (IsClassReplicatedByDefault(ChildClass))
						{
							constexpr bool bRequireForceEnabled = false;
							FName FilterProfile;
							const FNetObjectFilterHandle ChildClassFilter = GetDynamicFilter(ChildClass, bRequireForceEnabled, FilterProfile);

							// If the child class doesn't have an explicit config make sure its closest parent class with a config uses the same filter
							bShouldValidateChildClasses = ClassesWithConfig.Contains(ChildClass);
							if (!bShouldValidateChildClasses)
							{
								for (UClass* SuperClass = ChildClass->GetSuperClass(); SuperClass; SuperClass = SuperClass->GetSuperClass())
								{
									// GetDynamicFilter caches the classes it resolves in ClassesWithDynamicFilter, so only explicitly configured classes count here.
									if (!ClassesWithConfig.Contains(SuperClass))
									{
										continue;
									}

									const FName SuperClassPath = GetConfigClassPathName(SuperClass);
									if (const FClassFilterInfo* SuperClassFilterInfo = ClassesWithDynamicFilter.Find(SuperClassPath))
									{
										if (SuperClassFilterInfo->FilterHandle == ChildClassFilter || (bSkipActorChildIssues && SuperClass->GetFName() == NAME_Actor))
										{
											bShouldValidateChildClasses = true;
										}
										else
										{
											// Log a message and don't recurse into child classes
											UE_LOGF(LogIrisFilterConfig, Display, "Child class %ls uses a different filter than its closest configured super class %ls. Child class filter: %ls Parent class filter: %ls. Recommend adding an explicit filter config.", ToCStr(GetConfigClassPathName(ChildClass).ToString()), ToCStr(SuperClassPath.ToString()), ToCStr(RepSystem->GetFilterName(ChildClassFilter).ToString()), ToCStr(RepSystem->GetFilterName(SuperClassFilterInfo->FilterHandle).ToString()));
										}
										break;
									}
								}
							}
						}

						// Don't traverse subclasses to classes with potential issues.
						if (bShouldValidateChildClasses)
						{
							TArray<const FClassTree*> ChildClasses;
							constexpr bool bRecurse = false;
							ChildClassTree->GetChildClasses(ChildClasses, bRecurse);
							ClassesToValidateNext.Append(ChildClasses);
						}
					}

					Swap(ClassesToValidate, ClassesToValidateNext);
					ClassesToValidateNext.Reset();
				}
			}
		}
		UE_LOGF(LogIrisFilterConfig, Display, "### End Dynamic Filter Class Config Issue Detection ###");
	}
}

//-----------------------------------------------
FAutoConsoleCommand ObjectBridgePrintPrioritizerConfig(
	TEXT("Net.Iris.PrintPrioritizerConfig"),
	TEXT("Prints the prioritizers with their config values and the class to prioritizer mapping in use. OptionalParams: RepSystemId=X"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
{
	using namespace UE::Net::Private::ObjectBridgeDebugging;

	UReplicationSystem* RepSystem = FindReplicationSystemFromArg(Args);
	if (!RepSystem)
	{
		UE_LOGF(LogIris, Error, "Could not find ReplicationSystem.");
		return;
	}

	UObjectReplicationBridge* ObjectBridge = RepSystem->GetReplicationBridge();
	if (!ObjectBridge)
	{
		UE_LOGF(LogIris, Error, "Could not find ObjectReplicationBridge.");
		return;
	}

	ObjectBridge->PrintPrioritizerConfig();
}));

//-----------------------------------------------
FAutoConsoleCommand ObjectBridgePrintReplicatedObjects(
	TEXT("Net.Iris.PrintReplicatedObjects"), 
	TEXT("Prints all objects registered for replication, regardless of filtering or relevancy.")
	TEXT(" OptionalParams: RepSystemId=X WithSubObjects (adds each root object's subobjects) SortByClass|SortByNetRefHandle")
	TEXT(" FindByName=<name substring> FindByClass=<class path substring, includes super classes> FindById=<NetRefHandle ids> (only root objects that match any of them or own a matching subobject)"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray< FString >& Args)
{
	using namespace UE::Net::Private::ObjectBridgeDebugging;

	UReplicationSystem* RepSystem = FindReplicationSystemFromArg(Args);
	if (RepSystem)
	{
		if (UObjectReplicationBridge* ObjectBridge = RepSystem->GetReplicationBridge())
		{
			TArray<UE::Net::FNetRefHandle> ObjectsToPrint;
			if (FindObjectsToPrintFromArgs(RepSystem, Args, ObjectsToPrint))
			{
				EPrintTraits ArgTraits = FindPrintTraitsFromArgs(Args);
				ObjectBridge->PrintReplicatedObjects((uint32)ArgTraits, ObjectsToPrint);
			}
		}
	}
}));

void UObjectReplicationBridge::PrintReplicatedObjects(uint32 ArgTraits, TConstArrayView<FNetRefHandle> ObjectsToPrint) const
{
	using namespace UE::Net;
	using namespace UE::Net::Private;
	using namespace UE::Net::Private::ObjectBridgeDebugging;

	UE_LOGF(LogIris, Display, "################ Start Printing ALL Replicated Objects ################");
	UE_LOGF(LogIris, Display, "");

	uint32 TotalRootObjects = 0;
	uint32 TotalSubObjects = 0;

	FNetBitArray RootObjects;
	RootObjects.Init(NetRefHandleManager->GetCurrentMaxInternalNetRefIndex());
	FNetBitArrayView RootObjectsView = MakeNetBitArrayView(RootObjects);
	RootObjectsView.Set(NetRefHandleManager->GetGlobalScopableInternalIndices(), FNetBitArrayView::AndNotOp, NetRefHandleManager->GetSubObjectInternalIndicesView());

	TArray<FRootObjectData> RootObjectArray;
	{
		FillRootObjectArrayFromBitArray(RootObjectArray, RootObjectsView, NetRefHandleManager);
		FilterRootObjectArray(RootObjectArray, ObjectsToPrint, NetRefHandleManager);
		SortViaTrait(RootObjectArray, (EPrintTraits)ArgTraits, EPrintTraits::Default);
	}

	auto PrintClassOrProtocol = [&](FInternalNetRefIndex ObjectIndex) -> FString
	{
		const FNetRefHandleManager::FReplicatedObjectData& NetObjectData = NetRefHandleManager->GetReplicatedObjectDataNoCheck(ObjectIndex);
		UObject* ObjectPtr = NetRefHandleManager->GetReplicatedObjectInstance(ObjectIndex);

		return FString::Printf(TEXT("Class %s"), ObjectPtr ? *(ObjectPtr->GetClass()->GetName()) : NetObjectData.Protocol->DebugName->Name);
	};

	FLogContext LogContext = {.NetRefHandleManager = NetRefHandleManager, .RootObjectArray = RootObjectArray, .OptionalObjectPrint = PrintClassOrProtocol};
	LogViaTrait(LogContext, (EPrintTraits)ArgTraits, EPrintTraits::Default);

	UE_LOGF(LogIris, Display, "");
	UE_LOGF(LogIris, Display, "Printed %u root objects and %u sub objects", LogContext.NumRootObjects, LogContext.NumSubObjects);
	UE_LOGF(LogIris, Display, "################ Stop Printing ALL Replicated Objects ################");
}

//-----------------------------------------------
FAutoConsoleCommand ObjectBridgePrintRelevantObjects(
	TEXT("Net.Iris.PrintRelevantObjects"), 
	TEXT("Prints the objects relevant to at least one connection.")
	TEXT(" OptionalParams: RepSystemId=X WithSubObjects (adds each root object's subobjects) SortByClass|SortByNetRefHandle")
	TEXT(" FindByName=<name substring> FindByClass=<class path substring, includes super classes> FindById=<NetRefHandle ids> (only root objects that match any of them or own a matching subobject)"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray< FString >& Args)
{
	using namespace UE::Net::Private::ObjectBridgeDebugging;

	if (UReplicationSystem* RepSystem = FindReplicationSystemFromArg(Args))
	{
		if (UObjectReplicationBridge* ObjectBridge = RepSystem->GetReplicationBridge())
		{
			TArray<UE::Net::FNetRefHandle> ObjectsToPrint;
			if (FindObjectsToPrintFromArgs(RepSystem, Args, ObjectsToPrint))
			{
				EPrintTraits ArgTraits = FindPrintTraitsFromArgs(Args);
				ObjectBridge->PrintRelevantObjects((uint32)ArgTraits, ObjectsToPrint);
			}
		}
	}
}));

void UObjectReplicationBridge::PrintRelevantObjects(uint32 ArgTraits, TConstArrayView<FNetRefHandle> ObjectsToPrint) const
{
	using namespace UE::Net;
	using namespace UE::Net::Private;
	using namespace UE::Net::Private::ObjectBridgeDebugging;

	UE_LOGF(LogIris, Display, "################ Start Printing Relevant Objects ################");
	UE_LOGF(LogIris, Display, "");

	FNetBitArray RootObjects;
	RootObjects.Init(NetRefHandleManager->GetCurrentMaxInternalNetRefIndex());
	FNetBitArrayView RootObjectsView = MakeNetBitArrayView(RootObjects);
	RootObjectsView.Set(NetRefHandleManager->GetRelevantObjectsInternalIndices(), FNetBitArrayView::AndNotOp, NetRefHandleManager->GetSubObjectInternalIndicesView());

	TArray<FRootObjectData> RootObjectArray;
	{
		FillRootObjectArrayFromBitArray(RootObjectArray, RootObjectsView, NetRefHandleManager);
		FilterRootObjectArray(RootObjectArray, ObjectsToPrint, NetRefHandleManager);
		SortViaTrait(RootObjectArray, (EPrintTraits)ArgTraits, EPrintTraits::Default);
	}

	FLogContext LogContext = {.NetRefHandleManager = NetRefHandleManager, .RootObjectArray = RootObjectArray };
	LogViaTrait(LogContext, (EPrintTraits)ArgTraits, EPrintTraits::Default);

	UE_LOGF(LogIris, Display, "");
	UE_LOGF(LogIris, Display, "Printed %u root objects and %u sub objects", LogContext.NumRootObjects, LogContext.NumSubObjects);
	UE_LOGF(LogIris, Display, "################ Stop Printing Relevant Objects ################");
}

//-----------------------------------------------
FAutoConsoleCommand ObjectBridgePrintAlwaysRelevantObjects(
	TEXT("Net.Iris.PrintAlwaysRelevantObjects"),
	TEXT("Prints the objects that bypass filtering: those with no owner filter, dynamic filter or filter group, plus those assigned an AlwaysRelevantNetObjectFilter.")
	TEXT(" For group membership, including actors' level groups, see Net.Iris.PrintFilterGroups.")
	TEXT(" OptionalParams: RepSystemId=X WithSubObjects (adds each root object's subobjects) SortByClass|SortByNetRefHandle")
	TEXT(" FindByName=<name substring> FindByClass=<class path substring, includes super classes> FindById=<NetRefHandle ids> (only root objects that match any of them or own a matching subobject)"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray< FString >& Args)
{
	using namespace UE::Net::Private::ObjectBridgeDebugging;

	if (UReplicationSystem* RepSystem = FindReplicationSystemFromArg(Args))
	{
		if (UObjectReplicationBridge* ObjectBridge = RepSystem->GetReplicationBridge())
		{
			TArray<UE::Net::FNetRefHandle> ObjectsToPrint;
			if (FindObjectsToPrintFromArgs(RepSystem, Args, ObjectsToPrint))
			{
				EPrintTraits ArgTraits = FindPrintTraitsFromArgs(Args);
				ObjectBridge->PrintAlwaysRelevantObjects((uint32)ArgTraits, ObjectsToPrint);
			}
		}
	}
}));

void UObjectReplicationBridge::PrintAlwaysRelevantObjects(uint32 ArgTraits, TConstArrayView<FNetRefHandle> ObjectsToPrint) const
{
	using namespace UE::Net;
	using namespace UE::Net::Private;
	using namespace UE::Net::Private::ObjectBridgeDebugging;

	FReplicationSystemInternal* ReplicationSystemInternal = GetReplicationSystem()->GetReplicationSystemInternal();

	UE_LOGF(LogIris, Display, "################ Start Printing Always Relevant Objects ################");
	UE_LOGF(LogIris, Display, "");

	FNetBitArray AlwaysRelevantList;
	AlwaysRelevantList.Init(NetRefHandleManager->GetCurrentMaxInternalNetRefIndex());
	
	ReplicationSystemInternal->GetFiltering().BuildAlwaysRelevantList(MakeNetBitArrayView(AlwaysRelevantList), ReplicationSystemInternal->GetNetRefHandleManager().GetGlobalScopableInternalIndices());

	// Include objects configured with an AlwaysRelveantNetObjectFilter
	{
		const FName AlwaysRelevantFilterName("/Script/IrisCore.AlwaysRelevantNetObjectFilter");
		const UNetObjectFilterDefinitions* FilterDefinitions = GetDefault<UNetObjectFilterDefinitions>();
		for (const FNetObjectFilterDefinition& FilterConfig : FilterDefinitions->GetFilterDefinitions())
		{
			// In theory there can be multiple filters using the AlwaysRelevantNetObjectFilter. While unlikely we do support it.
			if (FilterConfig.ClassName == AlwaysRelevantFilterName)
			{
				FNetBitArray DynamicFilterAlwaysRelevantRelevant;
				DynamicFilterAlwaysRelevantRelevant.Init(NetRefHandleManager->GetCurrentMaxInternalNetRefIndex());
				ReplicationSystemInternal->GetFiltering().BuildObjectsInFilterList(MakeNetBitArrayView(DynamicFilterAlwaysRelevantRelevant), FilterConfig.FilterName);
				MakeNetBitArrayView(AlwaysRelevantList).Combine(MakeNetBitArrayView(DynamicFilterAlwaysRelevantRelevant), FNetBitArrayView::OrOp);
			}
		}
	}

	// Remove subobjects from the list.
	MakeNetBitArrayView(AlwaysRelevantList).Combine(NetRefHandleManager->GetSubObjectInternalIndicesView(), FNetBitArrayView::AndNotOp);

	TArray<FRootObjectData> AlwaysRelevantObjects;
	{
		FillRootObjectArrayFromBitArray(AlwaysRelevantObjects, MakeNetBitArrayView(AlwaysRelevantList), NetRefHandleManager);
		FilterRootObjectArray(AlwaysRelevantObjects, ObjectsToPrint, NetRefHandleManager);
		SortViaTrait(AlwaysRelevantObjects, (EPrintTraits)ArgTraits, EPrintTraits::SortByClass);
	}

	FLogContext LogContext = {.NetRefHandleManager=NetRefHandleManager, .RootObjectArray=AlwaysRelevantObjects };
	LogViaTrait(LogContext, (EPrintTraits)ArgTraits, EPrintTraits::Default);

	UE_LOGF(LogIris, Display, "");
	UE_LOGF(LogIris, Display, "Printed %u root objects and %u subobjects", LogContext.NumRootObjects, LogContext.NumSubObjects);
	UE_LOGF(LogIris, Display, "################ Stop Printing Always Relevant Objects ################");
}

//-----------------------------------------------
namespace UE::Net::Private::ObjectBridgeDebugging
{

FString PrintGroupInfo(const FNetObjectGroups& Groups, const FReplicationFiltering& Filtering, FNetObjectGroupHandle GroupHandle)
{
	const TCHAR* FilterType = TEXT("NoFilter");
	if (Filtering.IsExclusionFilterGroup(GroupHandle))
	{
		FilterType = TEXT("ExclusionFilter");
	}
	else if (Filtering.IsInclusionFilterGroup(GroupHandle))
	{
		FilterType = TEXT("InclusionFilter");
	}
	else if (Filtering.IsSubObjectFilterGroup(GroupHandle))
	{
		FilterType = TEXT("SubObjectFilter");
	}

	return FString::Printf(TEXT("%s (GroupIndex: %u) | %s"), *Groups.GetGroupNameString(GroupHandle), GroupHandle.GetGroupIndex(), FilterType);
}

void PrintFilterGroups(UReplicationSystem* ReplicationSystem)
{
	FReplicationSystemInternal* ReplicationSystemInternal = ReplicationSystem->GetReplicationSystemInternal();
	const FNetObjectGroups& NetObjectGroups = ReplicationSystemInternal->GetGroups();
	const FReplicationFiltering& Filtering = ReplicationSystemInternal->GetFiltering();
	FNetRefHandleManager* NetRefHandleManager = &ReplicationSystemInternal->GetNetRefHandleManager();

	UE_LOGF(LogIris, Display, "################ Start Printing Filter Groups ################");
	for (TSparseArray<FNetObjectGroup>::TConstIterator It = NetObjectGroups.Groups.CreateConstIterator(); It; ++It)
	{
		const FNetObjectGroupHandle::FGroupIndexType GroupIndex = static_cast<FNetObjectGroupHandle::FGroupIndexType>(It.GetIndex());
		if (GroupIndex == FNetObjectGroupHandle::InvalidNetObjectGroupIndex)
		{
			continue;
		}

		UE_LOGF(LogIris, Display, "Group: %ls | Members: %d", *PrintGroupInfo(NetObjectGroups, Filtering, NetObjectGroups.GetHandleFromIndex(GroupIndex)), It->Members.Num());
		for (const FInternalNetRefIndex MemberIndex : It->Members)
		{
			UE_LOGF(LogIris, Display, "\t%ls", *PrintNetObject(NetRefHandleManager, MemberIndex));
		}
	}
	UE_LOGF(LogIris, Display, "################ Stop Printing Filter Groups ################");
}

} // end namespace UE::Net::Private::ObjectBridgeDebugging

FAutoConsoleCommand ObjectBridgePrintFilterGroups(
	TEXT("Net.Iris.PrintFilterGroups"),
	TEXT("Prints each NetObjectGroup with its filter type, member count and members.")
	TEXT(" OptionalParams: RepSystemId=X"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray< FString >& Args)
{
	if (UReplicationSystem* RepSystem = UE::Net::Private::ObjectBridgeDebugging::FindReplicationSystemFromArg(Args))
	{
		UE::Net::Private::ObjectBridgeDebugging::PrintFilterGroups(RepSystem);
	}
}));

//-----------------------------------------------
FAutoConsoleCommand ObjectBridgePrintRelevantObjectsToConnection(
TEXT("Net.Iris.PrintRelevantObjectsToConnection"),
TEXT("Prints the objects relevant to each connection, and the connection's view positions.")
TEXT(" OptionalParams: RepSystemId=X ConnectionId=<id list> (default: all) WithFilter (adds each object's filter status) WithSubObjects (adds each root object's subobjects) SortByClass|SortByNetRefHandle")
TEXT(" FindByName=<name substring> FindByClass=<class path substring, includes super classes> FindById=<NetRefHandle ids> (only root objects that match any of them or own a matching subobject)"),
FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray< FString >& Args)
{
	using namespace UE::Net;
	using namespace UE::Net::Private;
	using namespace UE::Net::Private::ObjectBridgeDebugging;

	UReplicationSystem* RepSystem = FindReplicationSystemFromArg(Args);
	if (RepSystem)
	{
		if (UObjectReplicationBridge* ObjectBridge = RepSystem->GetReplicationBridge())
		{
			FReplicationSystemInternal* ReplicationSystemInternal = RepSystem->GetReplicationSystemInternal();

			ObjectBridge->PrintRelevantObjectsForConnections(Args);
		}
	}
}));

void UObjectReplicationBridge::PrintRelevantObjectsForConnections(const TArray<FString>& Args) const
{
	using namespace UE::Net;
	using namespace UE::Net::Private;
	using namespace UE::Net::Private::ObjectBridgeDebugging;

	TArray<FNetRefHandle> ObjectsToPrint;
	if (!FindObjectsToPrintFromArgs(GetReplicationSystem(), Args, ObjectsToPrint))
	{
		return;
	}

	FReplicationSystemInternal* ReplicationSystemInternal = GetReplicationSystem()->GetReplicationSystemInternal();

	FReplicationConnections& Connections = ReplicationSystemInternal->GetConnections();
	const FNetBitArray& ValidConnections = Connections.GetValidConnections();

	const FReplicationFiltering& Filtering = ReplicationSystemInternal->GetFiltering();

	// Default to all connections
	FNetBitArray ConnectionsToPrint;
	ConnectionsToPrint.InitAndCopy(ValidConnections);

	// Filter down the list if users wanted specific connections
	TArray<uint32> RequestedConnectionList = FindConnectionsFromArgs(Args);
	if (RequestedConnectionList.Num())
	{
		ConnectionsToPrint.ClearAllBits();
		for (uint32 ConnectionId : RequestedConnectionList)
		{
			if (ValidConnections.IsBitSet(ConnectionId))
			{
				ConnectionsToPrint.SetBit(ConnectionId);
			}
			else
			{
				UE_LOGF(LogIris, Warning, "UObjectReplicationBridge::PrintRelevantObjectsForConnections ConnectionId: %u is not valid", ConnectionId);
			}
		}
	}

	UE_LOGF(LogIris, Display, "################ Start Printing Relevant Objects of %d Connections ################", ConnectionsToPrint.CountSetBits());
	UE_LOGF(LogIris, Display, "");

	const bool bWithFilterInfo = nullptr != Args.FindByPredicate([](const FString& Str) { return Str.Contains(TEXT("WithFilter")); });

	EPrintTraits ArgTraits = FindPrintTraitsFromArgs(Args);

	ConnectionsToPrint.ForAllSetBits([&](uint32 ConnectionId)
	{
		const FReplicationView& ConnectionViews = Connections.GetReplicationView(ConnectionId);
		FString ViewLocs;
		for (const FReplicationView::FView& UserView : ConnectionViews.Views )
		{
			ViewLocs += FString::Printf(TEXT("%s "), *UserView.Pos.ToCompactString());
		}

		UE_LOGF(LogIris, Display, "");
		UE_LOGF(LogIris, Display, "###### Begin Relevant list of Connection:%u ViewPos:%ls Named: %ls ######", ConnectionId, *ViewLocs, *PrintConnectionInfo(ConnectionId));
		UE_LOGF(LogIris, Display, "");

		FNetBitArray RootObjects;
		RootObjects.Init(NetRefHandleManager->GetCurrentMaxInternalNetRefIndex());
		MakeNetBitArrayView(RootObjects).Set(GetReplicationSystem()->GetReplicationSystemInternal()->GetFiltering().GetRelevantObjectsInScope(ConnectionId), FNetBitArrayView::AndNotOp, NetRefHandleManager->GetSubObjectInternalIndicesView());

		TArray<FRootObjectData> RelevantObjects;
		{
			FillRootObjectArrayFromBitArray(RelevantObjects, MakeNetBitArrayView(RootObjects), NetRefHandleManager);
			FilterRootObjectArray(RelevantObjects, ObjectsToPrint, NetRefHandleManager);
			SortViaTrait(RelevantObjects, ArgTraits, EPrintTraits::SortByClass);
		}

		auto AddFilterInfo = [&](FInternalNetRefIndex ObjectIndex) -> FString
		{
            // TODO: When printing with subobjects. Try to tell if they are relevant or not to the connection.
			return FString::Printf(TEXT("\t%s"), *Filtering.PrintFilterObjectInfo(ObjectIndex, ConnectionId));
		};

		FLogContext LogContext = {.NetRefHandleManager=NetRefHandleManager, .RootObjectArray=RelevantObjects, .OptionalObjectPrint=AddFilterInfo};
		LogViaTrait(LogContext, ArgTraits, EPrintTraits::Default);

		UE_LOGF(LogIris, Display, "");
		UE_LOGF(LogIris, Display, "###### Stop Relevant list of Connection:%u | Total: %u root objects relevant ######", ConnectionId, LogContext.NumRootObjects);
		UE_LOGF(LogIris, Display, "");
	});

	UE_LOGF(LogIris, Display, "");
	UE_LOGF(LogIris, Display, "################ Stop Printing Relevant Objects of %d Connections ################", ConnectionsToPrint.CountSetBits());
}

//-----------------------------------------------
FAutoConsoleCommand ObjectBridgePrintNetCullDistances(
TEXT("Net.Iris.PrintNetCullDistances"),
TEXT("Prints net cull distances per class, largest first. Only objects in the Spatial dynamic filter use net culling.")
TEXT(" OptionalParams: RepSystemId=X NumClasses=X (only the X largest) SortByClass"),
FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray< FString >& Args)
{
	using namespace UE::Net;
	using namespace UE::Net::Private;
	using namespace UE::Net::Private::ObjectBridgeDebugging;

	UReplicationSystem* RepSystem = FindReplicationSystemFromArg(Args);
	if (RepSystem)
	{
		if (UObjectReplicationBridge* ObjectBridge = RepSystem->GetReplicationBridge())
		{
			ObjectBridge->PrintNetCullDistances(Args);
		}
	}
}));

void UObjectReplicationBridge::PrintNetCullDistances(const TArray<FString>& Args) const
{
	using namespace UE::Net;
	using namespace UE::Net::Private;
	using namespace UE::Net::Private::ObjectBridgeDebugging;

	// Number of classes to print. If 0, print all.
	int32 NumClassesToPrint = 0;
	if (const FString* ClassCountArg = Args.FindByPredicate([](const FString& Str) { return Str.Contains(TEXT("NumClasses=")); }))
	{
		FParse::Value(**ClassCountArg, TEXT("NumClasses="), NumClassesToPrint);
	}

	FReplicationSystemInternal* ReplicationSystemInternal = GetReplicationSystem()->GetReplicationSystemInternal();
	const FWorldLocations& WorldLocations = ReplicationSystemInternal->GetWorldLocations();

	struct FCullDistanceInfo
	{
		UClass* Class = nullptr;

		// Total replicated root objects of this class
		uint32 NumTotal = 0;

		// Total objects with a cull distance override
		uint32 NumOverrides = 0;

		// Track unique culldistance values for replicated root objects
		TMap<float /*CullDistance*/, uint32 /*ActorCount with culldistance value*/> UniqueCullDistances; 

		const float FindMostUsedCullDistance() const
		{
			float MostUsedCullDistance = 0.0;
			uint32 MostUsedCount = 0;
			for (auto It : UniqueCullDistances)
			{
				if (It.Value >= MostUsedCount)
				{
					MostUsedCount = It.Value;
					MostUsedCullDistance = FMath::Max(It.Key, MostUsedCullDistance);
				}
			}

			return MostUsedCullDistance;
		}
	};

	TMap<UClass*, FCullDistanceInfo> ClassCullDistanceMap;

	FNetBitArray RootObjects;
	RootObjects.InitAndCopy(NetRefHandleManager->GetGlobalScopableInternalIndices());
	
	// Remove objects that didn't register world location info
	MakeNetBitArrayView(RootObjects).Combine(WorldLocations.GetObjectsWithWorldInfo(), FNetBitArrayView::AndOp);

	// Filter down to objects in the GridFilter. Other filters do not use net culling
	{
		FNetBitArray GridFilterList;
		GridFilterList.Init(NetRefHandleManager->GetCurrentMaxInternalNetRefIndex());
		ReplicationSystemInternal->GetFiltering().BuildObjectsInFilterList(MakeNetBitArrayView(GridFilterList), TEXT("Spatial"));
		RootObjects.Combine(GridFilterList, FNetBitArray::AndOp);
	}

	RootObjects.ForAllSetBits([&](uint32 RootObjectIndex)
	{
		if( UObject* RepObj = NetRefHandleManager->GetReplicatedObjectInstance(RootObjectIndex) )
		{
			UClass* RepObjClass = RepObj->GetClass();

			FCullDistanceInfo& Info = ClassCullDistanceMap.FindOrAdd(RepObjClass);
			Info.Class = RepObjClass;
			Info.NumTotal++;

			if (WorldLocations.HasCullDistanceOverride(RootObjectIndex))
			{
				Info.NumOverrides++;
			}

			// Find this object's current net cull distance
			float RootObjectCullDistance = WorldLocations.GetCullDistance(RootObjectIndex);

			uint32& NumUsingCullDistance = Info.UniqueCullDistances.FindOrAdd(RootObjectCullDistance, 0);
			++NumUsingCullDistance;
		}
	});

	EPrintTraits PrintArgs = FindPrintTraitsFromArgs(Args);


	if (PrintArgs == EPrintTraits::Default)
	{
		// Sort from highest to lowest
		ClassCullDistanceMap.ValueSort([](const FCullDistanceInfo& lhs, const FCullDistanceInfo& rhs) 
		{ 
			const float LHSSortingCullDistance = lhs.FindMostUsedCullDistance();
			const float RHSSortingCullDistance = rhs.FindMostUsedCullDistance();
			return LHSSortingCullDistance >= RHSSortingCullDistance;
		});
	}
	else if (PrintArgs == EPrintTraits::SortByClass)
	{
		ClassCullDistanceMap.KeySort([](const UClass& lhs, const UClass& rhs)
		{
				return lhs.GetName() < rhs.GetName();
		});
	}

	UE_LOGF(LogIris, Display, "################ Start Printing NetCullDistance Values ################");
	UE_LOGF(LogIris, Display, "");

	int32 NumClassesPrinted = 0;
	for (auto ClassIt = ClassCullDistanceMap.CreateIterator(); ClassIt; ++ClassIt)
	{
		FCullDistanceInfo& Info = ClassIt.Value();
		UClass* Class = Info.Class;

		UE_LOGF(LogIris, Display, "MostCommon NetCullDistance: %f | Class: %ls | Instances: %u | Overrides: %u", Info.FindMostUsedCullDistance(), *Info.Class->GetName(), Info.NumTotal, Info.NumOverrides);

		Info.UniqueCullDistances.KeySort([](const float& lhs, const float& rhs){ return lhs >= rhs; });
		for (auto DivergentIt = Info.UniqueCullDistances.CreateConstIterator(); DivergentIt; ++DivergentIt)
		{
			UE_LOGF(LogIris, Display, "\tNetCullDistance: %f | UseCount: %d/%d (%.2f%%)", DivergentIt.Key(), DivergentIt.Value(), Info.NumTotal,((float)DivergentIt.Value()/(float)Info.NumTotal)*100.f);
		}

		if (++NumClassesPrinted == NumClassesToPrint)
		{
			break;
		}
	}
	
	UE_LOGF(LogIris, Display, "");
	UE_LOGF(LogIris, Display, "################ Stop Printing NetCullDistance Values ################");
}

//-----------------------------------------------
namespace UE::Net::Private::ObjectBridgeDebugging
{

// Count instances without state or polling separately from push based instances.
enum class EPushBasedStatus : uint8
{
	NoState,
	NoPolling,
	None,
	Partial,
	Full,
	Count,
};

// Push based status is determined by instance traits. NoPolling and NoState are counted separately from Full.
static EPushBasedStatus GetPushBasedStatus(const FReplicationInstanceProtocol& InstanceProtocol)
{
	if (InstanceProtocol.FragmentCount == 0)
	{
		return EPushBasedStatus::NoState;
	}

	const EReplicationInstanceProtocolTraits InstanceTraits = InstanceProtocol.InstanceTraits;
	if (!EnumHasAnyFlags(InstanceTraits, EReplicationInstanceProtocolTraits::NeedsPoll))
	{
		return EPushBasedStatus::NoPolling;
	}

	if (EnumHasAnyFlags(InstanceTraits, EReplicationInstanceProtocolTraits::HasFullPushBasedDirtiness))
	{
		return EPushBasedStatus::Full;
	}
	return EnumHasAnyFlags(InstanceTraits, EReplicationInstanceProtocolTraits::HasPushBasedDirtiness) ? EPushBasedStatus::Partial : EPushBasedStatus::None;
}

static const TCHAR* LexToString(EPushBasedStatus Status)
{
	switch (Status)
	{
		case EPushBasedStatus::NoState:
		{
			return TEXT("NoState");
		}
		case EPushBasedStatus::NoPolling:
		{
			return TEXT("NoPolling");
		}
		case EPushBasedStatus::None:
		{
			return TEXT("None");
		}
		case EPushBasedStatus::Partial:
		{
			return TEXT("Partial");
		}
		case EPushBasedStatus::Full:
		{
			return TEXT("Full");
		}
		default:
		{
			return TEXT("Invalid");
		}
	}
}

static bool HaveSameReplicationTraits(const FReplicationInstanceProtocol& A, const FReplicationInstanceProtocol& B)
{
	if (A.InstanceTraits != B.InstanceTraits || A.FragmentCount != B.FragmentCount)
	{
		return false;
	}
	for (uint32 FragmentIndex = 0; FragmentIndex < A.FragmentCount; ++FragmentIndex)
	{
		if (A.FragmentData[FragmentIndex].Traits != B.FragmentData[FragmentIndex].Traits)
		{
			return false;
		}
	}
	return true;
}

struct FPushBasedStatusCounts
{
	void Add(EPushBasedStatus Status, bool bIsSubObject)
	{
		++Counts[static_cast<uint32>(Status)];
		++InstanceCount;
		SubObjectCount += bIsSubObject ? 1U : 0U;
	}

	uint32 Get(EPushBasedStatus Status) const { return Counts[static_cast<uint32>(Status)]; }
	uint32 GetRootObjectCount() const { return InstanceCount - SubObjectCount; }

	uint32 InstanceCount = 0;
	uint32 SubObjectCount = 0;

private:
	uint32 Counts[static_cast<uint32>(EPushBasedStatus::Count)] = {};
};

static void PrintNonFullyPushBasedFragments(const FReplicationProtocol& Protocol, const FReplicationInstanceProtocol& InstanceProtocol)
{
	for (uint32 FragmentIndex = 0; FragmentIndex < InstanceProtocol.FragmentCount; ++FragmentIndex)
	{
		const EReplicationFragmentTraits FragmentTraits = InstanceProtocol.FragmentData[FragmentIndex].Traits;
		if (EnumHasAnyFlags(FragmentTraits, EReplicationFragmentTraits::HasFullPushBasedDirtiness))
		{
			continue;
		}
		const FReplicationStateDescriptor* Descriptor = FragmentIndex < Protocol.ReplicationStateCount ? Protocol.ReplicationStateDescriptors[FragmentIndex] : nullptr;
		UE_LOGF(LogIris, Display, "\t\tFragment[%u] %ls is not fully push based. NeedsPoll: %u | HasPushBasedDirtiness: %u", FragmentIndex, ToCStr(Descriptor ? Descriptor->DebugName : nullptr),
			static_cast<uint32>(EnumHasAnyFlags(FragmentTraits, EReplicationFragmentTraits::NeedsPoll)),
			static_cast<uint32>(EnumHasAnyFlags(FragmentTraits, EReplicationFragmentTraits::HasPushBasedDirtiness)));
		if (!Descriptor)
		{
			UE_LOGF(LogIris, Display, "\t\t\tCould not find replication state descriptor.");
			continue;
		}
		UE_LOGF(LogIris, Display, "\t\t\tMembers: %u | Functions: %u | IsInitState: %u | HasPropertyReplicationState: %u", Descriptor->MemberCount, Descriptor->FunctionCount,
			static_cast<uint32>(Descriptor->IsInitState()), static_cast<uint32>(EnumHasAnyFlags(FragmentTraits, EReplicationFragmentTraits::HasPropertyReplicationState)));
		if (EnumHasAnyFlags(Descriptor->Traits, EReplicationStateTraits::HasFullPushBasedDirtiness))
		{
			UE_LOGF(LogIris, Display, "\t\t\tThe state descriptor has HasFullPushBasedDirtiness, but the fragment does not.");
			continue;
		}
		if (Descriptor->MemberCount == 0 || !Descriptor->MemberTraitsDescriptors)
		{
			UE_LOGF(LogIris, Display, "\t\t\tNo member traits available. Check the fragment implementation and registration.");
			continue;
		}
		// Use descriptor member traits since custom fragments can differ from GetLifetimeReplicatedProps.
		uint32 NumNonPushBasedMembers = 0;
		for (uint32 MemberIndex = 0; MemberIndex < Descriptor->MemberCount; ++MemberIndex)
		{
			if (EnumHasAnyFlags(Descriptor->MemberTraitsDescriptors[MemberIndex].Traits, EReplicationStateMemberTraits::HasPushBasedDirtiness))
			{
				continue;
			}
			const FProperty* Property = Descriptor->MemberProperties ? Descriptor->MemberProperties[MemberIndex] : nullptr;
			++NumNonPushBasedMembers;
			const FNetDebugName* DebugName = Descriptor->MemberDebugDescriptors ? Descriptor->MemberDebugDescriptors[MemberIndex].DebugName : nullptr;
			const FString MemberName = Property ? Property->GetPathName() : FString(ToCStr(DebugName));
			UE_LOGF(LogIris, Display, "\t\t\tMember[%u] %ls is not push based.", MemberIndex, *MemberName);
		}
		if (NumNonPushBasedMembers == 0)
		{
			UE_LOGF(LogIris, Display, "\t\t\tAll members have HasPushBasedDirtiness. Check the fragment implementation and registration.");
		}
	}
}

} // end namespace UE::Net::Private::ObjectBridgeDebugging

FAutoConsoleCommand ObjectBridgePrintPushBasedStatuses(
	TEXT("Net.Iris.PrintPushBasedStatuses"),
	TEXT("Prints the push based status of local replicated objects, grouped by class, protocol and replication traits. Includes root object and subobject counts. OptionalParams: RepSystemId=X"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
{
	using namespace UE::Net::Private::ObjectBridgeDebugging;

	UReplicationSystem* RepSystem = FindReplicationSystemFromArg(Args);
	if (!RepSystem)
	{
		UE_LOGF(LogIris, Error, "Could not find ReplicationSystem.");
		return;
	}

	UObjectReplicationBridge* ObjectBridge = RepSystem->GetReplicationBridge();
	if (!ObjectBridge)
	{
		UE_LOGF(LogIris, Error, "Could not find ObjectReplicationBridge.");
		return;
	}

	ObjectBridge->PrintPushBasedStatuses();
}));

void UObjectReplicationBridge::PrintPushBasedStatuses() const
{
	using namespace UE::Net;
	using namespace UE::Net::Private;
	using namespace UE::Net::Private::ObjectBridgeDebugging;

	if (!NetRefHandleManager)
	{
		UE_LOGF(LogIris, Error, "Could not find NetRefHandleManager.");
		return;
	}

	struct FProtocolInfo
	{
		const FReplicationProtocol* Protocol = nullptr;
		const FReplicationInstanceProtocol* InstanceProtocol = nullptr;
		FString ExampleObjectName;
		EPushBasedStatus Status = EPushBasedStatus::NoState;
		uint32 InstanceCount = 0;
		uint32 SubObjectCount = 0;
	};
	struct FClassInfo
	{
		FString ClassPath;
		FPushBasedStatusCounts Counts;
		TArray<FProtocolInfo> Protocols;
	};

	TMap<const UClass*, FClassInfo> ClassPushBasedInfoMap;
	FPushBasedStatusCounts TotalCounts;
	uint32 NumSkippedRemoteObjects = 0;
	uint32 NumSkippedDestructionInfos = 0;
	uint32 NumSkippedStoppingObjects = 0;
	uint32 NumSkippedInvalidInstances = 0;
	uint32 NumObjectsMissingProtocols = 0;

	// Include dormant objects and skip remote objects, destruction infos and objects being stopped.
	NetRefHandleManager->GetAssignedInternalIndicesView().ForAllSetBits([&](FInternalNetRefIndex ObjectIndex)
	{
		// The invalid index is reserved in the assigned indices bit array.
		if (ObjectIndex == InvalidInternalNetRefIndex)
		{
			return;
		}

		const FNetRefHandleManager::FReplicatedObjectData& ObjectData = NetRefHandleManager->GetReplicatedObjectDataNoCheck(ObjectIndex);
		if (ObjectData.bIsDestructionInfo)
		{
			++NumSkippedDestructionInfos;
			return;
		}
		if (!ObjectData.bIsLocal)
		{
			++NumSkippedRemoteObjects;
			return;
		}
		if (ObjectData.bPendingEndReplication || ObjectData.bIsAsyncStopping || ObjectData.bNetObjectIsPendingDestroy)
		{
			++NumSkippedStoppingObjects;
			return;
		}
		const UObject* Instance = NetRefHandleManager->GetReplicatedObjectInstance(ObjectIndex);
		// Skip stale objects that have not yet been removed by PruneStaleObjects.
		if (!IsValid(Instance))
		{
			++NumSkippedInvalidInstances;
			return;
		}
		if (!ObjectData.Protocol || !ObjectData.InstanceProtocol)
		{
			++NumObjectsMissingProtocols;
			UE_LOGF(LogIris, Warning, "Skipping object %ls (InternalIndex: %u): MissingProtocol: %u | MissingInstanceProtocol: %u", *Instance->GetPathName(), ObjectIndex,
				static_cast<uint32>(ObjectData.Protocol == nullptr), static_cast<uint32>(ObjectData.InstanceProtocol == nullptr));
			return;
		}

		FClassInfo& ClassInfo = ClassPushBasedInfoMap.FindOrAdd(Instance->GetClass());
		if (ClassInfo.ClassPath.IsEmpty())
		{
			ClassInfo.ClassPath = Instance->GetClass()->GetPathName();
		}

		FProtocolInfo* ProtocolInfo = ClassInfo.Protocols.FindByPredicate([&](const FProtocolInfo& Info)
		{
			return Info.Protocol == ObjectData.Protocol && HaveSameReplicationTraits(*Info.InstanceProtocol, *ObjectData.InstanceProtocol);
		});
		if (!ProtocolInfo)
		{
			ProtocolInfo = &ClassInfo.Protocols.AddDefaulted_GetRef();
			ProtocolInfo->Protocol = ObjectData.Protocol;
			ProtocolInfo->InstanceProtocol = ObjectData.InstanceProtocol;
			ProtocolInfo->ExampleObjectName = Instance->GetPathName();
			ProtocolInfo->Status = GetPushBasedStatus(*ObjectData.InstanceProtocol);
		}

		const bool bIsSubObject = ObjectData.IsSubObject();
		++ProtocolInfo->InstanceCount;
		ProtocolInfo->SubObjectCount += bIsSubObject ? 1U : 0U;
		ClassInfo.Counts.Add(ProtocolInfo->Status, bIsSubObject);
		TotalCounts.Add(ProtocolInfo->Status, bIsSubObject);
	});

	// Sort by None and Partial instance count, then by total instance count and class name.
	ClassPushBasedInfoMap.ValueSort([](const FClassInfo& A, const FClassInfo& B)
	{
		const uint32 ANonFullyPushBasedCount = A.Counts.Get(EPushBasedStatus::None) + A.Counts.Get(EPushBasedStatus::Partial);
		const uint32 BNonFullyPushBasedCount = B.Counts.Get(EPushBasedStatus::None) + B.Counts.Get(EPushBasedStatus::Partial);
		if (ANonFullyPushBasedCount != BNonFullyPushBasedCount)
		{
			return ANonFullyPushBasedCount > BNonFullyPushBasedCount;
		}
		if (A.Counts.InstanceCount != B.Counts.InstanceCount)
		{
			return A.Counts.InstanceCount > B.Counts.InstanceCount;
		}
		return A.ClassPath < B.ClassPath;
	});

	auto PrintCounts = [](const TCHAR* Label, const FPushBasedStatusCounts& Counts)
	{
		UE_LOGF(LogIris, Display, "%ls | Instances: %u | RootObjects: %u | SubObjects: %u | Full: %u | Partial: %u | None: %u | NoPolling: %u | NoState: %u", Label, Counts.InstanceCount,
			Counts.GetRootObjectCount(), Counts.SubObjectCount, Counts.Get(EPushBasedStatus::Full), Counts.Get(EPushBasedStatus::Partial), Counts.Get(EPushBasedStatus::None),
			Counts.Get(EPushBasedStatus::NoPolling), Counts.Get(EPushBasedStatus::NoState));
	};

	const bool bPushModelEnabled = IsIrisPushModelEnabled();
	UE_LOGF(LogIris, Display, "################ Start Printing Push-Based Statuses ################");
	UE_LOGF(LogIris, Display, "RepSystemId: %u | IrisPushModelEnabled: %u | Local replicated objects, including dormant objects and subobjects.", GetReplicationSystem()->GetId(),
		static_cast<uint32>(bPushModelEnabled));
	if (!bPushModelEnabled)
	{
		UE_LOGF(LogIris, Display, "Iris push model is disabled. Objects with NeedsPoll are force polled.");
	}

	for (auto& ClassEntry : ClassPushBasedInfoMap)
	{
		FClassInfo& ClassInfo = ClassEntry.Value;
		PrintCounts(*ClassInfo.ClassPath, ClassInfo.Counts);
		Algo::Sort(ClassInfo.Protocols, [](const FProtocolInfo& A, const FProtocolInfo& B)
		{
			const uint32 AId = A.Protocol->ProtocolIdentifier;
			const uint32 BId = B.Protocol->ProtocolIdentifier;
			if (AId != BId)
			{
				return AId < BId;
			}
			return A.ExampleObjectName < B.ExampleObjectName;
		});

		for (const FProtocolInfo& Info : ClassInfo.Protocols)
		{
			const FReplicationProtocol& Protocol = *Info.Protocol;
			const FReplicationInstanceProtocol& InstanceProtocol = *Info.InstanceProtocol;
			const EPushBasedStatus Status = Info.Status;
			UE_LOGF(LogIris, Display, "\tProtocol: %ls | Id: 0x%08x | Instances: %u | RootObjects: %u | SubObjects: %u | PushBasedStatus: %ls | ExampleObject: %ls", ToCStr(Protocol.DebugName),
				Protocol.ProtocolIdentifier, Info.InstanceCount, Info.InstanceCount - Info.SubObjectCount, Info.SubObjectCount, LexToString(Status), *Info.ExampleObjectName);

			if (EnumHasAnyFlags(InstanceProtocol.InstanceTraits, EReplicationInstanceProtocolTraits::IsMultiObjectInstance) && !EnumHasAnyFlags(InstanceProtocol.InstanceTraits, EReplicationInstanceProtocolTraits::HasPushBasedDirtiness))
			{
				UE_LOGF(LogIris, Display, "\t\tPush based dirtiness is not supported for instances with multiple fragment owners unless net.Iris.UseSlotDirtyTracker and net.Iris.SlotDirtyTracker.UseMultiOwnerPushModel are set.");
			}
			if (Status == EPushBasedStatus::Full || Status == EPushBasedStatus::NoState || Status == EPushBasedStatus::NoPolling)
			{
				continue;
			}

			PrintNonFullyPushBasedFragments(Protocol, InstanceProtocol);
		}
	}

	PrintCounts(TEXT("Total"), TotalCounts);
	UE_LOGF(LogIris, Display, "Skipped objects | Remote: %u | DestructionInfo: %u | Stopping: %u | InvalidInstance: %u | MissingProtocol: %u", NumSkippedRemoteObjects, NumSkippedDestructionInfos,
		NumSkippedStoppingObjects, NumSkippedInvalidInstances, NumObjectsMissingProtocols);
	UE_LOGF(LogIris, Display, "################ Stop Printing Push-Based Statuses ################");
}

namespace UE::Net::Private::ObjectBridgeDebugging
{

template<typename ValueType, typename FormatValueFunctionType>
void PrintClassConfigMap(const TCHAR* Title, const TMap<FName, ValueType>& ClassConfigs, FormatValueFunctionType&& FormatValue)
{
	TMap<FName, ValueType> SortedClassConfigs = ClassConfigs;
	SortedClassConfigs.KeySort(FNameLexicalLess());

	UE_LOGF(LogIris, Display, "%ls:", Title);
	for (const TPair<FName, ValueType>& Pair : SortedClassConfigs)
	{
		const FString ClassPathName = Pair.Key.ToString();
		// Not loaded can also mean a misspelled path; FindObject never loads the class.
		const TCHAR* LoadStatus = FindObject<UClass>(nullptr, *ClassPathName) ? TEXT("") : TEXT(" [not loaded]");
		UE_LOGF(LogIris, Display, "\t%ls%ls -> %ls", *ClassPathName, LoadStatus, *FormatValue(Pair.Value));
	}
}

template<typename ValueType>
const ValueType* FindNearestClassConfig(const TMap<FName, ValueType>& ClassConfigs, const UClass* Class, FName& OutConfiguredClassName)
{
	for (const UClass* ClassToFind = Class; ClassToFind != nullptr; ClassToFind = ClassToFind->GetSuperClass())
	{
		const FName ClassPathName(ClassToFind->GetPathName());
		if (const ValueType* Value = ClassConfigs.Find(ClassPathName))
		{
			OutConfiguredClassName = ClassPathName;
			return Value;
		}
	}

	return nullptr;
}

FString PrintConfiguredClass(FName ConfiguredClassName)
{
	return ConfiguredClassName.IsNone() ? FString() : FString::Printf(TEXT(" (from %s)"), *ConfiguredClassName.ToString());
}

FString PrintAsyncLoadingPriorities(const FClassAsyncLoadingPriorities& Priorities)
{
	return FString::Printf(TEXT("%s OwnerUsesVeryHigh=%s"), LexToString(Priorities.IrisAsyncLoadingPriority), Priorities.bOwnerUsesVeryHighAsyncLoadingPriority ? TEXT("true") : TEXT("false"));
}

FString PrintPollFrequency(float PollFrequency)
{
	return PollFrequency > 0.0f ? FString::Printf(TEXT("%.2f"), PollFrequency) : FString(TEXT("0 (every frame)"));
}

bool IsConsoleVariableEnabled(const TCHAR* Name)
{
	const IConsoleVariable* ConsoleVariable = IConsoleManager::Get().FindConsoleVariable(Name);
	return ConsoleVariable && ConsoleVariable->GetBool();
}

} // end namespace UE::Net::Private::ObjectBridgeDebugging

//-----------------------------------------------
FAutoConsoleCommand ObjectBridgePrintClassConfig(
	TEXT("Net.Iris.PrintClassConfig"),
	TEXT("Prints the per-class poll, delta compression, critical, async loading and type stats configs in use. OptionalParams: RepSystemId=X"),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
{
	using namespace UE::Net::Private::ObjectBridgeDebugging;

	UReplicationSystem* RepSystem = FindReplicationSystemFromArg(Args);
	if (!RepSystem)
	{
		UE_LOGF(LogIris, Error, "Could not find ReplicationSystem.");
		return;
	}

	UObjectReplicationBridge* ObjectBridge = RepSystem->GetReplicationBridge();
	if (!ObjectBridge)
	{
		UE_LOGF(LogIris, Error, "Could not find ObjectReplicationBridge.");
		return;
	}

	ObjectBridge->PrintClassConfig();
}));

void UObjectReplicationBridge::PrintClassConfig() const
{
	using namespace UE::Net::Private;
	using namespace UE::Net::Private::ObjectBridgeDebugging;

	const auto FormatPollInfo = [](const FPollInfo& PollInfo) { return FString::Printf(TEXT("PollFrequency=%s"), *PrintPollFrequency(PollInfo.PollFrequency)); };
	const auto FormatHierarchyPollInfo = [](const FPollInfo& PollInfo) { return FString::Printf(TEXT("PollFrequency=%s ResolvedClass=%s"), *PrintPollFrequency(PollInfo.PollFrequency), *GetPathNameSafe(PollInfo.Class.Get())); };
	const auto FormatBool = [](bool bValue) { return FString(bValue ? TEXT("true") : TEXT("false")); };

	UE_LOGF(LogIris, Display, "################ Start Printing Class Config ################");
	UE_LOGF(LogIris, Display, "bAllClassesCritical=%ls net.Iris.UseFrequencyBasedPolling=%ls net.Iris.EnableForceNetUpdate=%ls net.Iris.AllowPollPeriodOverrides=%ls net.Iris.EnableDeltaCompression=%ls",
		UObjectReplicationBridgeConfig::GetConfig()->AreAllClassesCritical() ? TEXT("true") : TEXT("false"),
		IsConsoleVariableEnabled(TEXT("net.Iris.UseFrequencyBasedPolling")) ? TEXT("true") : TEXT("false"),
		IsConsoleVariableEnabled(TEXT("net.Iris.EnableForceNetUpdate")) ? TEXT("true") : TEXT("false"),
		IsConsoleVariableEnabled(TEXT("net.Iris.AllowPollPeriodOverrides")) ? TEXT("true") : TEXT("false"),
		IsDeltaCompressionEnabled() ? TEXT("true") : TEXT("false"));
	UE_LOGF(LogIris, Display, "Classes ignoring protocol mismatch, from net.Iris.Protocols.IgnoreMismatchForClasses when this ReplicationSystem started: %ls", *FString::Join(ClassNamesToIgnoreProtocolMismatch, TEXT(", ")));
	PrintClassConfigMap(TEXT("PollConfigs (bIncludeSubclasses)"), ClassHierarchyPollPeriodOverrides, FormatHierarchyPollInfo);
	PrintClassConfigMap(TEXT("PollConfigs (exact and cached)"), ClassesWithPollPeriodOverride, FormatPollInfo);
	PrintClassConfigMap(TEXT("DeltaCompressionConfigs"), ClassesWithDeltaCompression, FormatBool);
	PrintClassConfigMap(TEXT("CriticalClassConfigs"), ClassesFlaggedCritical, FormatBool);
	PrintClassConfigMap(TEXT("AsyncLoadingClassConfigs"), ClassesIrisAsyncLoadingPriority, &PrintAsyncLoadingPriorities);
	PrintClassConfigMap(TEXT("TypeStatsConfigs"), ClassesWithTypeStats, [](FName TypeStatsName) { return TypeStatsName.ToString(); });
	UE_LOGF(LogIris, Display, "################ Stop Printing Class Config ################");
}

void UObjectReplicationBridge::PrintPrioritizerConfig() const
{
	using namespace UE::Net;
	using namespace UE::Net::Private;
	using namespace UE::Net::Private::ObjectBridgeDebugging;

	const FReplicationPrioritization& Prioritization = ReplicationSystem->GetReplicationSystemInternal()->GetPrioritization();
	const TConstArrayView<FReplicationPrioritization::FPrioritizerInfo> PrioritizerInfos = Prioritization.GetPrioritizerInfos();
	const auto IsRegisteredPrioritizer = [&PrioritizerInfos](FNetObjectPrioritizerHandle Handle) { return Handle < static_cast<FNetObjectPrioritizerHandle>(PrioritizerInfos.Num()); };

	UE_LOGF(LogIris, Display, "");
	UE_LOGF(LogIris, Display, "### Begin Prioritizer Config (ReplicationSystem %u) ###", ReplicationSystem->GetId());

	for (int32 Index = 0; Index < PrioritizerInfos.Num(); ++Index)
	{
		const FReplicationPrioritization::FPrioritizerInfo& Info = PrioritizerInfos[Index];
		const UNetObjectPrioritizerConfig* Config = Info.Config.Get();
		const bool bIsDefaultSpatial = static_cast<FNetObjectPrioritizerHandle>(Index) == DefaultSpatialNetObjectPrioritizerHandle;
		UE_LOGF(LogIris, Display, "[%d] %ls%ls Class=%ls Config=%ls Objects=%u", Index, *Info.Name.ToString(), bIsDefaultSpatial ? TEXT(" (default spatial)") : TEXT(""),
			*Info.Prioritizer->GetClass()->GetPathName(), Config ? *Config->GetClass()->GetPathName() : TEXT("None"), Info.ObjectCount);

		if (Config)
		{
			for (TFieldIterator<FProperty> PropertyIt(Config->GetClass()); PropertyIt; ++PropertyIt)
			{
				for (int32 ArrayIndex = 0; ArrayIndex < PropertyIt->ArrayDim; ++ArrayIndex)
				{
					FString Value;
					PropertyIt->ExportTextItem_Direct(Value, PropertyIt->ContainerPtrToValuePtr<void>(Config, ArrayIndex), nullptr, nullptr, PPF_None);
					if (PropertyIt->ArrayDim > 1)
					{
						UE_LOGF(LogIris, Display, "\t%ls[%d]=%ls", *PropertyIt->GetName(), ArrayIndex, *Value);
					}
					else
					{
						UE_LOGF(LogIris, Display, "\t%ls=%ls", *PropertyIt->GetName(), *Value);
					}
				}
			}
		}
	}

	const auto FormatClassPrioritizerInfo = [&PrioritizerInfos, &IsRegisteredPrioritizer](const FClassPrioritizerInfo& ClassPrioritizerInfo)
	{
		const FString PrioritizerName = IsRegisteredPrioritizer(ClassPrioritizerInfo.PrioritizerHandle) ? PrioritizerInfos[ClassPrioritizerInfo.PrioritizerHandle].Name.ToString() : FString(TEXT("None (not a registered prioritizer)"));
		return FString::Printf(TEXT("%s ForceEnableOnAllInstances=%s"), *PrioritizerName, ClassPrioritizerInfo.bForceEnable ? TEXT("true") : TEXT("false"));
	};
	PrintClassConfigMap(TEXT("PrioritizerConfigs (configured and cached subclasses)"), ClassesWithPrioritizer, FormatClassPrioritizerInfo);

	// The bridge keeps only the handle, so list config entries naming no registered prioritizer with the name as written.
	bool bPrintedUnknownHeader = false;
	for (const FObjectReplicationBridgePrioritizerConfig& PrioritizerConfig : UObjectReplicationBridgeConfig::GetConfig()->GetPrioritizerConfigs())
	{
		if (!IsRegisteredPrioritizer(Prioritization.GetPrioritizerHandle(PrioritizerConfig.PrioritizerName)))
		{
			if (!bPrintedUnknownHeader)
			{
				UE_LOGF(LogIris, Display, "PrioritizerConfigs in the current ObjectReplicationBridgeConfig defaults with an unknown PrioritizerName (can differ from the bridge after a config reload):");
				bPrintedUnknownHeader = true;
			}
			UE_LOGF(LogIris, Display, "\t%ls -> %ls", *PrioritizerConfig.ClassName.ToString(), *PrioritizerConfig.PrioritizerName.ToString());
		}
	}

	UE_LOGF(LogIris, Display, "### End Prioritizer Config ###");
}

FString UObjectReplicationBridge::PrintClassConfigOfObject(UE::Net::FInternalNetRefIndex ObjectIndex) const
{
	using namespace UE::Net;
	using namespace UE::Net::Private;
	using namespace UE::Net::Private::ObjectBridgeDebugging;

	const UObject* Instance = NetRefHandleManager->GetReplicatedObjectInstance(ObjectIndex);
	if (!Instance)
	{
		return FString();
	}
	const UClass* Class = Instance->GetClass();

	const FNetRefHandleManager::FReplicatedObjectData& ObjectData = NetRefHandleManager->GetReplicatedObjectDataNoCheck(ObjectIndex);
	const FInternalNetRefIndex RootIndex = ObjectData.IsSubObject() ? ObjectData.SubObjectRootIndex : ObjectIndex;
	const UObject* RootInstance = NetRefHandleManager->GetReplicatedObjectInstance(RootIndex);
	const UClass* RootClass = RootInstance ? RootInstance->GetClass() : nullptr;

	FName DeltaCompressionClassName;
	const bool* bDeltaCompression = FindNearestClassConfig(ClassesWithDeltaCompression, Class, DeltaCompressionClassName);

	FName CriticalClassName;
	const bool* bCritical = FindNearestClassConfig(ClassesFlaggedCritical, Class, CriticalClassName);
	const bool bAllClassesCritical = UObjectReplicationBridgeConfig::GetConfig()->AreAllClassesCritical();
	const bool bIsCritical = bAllClassesCritical || (bCritical && *bCritical);
	const FString CriticalSource = bAllClassesCritical ? FString(TEXT(" (from bAllClassesCritical)")) : PrintConfiguredClass(CriticalClassName);

	FName AsyncLoadingClassName;
	FindNearestClassConfig(ClassesIrisAsyncLoadingPriority, RootClass, AsyncLoadingClassName);

	FName TypeStatsClassName;
	const FName* TypeStatsName = FindNearestClassConfig(ClassesWithTypeStats, Class, TypeStatsClassName);

	const FString ClassPolicy = FString::Printf(TEXT("ConfiguredDeltaCompression=%s%s Critical=%s%s ConfiguredAsyncLoadingClass=%s ConfiguredTypeStats=%s%s"),
		(bDeltaCompression && *bDeltaCompression) ? TEXT("true") : TEXT("false"), *PrintConfiguredClass(DeltaCompressionClassName),
		bIsCritical ? TEXT("true") : TEXT("false"), *CriticalSource,
		AsyncLoadingClassName.IsNone() ? TEXT("None") : *AsyncLoadingClassName.ToString(),
		TypeStatsName ? *TypeStatsName->ToString() : TEXT("None"), *PrintConfiguredClass(TypeStatsClassName));

	// Poll schedule, delta permission and async priorities are sender state, which a receiving peer never fills in.
	if (!NetRefHandleManager->IsLocal(ObjectIndex))
	{
		return FString::Printf(TEXT("%s SenderState=unavailable (remote object)"), *ClassPolicy);
	}

	FString PollSource;
	if (ObjectData.IsSubObject())
	{
		PollSource = FString::Printf(TEXT(" (polled with root %s)"), *GetNameSafe(RootInstance));
	}
	else
	{
		float ClassPollFrequency = 0.0f;
		if (GetClassPollFrequency(Class, ClassPollFrequency))
		{
			PollSource = FString::Printf(TEXT(" ClassPollOverride=%s"), *PrintPollFrequency(ClassPollFrequency));
		}
	}
	if (!IsConsoleVariableEnabled(TEXT("net.Iris.UseFrequencyBasedPolling")))
	{
		PollSource += TEXT(" [inactive: net.Iris.UseFrequencyBasedPolling=0]");
	}
	if (FObjectPoller::ShouldFilterOutNonDirtyPushBasedObjects() && NetRefHandleManager->GetObjectsPolledOnlyWhenDirty().GetBit(ObjectIndex))
	{
		PollSource += TEXT(" [polled only when dirty or affected by GC]");
	}

	const FDeltaCompressionBaselineManager& DeltaManager = GetReplicationSystem()->GetReplicationSystemInternal()->GetDeltaCompressionBaselineManager();
	const bool bDeltaCompressionAllowed = DeltaManager.GetDeltaCompressionStatus(ObjectIndex) == ENetObjectDeltaCompressionStatus::Allow;

	return FString::Printf(TEXT("PollSchedule=%s every %u frames%s DeltaCompressionAllowed=%s AsyncLoadingPriority=%s Owner=%s %s"),
		*PrintPollFrequency(PollFrequencyLimiter->GetPollFrequency(ObjectIndex)), uint32(PollFrequencyLimiter->GetPollFramePeriod(ObjectIndex)) + 1U, *PollSource,
		bDeltaCompressionAllowed ? TEXT("true") : TEXT("false"),
		LexToString(NetRefHandleManager->GetIrisAsyncLoadingPriority(ObjectIndex, false)), LexToString(NetRefHandleManager->GetIrisAsyncLoadingPriority(ObjectIndex, true)),
		*ClassPolicy);
}

//-----------------------------------------------
FAutoConsoleCommand ObjectBridgePrintNetInfoOfObject(
	TEXT("Net.Iris.PrintNetInfoOfObject"),
	TEXT("Prints replication state, filter status and per-connection relevancy for objects matching a search param; prints nothing without one.")
	TEXT(" SearchParams: FindByName=<name substring> FindByClass=<class path substring, includes super classes> FindById=<NetRefHandle ids, e.g. 2010>; prints objects matching any of them")
	TEXT(" OptionalParams: RepSystemId=X ConnectionId=<ids> (default: all)"),
FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray< FString >& Args)
{
	using namespace UE::Net;
	using namespace UE::Net::Private;
	using namespace UE::Net::Private::ObjectBridgeDebugging;

	UReplicationSystem* RepSystem = FindReplicationSystemFromArg(Args);
	if (!RepSystem)
	{
		UE_LOGF(LogIris, Error, "Could not find ReplicationSystem.");
		return;
	}

	UObjectReplicationBridge* ObjectBridge = RepSystem->GetReplicationBridge();
	if (!ObjectBridge)
	{
		UE_LOGF(LogIris, Error, "Could not find ObjectReplicationBridge.");
		return;
	}

	TArray<FNetRefHandle> NetHandles;
	if (!FindObjectsToPrintFromArgs(RepSystem, Args, NetHandles))
	{
		return;
	}

	UObjectReplicationBridge::EPrintDebugInfoTraits PrintTraits = UObjectReplicationBridge::EPrintDebugInfoTraits::Default;
	ObjectBridge->PrintDebugInfoForNetRefHandlesAndConnections(NetHandles, Args, PrintTraits);
	
}));

void UObjectReplicationBridge::PrintDebugInfoForNetRefHandlesAndConnections(const TArray<FNetRefHandle>& NetHandles, const TArray<FString>& Args, EPrintDebugInfoTraits PrintTraits)
{
	using namespace UE::Net;
	using namespace UE::Net::Private;
	using namespace UE::Net::Private::ObjectBridgeDebugging;

	FReplicationConnections& Connections = GetReplicationSystem()->GetReplicationSystemInternal()->GetConnections();
	const FNetBitArray& ValidConnections = Connections.GetValidConnections();

	// Default to all connections
	FNetBitArray ConnectionsToPrint(ValidConnections);

	// Filter down the list of specific connections if requested
	{
		const TArray<uint32> RequestedConnectionList = FindConnectionsFromArgs(Args);
		if (!RequestedConnectionList.IsEmpty())
		{
			ConnectionsToPrint.ClearAllBits();

			for (uint32 ConnectionId : RequestedConnectionList)
			{
				ConnectionsToPrint.SetBitValue(ConnectionId, ValidConnections.GetBit(ConnectionId));
			}
		}
	}

	EPrintDebugInfoTraits DebugPrintTraits = (EPrintDebugInfoTraits)PrintTraits;

	ConnectionsToPrint.ForAllSetBits([&](uint32 ConnectionId)
	{
		for (const FNetRefHandle& NetHandle : NetHandles)
		{
			PrintDebugInfoForNetRefHandle(NetHandle, ConnectionId, DebugPrintTraits);
		}

		// Do not print the object state for the other connections since there is only one global state for all
		EnumAddFlags(DebugPrintTraits, EPrintDebugInfoTraits::NoProtocolState);
	});
}


void UObjectReplicationBridge::PrintDebugInfoForNetRefHandle(const FNetRefHandle NetRefHandle, uint32 ConnectionId, EPrintDebugInfoTraits PrintTraits) const
{
	using namespace UE::Net::Private;
	using namespace UE::Net;
	using namespace UE::Net::Private::ObjectBridgeDebugging;

	FReplicationSystemInternal* ReplicationSystemInternal = GetReplicationSystem()->GetReplicationSystemInternal();

	const FWorldLocations& WorldLocations = ReplicationSystemInternal->GetWorldLocations();
	const FReplicationConnections& Connections = ReplicationSystemInternal->GetConnections();
	const FReplicationPrioritization& Prioritization = ReplicationSystemInternal->GetPrioritization();
	const FDeltaCompressionBaselineManager& DeltaManager = ReplicationSystemInternal->GetDeltaCompressionBaselineManager();
	const FReplicationFiltering& Filtering = ReplicationSystemInternal->GetFiltering();

	const FInternalNetRefIndex ObjectIndex = NetRefHandleManager->GetInternalIndex(NetRefHandle);

	UE_LOGF(LogIris, Display, "################ Start Printing debug info for: %ls ################", *NetRefHandleManager->PrintObjectFromNetRefHandle(NetRefHandle));
	UE_LOGF(LogIris, Display, "");

#if !UE_BUILD_SHIPPING
	if (!EnumHasAnyFlags(PrintTraits, EPrintDebugInfoTraits::NoProtocolState))
	{
		TStringBuilder<4096> StringBuilder;
		IrisDebugHelper::NetObjectStateToString(StringBuilder, NetRefHandle);

		// Protocol state
		UE_LOGF(LogIris, Display, "\tNetObjectState: %ls", *StringBuilder);
	}
#endif

	if (!EnumHasAnyFlags(PrintTraits, EPrintDebugInfoTraits::NoProtocolState))
	{
		const FString ClassConfig = PrintClassConfigOfObject(ObjectIndex);
		if (!ClassConfig.IsEmpty())
		{
			UE_LOGF(LogIris, Display, "\tClassConfig: %ls", *ClassConfig);
		}
	}

	UE_LOGF(LogIris, Display, "");
	UE_LOGF(LogIris, Display, "For Connection: %ls", *PrintConnectionInfo(ConnectionId))
	UE_LOGF(LogIris, Display, "");

	if (GetReplicationSystem()->IsServer())
	{
		// Connection info
		if (const FReplicationConnection* Connection = Connections.GetConnection(ConnectionId))
		{
			if (Filtering.GetRelevantObjectsInScope(ConnectionId).IsBitSet(ObjectIndex))
			{
				UE_LOGF(LogIris, Display, "\tRelevant to connection: %d", ConnectionId);
			}
			else
			{
				UE_LOGF(LogIris, Display, "\tNot relevant to connection: %d", ConnectionId);
			}

			if (const FReplicationWriter* ReplicationWriter = Connection->ReplicationWriter)
			{
				// Replication Writer Info
				UE_LOGF(LogIris, Display, "\tReplicationWriter: %ls", *ReplicationWriter->PrintObjectInfo(ObjectIndex));
			}
			else
			{
				UE_LOGF(LogIris, Display, "\tReplicationWriter: not found ?");
			}

			// Prioritizer; subobjects are scheduled with their root
			const FInternalNetRefIndex RootObjectIndex = NetRefHandleManager->GetRootObjectInternalIndexOfAnyObject(ObjectIndex);
			const FReplicationPrioritization::FPrioritizerInfo* PrioritizerInfo = Prioritization.GetObjectPrioritizerInfo(RootObjectIndex);
			const FString RootSource = RootObjectIndex != ObjectIndex ? FString::Printf(TEXT(" (from %s)"), *NetRefHandleManager->PrintObjectFromIndex(RootObjectIndex)) : FString();
			UE_LOGF(LogIris, Display, "\tPrioritizer: %ls Priority: %f%ls", PrioritizerInfo ? *PrioritizerInfo->Name.ToString() : TEXT("None (static priority)"),
				Prioritization.GetObjectPriorityForConnection(ConnectionId, RootObjectIndex), *RootSource);

			// DeltaCompression info
			if (DeltaManager.GetDeltaCompressionStatus(ObjectIndex) == ENetObjectDeltaCompressionStatus::Allow)
			{
				UE_LOGF(LogIris, Display, "\tDeltaCompression: %ls", *DeltaManager.PrintDeltaCompressionStatus(ConnectionId, ObjectIndex));
			}
			else
			{
				UE_LOGF(LogIris, Display, "\tDeltaCompression: not enabled");
			}
		}
		else
		{
			UE_LOGF(LogIris, Display, "\tNo valid connection with id: %u", ConnectionId);
		}

		// World location
		if (const TOptional<FWorldLocations::FWorldInfo> WorldInfo = WorldLocations.GetWorldInfo(ObjectIndex))
		{
			UE_LOGF(LogIris, Display, "\tWorldLocation: %ls | CullDistance: %f", *WorldInfo->WorldLocation.ToCompactString(), WorldInfo->CullDistance);
		}
		else
		{
			UE_LOGF(LogIris, Display, "\tWorldLocation: None");
		}

		// Filter Info
		UE_LOGF(LogIris, Display, "\tFilterInfo: %ls", *Filtering.PrintFilterObjectInfo(ObjectIndex, ConnectionId));

		// Filter groups; a subobject's parents and root are listed too since their groups can affect it
		{
			const FNetObjectGroups& NetObjectGroups = ReplicationSystemInternal->GetGroups();
			for (FInternalNetRefIndex GroupObjectIndex = ObjectIndex; GroupObjectIndex != InvalidInternalNetRefIndex; GroupObjectIndex = NetRefHandleManager->GetReplicatedObjectDataNoCheck(GroupObjectIndex).SubObjectParentIndex)
			{
				const TArrayView<const FNetObjectGroupHandle::FGroupIndexType> GroupIndexes = NetObjectGroups.GetGroupIndexesOfNetObject(GroupObjectIndex);
				if (GroupObjectIndex == ObjectIndex)
				{
					UE_LOGF(LogIris, Display, "\tFilterGroups: %d groups", GroupIndexes.Num());
				}
				else if (!GroupIndexes.IsEmpty())
				{
					UE_LOGF(LogIris, Display, "\tFilterGroups of parent %ls: %d groups", *NetRefHandleManager->PrintObjectFromIndex(GroupObjectIndex), GroupIndexes.Num());
				}

				for (int32 GroupIt = 0; GroupIt < GroupIndexes.Num(); ++GroupIt)
				{
					UE_LOGF(LogIris, Display, "\t\t[%i] %ls", GroupIt, *PrintGroupInfo(NetObjectGroups, Filtering, NetObjectGroups.GetHandleFromIndex(GroupIndexes[GroupIt])));
				}
			}
		}

		// Child Dependents
		{
			const TArrayView<const FDependentObjectInfo> DependentInfos = NetRefHandleManager->GetDependentObjectInfos(ObjectIndex);
			
			UE_CLOGF(!DependentInfos.IsEmpty(), LogIris, Display, "\tChildDependents: %d childs", DependentInfos.Num());
			for (int32 i=0; i < DependentInfos.Num(); ++i)
			{
				UE_LOGF(LogIris, Display, "\t\t[%i] %ls (%ls)", i, *NetRefHandleManager->PrintObjectFromIndex(DependentInfos[i].NetRefIndex), LexToString(DependentInfos[i].SchedulingHint));
			}

		}

		// Parent Dependents
		{
			const TArrayView<const FInternalNetRefIndex> ParentDependents = NetRefHandleManager->GetDependentObjectParents(ObjectIndex);
			UE_CLOGF(!ParentDependents.IsEmpty(), LogIris, Display, "\tParentDependents: %d parents", ParentDependents.Num());
			for (int32 i = 0; i < ParentDependents.Num(); ++i)
			{
				UE_LOGF(LogIris, Display, "\t\t[%i] %ls", i, *NetRefHandleManager->PrintObjectFromIndex(ParentDependents[i]));
			}
		}

		// Creation dependencies
		{
			TConstArrayView<const FInternalNetRefIndex> CreationDependencies = NetRefHandleManager->GetCreationDependencies(ObjectIndex);
			UE_CLOGF(!CreationDependencies.IsEmpty(), LogIris, Display, "\tCreationDependencies: %d parents", CreationDependencies.Num());
			for (int32 i=0; i < CreationDependencies.Num(); i++)
			{
				UE_LOGF(LogIris, Display, "\t\t[%i] %ls", i, *NetRefHandleManager->PrintObjectFromIndex(CreationDependencies[i]));
			}
		}
	}
	else
	{
		if (const FReplicationConnection* Connection = Connections.GetConnection(ConnectionId))
		{
			if (const FReplicationReader* ReplicationReader = Connection->ReplicationReader)
			{
				UE_LOGF(LogIris, Display, "\tReplicationReader: %ls", *ReplicationReader->PrintObjectInfo(ObjectIndex, NetRefHandle));
			}
			else
			{
				UE_LOGF(LogIris, Display, "\tReplicationReader not found ?");
			}
		}
		else
		{
			UE_LOGF(LogIris, Display, "\tNo valid connection with id: %u", ConnectionId);
		}
	}
	
	UE_LOGF(LogIris, Display, "");
	UE_LOGF(LogIris, Display, "################ Stopped Printing debug info for: %ls ################", *NetRefHandleManager->PrintObjectFromNetRefHandle(NetRefHandle));

	// Log dependents if requested
	if (GetReplicationSystem()->IsServer() && EnumHasAnyFlags(PrintTraits, EPrintDebugInfoTraits::WithDependents))
	{
		const TArrayView<const FDependentObjectInfo> ChildDependents = NetRefHandleManager->GetDependentObjectInfos(ObjectIndex);
		for (const FDependentObjectInfo& DependentInfo : ChildDependents)
		{
			UE_LOGF(LogIris, Display, "");
			UE_LOGF(LogIris, Display, "################ Start printing dependent %ls of parent %ls ################", *NetRefHandleManager->PrintObjectFromIndex(DependentInfo.NetRefIndex), *NetRefHandleManager->PrintObjectFromIndex(ObjectIndex));
			UE_LOGF(LogIris, Display, "");
			PrintDebugInfoForNetRefHandle(NetRefHandleManager->GetNetRefHandleFromInternalIndex(DependentInfo.NetRefIndex), ConnectionId, PrintTraits);
		}
	}
}
