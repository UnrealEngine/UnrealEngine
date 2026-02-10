// Copyright Epic Games, Inc. All Rights Reserved.

#include "Decoder/ITmvMediaDecoderFactory.h"
#include "Encoder/ITmvMediaEncoderFactory.h"
#include "ITmvMediaModule.h"
#include "Modules/ModuleManager.h"
#include "TmvMediaLog.h"
#include "Transcoder/TmvMediaTranscodeJobManager.h"

DEFINE_LOG_CATEGORY(LogTmvMedia);

class FTmvMediaModule : public ITmvMediaModule
{
	//~ Begin IModuleInterface
	virtual void StartupModule() override
	{
		TranscodeJobManager = MakeShared<FTmvMediaTranscodeJobManager>();
	}

	virtual void ShutdownModule() override
	{
		TranscodeJobManager.Reset();
	}
	//~ End IModuleInterface

	//~ Begin ITmvMediaModule
	virtual void RegisterDecoderFactory(TSharedPtr<ITmvMediaDecoderFactory, ESPMode::ThreadSafe> InDecoderFactory) override
	{
		if (InDecoderFactory.IsValid())
		{
			FScopeLock lock(&Lock);
			if (DecoderFactoryNames.Contains(InDecoderFactory->GetName()))
			{
				UE_LOG(LogTmvMedia, Error, TEXT("Failed to add decoder factory \"%s\", it is already registered."), *InDecoderFactory->GetName());
				return;
			}

			DecoderFactoryNames.Add(InDecoderFactory->GetName());
			DecoderFactories.Emplace(MoveTemp(InDecoderFactory));
		}
	}
	
	virtual void UnregisterDecoderFactory(TSharedPtr<ITmvMediaDecoderFactory, ESPMode::ThreadSafe> InDecoderFactory) override
	{
		if (InDecoderFactory.IsValid())
		{
			FScopeLock lock(&Lock);
			DecoderFactoryNames.Remove(InDecoderFactory->GetName());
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

	virtual void RegisterEncoderFactory(TSharedPtr<ITmvMediaEncoderFactory, ESPMode::ThreadSafe> InEncoderFactory) override
	{
		if (InEncoderFactory.IsValid())
		{
			FScopeLock lock(&Lock);
			if (EncoderFactoryNames.Contains(InEncoderFactory->GetName()))
			{
				UE_LOG(LogTmvMedia, Error, TEXT("Failed to add encoder factory \"%s\", it is already registered."), *InEncoderFactory->GetName().ToString());
				return;
			}
			EncoderFactoryNames.Add(InEncoderFactory->GetName());
			EncoderFactories.Emplace(MoveTemp(InEncoderFactory));
		}
	}

	virtual void UnregisterEncoderFactory(TSharedPtr<ITmvMediaEncoderFactory, ESPMode::ThreadSafe> InEncoderFactory) override
	{
		if (InEncoderFactory.IsValid())
		{
			FScopeLock lock(&Lock);
			EncoderFactoryNames.Remove(InEncoderFactory->GetName());
			EncoderFactories.RemoveSingleSwap(InEncoderFactory);
		}
	}

	virtual void GetEncoderFactories(TArray<TWeakPtr<ITmvMediaEncoderFactory, ESPMode::ThreadSafe>>& OutEncoderFactories) const override
	{
		FScopeLock lock(&Lock);
		OutEncoderFactories.Append(EncoderFactories);
	}

	virtual TSharedPtr<ITmvMediaEncoderFactory, ESPMode::ThreadSafe> FindEncoderFactory(FName InEncoderFactoryName) const override
	{
		FScopeLock lock(&Lock);
		for (TWeakPtr<ITmvMediaEncoderFactory, ESPMode::ThreadSafe> EncoderFactoryWeak : EncoderFactories)
		{
			if (TSharedPtr<ITmvMediaEncoderFactory, ESPMode::ThreadSafe> EncoderFactory = EncoderFactoryWeak.Pin())
			{
				if (EncoderFactory->GetName() == InEncoderFactoryName)
				{
					return EncoderFactory;
				}
			}
		}
		return nullptr;
	}

	virtual ITmvMediaTranscodeJobManager* GetTranscodeJobManager() const override
	{
		return TranscodeJobManager.Get();
	}
	//~ End ITmvMediaModule

private:
	mutable FCriticalSection Lock;
	TArray<TWeakPtr<ITmvMediaDecoderFactory, ESPMode::ThreadSafe>> DecoderFactories;
	TSet<FString> DecoderFactoryNames;
	TArray<TWeakPtr<ITmvMediaEncoderFactory, ESPMode::ThreadSafe>> EncoderFactories;
	TSet<FName> EncoderFactoryNames;

	TSharedPtr<FTmvMediaTranscodeJobManager> TranscodeJobManager;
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