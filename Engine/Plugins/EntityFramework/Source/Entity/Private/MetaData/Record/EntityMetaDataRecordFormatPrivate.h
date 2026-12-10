// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/NameTypes.h"
#include "UObject/OverriddenPropertySet.h"

class FMapProperty;

#if WITH_EDITORONLY_DATA

namespace UE::EntityMetaData::Record::Private
{

/** FEntityMetaDataSavedComponentLevelMap::Components, whose keys the operations on components are recorded on. */
const FMapProperty& GetComponentMapProperty();

/** The node ID of the component named InName in a component map's override set. */
FOverriddenPropertyNodeID GetComponentNodeID(FName InName);

} // namespace UE::EntityMetaData::Record::Private

#endif // WITH_EDITORONLY_DATA
