// Copyright Epic Games, Inc. All Rights Reserved.

#include "ApvMediaLog.h"
#include "ApvMediaTmvDecoderFactory.h"
#include "ITmvMediaModule.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY(LogApvMedia);

class FApvMediaModule : public IModuleInterface
{
public:
	//~ Begin IModuleInterface
	virtual void StartupModule() override
	{
		DecoderFactory = MakeShared<FApvMediaTmvDecoderFactory>();
		ITmvMediaModule::GetOrLoad().RegisterDecoderFactory(DecoderFactory);
	}

	virtual void ShutdownModule() override
	{
		if (ITmvMediaModule* TmvMediaModule = ITmvMediaModule::Get())
		{
			TmvMediaModule->UnregisterDecoderFactory(DecoderFactory);
		}
		DecoderFactory.Reset();
	}
	//~ End IModuleInterface
private:
	TSharedPtr<FApvMediaTmvDecoderFactory, ESPMode::ThreadSafe> DecoderFactory;
};

IMPLEMENT_MODULE(FApvMediaModule, ApvMedia);