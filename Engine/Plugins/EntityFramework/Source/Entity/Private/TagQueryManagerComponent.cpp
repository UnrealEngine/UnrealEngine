// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TagQueryManagerComponent.h"

#include "Entity.h"
#include "SimulationEntity.h"
#include "Tag.h"
#include "TagComponent.h"
#include "TagComponentLogging.h"
#include "UObject/UObjectGlobals.h"
#include "VerseTagTypeInfoContainer.h"

#include "Entity.gen.h"

#include "SceneGraph.tag_query_manager_component.gen.ipp"

namespace verse { TAG_QUERY_MANAGER_COMPONENT_IMPL() }

namespace verse 
{

tag_query_manager_component::tag_query_manager_component()
{
#if WITH_EDITOR
	FCoreUObjectDelegates::OnVerseDeadObjectReferences.AddUObject(this, &verse::tag_query_manager_component::HandleDeadObjectReferences);
#endif
}

#if WITH_EDITOR
void tag_query_manager_component::HandleDeadObjectReferences(const TSet<UClass*>& DeadClasses, const TSet<UObject*>& ActiveInstances, const TSet<UObject*>& TemplateInstances)
{
	for (auto It = TaggedObjectsMap.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid() || !It.Value().IsValid())
		{
			It.RemoveCurrent();
		}
	}

	TaggedObjectsMap.Compact();
	TaggedObjectsMap.Shrink();
}
#endif

void tag_query_manager_component::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);

	tag_query_manager_component* Instance = (tag_query_manager_component*)(InThis);

	for (auto& It : Instance->TaggedObjectsMap)
	{
		Collector.AddPropertyReferencesWithStructARO(FVerseTagTypeInfo::StaticStruct(), &It.Key, Instance);
	}
}

void tag_query_manager_component::OnUninitializingInternal()
{
	if (TaggedObjectsMap.Num() > 0)
	{
		VERSE_TAG_COMPONENT_LOGF(Warning, "Expecting zero registered objects at this point, but there are still %d registered in %ls. Clearing out remaining registrations.", TaggedObjectsMap.Num(), *GetFullName());

		TaggedObjectsMap.Empty();
	}

	Super::OnUninitializingInternal();
}

void tag_query_manager_component::RegisterObject(tag_component* TaggedObject)
{
#if WITH_SERVER_CODE
	if (!IsValid(TaggedObject))
	{
		return;
	}

	VERSE_TAG_COMPONENT_LOGF(Verbose, "Starting to register object %ls", *TaggedObject->GetFullName());

	TSet<FVerseTagTypeInfo> UniqueTagTypes;
	for (auto It = TaggedObject->CreateTypeInfoIterator(); It; ++It)
	{
		const FVerseTagTypeInfo& TypeInfo = *It;
		UniqueTagTypes.Add(TypeInfo);

		TArray<FVerseTagTypeInfo> ExpandedTags;
		TypeInfo.GetParentTagTypes(ExpandedTags);
		for (const FVerseTagTypeInfo& T : ExpandedTags)
		{
			UniqueTagTypes.Add(T);
		}
	}

	for (const FVerseTagTypeInfo& T : UniqueTagTypes)
	{
		if (T.IsValid())
		{
			VERSE_TAG_COMPONENT_LOGF(Verbose, "Registering object %ls for tag type %ls.", *TaggedObject->GetFullName(), *T.GetInternalType()->GetFullName());

			TaggedObjectsMap.Add(T, TaggedObject);
		}
		else
		{
			VERSE_TAG_COMPONENT_LOGF(Warning, "%ls contains an invalid tag, has the tag class been unloaded too early?", *TaggedObject->GetFullName());
		}
	}
#endif
}

void tag_query_manager_component::UnregisterObject(tag_component* TaggedObject)
{
#if WITH_SERVER_CODE
	if (!IsValid(TaggedObject))
	{
		return;
	}

	VERSE_TAG_COMPONENT_LOGF(Verbose, "Starting to unregister object %ls", *TaggedObject->GetFullName());

	TSet<FVerseTagTypeInfo> UniqueTagTypes;
	for (auto It = TaggedObject->CreateTypeInfoIterator(); It; ++It)
	{
		const FVerseTagTypeInfo& TypeInfo = *It;
		UniqueTagTypes.Add(TypeInfo);

		TArray<FVerseTagTypeInfo> ExpandedTags;
		TypeInfo.GetParentTagTypes(ExpandedTags);
		for (const FVerseTagTypeInfo& T : ExpandedTags)
		{
			UniqueTagTypes.Add(T);
		}
	}

	for (const FVerseTagTypeInfo& T : UniqueTagTypes)
	{
		if (T.IsValid())
		{
			VERSE_TAG_COMPONENT_LOGF(Verbose, "Unregistering object %ls for tag type %ls.", *TaggedObject->GetFullName(), *T.GetInternalType()->GetFullName());

			TaggedObjectsMap.Remove(T, TaggedObject);
			if (TaggedObjectsMap.Num(T) == 0)
			{
				TaggedObjectsMap.Remove(T);
			}
		}
		else
		{
			VERSE_TAG_COMPONENT_LOGF(Warning, "%ls contains an invalid tag, has the tag class been unloaded too early?", *TaggedObject->GetFullName());
		}
	}
#endif
}

TArray<TNonNullPtr<entity>> tag_query_manager_component::FindEntitiesWithTag(castable_subtype<tag> TagType) const
{
	TArray<TNonNullPtr<entity>> Results;
	VERSE_TAG_RETURN_IF_NULL_TYPE(TagType, this, Results);

	UClass* TagTypeClass = TagType.AsUEClassChecked();

	TArray<TWeakObjectPtr<tag_component>> ObjectsWithTag;
	TaggedObjectsMap.MultiFind(FVerseTagTypeInfo(TagTypeClass), ObjectsWithTag);

	VERSE_TAG_COMPONENT_LOGF(Verbose, "Found %d objects with tag type %ls.", ObjectsWithTag.Num(), *TagTypeClass->GetFullName());

	Results.Reserve(ObjectsWithTag.Num());

	for (TWeakObjectPtr<tag_component> Object : ObjectsWithTag)
	{
		if (!Object.IsValid())
		{
			continue;
		}

		VERSE_TAG_COMPONENT_LOGF(Verbose, "Found object %ls has tag type %ls.", *Object->GetFullName(), *TagTypeClass->GetFullName());

		Results.AddUnique(Object->GetEntity());
	}

	return Results;
}

tag_query_manager_component* tag_query_manager_component::GetForEntity(entity* InEntity)
{
	if (entity* SimulationEntity = ASimulationEntity::GetSimulationEntity(InEntity))
	{
		return SimulationEntity->GetComponentByType<tag_query_manager_component>();
	}

	VERSE_TAG_COMPONENT_LOGF(Verbose, "Found no simulation_entity for entity %ls.", *InEntity->GetFullName());

	return nullptr;
}

tag_query_manager_component* tag_query_manager_component::GetOrCreateForEntity(entity* InEntity)
{
	if (entity* SimulationEntity = ASimulationEntity::GetSimulationEntity(InEntity))
	{
		return SimulationEntity->GetOrCreateComponentByType<tag_query_manager_component>();
	}

	VERSE_TAG_COMPONENT_LOGF(Verbose, "Found no simulation_entity for entity %ls.", *InEntity->GetFullName());

	return nullptr;
}

} // namespace verse