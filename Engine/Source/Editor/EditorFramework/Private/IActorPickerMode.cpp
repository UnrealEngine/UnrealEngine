// Copyright Epic Games, Inc. All Rights Reserved.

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
