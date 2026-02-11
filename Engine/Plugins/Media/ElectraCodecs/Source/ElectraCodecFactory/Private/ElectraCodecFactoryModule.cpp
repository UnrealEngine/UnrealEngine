// Copyright Epic Games, Inc. All Rights Reserved.

#include "ElectraCodecFactoryModule.h"

#include "Misc/ScopeLock.h"
#include "Templates/SharedPointer.h"
#include "Features/IModularFeatures.h"
#include "Features/IModularFeature.h"

#include "IElectraCodecFactoryModule.h"
#include "IElectraCodecFactory.h"
#include "IElectraCodecRegistry.h"

#include "IElectraDecodersModule.h"

#define LOCTEXT_NAMESPACE "ElectraCodecFactoryModule"

DEFINE_LOG_CATEGORY(LogElectraCodecFactory);

// -----------------------------------------------------------------------------------------------------------------------------------

class FElectraCodecRegistry : public IElectraCodecModularFeature, public IElectraCodecRegistry
{
public:
	virtual ~FElectraCodecRegistry()
	{ }

	//-------------------------------------------------------------------------
	// Methods from IElectraCodecModularFeature
	//
	void GetListOfFactories(TArray<TWeakPtr<IElectraCodecFactory, ESPMode::ThreadSafe>>& OutCodecFactories) override;

	//-------------------------------------------------------------------------
	// Methods from IElectraCodecRegistry
	//
	void AddCodecFactory(TSharedPtr<IElectraCodecFactory, ESPMode::ThreadSafe> InCodecFactory) override;

private:
	mutable FCriticalSection Lock;
	TArray<TWeakPtr<IElectraCodecFactory, ESPMode::ThreadSafe>> RegisteredCodecFactories;
};

// -----------------------------------------------------------------------------------------------------------------------------------


class FElectraCodecFactoryModule : public IElectraCodecFactoryModule
{
public:
	void StartupModule() override
	{
		// Load the ElectraDecoders module that provides the standard decoders.
		IElectraDecodersModule* ElectraDecoders = static_cast<IElectraDecodersModule*>(FModuleManager::Get().LoadModule(TEXT("ElectraDecoders")));
		if (ElectraDecoders)
		{
			// Have the standard decoders register themselves with us.
			ElectraDecoders->RegisterDecodersWithCodecFactory(&StandardDecoders);

			// Add our factory as a modular feature.
			IModularFeatures::Get().RegisterModularFeature(GetModularFeatureName(), &StandardDecoders);
		}
		else
		{
			UE_LOG(LogElectraCodecFactory, Warning, TEXT("The standard ElectraDecoders module was not loaded correctly. Decoders may not be available."));
		}
	}

	void ShutdownModule() override
	{
		IModularFeatures::Get().UnregisterModularFeature(GetModularFeatureName(), &StandardDecoders);
	}

	bool SupportsDynamicReloading() override
	{
		return false;
	}

	TSharedPtr<IElectraCodecFactory, ESPMode::ThreadSafe> GetBestFactoryForFormat(TMap<FString, FVariant>& OutFormatInfo, const FString& InCodecFormat, bool bInEncoder, const TMap<FString, FVariant>& InOptions) override;
	TSharedPtr<IElectraCodecFactory, ESPMode::ThreadSafe> GetBestDecoderFactoryForFormat(TMap<FString, FVariant>& OutFormatInfo, const Electra::FCodecTypeFormat& InCodecFormat, const TMap<FString, FVariant>& InAdditionalOptions) override;

private:
	FElectraCodecRegistry StandardDecoders;
};

IMPLEMENT_MODULE(FElectraCodecFactoryModule, ElectraCodecFactory);


TSharedPtr<IElectraCodecFactory, ESPMode::ThreadSafe> FElectraCodecFactoryModule::GetBestFactoryForFormat(TMap<FString, FVariant>& OutFormatInfo, const FString& InCodecFormat, bool bInEncoder, const TMap<FString, FVariant>& InOptions)
{
	IModularFeatures::FScopedLockModularFeatureList ScopedLockModularFeatureList;
	// Get the list of registered factories
	TArray<IElectraCodecModularFeature*> Factories = IModularFeatures::Get().GetModularFeatureImplementations<IElectraCodecModularFeature>(GetModularFeatureName());
	TSharedPtr<IElectraCodecFactory, ESPMode::ThreadSafe> BestFactory;
	int32 BestPriority = 0;
	for(int32 i=0; i<Factories.Num(); ++i)
	{
		TArray<TWeakPtr<IElectraCodecFactory, ESPMode::ThreadSafe>> FormatFactories;
		Factories[i]->GetListOfFactories(FormatFactories);
		for(int32 j=0; j<FormatFactories.Num(); ++j)
		{
			TSharedPtr<IElectraCodecFactory, ESPMode::ThreadSafe> FormatFactory = FormatFactories[j].Pin();
			TMap<FString, FVariant> FormatInfo;
			int32 SupportedPriority = FormatFactory.IsValid() ? FormatFactory->SupportsFormat(FormatInfo, InCodecFormat, bInEncoder, InOptions) : 0;
			if (SupportedPriority > BestPriority)
			{
				BestPriority = SupportedPriority;
				BestFactory = FormatFactory;
				OutFormatInfo = MoveTemp(FormatInfo);
			}
		}
	}

	return BestFactory;
}

