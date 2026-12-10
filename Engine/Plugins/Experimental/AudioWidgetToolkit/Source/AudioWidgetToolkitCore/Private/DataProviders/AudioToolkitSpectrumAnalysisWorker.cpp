// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataProviders/AudioToolkitSpectrumAnalysisWorker.h"

#include "Interfaces/AudioThreadSafeDataReceiver.h"
#include "Templates/UnrealTemplate.h"

namespace UE::Audio::WidgetToolkit
{
	class FAudioToolkitSpectrumAnalysisWorker::FSamplesInbox final : public TAudioThreadSafeDataReceiver<FAudioToolkitFixedSampledSequenceView>
	{
	public:
		explicit FSamplesInbox(FAudioToolkitSpectrumDataProvider& InSpectrumProvider)
			: SpectrumProvider(InSpectrumProvider)
		{
		}

		// IAudioDataReceiver interface overrides
		// Called by ReadLatestFromInbox, on a pipe task.
		virtual void SetData(const FAudioToolkitFixedSampledSequenceView& InData) override
		{
			SpectrumProvider.SetData(InData);
		}

	private:
		FAudioToolkitSpectrumDataProvider& SpectrumProvider;
	};

	class FAudioToolkitSpectrumAnalysisWorker::FFramesInbox final : public TAudioThreadSafeDataReceiver<FAudioToolkitSpectrumFrame>
	{
	public:
		explicit FFramesInbox(FAudioToolkitSpectrumAnalysisWorker& InWorker)
			: Worker(InWorker)
		{
		}

		// IAudioDataReceiver interface overrides
		// Called by ReadLatestFromInbox, on the game thread.
		virtual void SetData(const FAudioToolkitSpectrumFrame& InData) override
		{
			Worker.LatestFrame = InData;
			Worker.Publish();
		}

	private:
		FAudioToolkitSpectrumAnalysisWorker& Worker;
	};

	FAudioToolkitSpectrumAnalysisWorker::FAudioToolkitSpectrumAnalysisWorker(const TSharedRef<IAudioDataRangeProvider<FAudioToolkitFixedSampledSequenceView>>& InSamplesProvider, const FAudioToolkitSpectrumDataProviderSettings& InSettings)
		: Settings(InSettings)
		, SpectrumProvider(InSettings)
		, SamplesInbox(MakeShared<FSamplesInbox>(SpectrumProvider))
		, FramesInbox(MakeShared<FFramesInbox>(*this))
		, SamplesProvider(InSamplesProvider)
		, Pipe(TEXT("AudioToolkitSpectrumAnalysisWorker"))
	{
		SpectrumProvider.AddCrossThreadReceiver(FramesInbox);
		InSamplesProvider->AddCrossThreadStreamReceiver(SamplesInbox);
	}

	FAudioToolkitSpectrumAnalysisWorker::~FAudioToolkitSpectrumAnalysisWorker()
	{
		Stop();

		if (const TSharedPtr<IAudioDataRangeProvider<FAudioToolkitFixedSampledSequenceView>> PinnedSamplesProvider = SamplesProvider.Pin())
		{
			PinnedSamplesProvider->RemoveReceiver(SamplesInbox);
		}

		// The tasks reference this worker, so none may outlive it.
		bDestroying.store(true);
		Pipe.WaitUntilEmpty();

		// Each inbox reads an empty frame after its queued frames, so frames from another provider never follow them directly.
		for (const TAudioDataReceiverEntry<FAudioToolkitSpectrumFrame>& Entry : Receivers)
		{
			const TSharedPtr<IAudioDataReceiver<FAudioToolkitSpectrumFrame>> PinnedReceiver = Entry.Receiver.Pin();

			if (PinnedReceiver.IsValid() && Entry.IsDeferredReceiver())
			{
				Entry.Inbox->ClearStream();
			}
		}
	}

