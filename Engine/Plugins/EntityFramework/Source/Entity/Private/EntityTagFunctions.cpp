// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityTagFunctions.h"

#include "Entity.h"
#include "EntityRegistryBase.h"
#include "SimulationEntity.h"
#include "Tag.h"
#include "TagComponent.h"
#include "TagComponentLogging.h"
#include "TagQueryManagerComponent.h"
#include "UObject/UObjectGlobals.h"

#include "Entity.gen.h"

bool GVerseEntityTagFunctionsUseSimpleEntityTraversal = false;
static FAutoConsoleVariableRef CVarVerseEntityTagFunctionsUseSimpleEntityTraversal(
	TEXT("Verse.EntityTagFunctions.UseSimpleEntityTraversal"),
	GVerseEntityTagFunctionsUseSimpleEntityTraversal,
	TEXT("If true the entity hierarchy is traversed not using the various acceleration caches.\n"),
	ECVF_Default);

namespace verse
{

namespace EntityTagFunctions
{

FVerseTagKey AddTag(TNonNullPtr<entity> InEntity, TNonNullPtr<tag> Tag)
{
	if (InEntity->IsInValidState())
	{
		if (tag_component* TagComponent = UE::SceneGraphAPI::GetOrCreateComponentByType<tag_component>(InEntity))
		{
			return TagComponent->AddTag(Tag);
		}
	}

	VERSE_TAG_COMPONENT_LOGF(Error, "%s: '%ls(0x%p)' cannot add a tag when not in a valid state.'", __FUNCTION__, *InEntity->GetName(), InEntity.Get());

	return FVerseTagKey();
}

TOptional<EVerseTrue> RemoveTag(TNonNullPtr<entity> InEntity, const FVerseTagKey& Key)
{
	if (tag_component* TagComponent = InEntity->GetComponentByType<tag_component>())
	{
		return TagComponent->RemoveTag(Key);
	}

	return TOptional<EVerseTrue>{};
}

TOptional<EVerseTrue> RemoveAllTags(TNonNullPtr<entity> InEntity, castable_subtype<tag> tag_type)
{
	if (tag_component* TagComponent = InEntity->GetComponentByType<tag_component>())
	{
		return TagComponent->RemoveAllTags(tag_type);
	}

	return TOptional<EVerseTrue>{};
}

TOptional<EVerseTrue> RemoveAllTagsExcept(TNonNullPtr<entity> InEntity, castable_subtype<tag> tag_type)
{
	if (tag_component* TagComponent = InEntity->GetComponentByType<tag_component>())
	{
		return TagComponent->RemoveAllTagsExcept(tag_type);
	}

	return TOptional<EVerseTrue>{};
}

TOptional<EVerseTrue> RemoveAllTagsExcept(TNonNullPtr<entity> InEntity, const TArray<castable_subtype<tag>>& tag_types)
{
	if (tag_component* TagComponent = InEntity->GetComponentByType<tag_component>())
	{
		return TagComponent->RemoveAllTagsExcept(tag_types);
	}

	return TOptional<EVerseTrue>{};
}

TOptional<EVerseTrue> ContainsTag(const TNonNullPtr<const entity> InEntity, castable_subtype<tag> tag_type)
{
	if (const tag_component* TagComponent = InEntity->GetComponentByType<tag_component>())
	{
		return TagComponent->ContainsTag(tag_type);
	}

	return TOptional<EVerseTrue>{};
}

TOptional<EVerseTrue> ContainsAllTags(const TNonNullPtr<const entity> InEntity, const TArray<castable_subtype<tag>>& tag_types)
{
	if (const tag_component* TagComponent = InEntity->GetComponentByType<tag_component>())
	{
		return TagComponent->ContainsAllTags(tag_types);
	}

	return TOptional<EVerseTrue>{};
}

TOptional<EVerseTrue> ContainsAnyTag(const TNonNullPtr<const entity> InEntity, const TArray<castable_subtype<tag>>& tag_types)
{
	if (const tag_component* TagComponent = InEntity->GetComponentByType<tag_component>())
	{
		return TagComponent->ContainsAnyTag(tag_types);
	}

	return TOptional<EVerseTrue>{};
}

// A null caller path is a native caller and is never filtered; a Verse caller path filters per Entity.EnforceAccessSpecifiers.
TArray<TNonNullPtr<entity>> Private::FindDescendantEntitiesWithTagImpl(const TNonNullPtr<entity> InEntity, castable_subtype<tag> tag_type, const UE::Core::FWeakVersePath* CallerPath)
{
	TArray<TNonNullPtr<entity>> Results;
	VERSE_TAG_RETURN_IF_NULL_TYPE(tag_type, InEntity, Results);

	const bool bFilterAccess = CallerPath && CVarEnforceAccessSpecifiers.GetValueOnAnyThread();
	// The tag component itself is not checked: this epic_internal implementation reads tags on the caller's behalf, so only the path to the entity matters.
	// Tag caches are not path aware, so their hits are checked against the hierarchy between the query root and the entity.
	auto AppendTagged = [&Results, &InEntity, CallerPath, bFilterAccess](const TArray<TNonNullPtr<entity>>& Tagged) {
		for (const TNonNullPtr<entity>& Entity : Tagged)
		{
			if (!bFilterAccess || FForEachEntityHelper::IsDescendantAccessible(InEntity, Entity, *CallerPath))
			{
				Results.Emplace(Entity);
			}
		}
	};

	// If not in the scene or simple traversal is forced do a trivial (and expensive) traversal of all children not using any entity caches.
	if (!InEntity->IsInScene() || UNLIKELY(GVerseEntityTagFunctionsUseSimpleEntityTraversal)
#if WITH_EDITOR
		|| UE::SceneGraphUtil::IsAuthoringEntityData(InEntity)
#endif
		)
	{
		auto PerEntityFunctor = [&Results, &tag_type](TNonNullPtr<entity> Entity) {
			if (Entity->ContainsTag(tag_type))
			{
				Results.Emplace(Entity);
			}
			return FForEachEntityHelper::EControlFlow::StepInto;
		};

		PerEntityFunctor(InEntity);
		if (CallerPath)
		{
			FForEachEntityHelper::VisitDescendants(InEntity, PerEntityFunctor, *CallerPath);
		}
		else
		{
			FForEachEntityHelper::VisitDescendants(InEntity, PerEntityFunctor);
		}
	}
	// Expect the world to be set up as well as the tag_query_manager_component if the entity is in the scene.
	else 
	{
		UWorld* World = InEntity->GetWorld();
		UEntityRegistryBase* EntityRegistry = UEntityRegistryBase::GetFromWorld(World);
		if (ensure(EntityRegistry))
		{
			tag_query_manager_component* RootTagQueryManagerComponent = nullptr;
			auto PerEntityRegistryFunctor = [&Results, &tag_type, &RootTagQueryManagerComponent, &AppendTagged](TNonNullPtr<IEntityRegistryQueryHelper> EntityRegistryQueryHelper) {
				for (component* C : EntityRegistryQueryHelper->FindComponents(tag_query_manager_component::StaticClass()))
				{
					tag_query_manager_component* TagQueryManagerComponent = static_cast<tag_query_manager_component*>(C);

					// If this is the iteration we found the RootTagQueryManagerComponent we should skip it here, it has been taken care of in the PerEntityFunctor.
					if (TagQueryManagerComponent != RootTagQueryManagerComponent)
					{
						AppendTagged(TagQueryManagerComponent->FindEntitiesWithTag(tag_type));
					}
				}
				};

			auto PerEntityFunctor = [&Results, &tag_type, &RootTagQueryManagerComponent, &AppendTagged](TNonNullPtr<entity> Entity) {
				// If we haven't found a tag_query_manager_component at this point we need to look for it. Once we have found one we should stop looking, if there are more nested simulations under us the PerEntityRegistryFunctor will take care of all those tagged entities. 
				if (!RootTagQueryManagerComponent)
				{
					if (tag_query_manager_component* TagQueryManagerComponent = Entity->GetComponentByType<tag_query_manager_component>())
					{
						RootTagQueryManagerComponent = TagQueryManagerComponent;
						AppendTagged(TagQueryManagerComponent->FindEntitiesWithTag(tag_type));
					}
					else if (Entity->ContainsTag(tag_type))
					{
						Results.Emplace(Entity);
					}
				}
			};

			if (CallerPath)
			{
				EntityRegistry->TraverseDescendantEntityHierarchy(InEntity, PerEntityFunctor, PerEntityRegistryFunctor, *CallerPath);
			}
			else
			{
				EntityRegistry->TraverseDescendantEntityHierarchy(InEntity, PerEntityFunctor, PerEntityRegistryFunctor);
			}
		}
	}

	return Results;
}

TArray<TNonNullPtr<entity>> FindDescendantEntitiesWithTag(const TNonNullPtr<entity> InEntity, castable_subtype<tag> tag_type)
{
	return Private::FindDescendantEntitiesWithTagImpl(InEntity, tag_type, nullptr);
}

TArray<TNonNullPtr<entity>> FindDescendantEntitiesWithTag(const TNonNullPtr<entity> InEntity, castable_subtype<tag> tag_type, const UE::Core::FWeakVersePath& CallerPath)
{
	return Private::FindDescendantEntitiesWithTagImpl(InEntity, tag_type, &CallerPath);
}

TArray<TNonNullPtr<entity>> FindAncestorEntitiesWithTag(const TNonNullPtr<entity> InEntity, castable_subtype<tag> tag_type)
{
	TArray<TNonNullPtr<entity>> Results;
	VERSE_TAG_RETURN_IF_NULL_TYPE(tag_type, InEntity, Results);

	FForEachEntityHelper::ForEachAncestorEntity(InEntity,
		[&Results, &tag_type](TNotNull<entity*> AncestorEntity) {
			if (auto* TagComp = AncestorEntity->GetComponentByType<tag_component>())
			{
				if (TagComp->ContainsTag(tag_type))
				{
					Results.Emplace(AncestorEntity);
				}
			}
			return true;
		});

	return Results;
}

TInterfaceInstance<has_tags> AsHasTags(const TNonNullPtr<entity> InEntity)
{
	if (InEntity->IsInValidState())
	{
		if (tag_component* TagComponent = InEntity->GetOrCreateComponentByType<tag_component>())
		{
			return TInterfaceInstance<has_tags>(TagComponent);
		}
	}

	VERSE_TAG_COMPONENT_LOGF(Error, "%s: '%ls(0x%p)' cannot interpret entity as has_tags when not in a valid state.'", __FUNCTION__, *InEntity->GetName(), InEntity.Get());

	return TInterfaceInstance<has_tags>(EDefaultConstructNonNullPtr::UnsafeDoNotUse);
}

} // namespace EntityTagFunctions

} // namespace verse

namespace verse
{

TArray<TNonNullPtr<entity>> SceneGraph::operator_U_2eFindDescendantEntitiesWithTag_U(TNonNullPtr<entity> InEntity, castable_subtype<tag> tag_type)
{
	return EntityTagFunctions::FindDescendantEntitiesWithTag(InEntity, tag_type, UE::AccessSpecifier::GetCallerVersePath());
}

TArray<TNonNullPtr<entity>> SceneGraph::operator_U_2eFindAncestorEntitiesWithTag_U(TNonNullPtr<entity> InEntity, castable_subtype<tag> tag_type)
{
	return EntityTagFunctions::FindAncestorEntitiesWithTag(InEntity, tag_type);
}

} // namespace verse