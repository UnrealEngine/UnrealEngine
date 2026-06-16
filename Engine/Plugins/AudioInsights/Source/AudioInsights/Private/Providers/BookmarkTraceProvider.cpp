// Copyright Epic Games, Inc. All Rights Reserved.
#include "Providers/BookmarkTraceProvider.h"

#include "Cache/AudioInsightsCacheManager.h"
#include "IAudioInsightsModule.h"
#include "Messages/BookmarkTraceMessages.h"
#include "Trace/Analyzer.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "TraceServices/Utils.h"

namespace UE::Audio::Insights
{
	FBookmarkTraceProvider::FBookmarkTraceProvider()
		: FTraceProviderBase(GetName_Static())
	{
	}

	FBookmarkTraceProvider::~FBookmarkTraceProvider()
	{
	}

	FName FBookmarkTraceProvider::GetName_Static()
	{
		return "AudioInsightsBookmarkProvider";
	}

	UE::Trace::IAnalyzer* FBookmarkTraceProvider::ConstructAnalyzer(TraceServices::IAnalysisSession& InSession)
	{
		class FBookmarkTraceAnalyzer : public FTraceAnalyzerBase
		{
		public:
			FBookmarkTraceAnalyzer(TSharedRef<FBookmarkTraceProvider> InProvider)
				: FTraceAnalyzerBase(InProvider)
				, CacheManager(IAudioInsightsModule::GetChecked().GetCacheManager())
			{
			}

			virtual void OnAnalysisBegin(const FOnAnalysisContext& Context) override
			{
				FTraceAnalyzerBase::OnAnalysisBegin(Context);

				UE::Trace::IAnalyzer::FInterfaceBuilder& Builder = Context.InterfaceBuilder;
				Builder.RouteEvent(RouteId_Bookmark, "Misc", "Bookmark");
			}

			virtual bool OnHandleEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context) override
			{
				LLM_SCOPE_BYNAME(TEXT("Insights/FBookmarkTraceAnalyzer"));

				if (RouteId != RouteId_Bookmark)
				{
					return OnEventFailure(RouteId, Style, Context);
				}

				const uint64 Cycle = Context.EventData.GetValue<uint64>("Cycle");
				const double Timestamp = Context.EventTime.AsSeconds(Cycle);

				// Decode FormatArgs the same way the engine's FBookmarksAnalyzer decodes this same event; "Legacy" only refers to its fallback to the event attachment for old traces
				const TArrayView<const uint8> FormatArgs = TraceServices::FTraceAnalyzerUtils::LegacyAttachmentArray("FormatArgs", Context);

				// All Audio Insights bookmarks carry the full label as a single string argument ("%s"),
				// both from TraceAudioInsightsBookmark and from the Trace.Bookmark console command, so the
				// label can be decoded without the Misc/BookmarkSpec format string. Bookmarks emitted with
				// any other format decode to a non-matching string and are filtered out below.
				TCHAR Label[1024];
				TCHAR Temp[1024];
				TraceServices::StringFormat(Label, UE_ARRAY_COUNT(Label) - 1, Temp, UE_ARRAY_COUNT(Temp) - 1, TEXT("%s"), FormatArgs.GetData());

				// Only cache bookmarks that originate from Audio Insights
				if (FStringView(Label).StartsWith(AudioInsightsBookmarkPrefix, ESearchCase::CaseSensitive))
				{
					CacheManager.AddMessageToCache(MakeShared<FBookmarkTraceMessage>(Timestamp, FString(Label)));
				}

				return OnEventSuccess(RouteId, Style, Context);
			}

		private:
			enum : uint16
			{
				RouteId_Bookmark
			};

			// Captured on the game thread at analyzer construction; used to cache from the analysis thread
			FAudioInsightsCacheManager& CacheManager;
		};

		return new FBookmarkTraceAnalyzer(AsShared());
	}
} // namespace UE::Audio::Insights
