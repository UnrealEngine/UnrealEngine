// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IActorPickerMode.h"

namespace
{
	IActorPickerMode* GActorPickerMode = nullptr;
}

void IActorPickerMode::Set(IActorPickerMode* InInstance)
{
	GActorPickerMode = InInstance;
}

IActorPickerMode* IActorPickerMode::Get()
{
	return GActorPickerMode;
}
