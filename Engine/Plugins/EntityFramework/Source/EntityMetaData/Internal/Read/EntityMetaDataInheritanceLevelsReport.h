// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

/**
 * What each inheritance level of an entity wrote, read again from the saved records.
 *
 * When: for the entity metadata viewer (EntityEditor), which shows an entity's values level by level. Not part of the module's public API.
 *
 * Why the levels are read again: compose keeps each level's composed values, not what the level wrote (Compose::ComposeEntityRecordLevel
 * drops the operations it reads).
 *
 * Steps:
 *   - the helpers fold every level again with compose's own function and the inputs compose used for that level
 *     (Compose::Private::ComposeRecord);
 *   - they keep that fold's report of the level (Compose::FComposeLevelReport).
 */

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Misc/Optional.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "Read/EntityMetaDataReaders.h"
#include "Read/EntityMetaDataResolvedEntityTree.h"
#include "MetaData/Compose/EntityMetaDataComposeLevelReport.h"
#include "EntityMetaDataStore.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"
#include "UObject/OverriddenPropertySet.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"

#define UE_API ENTITYMETADATA_API

class FProperty;
class UEntityClassMetaData;

namespace UE::EntityMetaData::Read
{

/** Which kind of object an inheritance level is. */
enum class EInheritanceLevelKind : uint8
{
	/** The entity's own record, in the world store. */
	Instance,

	/** A prefab's template entity for the entity, in that prefab's template store (FEntityClassMetaData::Templates). */
	Prefab,
};

/** Every inheritance level of one entity, nearest first, and its composed value: what the metadata viewer's grid is built from. */
struct FEntityInheritanceLevelsReport
{
	/** One inheritance level of an entity: what it is, its value once it applied, and what it wrote. */
	struct FLevel
	{
		/**
		 * What one level did to one component of the entity: the report of the fold of the level (Compose::FComposeLevelReport::FComponent).
		 *
		 * Results:
		 *   - present only for a component the level adds or modifies; the components the level removes are in ComponentRemovals.
		 */
		using FComponent = Compose::FComposeLevelReport::FComponent;

		EInheritanceLevelKind Kind = EInheritanceLevelKind::Instance;

		/** What a viewer names the level after: the entity's name at the instance level, the prefab asset's name at a prefab level. */
		FName DisplayName;

		/** The object the level is: the entity, or the prefab's template entity (under its class default object). */
		FSoftObjectPath ObjectPath;

		/**
		 * The level's package: for the instance level, the package that saved the entity; for a prefab level, the prefab's asset package (its
		 * class's package), also when the prefab saves the template entity in a package of its own.
		 */
		FName PackageName;

		/**
		 * Whether the level saved a record for the entity that could be decoded. False: the level is in the chain (a template entity) but wrote
		 * no record for it, or its record could not be decoded (Issues then has MetaDataUnreadable).
		 */
		bool HasRecord() const
		{
			return Composed.IsSet();
		}

		/**
		 * The record's FEntityMetaDataSavedRecord::bCreatedAtThisLevel: the entity was created at this level rather than inherited from a prefab.
		 * False without a record.
		 *
		 * Example: Truck_1, an instance of a prefab P_Truck placed in a map M:
		 *   - true on Truck_1's instance level (map M created Truck_1);
		 *   - false on the instance level of Truck_1's child Wheel when Wheel comes from P_Truck's template (inherited from P_Truck).
		 */
		bool bCreatedAtThisLevel = false;

		/** The entity issues of the level's node in its store. */
		EIssue Issues = EIssue::None;

		/**
		 * The composed record once this level applied, folded again with the inputs compose used (Compose::Private::ComposeRecord); unset when
		 * the level has no record. Holds class pointers: a holder reports it to the garbage collector.
		 */
		TOptional<FEntityMetaDataComposedRecord> Composed;

		/**
		 * Whether the level's component operations (which components it adds, modifies or removes) could be read (the fold's
		 * FComposeLevelReport::bDeltaRead). False when its components delta does not decode, when the record was read without its package's
		 * classes, or when the level could not be composed (its base is unavailable): what the level changed is unknown (the viewer's
		 * undetermined cells). False without a record.
		 */
		bool bComponentOperationsRead = false;

