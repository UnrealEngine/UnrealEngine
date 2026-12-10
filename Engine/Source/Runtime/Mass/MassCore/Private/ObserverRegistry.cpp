// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Mass/ObserverRegistry.h"
#include "Mass/ModuleElementLedger.h"
#include "ModuleElementLedgerImpl.h"
#include "HAL/CriticalSection.h"
#include "Misc/ScopeLock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ObserverRegistry)

//----------------------------------------------------------------------//
// UMassObserverRegistry
//----------------------------------------------------------------------//
UMassObserverRegistry::UMassObserverRegistry()
{
	// there can be only one!
	check(HasAnyFlags(RF_ClassDefaultObject));

	RegisterUnloadParticipant();
}

void UMassObserverRegistry::RegisterUnloadParticipant()
{
	// locked check-then-register, same latch idiom as RegisterStaticTypeRegistryUnloadParticipant: the handle is a
	// CDO-singleton member and this is reachable from every RegisterObserver and FMassObserverManager::Initialize
	static FCriticalSection LatchCS;
	UE::TScopeLock ScopeLock(LatchCS);
	if (UE::Mass::ModuleElementLedger::IsParticipantRegistrationCurrent(UnloadParticipantHandle))
	{
		return;
	}
	// once the OnPreExit retirement has landed there is nothing to re-register with: the attempt would only
	// revive-and-register a husk, on every call
	if (UE::Mass::FModuleElementLedger::IsRetiredAtExit())
	{
		return;
	}
	UnloadParticipantHandle.Reset();

	// never parks: no notification walk holds references into the registry's maps
	const auto ApplyDuringBroadcast = [this](const UE::Mass::FModuleUnloadContext& Context, const TSharedRef<const UE::Mass::FModuleUnloadManifest>&)
	{
		OnModulePackagesUnloaded(Context);
		return UE::Mass::EModuleUnloadDisposition::Applied;
	};
	const auto NoParkedWorkDeadline = [](UE::Mass::EModuleUnloadDeadline) {};
	UnloadParticipantHandle = UE::Mass::ModuleElementLedger::RegisterManifestUnloadParticipant(
		ApplyDuringBroadcast, NoParkedWorkDeadline, TEXT("MassObserverRegistry"));
}

void UMassObserverRegistry::BeginDestroy()
{
	UE::Mass::ModuleElementLedger::UnregisterUnloadParticipant(UnloadParticipantHandle);
	Super::BeginDestroy();
}

void UMassObserverRegistry::RegisterObserver(TNotNull<const UScriptStruct*> ObservedType, const uint8 OperationFlags, const TSubclassOf<UMassProcessor>& ObserverClass)
{
	check(ObserverClass);
	RegisterUnloadParticipant();
	ensureAlwaysMsgf(UE::Mass::IsSparse(ObservedType) == false, TEXT("%hs: trying to register observer for %s, but observing sparse elements is not supported at the moment.")
		, __FUNCTION__, *ObservedType->GetName());

	for (uint8 OperationIndex = 0; OperationIndex < static_cast<uint8>(EMassObservedOperation::MAX); ++OperationIndex)
	{
		if ((OperationFlags & (1 << OperationIndex)))
		{
			ElementObserverMaps[OperationIndex].FindOrAdd(ObservedType).AddUnique(FSoftClassPath(ObserverClass));
		}
	}
}

void UMassObserverRegistry::RegisterObserver(const UScriptStruct& ObservedType, const EMassObservedOperation Operation, const TSubclassOf<UMassProcessor>& ObserverClass)
{
	ensureAlwaysMsgf(UE::Mass::IsSparse(&ObservedType) == false, TEXT("%hs: trying to register observer for %s, but observing sparse elements is not supported at the moment.")
		, __FUNCTION__, *ObservedType.GetName());

	RegisterObserver(&ObservedType, static_cast<uint8>(1 << static_cast<uint8>(Operation)), ObserverClass);
}

void UMassObserverRegistry::OnModulePackagesUnloaded(const UE::Mass::FModuleUnloadContext& Context)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UMassObserverRegistry::OnModulePackagesUnloaded);

	// observer classes are soft paths, matchable only by package name
	const auto ProcessObserversMap = [&Context](FObserverClassesMap& ObserversMap)
	{
		for (auto MapIt = ObserversMap.CreateIterator(); MapIt; ++MapIt)
		{
			// the entry dies with its observed type too; a null-resolving key is a type already destroyed,
			// removable only here
			const UScriptStruct* ObservedType = MapIt->Key.ResolveObjectPtr();
			if (ObservedType == nullptr || Context.IsAffected(ObservedType))
			{
				UE_LOGF(LogMass, Log, "%s: removed registered observers of unloaded type %ls", __FUNCTION__
					, ObservedType ? *ObservedType->GetName() : TEXT("null"));
				MapIt.RemoveCurrent();
				continue;
			}

			TArray<FSoftClassPath>& ObserverClasses = MapIt->Value;

			for (auto ObserverIt = ObserverClasses.CreateIterator(); ObserverIt; ++ObserverIt)
			{
				const FSoftClassPath& ObserverClass = *ObserverIt;
				const FName ObserverPackageName = ObserverClass.GetLongPackageFName();
				if (Context.IsUnloading(ObserverPackageName))
				{
					UE_LOGF(LogMass, Log, "%s: removed observer %ls (%ls)", __FUNCTION__, *ObserverClass.ToString()
						, *ObserverPackageName.ToString());
					ObserverIt.RemoveCurrent();
				}
			}

			if (ObserverClasses.Num() == 0)
			{
				MapIt.RemoveCurrent();
			}
		}
	};

	for (uint8 OperationIndex = 0; OperationIndex < static_cast<uint8>(EMassObservedOperation::MAX); ++OperationIndex)
	{
		ProcessObserversMap(ElementObserverMaps[OperationIndex]);
	}
}
