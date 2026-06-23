// Copyright Epic Games, Inc. All Rights Reserved.

#include "PropertyEditorEditorHooks.h"

FPropertyEditorHooks& GetPropertyEditorHooks()
{
	static FPropertyEditorHooks Hooks;
	return Hooks;
}
