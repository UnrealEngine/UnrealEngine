// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EntityMetaDataStore.h"
#include "UObject/TopLevelAssetPath.h"

#define UE_API ENTITYMETADATA_API

class UEntityClassMetaData;

namespace UE::EntityMetaData
{

struct FEntityClassMetaData;

} // namespace UE::EntityMetaData

namespace UE::EntityMetaData::Read
{

/**
 * Every entity of the store whose class is one of InClassPaths: the instances of those prefab classes.
 *
 * Called when a class's metadata changes (the class's prefab saved or deleted). UEntityClassMetaData::OnClassesInvalidated also lists the
 * classes deriving from the changed class or holding an instance of it.
 *
 * It is called then because these are the entities to compose again, with their descendants. Every level an entity folds from comes from the
 * entity's own class or from the class of an ancestor.
 *
 * Example: a prefab P_Truck, a prefab P_Garage whose template holds GarageTruck, an instance of P_Truck, and a map M that places Truck_1
 * (an instance of P_Truck) and Garage_1 (an instance of P_Garage). P_Truck is saved:
 *   - InClassPaths holds P_Truck and P_Garage;
 *   - the result holds Truck_1, Garage_1, and every other entity of map M's store whose class is P_Truck (Garage_1.GarageTruck when the
 *     store has a record for it).
 */
UE_API void FindInstancesOfClasses(const FEntityMetaDataStore& InStore, TConstArrayView<FTopLevelAssetPath> InClassPaths, TArray<FEntityMetaDataId>& OutIds);

} // namespace UE::EntityMetaData::Read

#undef UE_API
