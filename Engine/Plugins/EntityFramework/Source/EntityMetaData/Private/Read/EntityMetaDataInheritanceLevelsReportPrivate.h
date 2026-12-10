// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * The levels report of an entity's prefab inheritance chain (Compose::Private::FPrefabInheritanceChain), internal to the module: the node
 * forms of EntityMetaDataInheritanceLevelsReport.h make the node's chain (Read::Private::MakeNodeChain) and call these.
 *
 * It exists for the entity metadata viewer (EntityEditor), as EntityMetaDataInheritanceLevelsReport.h does; not part of the module's public API.
 */

#pragma once

#include "Compose/EntityMetaDataInheritanceChain.h"
#include "Read/EntityMetaDataInheritanceLevelsReport.h"

class UEntityClassMetaData;

namespace UE::EntityMetaData::Read
{

/**
 * The levels report of InEntityChain, into Out.
 *
 * Results:
 *   - every inheritance level of InEntityChain, nearest first, each with its composed value and what it wrote;
 *   - the entity's composed record and read status;
 *   - InEntityPath, the entity's path, as EntityPath.
 *
 * When: game thread; InEntityChain made in the same call.
 *
 * Edge cases:
 *   - loads nothing: each level's saved record is read again with the inputs compose used.
 *
 * Example: a prefab P_Truck with a mesh component Body, a prefab P_TruckLite derived from P_Truck that sets Body's sort priority to 13,
 * and Truck_1, an instance of P_TruckLite in a map M that sets Body's sort priority to 17. Levels, nearest first:
 *   - Truck_1: writes Body's TranslucencySortPriority, 17 (the instance's override);
 *   - P_TruckLite: writes Body's TranslucencySortPriority, 13 (the derived prefab's override);
 *   - P_Truck: does not write TranslucencySortPriority (the base prefab does not override the value).
 *
 * @return False when there is no composed record to show:
 *         - the entity's own record was not composed yet: Out holds EntityPath;
 *         - FindComposedRecord finds no composed record: Out holds the read status and the levels, with Composed unset.
 */
bool GetEntityLevelsReport(const Compose::Private::FPrefabInheritanceChain& InEntityChain, const FSoftObjectPath& InEntityPath, UEntityClassMetaData* InClassMetaData, FEntityInheritanceLevelsReport& Out);

/**
 * The child entities of InEntityChain that some inheritance level removed and that InEntityChain's resolved children do not have
 * (GetResolvedChildren): what loading does not create.
 *
 * Results, for each child:
 *   - the nearest level that removed it, in its record (RemovedEntities of FEntityMetaDataRecordDecoded) or with a removal placeholder:
 *     the entity's own level first, then each prefab level, nearest first;
 *   - or the nearest level that saved its owned entities array whole, for a child of a farther level that array does not have (that
 *     level lists no removal of it). Example: a prefab P_Garage whose template holds GarageTruck, an instance of a prefab P_Truck with a
 *     child Kept, its owned entities array overridden whole in P_Garage; P_Truck then gains a child Added: GarageTruck's Added is reported
 *     removed at P_Garage, not at any P_Truck level;
 *   - its class (FRemovedChild::ClassPath).
 *
 * When: game thread; InEntityChain made in the same call.
 *
 * Edge cases:
 *   - a child a farther level removed and a nearer level adds again is one of the resolved children, so not listed.
 *
 * Example: a prefab P_Truck with a child entity Trailer, a prefab P_TruckLite derived from P_Truck that removes Trailer, and Truck_1, an
 * instance of P_TruckLite placed in a map M:
 *   - Truck_1's removed children are Trailer, removed at P_TruckLite (P_TruckLite's record lists the removal; Truck_1 has no Trailer);
 *   - with the class of the Trailer child of the nearest prefab level's template store that has one.
 */
void GetRemovedChildEntities(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, TArray<FRemovedChild>& OutRemoved);

} // namespace UE::EntityMetaData::Read
