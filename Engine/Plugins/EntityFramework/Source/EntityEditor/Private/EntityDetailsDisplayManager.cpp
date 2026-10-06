//  Copyright Epic Games, Inc. All Rights Reserved.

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
