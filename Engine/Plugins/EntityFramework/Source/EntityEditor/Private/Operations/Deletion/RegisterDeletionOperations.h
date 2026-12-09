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
	UE_API void RegisterDeleteEntity(ICoreProvider& Storage);
	UE_API void RegisterDeleteActor(ICoreProvider& Storage);

	inline void RegisterDeletionOperations(ICoreProvider& Storage)
	{
		RegisterDeleteEntity(Storage);
		RegisterDeleteActor(Storage);
	}
}

#undef UE_API
