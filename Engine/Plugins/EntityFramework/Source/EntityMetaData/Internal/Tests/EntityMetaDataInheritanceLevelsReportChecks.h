// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

/**
 * Checks of a levels report (Read::GetEntityLevelsReport) against what compose stored, shared by the tests of the EntityMetaData module and of
 * the metadata viewer. Test-only and compiled only with the automation tests.
 *
 * It exists for the entity metadata viewer (EntityEditor), as EntityMetaDataInheritanceLevelsReport.h does; not part of the module's public API.
 */

#include "Misc/CoreMiscDefines.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "EntityClassMetaData.h"
#include "EntityMetaDataStore.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "Read/EntityMetaDataInheritanceLevelsReport.h"

namespace UE::EntityMetaData::Tests
{

/**
 * The composed record the store of InLevel holds for the level's node: InWorldStore for the instance level, the template store of the prefab
 * whose package saved the level (cached by InClassMetaData) for a prefab level. Null when the store or the node is not found, or the node has
 * no composed record yet.
 */
inline const FEntityMetaDataComposedRecord* FindStoredComposedRecord(const FEntityMetaDataStore& InWorldStore, UEntityClassMetaData* InClassMetaData, const Read::FEntityInheritanceLevelsReport::FLevel& InLevel)
{
	if (InLevel.Kind == Read::EInheritanceLevelKind::Instance)
	{
		const FEntityMetaDataId Id = InWorldStore.FindEntity(InLevel.ObjectPath);
		return Id.IsSet() ? InWorldStore.FindComposedRecordIfComposed(Id) : nullptr;
	}
	const FEntityMetaDataComposedRecord* Found = nullptr;
	if (InClassMetaData != nullptr)
	{
		InClassMetaData->ForEachCachedClass([&InLevel, &Found](const FEntityClassMetaData& Class)
		{
			const FEntityMetaDataId Id = Class.PackageName == InLevel.PackageName ? Class.Templates.FindEntity(InLevel.ObjectPath) : FEntityMetaDataId();
			if (Found == nullptr && Id.IsSet())
			{
				Found = Class.Templates.FindComposedRecordIfComposed(Id);
			}
		});
	}
	return Found;
}

/**
 * Whether InLevel, a level of a levels report that has a record, folds again to exactly the composed record and issues compose stored for the
 * level's node (FindStoredComposedRecord). A level without a record matches.
 */
inline bool DoesLevelMatchCompose(const FEntityMetaDataStore& InWorldStore, UEntityClassMetaData* InClassMetaData, const Read::FEntityInheritanceLevelsReport::FLevel& InLevel)
{
	if (!InLevel.HasRecord())
	{
		return true;
	}
	const FEntityMetaDataComposedRecord* Stored = FindStoredComposedRecord(InWorldStore, InClassMetaData, InLevel);
	return Stored != nullptr && FEntityMetaDataComposedRecord::StaticStruct()->CompareScriptStruct(Stored, InLevel.Composed.GetPtrOrNull(), PPF_None) && Stored->Issues == InLevel.Composed->Issues;
}

} // namespace UE::EntityMetaData::Tests

#endif // WITH_DEV_AUTOMATION_TESTS
