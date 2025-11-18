// Copyright Epic Games, Inc. All Rights Reserved.

#include "ITmvMediaModule.h"
#include "Decoder/ITmvMediaDecoderFactory.h"
#include "Modules/ModuleManager.h"
#include "TmvMediaLog.h"

DEFINE_LOG_CATEGORY(LogTmvMedia);

class FTmvMediaModule : public ITmvMediaModule
{
	//~ Begin IModuleInterface
	virtual bool SupportsDynamicReloading() override
	{
		return false;
	}
	//~ End IModuleInterface

	//~ Begin ITmvMediaModule
	virtual void RegisterDecoderFactory(TSharedPtr<ITmvMediaDecoderFactory, ESPMode::ThreadSafe> InDecoderFactory) override
	{
		if (InDecoderFactory.IsValid())
		{
			FScopeLock lock(&Lock);
			DecoderFactories.Emplace(MoveTemp(InDecoderFactory));
		}
	}
	
	virtual void UnregisterDecoderFactory(TSharedPtr<ITmvMediaDecoderFactory, ESPMode::ThreadSafe> InDecoderFactory) override
	{
		if (InDecoderFactory.IsValid())
		{
			FScopeLock lock(&Lock);
			DecoderFactories.RemoveSingleSwap(InDecoderFactory);
		}
	}
	
	virtual void GetDecoderFactories(TArray<TWeakPtr<ITmvMediaDecoderFactory, ESPMode::ThreadSafe>>& OutDecoderFactories) override
	{
		FScopeLock lock(&Lock);
		OutDecoderFactories.Append(DecoderFactories);
	}
	
	virtual TSharedPtr<ITmvMediaDecoderFactory, ESPMode::ThreadSafe> GetBestDecoderFactoryForFormat(const FString& InCodecFormat, const TMap<FString, FVariant>& InOptions) override
	{
		TArray<TWeakPtr<ITmvMediaDecoderFactory, ESPMode::ThreadSafe>> Factories;
		GetDecoderFactories(Factories);
		
		// Get the list of registered factories
		TSharedPtr<ITmvMediaDecoderFactory, ESPMode::ThreadSafe> BestFactory;
		int32 BestPriority = 0;
		for(const TWeakPtr<ITmvMediaDecoderFactory, ESPMode::ThreadSafe>& FactoryWeak : Factories)
		{
			TSharedPtr<ITmvMediaDecoderFactory, ESPMode::ThreadSafe> Factory = FactoryWeak.Pin();
			int32 SupportedPriority = Factory.IsValid() ? Factory->SupportsFormat(InCodecFormat, InOptions) : 0;
			if (SupportedPriority > BestPriority)
			{
				BestPriority = SupportedPriority;
				BestFactory = Factory;
			}
		}
		return BestFactory;
	}
	//~ End ITmvMediaModule

private:
	mutable FCriticalSection Lock;
	TArray<TWeakPtr<ITmvMediaDecoderFactory, ESPMode::ThreadSafe>> DecoderFactories;
};

ITmvMediaModule* ITmvMediaModule::Get()
{
	return FModuleManager::GetModulePtr<FTmvMediaModule>("TmvMedia");
}

ITmvMediaModule& ITmvMediaModule::GetOrLoad()
{
	return FModuleManager::LoadModuleChecked<FTmvMediaModule>("TmvMedia");
}


IMPLEMENT_MODULE(FTmvMediaModule, TmvMedia);