// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VisualizerRowUtils.h"

#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"

namespace UE::InteractiveVisualizers
{

UObject* ResolveObjectFromRow(UE::Editor::DataStorage::RowHandle Row)
{
	using namespace UE::Editor::DataStorage;

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (DataStorage == nullptr || !DataStorage->IsRowAvailable(Row))
	{
		return nullptr;
	}

	if (const FTypedElementUObjectColumn* ObjectColumn = DataStorage->GetColumn<FTypedElementUObjectColumn>(Row))
	{
		return ObjectColumn->Object.Get();
	}

	return nullptr;
}

} // namespace UE::InteractiveVisualizers
