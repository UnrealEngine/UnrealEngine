// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
