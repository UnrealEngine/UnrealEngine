// Copyright Epic Games, Inc. All Rights Reserved.

#include "Containers/Ticker.h"
#include "HAL/IConsoleManager.h"
#include "Modules/ModuleManager.h"
#include "VerseFields/VerseFieldsAPI.h"

namespace UE::TedsVerseEntityFields::Private
{
	class FTedsVerseEntityFieldsModule : public IModuleInterface
	{
	public:
		virtual void StartupModule() override
		{
		}

		virtual void ShutdownModule() override
		{
		}
	};
}

IMPLEMENT_MODULE(UE::TedsVerseEntityFields::Private::FTedsVerseEntityFieldsModule, TedsVerseEntityFields);
