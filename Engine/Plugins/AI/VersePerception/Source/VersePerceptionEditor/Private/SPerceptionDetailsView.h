// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Optional.h"
#include "PerceptionDetails.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SVerticalBox;

namespace TraceServices
{
	class IAnalysisSession;
}

namespace UE::VersePerception::Editor
{
	/** Rewind Details content for a perception track, rebuilt at the scrub time by the track's details builder. */
	class SPerceptionDetailsView : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SPerceptionDetailsView) {}
		SLATE_END_ARGS()

		/** Builds the view with InBuilder. */
		void Construct(const FArguments& InArgs, FDetailsBuilder InBuilder);

		//~ Begin SWidget Interface
		virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
		//~ End SWidget Interface

	private:
		/** Rebuilds the content when the session, scrub time or recorded data changed. */
		void Refresh();

		/** Replaces the content with Details. */
		void Populate(const FDetailsContent& Details);

		/** Replaces the content with an empty-state line once and forgets what it was built from. */
		void ShowNoSession();

		/** Builds the content shown. */
		FDetailsBuilder Builder;

		/** Box the sections are rebuilt into. */
		TSharedPtr<SVerticalBox> Content;

		/** Session the content was built from. */
		const TraceServices::IAnalysisSession* LastSession = nullptr;

		/** Scrub time the content was built for. */
		TOptional<double> LastScrubTime;

		/** Scrub time seen on the latest Refresh. */
		TOptional<double> TickScrubTime;

		/** Provider change serial the content was built at. */
		TOptional<uint32> LastChangeSerial;

		/** Provider participant serial the content was built at. */
		TOptional<uint32> LastParticipantSerial;

		/** FPlatformTime seconds of the last rebuild. */
		double LastBuildTime = 0.0;

		/** Whether the content is the no-session line. */
		bool bShowingNoSession = false;
	};
}
