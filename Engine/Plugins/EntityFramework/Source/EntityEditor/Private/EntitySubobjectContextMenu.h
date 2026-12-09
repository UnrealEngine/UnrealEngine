// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Entity.h"
#include "Component.h"
#include "Misc/NotNull.h"

class UToolMenu;

class FEntitySubobjectContextMenu
{
public:

	void RegisterContextMenu();
	void UnregisterContextMenu();

private:

	void FillMenu(UToolMenu* InMenu);
};
