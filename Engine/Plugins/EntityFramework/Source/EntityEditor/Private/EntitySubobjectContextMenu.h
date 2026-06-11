// Copyright Epic Games, Inc. All Rights Reserved.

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
