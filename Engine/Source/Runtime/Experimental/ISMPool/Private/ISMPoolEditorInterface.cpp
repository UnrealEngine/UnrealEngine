// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ISMPool/ISMPoolEditorInterface.h"

static IISMPoolEditorProvider* GISMPoolEditorProvider = nullptr;

void SetISMPoolEditorProvider(IISMPoolEditorProvider* Provider)
{
	GISMPoolEditorProvider = Provider;
}

IISMPoolEditorProvider* GetISMPoolEditorProvider()
{
	return GISMPoolEditorProvider;
}
