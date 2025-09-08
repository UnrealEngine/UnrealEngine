// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioInsightsTraceProviderBase.h"

#include "AudioInsightsModule.h"
#include "AudioInsightsTimingViewExtender.h"
#include "Modules/ModuleManager.h"

namespace UE::Audio::Insights
{
	FTraceProviderBase::FTraceProviderBase(FName InName)
		: Name(InName)
	{
		FAudioInsightsModule& AudioInsightsModule = FAudioInsightsModule::GetChecked();
		FAudioInsightsTimingViewExtender& AudioInsightsTimingViewExtender = AudioInsightsModule.GetTimingViewExtender();
		AudioInsightsTimingViewExtender.OnTimingViewTimeMarkerChanged.AddRaw(this, &FTraceProviderBase::OnTimingViewTimeMarkerChanged);
		AudioInsightsTimingViewExtender.OnTimeControlMethodReset.AddRaw(this, &FTraceProviderBase::OnTimeControlMethodReset);
	}

	FTraceProviderBase::~FTraceProviderBase()
	{
		if (FModuleManager::Get().IsModuleLoaded("AudioInsights"))
		{
			FAudioInsightsModule& AudioInsightsModule = FAudioInsightsModule::GetChecked();
			FAudioInsightsTimingViewExtender& AudioInsightsTimingViewExtender = AudioInsightsModule.GetTimingViewExtender();
			AudioInsightsTimingViewExtender.OnTimingViewTimeMarkerChanged.RemoveAll(this);
			AudioInsightsTimingViewExtender.OnTimeControlMethodReset.RemoveAll(this);
		}
	}

	FName FTraceProviderBase::GetName() const
	{
		return Name;
	}

	FTraceProviderBase::FTraceAnalyzerBase::FTraceAnalyzerBase(TSharedRef<FTraceProviderBase> InProvider)
		: Provider(InProvider)
	{
	}

	void FTraceProviderBase::FTraceAnalyzerBase::OnAnalysisBegin(const FOnAnalysisContext& Context)
	{
		Provider->Reset();
	}

	bool FTraceProviderBase::FTraceAnalyzerBase::OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context)
	{
#if WITH_EDITOR
		if (ShouldIgnoreNewEvents())
		{
			return true;
		}
#endif // WITH_EDITOR

		return OnHandleEvent(RouteId, Style, Context);
	}

	bool FTraceProviderBase::FTraceAnalyzerBase::OnEventSuccess(uint16 RouteId, EStyle Style, const FOnEventContext& Context)
	{
		++(Provider->LastMessageId);
		return true;
	}

	bool FTraceProviderBase::FTraceAnalyzerBase::OnEventFailure(uint16 RouteId, EStyle Style, const FOnEventContext& Context)
	{
		++(Provider->LastMessageId);

		const FString ProviderName = Provider->GetName().ToString();
		constexpr bool bEventSucceeded = false;
		ensureAlwaysMsgf(bEventSucceeded, TEXT("'%s' TraceProvider's Analyzer message with RouteId '%u' event not handled"), *ProviderName, RouteId);
		return bEventSucceeded;
	}

	bool FTraceProviderBase::FTraceAnalyzerBase::ShouldIgnoreNewEvents() const
	{
		return Provider->GetMessageCacheAndProcessingStatus() == ECacheAndProcess::None;
	}

	bool FTraceProviderBase::FTraceAnalyzerBase::ShouldProcessNewEvents() const
	{
		return Provider->GetMessageCacheAndProcessingStatus() == ECacheAndProcess::Latest;
	}

	bool FTraceProviderBase::IsMessageProcessingPaused() const
	{
#if WITH_EDITOR
		return GetMessageCacheAndProcessingStatus() != ECacheAndProcess::Latest;
#else
		return false;
#endif // WITH_EDITOR
	}

	ECacheAndProcess FTraceProviderBase::GetMessageCacheAndProcessingStatus() const
	{
		const FAudioInsightsModule& AudioInsightsModule = FAudioInsightsModule::GetChecked();
		return AudioInsightsModule.GetTimingViewExtender().GetMessageCacheAndProcessingStatus();
	}

	void FTraceProviderBase::ResetMessageProcessType()
	{
		FAudioInsightsModule& AudioInsightsModule = FAudioInsightsModule::GetChecked();
		AudioInsightsModule.GetTimingViewExtender().ResetMessageProcessType();
	}
} // namespace UE::Audio::Insights
