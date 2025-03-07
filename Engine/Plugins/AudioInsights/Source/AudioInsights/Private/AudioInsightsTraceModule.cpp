// Copyright Epic Games, Inc. All Rights Reserved.
#include "AudioInsightsTraceModule.h"

#include "CoreGlobals.h"
#include "Insights/IUnrealInsightsModule.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#include "Providers/MixerSourceTraceProvider.h"
#include "Providers/VirtualLoopTraceProvider.h"
#include "Templates/SharedPointer.h"
#include "Trace/Trace.h"


namespace UE::Audio::Insights
{
	namespace FTraceModulePrivate
	{
		static const TCHAR* CPUChannelName = TEXT("CpuChannel");
		static const TCHAR* AudioChannelName = TEXT("AudioChannel");
		static const TCHAR* AudioMixerChannelName = TEXT("AudioMixerChannel");
	}

	FTraceModule::FTraceModule()
		: ChannelManager(MakeShared<FTraceChannelManager>())
	{
		// Don't run providers in any commandlet to avoid additional, unnecessary overhead as audio insights is dormant.
		if (!IsRunningCommandlet())
		{
			TSharedPtr<FMixerSourceTraceProvider> SourceProvider = MakeShared<FMixerSourceTraceProvider>(ChannelManager);
			TSharedPtr<FVirtualLoopTraceProvider> VirtualLoopProvider = MakeShared<FVirtualLoopTraceProvider>(ChannelManager);

			TraceProviders.Add(SourceProvider->GetName(), SourceProvider);
			TraceProviders.Add(VirtualLoopProvider->GetName(), VirtualLoopProvider);
		}
	}

	void FTraceModule::GetModuleInfo(TraceServices::FModuleInfo& OutModuleInfo)
	{
		OutModuleInfo.Name = GetName();
		OutModuleInfo.DisplayName = TEXT("Audio");
	}

	void FTraceModule::AddTraceProvider(TSharedPtr<FTraceProviderBase> TraceProvider)
	{
		TraceProviders.Add(TraceProvider->GetName(), TraceProvider);
	}

	TSharedRef<FTraceChannelManager> FTraceModule::GetChannelManager()
	{
		return ChannelManager;
	}

	const FName FTraceModule::GetName()
	{
		const FLazyName TraceName = { "TraceModule_AudioTrace" };
		return TraceName.Resolve();
	}

	void FTraceModule::DisableAllTraceChannels()
	{
		UE::Trace::EnumerateChannels([](const UE::Trace::FChannelInfo& ChannelInfo, void* User)
		{
			// Only disable channels that are not read only (i.e. set from the command line)
			if (!ChannelInfo.bIsReadOnly && ChannelInfo.bIsEnabled)
			{
				UE::Trace::ToggleChannel(ANSI_TO_TCHAR(ChannelInfo.Name), false);
			}
			return true;
		}
		, nullptr);
	}

	void FTraceModule::EnableAudioInsightsTraceChannels()
	{
		using namespace FTraceModulePrivate;

		UE::Trace::ToggleChannel(CPUChannelName, true);
		UE::Trace::ToggleChannel(AudioChannelName, true);
		UE::Trace::ToggleChannel(AudioMixerChannelName, true);
	}

	void FTraceModule::DisableAudioInsightsTraceChannels() const
	{
		using namespace FTraceModulePrivate;

		auto DisableIfNotMarkedToRestore = [this](const TCHAR* ChannelName)
		{
			if (!ChannelsToRestore.Contains(ChannelName))
			{
				UE::Trace::ToggleChannel(ChannelName, false);
			}
		};

		DisableIfNotMarkedToRestore(CPUChannelName);
		DisableIfNotMarkedToRestore(AudioChannelName);
		DisableIfNotMarkedToRestore(AudioMixerChannelName);
	}

