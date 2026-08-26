// Copyright Epic Games, Inc. All Rights Reserved.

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
