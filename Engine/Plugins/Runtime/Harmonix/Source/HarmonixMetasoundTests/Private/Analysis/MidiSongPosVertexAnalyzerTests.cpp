// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NodeTestGraphBuilder.h"

#include "HarmonixMetasound/Analysis/MidiSongPosVertexAnalyzer.h"
#include "HarmonixMetasound/DataTypes/MidiClock.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace HarmonixMetasoundTests::MidiSongPosVertexAnalyzer
{
	template<typename DataType>
	TUniquePtr<Metasound::FMetasoundGenerator> BuildPassthroughGraph(
		FAutomationTestBase& Test,
		const FName& InputName,
		const FName& OutputName,
		const Metasound::FSampleRate SampleRate,
		const int32 NumSamplesPerBlock,
		FGuid& OutputGuid)
	{
		Metasound::Test::FNodeTestGraphBuilder Builder;
		const Metasound::Frontend::FNodeHandle InputNode = Builder.AddInput(InputName, Metasound::GetMetasoundDataTypeName<DataType>());
		const Metasound::Frontend::FNodeHandle OutputNode = Builder.AddOutput(OutputName, Metasound::GetMetasoundDataTypeName<DataType>());
		const Metasound::Frontend::FOutputHandle OutputToConnect = InputNode->GetOutputWithVertexName(InputName);
		const Metasound::Frontend::FInputHandle InputToConnect = OutputNode->GetInputWithVertexName(OutputName);

		if (!Test.TestTrue("Connected input to output", InputToConnect->Connect(*OutputToConnect)))
		{
			return nullptr;
		}

		OutputGuid = OutputNode->GetID();

		// have to add an audio output for the generator to render
		Builder.AddOutput("Audio", Metasound::GetMetasoundDataTypeName<Metasound::FAudioBuffer>());
		
		return Builder.BuildGenerator(SampleRate, NumSamplesPerBlock);
	}

	void ResetAndStartClock(const HarmonixMetasound::FMidiClockWriteRef& ClockInput, bool bWithLoop = true)
	{
		const TSharedPtr<FSongMaps> SongMaps = MakeShared<FSongMaps>(240.3f, 4, 4);
		check(SongMaps);

		SongMaps->AddTimeSignatureAtBarIncludingCountIn(4, 7, 8);
		SongMaps->AddTempoChange(960, 200.0f);
		SongMaps->SetSongLengthTicks(std::numeric_limits<int32>::max());

		ClockInput->AttachToSongMapEvaluator(SongMaps);
		ClockInput->SeekTo(0,0,0);
		ClockInput->SetSpeed(0, 1.0f);
		ClockInput->SetTransportState(0, HarmonixMetasound::EMusicPlayerTransportState::Playing);
		if (bWithLoop)
		{
			int32 Bar1Tick = SongMaps->BarBeatTickToTick(1, 1, 0);
			int32 Bar7Tick = SongMaps->BarBeatTickToTick(7, 1, 0);
			ClockInput->SetupPersistentLoop(Bar1Tick, Bar7Tick - Bar1Tick);
		}
	}
	
	void AdvanceClock(
		bool bNeedsPrepare,
		const HarmonixMetasound::FMidiClockWriteRef& ClockInput,
		const int32 NumSamples)
	{
		if (bNeedsPrepare)
		{
			ClockInput->PrepareBlock();
		}
		ClockInput->Advance(0, NumSamples);
	}
	
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiSongPosVertexAnalyzerTestBasic,
		"Harmonix.Metasound.Analysis.MidiSongPosVertexAnalyzer.Basic",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMidiSongPosVertexAnalyzerTestBasic::RunTest(const FString&)
	{
		const FName InputName = "MidiClockIn";
		const FName OutputName = "MidiClockOut";
		constexpr Metasound::FSampleRate SampleRate = 48000;
		constexpr int32 NumSamplesPerBlock = 480;
		
		FGuid OutputGuid;
		const TUniquePtr<Metasound::FMetasoundGenerator> Generator =
			BuildPassthroughGraph<HarmonixMetasound::FMidiClock>(
				*this,
				InputName,
				OutputName,
				SampleRate,
				NumSamplesPerBlock,
				OutputGuid);
		UTEST_TRUE("Generator is valid", Generator.IsValid());

		// Add an analyzer to get the timestamp
		Metasound::Frontend::FAnalyzerAddress AnalyzerAddress;
		AnalyzerAddress.DataType = Metasound::GetMetasoundDataTypeName<HarmonixMetasound::FMidiClock>();
		AnalyzerAddress.InstanceID = 1234;
		AnalyzerAddress.OutputName = OutputName;
		AnalyzerAddress.AnalyzerName = HarmonixMetasound::Analysis::FMidiSongPosVertexAnalyzer::GetAnalyzerName();
		AnalyzerAddress.AnalyzerInstanceID = FGuid::NewGuid();
		AnalyzerAddress.AnalyzerMemberName = HarmonixMetasound::Analysis::FMidiSongPosVertexAnalyzer::SongPosition.Name;
		AnalyzerAddress.NodeID = OutputGuid;
		Generator->AddOutputVertexAnalyzer(AnalyzerAddress);
		
		UMidiClockUpdateSubsystem::FClockHistoryPtr ClockHistory = UMidiClockUpdateSubsystem::GetOrCreateClockHistory(AnalyzerAddress);
		auto ClockHistoryCursor = ClockHistory->CreateReadCursor();

		// Get the clock
		const TOptional<HarmonixMetasound::FMidiClockWriteRef> ClockRef = Generator->GetInputWriteReference<HarmonixMetasound::FMidiClock>(InputName);
		UTEST_TRUE("Got clock", ClockRef.IsSet());

		// Reset the clock
		constexpr float Tempo = 240;
		constexpr float Speed = 1.0f;
		const FTimeSignature TimeSignature{ 3, 4 };
		ResetAndStartClock(*ClockRef);

		// Listen for changes
		bool CallbackSuccess = false;
		TArray<HarmonixMetasound::Analysis::FMidiClockSongPosition> ReceivedPositions;
		
		Generator->OnOutputChanged.AddLambda([ExpectedOutputName = OutputName, &CallbackSuccess, &ReceivedPositions](
			const FName AnalyzerName,
			const FName OutputName,
			const FName AnalyzerOutputName,
			TSharedPtr<Metasound::IOutputStorage> OutputData)
		{
			const bool IsExpectedCallback =
				OutputData->GetDataTypeName() == Metasound::GetMetasoundDataTypeName<HarmonixMetasound::Analysis::FMidiClockSongPosition>()
				&& AnalyzerName == HarmonixMetasound::Analysis::FMidiSongPosVertexAnalyzer::GetAnalyzerName()
				&& OutputName == ExpectedOutputName
				&& AnalyzerOutputName == HarmonixMetasound::Analysis::FMidiSongPosVertexAnalyzer::SongPosition.Name;

			if (!IsExpectedCallback)
			{
				return;
			}

			CallbackSuccess = true;
			ReceivedPositions.Add(static_cast<Metasound::TOutputStorage<HarmonixMetasound::Analysis::FMidiClockSongPosition>*>(OutputData.Get())->Get());
		});

		// Render some blocks and make sure we're advancing at the expected rate
		constexpr int32 NumBlocks = 60 * SampleRate / NumSamplesPerBlock;
		Metasound::FSampleCount SampleCount = 0;

		int32 LastTick = -1;
		TArray<float> Buffer;
		Buffer.SetNumUninitialized(NumSamplesPerBlock);

		FMidiSongPos NewSongPos;
		FMidiSongPos PreviousSongPos;

		auto LogSongPos = [](const FMidiSongPos& Pos)
			{
			#if 0
				UE_LOGF(LogMIDI, Log, "\tSeconds From Bar One: %f", Pos.SecondsFromBarOne);
				UE_LOGF(LogMIDI, Log, "\tSeconds Including Count In: %f", Pos.SecondsIncludingCountIn);
				UE_LOGF(LogMIDI, Log, "\tTime Signature: %d/%d", Pos.TimeSignature.Numerator, Pos.TimeSignature.Denominator);
				UE_LOGF(LogMIDI, Log, "\tTempo: %f", Pos.AuthoredTempo);
				UE_LOGF(LogMIDI, Log, "\tIncluding Count In: Bars = %f, Beats = %f", Pos.BarsIncludingCountIn, Pos.BeatsIncludingCountIn);
				UE_LOGF(LogMIDI, Log, "\tBeatType: %ls", *MusicalBeatTypeToString(Pos.BeatType));
				UE_LOGF(LogMIDI, Log, "\tTimestamp: %d : %f", Pos.Timestamp.Bar, Pos.Timestamp.Beat);
			#endif
			};

		for(int32 i = 0; i < NumBlocks; ++i)
		{
			// Reset
			CallbackSuccess = false;
			
			// Advance the clock
			AdvanceClock(i != 0, *ClockRef, NumSamplesPerBlock);

			// Render a block
			Generator->OnGenerateAudio(Buffer.GetData(), Buffer.Num());

			while (auto PosRef = ClockHistoryCursor.ConsumeNext())
			{
				const HarmonixMetasound::Analysis::FMidiClockSongPosition& Pos = *PosRef;

				check(Pos.SampleCount >= SampleCount);
				UTEST_TRUE("Timestamps monotonically increasing", Pos.SampleCount >= SampleCount);
				SampleCount = Pos.SampleCount;

				if (Pos.UpToTick < LastTick)
				{
					UE_LOGF(LogMIDI, VeryVerbose, "----------------- LOOPED----------------- ");
				}
				LastTick = Pos.UpToTick;

				UE_LOGF(LogMIDI, VeryVerbose, "POSITION: SampleCount = %" INT64_FMT ", Transport = %ls", Pos.SampleCount, *MusicPlayerTransportStateToString(Pos.CurrentTransportState));
				
				NewSongPos.SetByTick(LastTick, *(ClockHistory->GetLatestMapsForConsumer()->SongMaps));

				LogSongPos(NewSongPos);

				UE_LOGF(LogMIDI, VeryVerbose, "LERP POSITION:");
				LogSongPos(FMidiSongPos::Lerp(PreviousSongPos, NewSongPos, 0.5));
				PreviousSongPos = NewSongPos;
			}
			ReceivedPositions.Reset();
		}

		return true;
	}

	// Renders a pass-through graph with the song position analyzer on its clock, a block at a time.
	// Seek(Block) returns a tick to seek to before that block's advance, or INDEX_NONE for none.
	bool RenderWithSeeks(FAutomationTestBase& Test, bool bWithLoop, int32 NumBlocks, TFunctionRef<int32(int32)> Seek,
		TArray<HarmonixMetasound::Analysis::FMidiClockSongPosition>& OutEntries, TArray<int32>& OutFirstEntryOfBlock)
	{
		const FName InputName = "MidiClockIn";
		const FName OutputName = "MidiClockOut";
		constexpr Metasound::FSampleRate SampleRate = 48000;
		constexpr int32 NumSamplesPerBlock = 480;

		FGuid OutputGuid;
		const TUniquePtr<Metasound::FMetasoundGenerator> Generator = BuildPassthroughGraph<HarmonixMetasound::FMidiClock>(
			Test, InputName, OutputName, SampleRate, NumSamplesPerBlock, OutputGuid);
		if (!Test.TestTrue("Generator is valid", Generator.IsValid()))
		{
			return false;
		}

		Metasound::Frontend::FAnalyzerAddress AnalyzerAddress;
		AnalyzerAddress.DataType = Metasound::GetMetasoundDataTypeName<HarmonixMetasound::FMidiClock>();
		AnalyzerAddress.InstanceID = 1234;
		AnalyzerAddress.OutputName = OutputName;
		AnalyzerAddress.AnalyzerName = HarmonixMetasound::Analysis::FMidiSongPosVertexAnalyzer::GetAnalyzerName();
		AnalyzerAddress.AnalyzerInstanceID = FGuid::NewGuid();
		AnalyzerAddress.AnalyzerMemberName = HarmonixMetasound::Analysis::FMidiSongPosVertexAnalyzer::SongPosition.Name;
		AnalyzerAddress.NodeID = OutputGuid;
		Generator->AddOutputVertexAnalyzer(AnalyzerAddress);

		UMidiClockUpdateSubsystem::FClockHistoryPtr ClockHistory = UMidiClockUpdateSubsystem::GetOrCreateClockHistory(AnalyzerAddress);
		auto Cursor = ClockHistory->CreateReadCursor();

		const TOptional<HarmonixMetasound::FMidiClockWriteRef> ClockRef =
			Generator->GetInputWriteReference<HarmonixMetasound::FMidiClock>(InputName);
		if (!Test.TestTrue("Got clock", ClockRef.IsSet()))
		{
			return false;
		}
		ResetAndStartClock(*ClockRef, bWithLoop);

		TArray<float> Buffer;
		Buffer.SetNumUninitialized(NumSamplesPerBlock);
		for (int32 Block = 0; Block < NumBlocks; ++Block)
		{
			if (Block != 0)
			{
				(*ClockRef)->PrepareBlock();
			}
			const int32 SeekTick = Seek(Block);
			if (SeekTick != INDEX_NONE)
			{
				(*ClockRef)->SeekTo(0, SeekTick, SeekTick);
			}
			(*ClockRef)->Advance(0, NumSamplesPerBlock);
			Generator->OnGenerateAudio(Buffer.GetData(), Buffer.Num());

			OutFirstEntryOfBlock.Add(OutEntries.Num());
			while (auto PosRef = Cursor.ConsumeNext())
			{
				OutEntries.Add(*PosRef);
			}
		}
		return Test.TestTrue("Analyzer wrote entries", OutEntries.Num() > 0);
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiSongPosVertexAnalyzerTestSeekCount,
		"Harmonix.Metasound.Analysis.MidiSongPosVertexAnalyzer.SeekCount",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMidiSongPosVertexAnalyzerTestSeekCount::RunTest(const FString&)
	{
		using HarmonixMetasound::Analysis::FMidiClockSongPosition;

		// A long jump forward, then back, half a second apart.
		constexpr int32 FirstSeekBlock = 50;
		constexpr int32 FirstSeekTick = 20000;
		constexpr int32 SecondSeekBlock = 100;
		constexpr int32 SecondSeekTick = 1000;
		TArray<FMidiClockSongPosition> Entries;
		TArray<int32> FirstEntryOfBlock;
		const bool bRendered = RenderWithSeeks(*this, false, 150,
			[](int32 Block)
			{
				return Block == FirstSeekBlock ? FirstSeekTick : Block == SecondSeekBlock ? SecondSeekTick : INDEX_NONE;
			},
			Entries, FirstEntryOfBlock);
		UTEST_TRUE("Rendered", bRendered);

		const uint32 Base = Entries[0].JumpCounts.Seek;
		int32 FirstAfterSeek = INDEX_NONE;
		int32 SecondAfterSeek = INDEX_NONE;
		for (int32 Index = 0; Index < Entries.Num(); ++Index)
		{
			const uint32 SeekCount = Entries[Index].JumpCounts.Seek;
			UTEST_TRUE("Seek count never steps back or skips", Index == 0 || SeekCount - Entries[Index - 1].JumpCounts.Seek <= 1);
			UTEST_TRUE("Seeks leave the loop count alone", Entries[Index].JumpCounts.Loop == Entries[0].JumpCounts.Loop);
			if (SeekCount == Base + 1 && FirstAfterSeek == INDEX_NONE)
			{
				FirstAfterSeek = Index;
			}
			if (SeekCount == Base + 2 && SecondAfterSeek == INDEX_NONE)
			{
				SecondAfterSeek = Index;
			}
		}
		UTEST_TRUE("Ends two seeks on", Entries.Last().JumpCounts.Seek == Base + 2);

		// Each seek's first entry is in its own block, is the discontinuous anchor, and sits at the destination.
		UTEST_TRUE("First seek counted", FirstAfterSeek != INDEX_NONE);
		UTEST_TRUE("Not before the first seek", FirstAfterSeek >= FirstEntryOfBlock[FirstSeekBlock]);
		UTEST_TRUE("Not after the first seek's block", FirstAfterSeek < FirstEntryOfBlock[FirstSeekBlock + 1]);
		UTEST_TRUE("First seek lands an anchor", Entries[FirstAfterSeek].IsAnchor());
		UTEST_TRUE("First seek's anchor is discontinuous", Entries[FirstAfterSeek].bDiscontinuous);
		UTEST_TRUE("First seek's anchor is at the destination", Entries[FirstAfterSeek].UpToTick >= FirstSeekTick);

		UTEST_TRUE("Second seek counted", SecondAfterSeek != INDEX_NONE);
		UTEST_TRUE("Not before the second seek", SecondAfterSeek >= FirstEntryOfBlock[SecondSeekBlock]);
		UTEST_TRUE("Not after the second seek's block", SecondAfterSeek < FirstEntryOfBlock[SecondSeekBlock + 1]);
		UTEST_TRUE("Second seek lands an anchor", Entries[SecondAfterSeek].IsAnchor());
		UTEST_TRUE("Second seek's anchor is discontinuous", Entries[SecondAfterSeek].bDiscontinuous);
		UTEST_TRUE("Second seek's anchor is at the destination",
			Entries[SecondAfterSeek].UpToTick >= SecondSeekTick && Entries[SecondAfterSeek].UpToTick < FirstSeekTick);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(
		FMidiSongPosVertexAnalyzerTestLoopIsNotASeek,
		"Harmonix.Metasound.Analysis.MidiSongPosVertexAnalyzer.LoopIsCountedNotASeek",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	bool FMidiSongPosVertexAnalyzerTestLoopIsNotASeek::RunTest(const FString&)
	{
		// Long enough to go round the six bar loop more than once.
		TArray<HarmonixMetasound::Analysis::FMidiClockSongPosition> Entries;
		TArray<int32> FirstEntryOfBlock;
		const bool bRendered = RenderWithSeeks(*this, true, 1500, [](int32) { return INDEX_NONE; }, Entries, FirstEntryOfBlock);
		UTEST_TRUE("Rendered", bRendered);

		int32 Wraps = 0;
		int32 Loops = 0;
		for (int32 Index = 1; Index < Entries.Num(); ++Index)
		{
			const HarmonixMetasound::Analysis::FMidiClockSongPosition& Entry = Entries[Index];
			Wraps += Entry.UpToTick < Entries[Index - 1].UpToTick ? 1 : 0;
			UTEST_TRUE("A loop leaves the seek count alone", Entry.JumpCounts.Seek == Entries[0].JumpCounts.Seek);
			if (Entry.JumpCounts.Loop != Entries[Index - 1].JumpCounts.Loop)
			{
				UTEST_TRUE("Loop count steps by one", Entry.JumpCounts.Loop - Entries[Index - 1].JumpCounts.Loop == 1);
				UTEST_TRUE("The first entry after a loop is its discontinuous anchor", Entry.IsAnchor() && Entry.bDiscontinuous);
				++Loops;
			}
		}
		UTEST_TRUE("The clock looped", Wraps > 0);
		UTEST_EQUAL("Every loop counted once", Loops, Wraps);
		return true;
	}
}

#endif
