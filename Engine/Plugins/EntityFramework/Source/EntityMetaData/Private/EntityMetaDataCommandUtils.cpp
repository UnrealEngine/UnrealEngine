// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityMetaDataCommandUtils.h"

#include "Editor.h"
#include "Engine/World.h"
#include "EntityClassMetaData.h"
#include "EntityMetaDataEnabledForTests.h"
#include "EntityMetaDataLog.h"
#include "EntityMetaDataPackageScan.h"
#include "EntityWorldMetaData.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsInvalidation.h"
#include "Subsystems/SubsystemCollection.h"
#include "UObject/UObjectGlobals.h"

namespace UE::EntityMetaData
{

void Private::LogNoWorldMetaData(const UWorld* InWorld)
{
	if (!IsEnabled())
	{
		UE_LOGF(LogEntityMetaData, Display, "No entity metadata for world '%ls': SceneGraph.EntityMetaData.Enabled is off", *GetNameSafe(InWorld));
		return;
	}
	UE_LOGF(LogEntityMetaData, Display, "No entity metadata for world '%ls'", *GetNameSafe(InWorld));
}

void Private::ApplyEntityMetaDataEnabledChange()
{
	// Before the editor exists (a value read at startup), the editor and its worlds create the subsystems themselves (ShouldCreateSubsystem)
	if (!UObjectInitialized() || GEditor == nullptr)
	{
		return;
	}
	check(IsInGameThread());
	// Set from inside a read (a reader holding metadata pointers): removing the subsystems would free what the reader holds, so the change is
	// made once nothing reads the metadata. It decides from the live state below, so running it later, or more than once, is the same
	if (UE::EntityMetaData::Generated::IsMetaDataInUse())
	{
		UE::EntityMetaData::Generated::DeferWhileMetaDataInUse([]()
		{
			ApplyEntityMetaDataEnabledChange();
		});
		return;
	}
	// Set from inside a change of a world store (a listener of its OnChanging, OnStoreChanged or OnStoreRebuilt, or a Refresh) or from inside
	// a package change notification:
	// removing the subsystems would stop that notifying watcher and reset that store in the middle of the change. Only a test switches the
	// variable (the console cannot), and no test does it from there: refused, with nothing changed
	bool bChanging = UEntityClassMetaData::Get() != nullptr && UEntityClassMetaData::Get()->IsNotifyingPackageChanges();
	for (const FWorldContext& Context : GEditor->GetWorldContexts())
	{
		const UEntityWorldMetaData* WorldMetaData = UEntityWorldMetaData::Get(Context.World());
		bChanging = bChanging || (WorldMetaData != nullptr && WorldMetaData->IsStoreChanging());
	}
	if (!ensureMsgf(!bChanging, TEXT("SceneGraph.EntityMetaData.Enabled switched from inside a store change or a package change notification: refused, the subsystems are left as they are")))
	{
		return;
	}
	// Compared with what exists rather than with the variable's previous value: a value from an ini is applied before this callback is bound.
	// Off, the world metadata of an editor world counts too, as a safeguard: no world metadata exists without the class metadata (the editor
	// initializes its subsystems before it creates its first world, and a value set before that creates nothing)
	const bool bEnabledNow = IsEnabled();
	if (bEnabledNow)
	{
		if (UEntityClassMetaData::Get() != nullptr)
		{
			return;
		}
	}
	else
	{
		bool bAnyExists = UEntityClassMetaData::Get() != nullptr;
		for (const FWorldContext& Context : GEditor->GetWorldContexts())
		{
			bAnyExists = bAnyExists || UEntityWorldMetaData::Get(Context.World()) != nullptr;
		}
		if (!bAnyExists)
		{
			return;
		}
	}
	if (bEnabledNow)
	{
		// The class metadata first: the world metadata subscribes to it when it initializes. Each world metadata created here reads its world
		// in its PostInitialize, which the world's subsystem collection calls on a subsystem added after the world's own PostInitialize
		FSubsystemCollectionBase::ActivateExternalSubsystem(UEntityClassMetaData::StaticClass());
		FSubsystemCollectionBase::ActivateExternalSubsystem(UEntityWorldMetaData::StaticClass());
		// A listener of a tree built during the activation (an OnResolvedTreeCreated handler reads the tree) may have turned the metadata off:
		// that turn-off ran at the end of the build and broadcast false, so true is not broadcast after it. Tested on the variable, which that
		// turn-off set: before the editor's subsystems exist the activation creates nothing, and true is broadcast all the same
		if (IsEnabled())
		{
			OnEnabledChanged().Broadcast(true);
		}
	}
	else
	{
		// The listeners first, while the world metadata they are made on still exists
		OnEnabledChanged().Broadcast(false);
		FSubsystemCollectionBase::DeactivateExternalSubsystem(UEntityWorldMetaData::StaticClass());
		FSubsystemCollectionBase::DeactivateExternalSubsystem(UEntityClassMetaData::StaticClass());
	}
}

} // namespace UE::EntityMetaData
