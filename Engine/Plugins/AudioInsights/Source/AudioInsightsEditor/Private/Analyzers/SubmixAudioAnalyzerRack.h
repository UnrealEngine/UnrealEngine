// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"

namespace AudioWidgets { class FAudioAnalyzerRack; }

class SDockTab;
class SWidget;
class USoundSubmix;

namespace UE::Audio::Insights
{
	class FSubmixAudioAnalyzerRack : public TSharedFromThis<FSubmixAudioAnalyzerRack>
	{
	public:
		FSubmixAudioAnalyzerRack(TWeakObjectPtr<USoundSubmix> InSoundSubmix);
		virtual ~FSubmixAudioAnalyzerRack();

		TSharedRef<SWidget> MakeWidget(TSharedRef<SDockTab> InOwnerTab);

		void RebuildAudioAnalyzerRack(TWeakObjectPtr<USoundSubmix> InSoundSubmix);

	private:
		void CleanupAudioAnalyzerRack();

		TSharedRef<AudioWidgets::FAudioAnalyzerRack> AudioAnalyzerRack;
		TWeakObjectPtr<USoundSubmix> SoundSubmix;
	};
} // namespace UE::Audio::Insights
