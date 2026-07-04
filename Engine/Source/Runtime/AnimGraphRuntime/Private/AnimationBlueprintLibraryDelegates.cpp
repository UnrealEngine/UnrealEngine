// Copyright Epic Games, Inc. All Rights Reserved.
#include "AnimationBlueprintLibraryDelegates.h"

FOnMarkBlueprintModified& GetMarkBlueprintModifiedDelegate()
{
	static FOnMarkBlueprintModified Delegate;
	return Delegate;
}
