// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"

class IVerseRestrictedModule : public IModuleInterface
{
public:
	static VERSERESTRICTED_API IVerseRestrictedModule& Get();
};
