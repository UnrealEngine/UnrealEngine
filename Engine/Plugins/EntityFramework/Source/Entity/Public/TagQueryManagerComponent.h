// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "EntityTagFunctions.h"
#include "VerseTagTypeInfo.h"

#include "SceneGraph.tag_query_manager_component.gen.h"

#if WITH_AUTOMATION_WORKER
namespace FVerseTagQueryTest { class FTagQueryTestFixture; }
#endif


namespace verse
{

class tag;
class tag_component;

class tag_query_manager_component : public component
{
	TAG_QUERY_MANAGER_COMPONENT_DEF()

public:
	ENTITY_API tag_query_manager_component();

	ENTITY_API static void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	ENTITY_API static tag_query_manager_component* GetForEntity(entity* InEntity);
	static tag_query_manager_component* GetOrCreateForEntity(entity* InEntity);

	virtual void OnUninitializingInternal() override;

	void RegisterObject(tag_component* TaggedObject);
	void UnregisterObject(tag_component* TaggedObject);

#if WITH_EDITOR
	void HandleDeadObjectReferences(const TSet<UClass*>& DeadClasses, const TSet<UObject*>& ActiveInstances, const TSet<UObject*>& TemplateInstances);
#endif

private:
	friend TArray<TNonNullPtr<entity>> verse::EntityTagFunctions::Private::FindDescendantEntitiesWithTagImpl(const TNonNullPtr<entity> InEntity, castable_subtype<tag> tag_type, const UE::Core::FWeakVersePath* CallerPath);

#if WITH_AUTOMATION_WORKER
	friend class FVerseTagQueryTest::FTagQueryTestFixture;
#endif

	// Note: do not use the tag_query_manager_component directly when needing to find descendant entities with tags, use the free EntityTagFunctions instead. The tag_query_manager_component is only an implementational detail. 
	ENTITY_API TArray<TNonNullPtr<entity>> FindEntitiesWithTag(castable_subtype<tag> TagType) const;

	TMultiMap<FVerseTagTypeInfo, TWeakObjectPtr<tag_component>> TaggedObjectsMap;
};

}