TSharedPtr<IElectraCodecFactory, ESPMode::ThreadSafe> FElectraCodecFactoryModule::GetBestDecoderFactoryForFormat(TMap<FString, FVariant>& OutFormatInfo, const Electra::FCodecTypeFormat& InCodecFormat, const TMap<FString, FVariant>& InAdditionalOptions)
{
	// This is a temporary helper until all decoder factories `SupportsFormat()` methods have been changed to support the `FCodecTypeFormat` as a parameter.
	if (InCodecFormat.Type == Electra::FCodecTypeFormat::EType::Video || InCodecFormat.Type == Electra::FCodecTypeFormat::EType::Audio)
	{
		TMap<FString, FVariant> Params(InAdditionalOptions);
		switch(InCodecFormat.Type)
		{
			case Electra::FCodecTypeFormat::EType::Video:
			{
				const Electra::FCodecTypeFormat::FVideo& Video(InCodecFormat.Properties.Get<Electra::FCodecTypeFormat::FVideo>());
				Params.Add(TEXT("width"), FVariant(Video.Width));
				Params.Add(TEXT("height"), FVariant(Video.Height));
				if (Video.FrameRate.IsValid())
				{
					Params.Add(TEXT("fps"), FVariant((double)Video.FrameRate.AsDecimal()));
					Params.Add(TEXT("fps_n"), FVariant((int64)Video.FrameRate.Numerator));
					Params.Add(TEXT("fps_d"), FVariant((uint32)Video.FrameRate.Denominator));
				}
				else
				{
					Params.Add(TEXT("fps"), FVariant((double)0.0));
					Params.Add(TEXT("fps_n"), FVariant((int64)0));
					Params.Add(TEXT("fps_d"), FVariant((uint32)1));
				}
				break;
			}
			case Electra::FCodecTypeFormat::EType::Audio:
			{
				const Electra::FCodecTypeFormat::FAudio& Audio(InCodecFormat.Properties.Get<Electra::FCodecTypeFormat::FAudio>());
				Params.Add(TEXT("channel_configuration"), FVariant(Audio.ChannelConfiguration));
				Params.Add(TEXT("num_channels"), FVariant((int32) Audio.NumChannels));
				Params.Add(TEXT("sample_rate"), FVariant((int32) Audio.SampleRate));
				break;
			}
		}
		Params.Add(TEXT("dcr"), FVariant(InCodecFormat.DCR));
		Params.Add(TEXT("codec_4cc"), FVariant(InCodecFormat.FourCC));
		Params.Add(TEXT("codec_name"), FVariant(InCodecFormat.RFC6381));
		// Add children box data
		auto GetPrintableBoxAtom = [](uint32 InAtom) -> FString
		{
			TCHAR tc[4];
			tc[0] = (TCHAR) ((InAtom >> 24) & 255);
			tc[1] = (TCHAR) ((InAtom >> 16) & 255);
			tc[2] = (TCHAR) ((InAtom >>  8) & 255);
			tc[3] = (TCHAR) ((InAtom >>  0) & 255);
			for(int32 i=0;i<4; ++i)
			{
				tc[i] = tc[i] >= 32 && tc[i] <= 127 ? tc[i] : TCHAR(' ');
			}
			return FString::ConstructFromPtrSize(tc, 4);
		};
		for(auto& Ch : InCodecFormat.ExtraBoxes)
		{
			FString BoxName = FString::Printf(TEXT("$%s_box"), *GetPrintableBoxAtom(Ch.Key));
			Params.Add(BoxName, FVariant(Ch.Value));
		}
		return GetBestFactoryForFormat(OutFormatInfo, InCodecFormat.RFC6381, false, Params);
	}
	else
	{
		UE_LOG(LogElectraCodecFactory, Warning, TEXT("GetBestDecoderFactoryForFormat() handles only video and audio at the moment."));
		return nullptr;
	}
}


// -----------------------------------------------------------------------------------------------------------------------------------
void FElectraCodecRegistry::AddCodecFactory(TSharedPtr<IElectraCodecFactory, ESPMode::ThreadSafe> InCodecFactory)
{
	if (InCodecFactory.IsValid())
	{
		FScopeLock lock(&Lock);
		RegisteredCodecFactories.Emplace(MoveTemp(InCodecFactory));
	}
}

void FElectraCodecRegistry::GetListOfFactories(TArray<TWeakPtr<IElectraCodecFactory, ESPMode::ThreadSafe>>& OutCodecFactories)
{
	FScopeLock lock(&Lock);
	OutCodecFactories.Append(RegisteredCodecFactories);
}


#undef LOCTEXT_NAMESPACE
