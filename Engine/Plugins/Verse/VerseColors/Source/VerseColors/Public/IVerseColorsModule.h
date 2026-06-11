// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"

#define UE_API VERSECOLORS_API

class IVerseColorsModule : public IModuleInterface
{
public:
	static UE_API IVerseColorsModule& Get();
};

#undef UE_API
