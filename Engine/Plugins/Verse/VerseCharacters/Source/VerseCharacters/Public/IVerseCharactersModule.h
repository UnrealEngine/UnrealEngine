// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"

class IVerseCharactersModule : public IModuleInterface
{
public:
	static VERSECHARACTERS_API IVerseCharactersModule& Get();
};