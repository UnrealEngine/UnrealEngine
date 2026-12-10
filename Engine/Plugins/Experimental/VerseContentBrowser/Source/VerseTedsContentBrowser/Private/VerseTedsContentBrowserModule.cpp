// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Modules/ModuleManager.h"

#include "DataStorage/Features.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"

#include "VerseContentBrowserFactory.h"
#include "VerseContentBrowserStyle.h"

class FVerseTedsContentBrowserModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// UVerseContentBrowserFactory registers the Verse content source after TEDS registers its factories
		FVerseContentBrowserStyle::Register();
	}

	virtual void ShutdownModule() override
	{
		using namespace UE::Editor::DataStorage;

		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (Storage && Storage->IsAvailable())
		{
			if (UVerseContentBrowserFactory* Factory = Storage->FindFactory<UVerseContentBrowserFactory>())
			{
				Factory->Shutdown();
			}
		}

		FVerseContentBrowserStyle::Unregister();
	}
};

IMPLEMENT_MODULE(FVerseTedsContentBrowserModule, VerseTedsContentBrowser);
