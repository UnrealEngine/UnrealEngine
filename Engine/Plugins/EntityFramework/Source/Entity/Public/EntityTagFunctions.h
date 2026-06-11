// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Entity.h"
#include "TagKey.h"

#include "Simulation.Tags.has_tags.gen.h"

namespace verse { class entity; }
namespace verse { class tag; }

namespace verse
{

namespace EntityTagFunctions
{
	ENTITY_API FVerseTagKey AddTag(TNonNullPtr<entity> InEntity, TNonNullPtr<tag> Tag);
	ENTITY_API TOptional<EVerseTrue> RemoveTag(TNonNullPtr<entity> InEntity, const FVerseTagKey& Key);
	ENTITY_API TOptional<EVerseTrue> RemoveAllTags(TNonNullPtr<entity> InEntity, castable_subtype<tag> tag_type);
	ENTITY_API TOptional<EVerseTrue> RemoveAllTagsExcept(TNonNullPtr<entity> InEntity, castable_subtype<tag> tag_type);
	ENTITY_API TOptional<EVerseTrue> RemoveAllTagsExcept(TNonNullPtr<entity> InEntity, const TArray<castable_subtype<tag>>& tag_types);
	ENTITY_API TOptional<EVerseTrue> ContainsTag(const TNonNullPtr<const entity> InEntity, castable_subtype<tag> tag_type);
	ENTITY_API TOptional<EVerseTrue> ContainsAllTags(const TNonNullPtr<const entity> InEntity, const TArray<castable_subtype<tag>>& tag_types);
	ENTITY_API TOptional<EVerseTrue> ContainsAnyTag(const TNonNullPtr<const entity> InEntity, const TArray<castable_subtype<tag>>& tag_types);
	
	ENTITY_API TInterfaceInstance<has_tags> AsHasTags(const TNonNullPtr<entity> InEntity);

	ENTITY_API TArray<TNonNullPtr<entity>> FindDescendantEntitiesWithTag(const TNonNullPtr<entity> InEntity, castable_subtype<tag> tag_type);
	ENTITY_API TArray<TNonNullPtr<entity>> FindAncestorEntitiesWithTag(const TNonNullPtr<entity> InEntity, castable_subtype<tag> tag_type);
} // namespace EntityTagFunctions

} // namespace verse
