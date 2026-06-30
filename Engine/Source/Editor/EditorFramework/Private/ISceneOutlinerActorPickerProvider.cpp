// Copyright Epic Games, Inc. All Rights Reserved.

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