		/**
		 * What the level did to each component it adds or modifies, by the component's name after compose (a class conflict may move it): the
		 * key of FEntityMetaDataComposedRecord::Components.
		 */
		TMap<FName, FComponent> Components;

		/**
		 * The saved names of the inherited components the level removes, in the order its components delta lists them.
		 *
		 * Results:
		 *   - kept apart from Components: a component of the level's own can have the name of one it removes, when compose renames it out of
		 *     a class conflict (EComponentClassConflict::Rename) into the first free name, or when the level replaces an inherited component
		 *     with one of its own under the same name.
		 *
		 * Example: Truck_1, an instance of a prefab P_Truck, removes the Horn_1 it inherits and adds a component Horn_0 of class HornA; P_Truck
		 * has since gained a Horn_0 of class HornB, so compose renames Truck_1's Horn_0 to Horn_1:
		 *   - Components has Horn_1, added (SavedName Horn_0);
		 *   - ComponentRemovals lists Horn_1.
		 */
		TArray<FName> ComponentRemovals;
	};

	FSoftObjectPath EntityPath;

	/** The entity's read status (GetEntityReadResult). */
	FReadResult EntityReadResult;

	/**
	 * The entity's composed record (FindComposedRecord); unset when there is none. Holds class pointers: a holder reports it to the garbage
	 * collector.
	 */
	TOptional<FEntityMetaDataComposedRecord> Composed;

	/** The read status of each component of Composed, by component name (a reader of all of its fields). */
	TMap<FName, FReadResult> ComponentReadResults;

	/**
	 * The inherited components loading does not create.
	 *
	 * Results:
	 *   - the template components some level deleted, unioned (GetComposedRemovedSubObjects);
	 *   - without the names Composed has a component of (a nearer level added a component of that name again), composed or uncomposed.
	 *
	 * Example: a prefab P_Truck whose template root has the components Body and Headlight, and Truck_1, an instance of P_Truck that deletes
	 * Headlight:
	 *   - [Headlight] for Truck_1;
	 *   - if Truck_1 then adds a new component named Headlight, Composed has it and the list is empty.
	 */
	TArray<FName> RemovedComponents;

	/**
	 * The levels, nearest first: the instance level when the entity is in the store, then each prefab level, as compose reads them.
	 *
	 * Edge cases:
	 *   - the instance level is there also when the store holds no record for the entity: its HasRecord() is then false.
	 */
	TArray<FLevel> Levels;

	/** The entity's class, whatever its issues say (the class GetEntityClass reads, without its status). */
	FTopLevelAssetPath ClassPath;

	/** Whether the class at ClassPath is loaded. */
	bool bClassAvailable = false;

	/**
	 * The class defaults of each component of the entity, by component name.
	 *
	 * Results:
	 *   - the values of the component class's default object, as a component added at a level starts from them (Record::GetDefaultsLevel);
	 *   - every component of Composed and of the levels' composed records;
	 *   - holds class pointers: a holder reports it to the garbage collector.
	 *
	 * Edge cases:
	 *   - a component whose class is not in memory (or has no generated structs) has no entry.
	 *
	 * Example: a prefab P_Truck with a mesh component Body of class Cube_mesh, and Truck_1, an instance of P_Truck that sets Body's
	 * TranslucencySortPriority to 17:
	 *   - Body's entry holds Cube_mesh's default priority, 0 (the value no level overrides).
	 */
	FEntityMetaDataComposedRecord ClassDefaults;

