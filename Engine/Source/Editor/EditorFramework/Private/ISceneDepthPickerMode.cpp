// Copyright Epic Games, Inc. All Rights Reserved.

#include "ISceneDepthPickerMode.h"

namespace
{
	ISceneDepthPickerMode* GSceneDepthPickerMode = nullptr;
}

void ISceneDepthPickerMode::Set(ISceneDepthPickerMode* InInstance)
{
	GSceneDepthPickerMode = InInstance;
}

ISceneDepthPickerMode* ISceneDepthPickerMode::Get()
{
	return GSceneDepthPickerMode;
}
