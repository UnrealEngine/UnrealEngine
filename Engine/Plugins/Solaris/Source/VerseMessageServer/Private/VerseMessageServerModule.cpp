// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IVerseMessageServerModule.h"

DEFINE_LOG_CATEGORY_STATIC(LogVerseMessageServerModule, Log, All);

class FVerseMessageServerModule : public IVerseMessageServerModule
{
public:
	FVerseMessageServerModule() = default;

private:
	//~ Begin IModuleInterface interface
	virtual void StartupModule() override {};
	virtual void ShutdownModule() override {};
	//~ End IModuleInterface interface
};

IMPLEMENT_MODULE(FVerseMessageServerModule, VerseMessageServer);