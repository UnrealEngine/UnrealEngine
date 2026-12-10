// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "DataStorage/Handles.h"
#include "Templates/Casts.h"

namespace UE::InteractiveVisualizers
{

/** Object a TEDS row refers to, or null once the row or its object column has gone. */
INTERACTIVEVISUALIZERS_API UObject* ResolveObjectFromRow(UE::Editor::DataStorage::RowHandle Row);

/** Also null when the object is not an ObjectType. */
template <typename ObjectType>
ObjectType* ResolveObjectFromRow(UE::Editor::DataStorage::RowHandle Row)
{
	return Cast<ObjectType>(ResolveObjectFromRow(Row));
}

} // namespace UE::InteractiveVisualizers