	void FTraceModule::CacheCurrentlyEnabledTraceChannels()
	{	
		ChannelsToRestore.Empty();

		UE::Trace::EnumerateChannels([](const UE::Trace::FChannelInfo& ChannelInfo, void* User)
		{
			TArray<FString>* EnabledChannels = static_cast<TArray<FString>*>(User);
			if (!ChannelInfo.bIsReadOnly && ChannelInfo.bIsEnabled)
			{
				EnabledChannels->Emplace(ANSI_TO_TCHAR(ChannelInfo.Name));
			}

			return true;
		}, &ChannelsToRestore);
	}

	void FTraceModule::RestoreCachedChannels() const
	{
		for (const FString& Channel : ChannelsToRestore)
		{
			UE::Trace::ToggleChannel(Channel.GetCharArray().GetData(), true);
		}
	}

	void FTraceModule::OnAnalysisBegin(TraceServices::IAnalysisSession& InSession)
	{
		for (const auto& [ProviderName, Provider] : TraceProviders)
		{
#if !WITH_EDITOR
			Provider->InitSessionCachedMessages(InSession);
#endif // !WITH_EDITOR

			InSession.AddProvider(ProviderName, Provider, Provider);
			InSession.AddAnalyzer(Provider->ConstructAnalyzer(InSession));
		}

		OnAnalysisStarting.Broadcast(FPlatformTime::Seconds());
	}

	void FTraceModule::StartTraceAnalysis(const bool bOnlyTraceAudioChannels)
	{
		if (bAudioTracesAreAcive)
		{
			return;
		}

		// We don't want to stop any traces that were started prior to running Audio Insights
		// Check the original state here
		bStopTracingAfterAudioInsightsIsFinished = !FTraceAuxiliary::IsConnected();
		
		CacheCurrentlyEnabledTraceChannels();

		if (bOnlyTraceAudioChannels)
		{
			DisableAllTraceChannels();
		}

		EnableAudioInsightsTraceChannels();

		if (!FTraceAuxiliary::IsConnected())
		{
			// Clear all buffered data and prevent data from previous recordings from leaking into the new recording
			FTraceAuxiliary::FOptions Options;
			Options.bExcludeTail = true;

			FTraceAuxiliary::Start(FTraceAuxiliary::EConnectionType::Network, TEXT("localhost"), TEXT(""), &Options);
		}

		// Even if a trace was already active, we still need to notify Audio Insights that analysis has begun
		IUnrealInsightsModule& InsightsModule = FModuleManager::GetModuleChecked<IUnrealInsightsModule>("TraceInsights");
		InsightsModule.StartAnalysisForLastLiveSession();

		bAudioTracesAreAcive = true;
	}

	void FTraceModule::StopTraceAnalysis()
	{
		if (FTraceAuxiliary::IsConnected())
		{
			DisableAudioInsightsTraceChannels();

			if (bStopTracingAfterAudioInsightsIsFinished)
			{
				FTraceAuxiliary::Stop();
			}

			RestoreCachedChannels();
		}

		ChannelsToRestore.Empty();
		bAudioTracesAreAcive = false;
	}

	void FTraceModule::OnOnlyTraceAudioChannelsStateChanged(const bool bOnlyTraceAudioChannels)
	{
		if (!bAudioTracesAreAcive)
		{
			return;
		}

		if (bOnlyTraceAudioChannels)
		{
			// Re-cache the current settings for enabled channels. This may have changed since Audio Insights began.
			CacheCurrentlyEnabledTraceChannels();
			DisableAllTraceChannels();
			EnableAudioInsightsTraceChannels();
		}
		else
		{
			RestoreCachedChannels();
		}
	}

	bool FTraceModule::IsTraceAnalysisActive() const
	{
		return FTraceAuxiliary::IsConnected() && bAudioTracesAreAcive;
	}

	void FTraceModule::GetLoggers(TArray<const TCHAR *>& OutLoggers)
	{
		OutLoggers.Add(TEXT("Audio"));
	}

	void FTraceModule::GenerateReports(const TraceServices::IAnalysisSession& Session, const TCHAR* CmdLine, const TCHAR* OutputDirectory)
	{

	}
} // namespace UE::Audio::Insights