	void FAudioToolkitSpectrumAnalysisWorker::SetSettings(const FAudioToolkitSpectrumDataProviderSettings& InSettings)
	{
		if (InSettings == Settings)
		{
			return;
		}

		Settings = InSettings;

		Pipe.Launch(TEXT("AudioToolkitSpectrumAnalysisWorker.SetSettings"), [this, InSettings]()
		{
			AnalyzeStoredSamples();
			SpectrumProvider.SetSettings(InSettings);
		});
	}

	void FAudioToolkitSpectrumAnalysisWorker::Reset()
	{
		Pipe.Launch(TEXT("AudioToolkitSpectrumAnalysisWorker.Reset"), [this]()
		{
			AnalyzeStoredSamples();
			SpectrumProvider.Reset();
		});
	}

	void FAudioToolkitSpectrumAnalysisWorker::Update()
	{
		// A receiver calling this from SetData would send newer frames to the receivers this pass has not reached yet.
		if (bUpdating)
		{
			return;
		}

		TGuardValue<bool> UpdatingGuard(bUpdating, true);

		// Frames analyzed so far, sent on the game thread in order.
		while (FramesInbox->ReadLatestFromInbox())
		{
		}

		// A destroyed samples provider clears the samples inbox to a reset: one last task reads it and starts over.
		if (!SamplesProvider.IsValid())
		{
			if (!bSamplesProviderGone)
			{
				bSamplesProviderGone = true;

				Pipe.Launch(TEXT("AudioToolkitSpectrumAnalysisWorker.SamplesProviderGone"), [this]()
				{
					AnalyzeStoredSamples();
					SpectrumProvider.Reset();
				});
			}

			return;
		}

		if (bAnalysisQueued.exchange(true))
		{
			return;
		}

		Pipe.Launch(TEXT("AudioToolkitSpectrumAnalysisWorker.Analyze"), [this]()
		{
			// Cleared before reading, so samples stored during the read get a task of their own.
			bAnalysisQueued.store(false);

			AnalyzeStoredSamples();
		});
	}

	void FAudioToolkitSpectrumAnalysisWorker::WaitForQueuedTasks()
	{
		Pipe.WaitUntilEmpty();
	}

	void FAudioToolkitSpectrumAnalysisWorker::Start()
	{
		if (TickerHandle.IsValid())
		{
			return;
		}

		TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FAudioToolkitSpectrumAnalysisWorker::Tick));
	}

	void FAudioToolkitSpectrumAnalysisWorker::Stop()
	{
		if (!TickerHandle.IsValid())
		{
			return;
		}

		FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}

	void FAudioToolkitSpectrumAnalysisWorker::OnReceiverRemoving(IAudioDataReceiver<FAudioToolkitSpectrumFrame>& InReceiver, const TAudioDataReceiverEntry<FAudioToolkitSpectrumFrame>& InEntry)
	{
		// A removed inbox reads an empty frame after its queued frames, so frames from another provider never follow them directly.
		if (InEntry.IsDeferredReceiver())
		{
			InEntry.Inbox->ClearStream();
		}

		TAudioDataValueProviderBase<FAudioToolkitSpectrumFrame>::OnReceiverRemoving(InReceiver, InEntry);
	}

	bool FAudioToolkitSpectrumAnalysisWorker::Tick(float InDeltaTime)
	{
		Update();

		return true;
	}

	void FAudioToolkitSpectrumAnalysisWorker::AnalyzeStoredSamples()
	{
		while (!bDestroying.load() && SamplesInbox->ReadLatestFromInbox())
		{
		}
	}

	void FAudioToolkitSpectrumAnalysisWorker::Publish()
	{
		ForEachLiveReceiver([this](IAudioDataReceiver<FAudioToolkitSpectrumFrame>& InReceiver, const TAudioDataReceiverEntry<FAudioToolkitSpectrumFrame>& InEntry)
		{
			DeliverToReceiver(InReceiver, InEntry, LatestFrame);
		});
	}
}
