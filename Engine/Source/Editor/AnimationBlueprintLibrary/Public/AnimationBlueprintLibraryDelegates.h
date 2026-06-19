// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "Delegates/Delegate.h"

class UBlueprint;

DECLARE_DELEGATE_OneParam(FOnMarkBlueprintModified, UBlueprint*);

ANIMATIONBLUEPRINTLIBRARY_API FOnMarkBlueprintModified& GetMarkBlueprintModifiedDelegate();
