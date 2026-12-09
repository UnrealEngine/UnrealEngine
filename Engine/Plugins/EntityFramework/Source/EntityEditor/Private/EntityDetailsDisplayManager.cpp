// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityDetailsDisplayManager.h"

bool FEntityDetailsDisplayManager::ShouldHideComponentEditor()
{
	return false;
}

void FEntityDetailsDisplayManager::AddComponentToDisplay(verse::component* Component)
{
	if ( Component )
	{
		bHasDisplayedComponents = true;
		OnComponentListModified.Broadcast(this);
	}
}

void FEntityDetailsDisplayManager::ClearDisplayedComponents()
{
	if (bHasDisplayedComponents)
	{
		bHasDisplayedComponents = false;
		OnComponentListModified.Broadcast(this);
	}
}
