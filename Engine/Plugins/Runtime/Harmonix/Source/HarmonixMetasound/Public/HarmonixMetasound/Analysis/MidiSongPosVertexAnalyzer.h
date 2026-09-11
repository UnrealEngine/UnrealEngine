// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Analysis/MetasoundFrontendAnalyzerFactory.h"
#include "Analysis/MetasoundFrontendVertexAnalyzer.h"
#include "MetasoundSampleCounter.h"

#include "SpmcAnalysisResultQueue.h"
#include "MidiClockSongPos.h"
#include "HarmonixMidi/MidiSongPos.h"
#include "HarmonixMetasound/DataTypes/MusicTransport.h"
#include "HarmonixMetasound/Subsystems/MidiClockUpdateSubsystem.h"

#include <memory>

#define UE_API HARMONIXMETASOUND_API

namespace HarmonixMetasound
{
	struct FMidiClockEvent;

	namespace MidiClockMessageTypes
	{
		struct FAdvance;
		struct FTempoChange;
		struct FTimeSignatureChange;
		struct FSpeedChange;
		struct FTransportChange;
		struct FLoop;
		struct FSeek;
	}
}

namespace HarmonixMetasound::Analysis
{
	class FMidiSongPosVertexAnalyzer final : public Metasound::Frontend::FVertexAnalyzerBase
	{
	public:
		static UE_API const Metasound::Frontend::FAnalyzerOutput SongPosition;

 		class FFactory final : public Metasound::Frontend::TVertexAnalyzerFactory<FMidiSongPosVertexAnalyzer>
		{
		public:
			UE_API virtual const TArray<Metasound::Frontend::FAnalyzerOutput>& GetAnalyzerOutputs() const override;
		};

		static UE_API const FName& GetAnalyzerName();
		static UE_API const FName& GetDataType();

		UE_API explicit FMidiSongPosVertexAnalyzer(const Metasound::Frontend::FCreateAnalyzerParams& InParams);
		UE_API virtual ~FMidiSongPosVertexAnalyzer();

		UE_API virtual void Execute() override;

	private:
		TWeakPtr<const FMidiClock, ESPMode::NotThreadSafe> LastClock;
		FMidiClockSongPositionWriteRef LastMidiClockSongPos;
		TSharedPtr<FMidiClockSongPositionHistory> History;
		bool LastPosWasSeekOrLoop {false};
		float SampleRate {0.0f};
		int32 BlockSize {0};
		Metasound::FSampleCount SampleCount {0};
		int32 LastTickProcessed {-1};
		int32 LastTempoMapTickProcessed {-1};
		int32 LastAdvanceUpToTick {-1};
		float CurrentFramesPerTick {0.0f};
		const ISongMapEvaluator* CurrentSongMapEvaluator {nullptr};

		// Each returns true when it has staged a position that the caller should write into the history. One per variant.
		bool ProcessAdvance(const MidiClockMessageTypes::FAdvance& Msg, const HarmonixMetasound::FMidiClockEvent& Event, int32& InOutBlockFrameAdvance);
		bool ProcessTempoChange(const MidiClockMessageTypes::FTempoChange& Msg, const HarmonixMetasound::FMidiClockEvent& Event, int32 BlockFrameAdvance);
		bool ProcessTimeSignatureChange(const MidiClockMessageTypes::FTimeSignatureChange& Msg, const HarmonixMetasound::FMidiClockEvent& Event, int32 BlockFrameAdvance);
		bool ProcessSpeedChange(const MidiClockMessageTypes::FSpeedChange& Msg, const HarmonixMetasound::FMidiClockEvent& Event, int32 BlockFrameAdvance);
		bool ProcessTransportChange(const MidiClockMessageTypes::FTransportChange& Msg, const HarmonixMetasound::FMidiClockEvent& Event, int32 BlockFrameAdvance);
		bool ProcessLoop(const MidiClockMessageTypes::FLoop& Msg, const HarmonixMetasound::FMidiClockEvent& Event, int32 BlockFrameAdvance);
		bool ProcessSeek(const MidiClockMessageTypes::FSeek& Msg, const HarmonixMetasound::FMidiClockEvent& Event, int32 BlockFrameAdvance);
	};
}

#undef UE_API
