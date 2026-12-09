// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"

namespace UE::Editor::DataStorage
{
class ICoreProvider;
}

#define UE_API ENTITYEDITOR_API

namespace UE::Editor::DataStorage::Operations
{
	UE_API void RegisterPlacementSubsystemOperations(ICoreProvider& Storage);
	UE_API void RegisterReparentEntity(ICoreProvider& Storage);
	UE_API void RegisterPlacePrefabAsset(ICoreProvider& Storage);
	UE_API void RegisterPlaceClassAsset(ICoreProvider& Storage);
	UE_API void RegisterPlaceComponentAsset(ICoreProvider& Storage);
	UE_API void RegisterPlaceComponentClass(ICoreProvider& Storage);

	inline void RegisterDropOperations(ICoreProvider& Storage)
	{
		RegisterPlacementSubsystemOperations(Storage);
		RegisterReparentEntity(Storage);
		RegisterPlacePrefabAsset(Storage);
		RegisterPlaceClassAsset(Storage);
		RegisterPlaceComponentAsset(Storage);
		RegisterPlaceComponentClass(Storage);
	}
}

#undef UE_API
