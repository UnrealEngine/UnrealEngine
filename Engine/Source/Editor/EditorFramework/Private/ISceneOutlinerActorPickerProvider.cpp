// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ISceneOutlinerActorPickerProvider.h"

namespace
{
	ISceneOutlinerActorPickerProvider* GSceneOutlinerActorPickerProvider = nullptr;
}

void ISceneOutlinerActorPickerProvider::Set(ISceneOutlinerActorPickerProvider* InInstance)
{
	GSceneOutlinerActorPickerProvider = InInstance;
}

ISceneOutlinerActorPickerProvider* ISceneOutlinerActorPickerProvider::Get()
{
	return GSceneOutlinerActorPickerProvider;
}