	/** Composed, or an empty composed record (no component) when unset: for a caller that shows nothing without a composed record. */
	const FEntityMetaDataComposedRecord& GetComposedOrEmpty() const
	{
		static const FEntityMetaDataComposedRecord Empty;
		return Composed.IsSet() ? Composed.GetValue() : Empty;
	}
};

/**
 * The value of the payload field at InPath (Compose::FPropertyPathSetAtLevel::Path: "Field" or "<subobject property path>.Field") of InComponent,
 * with the field in OutField. Null when the payload has no such field.
 */
UE_API const void* FindPayloadFieldValue(const FEntityMetaDataComposedComponent& InComponent, const FEntityMetaDataRecordPath& InPath, const FProperty*& OutField);

/**
 * InSegment as shown: its field's Verse name (GetVerseNameOfRecordKey), then "[<element>]" for an array element, the element's object name as
 * it is.
 *
 * Example: the segment {__verse_0x1A2B3C4D_Details, D0} (Details, a Verse field, element D0) shows as "Details[D0]"; {Tan} as "Tan".
 */
UE_API FString MakeDisplaySegment(const FEntityMetaDataRecordPathSegment& InSegment);

/** Each segment of InPath as shown (MakeDisplaySegment), in order. Empty for the empty path (the component itself). */
UE_API TArray<FString> MakeDisplaySegments(const FEntityMetaDataRecordPath& InPath);

/**
 * MakeDisplaySegments joined with '.': for a tooltip, a log, a test lookup. A text, never a name: a path's text has no length limit. The
 * empty path (the component itself) gives an empty text: a caller showing the component itself labels it.
 */
UE_API FString MakeDisplayPath(const FEntityMetaDataRecordPath& InPath);

/**
 * GetEntityLevelsReport for a node of a resolved entity tree.
 *
 * Results:
 *   - false, Out holding nothing, when the node's inheritance chain cannot be built: an invalid handle, or a binding that reads invalid
 *     between a store change and the tree's flush;
 *   - false also when there is no composed record to show: Out then holds EntityPath alone (the entity's record is not composed yet), or
 *     the read status and the levels with Composed unset. A caller that shows the levels tests Out, not the return value.
 */
UE_API bool GetEntityLevelsReport(const FResolvedEntityTree& InTree, FResolvedEntityId InNode, FEntityInheritanceLevelsReport& Out);

/**
 * GetEntityLevelsReport for a record of the store, whether or not the resolved tree has a node for it.
 *
 * Results:
 *   - false, Out holding nothing, for an invalid id;
 *   - false also when there is no composed record to show: Out then holds EntityPath alone (the entity's record is not composed yet), or
 *     the read status and the levels with Composed unset. A caller that shows the levels tests Out, not the return value.
 *
 * When: also for a store entity loading does not create (a viewer lists it apart). It is read with the same inheritance chain compose read
 * it with.
 */
UE_API bool GetEntityLevelsReport(const FEntityMetaDataStore& InStore, FEntityMetaDataId InStoreEntityId, UEntityClassMetaData* InClassMetaData, FEntityInheritanceLevelsReport& Out);

/** A child entity some inheritance level of its parent removed, the nearest level that removed it, and the child's class. */
struct FRemovedChild
{
	/** The child entity's name. */
	FName Name;

	/** The nearest level that removed the child, named as FEntityInheritanceLevelsReport::FLevel::DisplayName names it. */
	FName LevelDisplayName;

	/** The object that level is (FEntityInheritanceLevelsReport::FLevel::ObjectPath). */
	FSoftObjectPath LevelObjectPath;

	/**
	 * The child's class.
	 *
	 * Results:
	 *   - the class path of the child of that name in the template store of the nearest prefab level that still has one;
	 *   - empty when no prefab level has a child of that name any more.
	 *
	 * Why from the template stores: the removed child has no record, and the level that removed it saved only the child's name.
	 *
	 * Example: a prefab P_Truck whose template has a child entity Trailer, an instance of a prefab P_Trailer, and Truck_1, an instance of
	 * P_Truck placed in a map M that removes Trailer:
	 *   - Trailer's class path is P_Trailer's class, /Game/P_Trailer.P_Trailer_C (the class P_Truck's template store holds for its child
	 *     Trailer);
	 *   - empty when P_Truck is saved again without Trailer: M still lists the removal, and no template has the child.
	 */
	FTopLevelAssetPath ClassPath;
};

/**
 * The child entities of the node InNode of InTree some inheritance level removed and that the node's children do not have: what loading
 * does not create (GetRemovedChildEntities).
 *
 * Why: deleted entities are never nodes.
 *
 * Edge cases:
 *   - empty when the node's chain cannot be built.
 */
UE_API void GetRemovedChildren(const FResolvedEntityTree& InTree, FResolvedEntityId InNode, TArray<FRemovedChild>& OutRemoved);

} // namespace UE::EntityMetaData::Read

#undef UE_API
