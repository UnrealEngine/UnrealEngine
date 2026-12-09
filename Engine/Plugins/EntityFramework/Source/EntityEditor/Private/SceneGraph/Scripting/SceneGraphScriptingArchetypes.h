// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "CoreTypes.h"
#include "SceneGraph/SceneGraphEditorTypes.h"

class UBaseEntity;
class UObject;

namespace verse
{
	class entity;
}

/** Archetype inspection: the archetype chain of every object under a set of entities, gathered into one report. */
namespace UE::SceneGraphScripting
{
	/**
	 * Builds an archetype report one source at a time: AddSource follows the object's archetype chain, recording every
	 * object once, and Finish links each record to its archetype's record. Caps and flags are the tool parameters.
	 */
	struct FArchetypeGraphBuilder
	{
		FSceneGraphArchetypeReport& Report;
		int32 MaxObjects;
		int32 MaxChainDepth;
		bool bIncludeOverrides;
		bool bIncludeProperties;
		TMap<UObject*, int32> ObjectIds;

		/** Each record's archetype by record id, read once so a chain is followed through this snapshot rather than the live objects. */
		TArray<UObject*> Archetypes;
		TSet<UObject*> SourceObjects;
		bool bObjectLimitReached = false;

		/** The record id of Object, adding its record when new; INDEX_NONE once MaxObjects is reached. */
		int32 Intern(UObject* Object);

		/** Adds Object as a source with its chain. Entity is the entity it was found under, null outside any entity. */
		void AddSource(UObject* Object, UBaseEntity* Entity, ESceneGraphArchetypeSourceRole Role);

		void Finish();
	};

	/**
	 * Appends to Report the archetype graph of the entities under Roots, depth-first, with their components and owned
	 * subobjects when asked. A zero MaxEntities or MaxObjects adds nothing and sets bTruncated when there was something.
	 */
	void BuildArchetypeGraph(const TArray<verse::entity*>& Roots, FSceneGraphArchetypeReport& Report, int32 MaxEntities, int32 MaxObjects,
		int32 MaxChainDepth, bool bIncludeComponents, bool bIncludeSubobjects, bool bIncludeOverrides, bool bIncludeProperties);

	/** True when MaxChainDepth can hold a chain's own source. Raises otherwise. */
	bool ValidateMaxChainDepth(int32 MaxChainDepth);
}
