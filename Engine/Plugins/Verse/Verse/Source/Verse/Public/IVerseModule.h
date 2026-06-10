// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"

#define UE_API VERSE_API

namespace verse
{
	class FLocalizationProcessor;
}

class IVerseModule : public IModuleInterface
{
public:
	static UE_API IVerseModule& Get();

	virtual verse::FLocalizationProcessor& GetLocalizationProcessor() = 0;
};

#undef UE_API
