// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioToolkitTestUtils.h"
#include "Containers/ArrayView.h"
#include "DataProviders/AudioToolkitDataChannel.h"
#include "DataSources/AudioToolkitFixedSampledSequenceView.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::Audio::WidgetToolkit::Tests
{
	namespace ChannelTestsPrivate
	{
		FAudioToolkitFixedSampledSequenceView MakeSlice(const TArray<float>& InSource, const int32 InIndex, const int32 InCount)
		{
			return MakeView(MakeArrayView(InSource.GetData() + InIndex, InCount));
		}
	}

	// A channel reports nothing until the first StoreData, and a read consumes what it returns.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitChannelValueReadIsOneShot,
		"System.AudioWidgetToolkit.DataChannel.Value.ReadIsOneShot",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitChannelValueReadIsOneShot::RunTest(const FString&)
	{
		TAudioDataChannel<float> Channel;

		float Read = -1.0f;
		UTEST_FALSE("Read before any store reports no data", Channel.ReadLatestData(Read));

		constexpr float StoredValue = 0.25f;
		Channel.StoreData(StoredValue);

		UTEST_TRUE("Read after store reports data", Channel.ReadLatestData(Read));
		UTEST_EQUAL("Read returns the stored value", Read, StoredValue);

		UTEST_FALSE("Second read with nothing new reports no data", Channel.ReadLatestData(Read));
		UTEST_EQUAL("Second read with nothing new does not change the passed in value", Read, StoredValue);

		return true;
	}

	// The channel is latest-wins, not a queue: an unread value is discarded by the next store.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitChannelValueLatestWins,
		"System.AudioWidgetToolkit.DataChannel.Value.LatestWins",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitChannelValueLatestWins::RunTest(const FString&)
	{
		TAudioDataChannel<float> Channel;

		Channel.StoreData(0.25f);
		Channel.StoreData(0.5f);

		constexpr float LatestValue = 0.75f;
		Channel.StoreData(LatestValue);

		float Read = -1.0f;
		UTEST_TRUE("Read reports data", Channel.ReadLatestData(Read));
		UTEST_EQUAL("Read returns the newest stored value", Read, LatestValue);
		UTEST_FALSE("Intermediate values were discarded rather than queued", Channel.ReadLatestData(Read));

		return true;
	}

	// The sample-window channel cannot accept data until it has been sized.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitChannelWindowRequiresSizing,
		"System.AudioWidgetToolkit.DataChannel.Window.RequiresSizing",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitChannelWindowRequiresSizing::RunTest(const FString&)
	{
		TAudioDataChannel<FAudioToolkitFixedSampledSequenceView> Channel;

		const TArray<float> Source = MakeRamp(8);

		FAudioToolkitFixedSampledSequenceView Read;
		UTEST_FALSE("Read before sizing reports no data", Channel.ReadLatestData(Read));

		// Storing into an unsized channel is a silent no-op rather than a crash.
		Channel.StoreData(MakeView(Source));
		UTEST_FALSE("Store into an unsized channel is dropped", Channel.ReadLatestData(Read));

		return true;
	}

	// A window round-trips with its format, and critically the delivered view must NOT alias the stored buffer.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitChannelWindowDoesNotAliasSource,
		"System.AudioWidgetToolkit.DataChannel.Window.DoesNotAliasSource",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitChannelWindowDoesNotAliasSource::RunTest(const FString&)
	{
		TAudioDataChannel<FAudioToolkitFixedSampledSequenceView> Channel;
		Channel.SetWindow(64, 0, 2, 48000);

		const TArray<float> Source = MakeRamp(8);

		Channel.StoreData(MakeView(Source));

		FAudioToolkitFixedSampledSequenceView Read;
		UTEST_TRUE("Read after store reports data", Channel.ReadLatestData(Read));
		UTEST_EQUAL("Sample count round-trips", Read.SampleData.Num(), Source.Num());
		UTEST_EQUAL("Channel count round-trips", static_cast<int32>(Read.NumDimensions), 2);
		UTEST_EQUAL("Sample rate round-trips", static_cast<int32>(Read.SampleRate), 48000);

		for (int32 Index = 0; Index < Source.Num(); ++Index)
		{
			UTEST_EQUAL("Sample round-trips", Read.SampleData[Index], Source[Index]);
		}

		// The whole point of the specialization: a value copy would leave this pointing at the producer's memory.
		UTEST_TRUE("Delivered view points at channel-owned memory", Read.SampleData.GetData() != Source.GetData());

		UTEST_FALSE("Second read with nothing new reports no data", Channel.ReadLatestData(Read));

		return true;
	}

	// A resize builds a new ring on the provider side and is adopted at the receiver's next read: windows left
	// in the old ring are abandoned, and later stores arrive against the new capacity.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitChannelWindowResizeAdoptedOnRead,
		"System.AudioWidgetToolkit.DataChannel.Window.ResizeAdoptedOnRead",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitChannelWindowResizeAdoptedOnRead::RunTest(const FString&)
	{
		constexpr int32 FirstWindowNumSamples = 8;
		constexpr int32 SecondWindowNumSamples = 64;
		constexpr int32 NumChannels = 2;
		constexpr int32 SampleRate = 48000;

		TAudioDataChannel<FAudioToolkitFixedSampledSequenceView> Channel;
		Channel.SetWindow(FirstWindowNumSamples, 0, NumChannels, SampleRate);

		const TArray<float> Source = MakeRamp(64);

		Channel.StoreData(MakeView(Source));

		FAudioToolkitFixedSampledSequenceView Read;
		UTEST_TRUE("Read before the resize reports data", Channel.ReadLatestData(Read));
		UTEST_TRUE("Delivered window is bounded by the old capacity", Read.SampleData.Num() <= FirstWindowNumSamples);

		// This store lands in the old ring; the resize below abandons it along with that ring. The adopting
		// read reallocates the consumer buffer, so it refreshes the borrow with an empty view instead of returning false.
		Channel.StoreData(MakeView(Source));
		Channel.SetWindow(SecondWindowNumSamples, 0, NumChannels, SampleRate);

		UTEST_TRUE("The read adopting the resize refreshes the borrow", Channel.ReadLatestData(Read));
		UTEST_EQUAL("The abandoned window is replaced by an empty view", Read.SampleData.Num(), 0);
		UTEST_EQUAL("The refresh still carries the format", static_cast<int32>(Read.NumDimensions), NumChannels);

		// A resize to the unchanged capacity and format must not republish the ring, or this store would be abandoned too.
		Channel.StoreData(MakeView(Source));
		Channel.SetWindow(SecondWindowNumSamples, 0, NumChannels, SampleRate);

		UTEST_TRUE("A store survives a same-capacity resize", Channel.ReadLatestData(Read));
		UTEST_EQUAL("The full window arrives once the resize is adopted", Read.SampleData.Num(), Source.Num());

		return true;
	}

	// ReserveAndLockMaxCapacitySamples is the realtime provider's policy: pre-size once, then no later change may
	// rebuild the ring, so nothing is ever allocated or freed while the producer runs. Geometry still re-stamps within it.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitChannelWindowReserveAndLockBlocksResize,
		"System.AudioWidgetToolkit.DataChannel.Window.ReserveAndLockBlocksResize",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitChannelWindowReserveAndLockBlocksResize::RunTest(const FString&)
	{
		constexpr int32 FirstWindowNumSamples = 64;
		constexpr int32 SecondWindowNumSamples = 16;
		constexpr int32 ThirdWindowNumSamples = 128;
		constexpr int32 NumChannels = 2;
		constexpr int32 SampleRate = 48000;

		TAudioDataChannel<FAudioToolkitFixedSampledSequenceView> Channel;
		Channel.ReserveAndLockMaxCapacitySamples(FirstWindowNumSamples, NumChannels, SampleRate);

		const TArray<float> Source = MakeRamp(FirstWindowNumSamples);

		Channel.StoreData(MakeView(Source));

		FAudioToolkitFixedSampledSequenceView Read;
		UTEST_TRUE("Read after the reserve reports data", Channel.ReadLatestData(Read));
		UTEST_EQUAL("The full reserved window arrives", Read.SampleData.Num(), Source.Num());

		// A shrink on a locked inbox re-stamps geometry without rebuilding the ring, so the pending stream survives
		// and the read is bounded by the new window.
		Channel.StoreData(MakeView(Source));
		Channel.SetWindow(SecondWindowNumSamples, 0, NumChannels, SampleRate);

		UTEST_TRUE("A store survives a geometry change on a locked inbox", Channel.ReadLatestData(Read));
		UTEST_EQUAL("The read is bounded by the re-stamped window", Read.SampleData.Num(), SecondWindowNumSamples);

		// Growing past the reservation would need a rebuild, which the lock forbids; the geometry stays put.
		Channel.StoreData(MakeView(Source));
		Channel.SetWindow(ThirdWindowNumSamples, 0, NumChannels, SampleRate);

		UTEST_TRUE("A store survives a rebuild attempt on a locked inbox", Channel.ReadLatestData(Read));
		UTEST_EQUAL("The rejected rebuild leaves the window unchanged", Read.SampleData.Num(), SecondWindowNumSamples);

		return true;
	}

	// Two resizes between reads: the receiver adopts only the newest ring; the displaced middle ring and
	// anything stored in it are abandoned.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitChannelWindowDoubleResizeAdoptsNewest,
		"System.AudioWidgetToolkit.DataChannel.Window.DoubleResizeAdoptsNewest",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitChannelWindowDoubleResizeAdoptsNewest::RunTest(const FString&)
	{
		constexpr int32 FirstWindowNumSamples = 32;
		constexpr int32 SecondWindowNumSamples = 64;
		constexpr int32 NumChannels = 2;
		constexpr int32 SampleRate = 48000;

		TAudioDataChannel<FAudioToolkitFixedSampledSequenceView> Channel;

		const TArray<float> Source = MakeRamp(SecondWindowNumSamples);

		// The store lands in the first ring, which the second resize displaces before it is ever adopted.
		Channel.SetWindow(FirstWindowNumSamples, 0, NumChannels, SampleRate);
		Channel.StoreData(MakeView(Source));
		Channel.SetWindow(SecondWindowNumSamples, 0, NumChannels, SampleRate);

		FAudioToolkitFixedSampledSequenceView Read;
		UTEST_TRUE("The read adopting the newest ring refreshes the borrow", Channel.ReadLatestData(Read));
		UTEST_EQUAL("The window stored in the displaced middle ring is abandoned", Read.SampleData.Num(), 0);

		Channel.StoreData(MakeView(Source));

		UTEST_TRUE("Read after a store into the newest ring reports data", Channel.ReadLatestData(Read));
		UTEST_EQUAL("The newest capacity was adopted, skipping the middle one", Read.SampleData.Num(), Source.Num());

		return true;
	}

	// A burst far larger than the ring overflows it; the ring keeps the frames that fit and the reader stays bounded.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitChannelWindowOverlargeStore,
		"System.AudioWidgetToolkit.DataChannel.Window.OverlargeStore",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitChannelWindowOverlargeStore::RunTest(const FString&)
	{
		constexpr int32 WindowNumSamples = 16;

		TAudioDataChannel<FAudioToolkitFixedSampledSequenceView> Channel;
		Channel.SetWindow(WindowNumSamples, 0, 2, 48000);

		// Far more than the ring holds, so the reader should still get a bounded, valid window.
		const TArray<float> Source = MakeRamp(1024);

		Channel.StoreData(MakeView(Source));

		FAudioToolkitFixedSampledSequenceView Read;
		UTEST_TRUE("Read after an overlarge store reports data", Channel.ReadLatestData(Read));
		UTEST_TRUE("Delivered window is non-empty", Read.SampleData.Num() > 0);
		UTEST_TRUE("Delivered window is bounded by the configured capacity", Read.SampleData.Num() <= WindowNumSamples);

		return true;
	}

	// A format change at an unchanged capacity still republishes the ring, so windows stored under the old
	// format are abandoned rather than delivered mislabeled with the new one.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitChannelWindowFormatChangeRepublishes,
		"System.AudioWidgetToolkit.DataChannel.Window.FormatChangeRepublishes",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitChannelWindowFormatChangeRepublishes::RunTest(const FString&)
	{
		constexpr int32 WindowNumSamples = 64;
		constexpr int32 NewNumChannels = 1;
		constexpr int32 NewSampleRate = 44100;

		TAudioDataChannel<FAudioToolkitFixedSampledSequenceView> Channel;
		Channel.SetWindow(WindowNumSamples, 0, 2, 48000);

		const TArray<float> Source = MakeRamp(WindowNumSamples);

		// The store lands in the stereo ring; the format change below abandons it along with that ring.
		Channel.StoreData(MakeView(Source));
		Channel.SetWindow(WindowNumSamples, 0, NewNumChannels, NewSampleRate);

		FAudioToolkitFixedSampledSequenceView Read;
		UTEST_TRUE("The read adopting the format change refreshes the borrow", Channel.ReadLatestData(Read));
		UTEST_EQUAL("The old-format window is abandoned rather than mislabeled", Read.SampleData.Num(), 0);
		UTEST_EQUAL("The refresh carries the new channel count", static_cast<int32>(Read.NumDimensions), NewNumChannels);
		UTEST_EQUAL("The refresh carries the new sample rate", static_cast<int32>(Read.SampleRate), NewSampleRate);

		Channel.StoreData(MakeView(Source, NewNumChannels, NewSampleRate));

		UTEST_TRUE("A store in the new format arrives", Channel.ReadLatestData(Read));
		UTEST_EQUAL("The delivered view carries the ring's format", static_cast<int32>(Read.NumDimensions), NewNumChannels);
		UTEST_EQUAL("Sample count round-trips", Read.SampleData.Num(), Source.Num());

		return true;
	}

	// The reservation lock blocks re-reserves too; a format change requires an explicit UnlockResizeCapacity first.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitChannelWindowUnlockAllowsFormatChange,
		"System.AudioWidgetToolkit.DataChannel.Window.UnlockAllowsFormatChange",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitChannelWindowUnlockAllowsFormatChange::RunTest(const FString&)
	{
		constexpr int32 FirstWindowNumSamples = 64;
		constexpr int32 SecondWindowNumSamples = 16;
		constexpr int32 NumChannels = 2;
		constexpr int32 SampleRate = 48000;
		constexpr int32 NewNumChannels = 1;
		constexpr int32 NewSampleRate = 44100;

		TAudioDataChannel<FAudioToolkitFixedSampledSequenceView> Channel;
		Channel.ReserveAndLockMaxCapacitySamples(FirstWindowNumSamples, NumChannels, SampleRate);

		const TArray<float> Source = MakeRamp(FirstWindowNumSamples);

		// A re-reserve on a locked inbox must be a no-op, or this store would be abandoned with its ring.
		Channel.StoreData(MakeView(Source));
		Channel.ReserveAndLockMaxCapacitySamples(FirstWindowNumSamples, NewNumChannels, NewSampleRate);

		FAudioToolkitFixedSampledSequenceView Read;
		UTEST_TRUE("A store survives a re-reserve attempt on a locked inbox", Channel.ReadLatestData(Read));
		UTEST_EQUAL("The delivered view keeps the locked ring's format", static_cast<int32>(Read.NumDimensions), NumChannels);

		Channel.UnlockResizeCapacity();
		Channel.ReserveAndLockMaxCapacitySamples(FirstWindowNumSamples, NewNumChannels, NewSampleRate);

		UTEST_TRUE("The read adopting the unlocked re-reserve refreshes the borrow", Channel.ReadLatestData(Read));
		UTEST_EQUAL("The re-reserved ring starts empty", Read.SampleData.Num(), 0);
		UTEST_EQUAL("The refresh carries the new channel count", static_cast<int32>(Read.NumDimensions), NewNumChannels);

		// The re-reserve locked again, so a later shrink re-stamps geometry without rebuilding this store's ring.
		Channel.StoreData(MakeView(Source, NewNumChannels, NewSampleRate));
		Channel.SetWindow(SecondWindowNumSamples, 0, NewNumChannels, NewSampleRate);

		UTEST_TRUE("A store survives a geometry change after the re-reserve", Channel.ReadLatestData(Read));
		UTEST_EQUAL("The read is bounded by the re-stamped window", Read.SampleData.Num(), SecondWindowNumSamples);

		return true;
	}

	// The inbox carries a stream: successive stores accumulate into the receiver's rolling window across reads,
	// and the oldest samples fall out once the window is full.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitChannelWindowStreamAccumulates,
		"System.AudioWidgetToolkit.DataChannel.Window.StreamAccumulates",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitChannelWindowStreamAccumulates::RunTest(const FString&)
	{
		constexpr int32 WindowNumSamples = 8;
		constexpr int32 SliceNumSamples = 4;
		constexpr int32 NumSourceSamples = 12;

		TAudioDataChannel<FAudioToolkitFixedSampledSequenceView> Channel;
		Channel.SetWindow(WindowNumSamples, 0, 2, 48000);

		const TArray<float> Source = MakeRamp(NumSourceSamples);

		FAudioToolkitFixedSampledSequenceView Read;

		// First increment fills part of the window.
		Channel.StoreData(ChannelTestsPrivate::MakeSlice(Source, 0, SliceNumSamples));
		UTEST_TRUE("Read after the first increment reports data", Channel.ReadLatestData(Read));
		UTEST_EQUAL("The partial window holds the first increment", Read.SampleData.Num(), SliceNumSamples);

		// Second increment accumulates onto the first rather than replacing it.
		Channel.StoreData(ChannelTestsPrivate::MakeSlice(Source, SliceNumSamples, SliceNumSamples));
		UTEST_TRUE("Read after the second increment reports data", Channel.ReadLatestData(Read));
		UTEST_EQUAL("The window accumulated both increments", Read.SampleData.Num(), WindowNumSamples);
		UTEST_EQUAL("The window starts at the oldest retained sample", Read.SampleData[0], Source[0]);

		// A third increment rolls the oldest samples out of the full window.
		Channel.StoreData(ChannelTestsPrivate::MakeSlice(Source, 2 * SliceNumSamples, SliceNumSamples));
		UTEST_TRUE("Read after the third increment reports data", Channel.ReadLatestData(Read));
		UTEST_EQUAL("The full window keeps its size", Read.SampleData.Num(), WindowNumSamples);
		UTEST_EQUAL("The oldest samples rolled out", Read.SampleData[0], Source[SliceNumSamples]);
		UTEST_EQUAL("The newest sample is at the tail", Read.SampleData[WindowNumSamples - 1], Source[NumSourceSamples - 1]);

		return true;
	}

	// An end offset excludes the newest samples from the delivered view, serving windows that end in the past.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitChannelWindowEndOffsetExcludesNewest,
		"System.AudioWidgetToolkit.DataChannel.Window.EndOffsetExcludesNewest",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitChannelWindowEndOffsetExcludesNewest::RunTest(const FString&)
	{
		constexpr int32 WindowNumSamples = 8;
		constexpr int32 EndOffsetNumSamples = 4;
		constexpr int32 NumSourceSamples = 24;

		TAudioDataChannel<FAudioToolkitFixedSampledSequenceView> Channel;
		Channel.SetWindow(WindowNumSamples, EndOffsetNumSamples, 2, 48000);

		// More than window plus offset, so the backlogged read keeps only the newest total.
		const TArray<float> Source = MakeRamp(NumSourceSamples);

		Channel.StoreData(MakeView(Source));

		FAudioToolkitFixedSampledSequenceView Read;
		UTEST_TRUE("Read after the store reports data", Channel.ReadLatestData(Read));
		UTEST_EQUAL("The view spans the window, not the offset", Read.SampleData.Num(), WindowNumSamples);
		UTEST_EQUAL("The view starts window plus offset back from now", Read.SampleData[0], Source[NumSourceSamples - WindowNumSamples - EndOffsetNumSamples]);
		UTEST_EQUAL("The view ends offset back from now", Read.SampleData[WindowNumSamples - 1], Source[NumSourceSamples - EndOffsetNumSamples - 1]);

		return true;
	}

	// ClearStream drops the assembled window and ring backlog without rebuilding the ring, so pre-clear audio can
	// never weld onto post-clear samples.
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FAudioToolkitChannelWindowClearStreamDropsStaleAudio,
		"System.AudioWidgetToolkit.DataChannel.Window.ClearStreamDropsStaleAudio",
		EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	bool FAudioToolkitChannelWindowClearStreamDropsStaleAudio::RunTest(const FString&)
	{
		constexpr int32 SliceNumSamples = 4;

		TAudioDataChannel<FAudioToolkitFixedSampledSequenceView> Channel;
		Channel.SetWindow(8, 0, 2, 48000);

		const TArray<float> Source = MakeRamp(12);

		FAudioToolkitFixedSampledSequenceView Read;

		// Assemble a window, then leave more samples as unread ring backlog.
		Channel.StoreData(ChannelTestsPrivate::MakeSlice(Source, 0, SliceNumSamples));
		UTEST_TRUE("Read before the clear reports data", Channel.ReadLatestData(Read));
		Channel.StoreData(ChannelTestsPrivate::MakeSlice(Source, SliceNumSamples, SliceNumSamples));

		Channel.ClearStream();

		UTEST_TRUE("The read adopting the clear refreshes the borrow", Channel.ReadLatestData(Read));
		UTEST_EQUAL("The refresh is empty", Read.SampleData.Num(), 0);

		// Post-clear samples arrive alone, not welded onto the pre-clear window or backlog.
		Channel.StoreData(ChannelTestsPrivate::MakeSlice(Source, 2 * SliceNumSamples, SliceNumSamples));
		UTEST_TRUE("Read after a post-clear store reports data", Channel.ReadLatestData(Read));
		UTEST_EQUAL("Only the fresh samples arrived", Read.SampleData.Num(), SliceNumSamples);
		UTEST_EQUAL("The window starts at the first post-clear sample", Read.SampleData[0], Source[2 * SliceNumSamples]);

		return true;
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
