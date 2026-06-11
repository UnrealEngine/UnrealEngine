// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"

class UTagRegistrationHandler;

class IVerseTagsModule : public IModuleInterface
{
public:
	static VERSETAGS_API IVerseTagsModule& Get();

#if WITH_EDITOR
	virtual UTagRegistrationHandler* GetTagRegistrationHandler();
#endif //#if WITH_EDITOR
};
