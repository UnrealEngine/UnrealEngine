// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

class AActor;
struct FVerseTagTypeInfo;
struct FVerseTagTypeInfoContainer;

namespace verse
{
class entity;

// Actor-level Verse tag queries. An actor's tags live in either its authored markup or its backing entity's
// tag_component, never both; callers ask about the actor rather than reaching into a store. Read-only, and
// never create entities or components - mutation goes through `has_tags`, which owns the migration.
namespace ActorTagFunctions
{
	// Matching expands parent tag types. An actor with no tag store at all matches nothing, except
	// ContainsAllTags with an empty container, which has_tags documents as succeeding.
	ACTORENTITY_API bool ContainsTag(const AActor* Actor, const FVerseTagTypeInfo& TagTypeInfo);
	ACTORENTITY_API bool ContainsAllTags(const AActor* Actor, const FVerseTagTypeInfoContainer& TagTypeInfos);
	ACTORENTITY_API bool ContainsAnyTag(const AActor* Actor, const FVerseTagTypeInfoContainer& TagTypeInfos);

	// Appends the actor's tag types, deduplicated: the runtime store holds instances, so a type can repeat.
	ACTORENTITY_API void GetTagTypeInfos(const AActor* Actor, FVerseTagTypeInfoContainer& OutTagTypeInfos);

	// The entity owning Actor's runtime tags, or nullptr while its tags are still the authored ones. Lets the
	// mutation path skip the migration check on already-migrated actors; readers should use the queries above.
	ACTORENTITY_API entity* FindTagOwningEntity(const AActor* Actor);
} // namespace ActorTagFunctions

} // namespace verse
