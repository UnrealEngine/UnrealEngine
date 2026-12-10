// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityMetaDataProxyObserver.h"

#include "EntityCommonFragments.h"
#include "EntityMetaDataProxySubsystem.h"
#include "Mass/ExecutionContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityMetaDataProxyObserver)

UEntityMetaDataProxyObserver::UEntityMetaDataProxyObserver()
	: Query(*this)
{
	ObservedTypes.Add(FVerseEntityFragment::StaticStruct());
	ObservedOperations = EMassObservedOperationFlags::Add;

	// Where UEntityMetaDataProxySubsystem is
	ExecutionFlags = static_cast<int32>(EProcessorExecutionFlags::EditorWorld);
}

void UEntityMetaDataProxyObserver::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	Query.AddRequirement<FVerseEntityFragment>(EMassFragmentAccess::ReadOnly);
}

void UEntityMetaDataProxyObserver::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	const UEntityMetaDataProxySubsystem* Subsystem = UEntityMetaDataProxySubsystem::Get(GetWorld());
	UE::EntityMetaData::FEntityMetaDataProxies* Proxies = Subsystem ? Subsystem->GetProxies() : nullptr;
	if (!Proxies)
	{
		return;
	}

	Query.ForEachEntityChunk(Context, [Proxies](FMassExecutionContext& Context)
	{
		// Which entities they are is not known here: the creation observers run before the initial fragment values are applied, so
		// FVerseEntityFragment still points to nothing. The proxies look them up at their next Tick
		Proxies->NotifyMassEntitiesAddedToScene(Context.GetEntities());
	});
}
