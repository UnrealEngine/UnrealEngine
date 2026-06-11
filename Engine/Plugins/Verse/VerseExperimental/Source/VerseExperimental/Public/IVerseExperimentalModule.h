// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"

class IVerseExperimentalModule : public IModuleInterface
{
public:
	static VERSEEXPERIMENTAL_API IVerseExperimentalModule& Get();
};
