// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "PlayCheckSceneShared.h"

class FArchive;

/**
 * The binary scene recording (.pcsrec): what the recorder writes on the game thread, and how it is read back.
 *
 * File: uint32 magic ("PCSR" in the file), uint32 format version, the recording's FPlayCheckSceneRecordingInfo as a
 * JSON FString, then records. A record is uint8 type, uint32 payload length, payload; readers skip types they do not
 * know. Everything is serialized through FArchive, so values are little-endian on every platform the module runs on.
 *   ActorAdded   uint64 frame, uint32 id, FString name, FString class, uint8 kind (EPlayCheckSceneKind), FString object
 *                name (absent in older files, which read it as empty).
 *   ActorRemoved uint64 frame, uint32 id.
 *   Frame        uint64 frame, double world seconds, double server world seconds, FVector3f subject location,
 *                float subject yaw, uint8 flags (1 keyframe, 2 has subject), uint32 count, then count FSampleRecords.
 *                A keyframe holds every tracked actor; other frames hold only the actors that moved, and the rest
 *                keep their last sample.
 *   Properties   uint64 frame, uint32 count, then count of: uint32 id, uint16 index into the header's
 *                Options.Properties, uint8 set, and the value as an FString when set. Written just before its frame's
 *                Frame record, which the frame index points at it instead; a keyframe's holds every value an actor
 *                has, other frames' only the values that changed.
 *   LogLine      uint64 frame logged in, double world seconds, double server world seconds (of that frame when it was
 *                recorded, else of the first recorded frame after it), uint8 verbosity (ELogVerbosity), uint8 flags
 *                (1 game thread, 2 message truncated), int32 PIE instance (INDEX_NONE when none), FString category,
 *                FString message, uint8 kind (EPlayCheckSceneLogKind), FString site, FString exception type, FString
 *                call stack (the last three empty unless a Blueprint exception), int64 lines dropped (0 unless
 *                LinesDropped). Written at the sample after the line was logged, before that sample's Properties and
 *                Frame records.
 *   EffectStarted uint64 frame, double world seconds, double server world seconds, uint32 id, FString asset name,
 *                FString asset path, uint8 has owner, FString owner label, FVector3f location. Written at the first
 *                sample the effect is playing on, before that sample's Properties and Frame records.
 *   EffectEnded  uint64 frame, uint32 id. Written at the first sample the effect has stopped (or gone) on.
 */
namespace UE::PlayCheckScene::Private
{
	// 'P' 'C' 'S' 'R' as a little-endian uint32, so the file starts with the readable bytes PCSR.
	inline constexpr uint32 RecordingMagic = 'P' | ('C' << 8) | ('S' << 16) | ('R' << 24);
	inline constexpr uint32 RecordingFormatVersion = 2;
	inline constexpr int32 MaxFramesCeiling = 1000;
	inline constexpr int32 MaxLogLinesCeiling = 5000;
	inline constexpr int32 MaxEffectsCeiling = 5000;

	enum class ERecordType : uint8
	{
		ActorAdded = 1,
		ActorRemoved = 2,
		Frame = 3,
		Properties = 4,
		LogLine = 5,
		EffectStarted = 6,
		EffectEnded = 7,
	};

	/** One property value of one actor, as a Properties record holds it. An unset value means the actor lost it. */
	struct FPropertyRecord
	{
		uint32 Id = 0;
		uint16 Index = 0;
		TOptional<FString> Value;
	};

	/** Each recorded actor's current property values, indexed like the header's Options.Properties. */
	using FPropertyState = TMap<uint32, TArray<TOptional<FString>>>;

	/** One actor at one frame: 40 bytes, written in bulk. */
	struct FSampleRecord
	{
		uint32 Id = 0;
		FVector3f Location = FVector3f::ZeroVector;
		FVector3f Rotation = FVector3f::ZeroVector;  // pitch, yaw, roll
		FVector3f Velocity = FVector3f::ZeroVector;
	};
	static_assert(sizeof(FSampleRecord) == 40, "FSampleRecord is serialized in bulk");

	struct FFrameHeader
	{
		uint64 Frame = 0;
		double WorldSeconds = 0.0;
		double ServerWorldSeconds = 0.0;
		FVector3f SubjectLocation = FVector3f::ZeroVector;
		float SubjectYaw = 0.0f;
		bool bKeyframe = false;
		bool bHasSubject = false;
	};

	/** Where a frame's records start (its Properties record, else its Frame record), so a read can begin at the keyframe before the frames it wants. */
	struct FFrameIndexEntry
	{
		uint64 Frame = 0;
		int32 Chunk = 0;
		int32 Offset = 0;
		bool bKeyframe = false;
	};

	void WriteActorAdded(TArray<uint8>& Bytes, uint64 Frame, uint32 Id, const FString& Name, const FString& Class, EPlayCheckSceneKind Kind, const FString& ObjectName);
	void WriteActorRemoved(TArray<uint8>& Bytes, uint64 Frame, uint32 Id);

	/** Appends a frame record and returns the offset it starts at. */
	int32 WriteFrame(TArray<uint8>& Bytes, const FFrameHeader& Header, TConstArrayView<FSampleRecord> Samples);

	void WriteProperties(TArray<uint8>& Bytes, uint64 Frame, TConstArrayView<FPropertyRecord> Values);

	/** A LogLine record's fields, pointing at strings the caller owns, so writing one copies nothing. */
	struct FLogLineRecord
	{
		uint64 Frame = 0;
		double WorldSeconds = 0.0;
		double ServerWorldSeconds = 0.0;
		ELogVerbosity::Type Verbosity = ELogVerbosity::Log;
		EPlayCheckSceneLogKind Kind = EPlayCheckSceneLogKind::Line;
		bool bGameThread = true;
		bool bTruncated = false;
		int32 PIEInstance = INDEX_NONE;
		const FString* Category = nullptr;
		const FString* Message = nullptr;
		const FString* Site = nullptr;
		const FString* ExceptionType = nullptr;
		const FString* CallStack = nullptr;
		int64 LinesDropped = 0;
	};

	/** Appends a LogLine record and returns the offset it starts at. Null strings are written empty. */
	int32 WriteLogLine(TArray<uint8>& Bytes, const FLogLineRecord& Line);

	struct FEffectStartedRecord
	{
		uint64 Frame = 0;
		double WorldSeconds = 0.0;
		double ServerWorldSeconds = 0.0;
		uint32 Id = 0;
		FString AssetName;
		FString Asset;
		TOptional<FString> Owner;
		FVector Location = FVector::ZeroVector;
	};

	void WriteEffectStarted(TArray<uint8>& Bytes, const FEffectStartedRecord& Effect);
	void WriteEffectEnded(TArray<uint8>& Bytes, uint64 Frame, uint32 Id);

	/**
	 * The effects that started within a frame range and whose asset name matches AssetPattern (a case-insensitive
	 * substring or /regex/, empty for any), counted per asset, the first MaxEffects listed. Shared by live recordings and files.
	 */
	TValueOrError<FPlayCheckSceneRecordedEffects, FString> SelectEffects(const FPlayCheckSceneRecordingInfo& Info, TConstArrayView<FPlayCheckSceneRecordedEffect> Effects,
		TOptional<int64> FromFrame, TOptional<int64> ToFrame, const FString& AssetPattern, int32 MaxEffects);

	/** Reads the LogLine record starting at Offset in Bytes. */
	TValueOrError<FPlayCheckSceneLogEntry, FString> ReadLogLine(TConstArrayView<uint8> Bytes, int32 Offset);

	/** ELogVerbosity to the recorded verbosity, Fatal counted as Error; and back, for the most verbose level wanted. */
	EPlayCheckSceneLogVerbosity ToSceneVerbosity(ELogVerbosity::Type Verbosity);
	ELogVerbosity::Type ToLogVerbosity(EPlayCheckSceneLogVerbosity Verbosity);

	/**
	 * Picks the lines within a frame range, at Verbosity or more severe, whose category and message match the patterns
	 * (each a case-insensitive substring or /regex/, empty for any), and keeps the latest MaxLines as they are offered,
	 * so a reader never holds more than twice that. Shared by live recordings, files and merged timelines.
	 */
	class FLogLineFilter
	{
	public:
		static TValueOrError<FLogLineFilter, FString> Make(TOptional<int64> FromFrame, TOptional<int64> ToFrame, const FString& CategoryPattern,
			const FString& TextPattern, EPlayCheckSceneLogVerbosity Verbosity, int32 MaxLines);

		bool Matches(const FPlayCheckSceneLogEntry& Line) const;

		/** Offers a line, oldest first, keeping it when it matches. */
		void Offer(FPlayCheckSceneLogEntry&& Line);

		/** The latest MaxLines kept, oldest first, and the counts. */
		FPlayCheckSceneLogsStats Finish(TArray<FPlayCheckSceneLogEntry>& OutLines);

		int32 GetMaxLines() const { return MaxLines; }

	private:
		FLogLineFilter(TOptional<int64> InFromFrame, TOptional<int64> InToFrame, const FString& CategoryPattern, const FString& TextPattern,
			EPlayCheckSceneLogVerbosity InVerbosity, int32 InMaxLines);

		TOptional<int64> FromFrame;
		TOptional<int64> ToFrame;
		FNamePattern Category;
		FNamePattern Text;
		EPlayCheckSceneLogVerbosity Verbosity = EPlayCheckSceneLogVerbosity::Log;
		int32 MaxLines = 1;
		int32 Offered = 0;
		int32 Matched = 0;
		TArray<FPlayCheckSceneLogEntry> Kept;
	};

	void WriteFileHeader(FArchive& Ar, const FPlayCheckSceneRecordingInfo& Info);
	TValueOrError<FPlayCheckSceneRecordingInfo, FString> ReadFileHeader(FArchive& Ar);

	/**
	 * Replays records in order, keeping the full state of every live actor. Feed it records in the order they were
	 * written, starting at the start of the recording or at a keyframe; each Frame record calls OnFrame with the
	 * state after it.
	 */
	class FRecordingReader
	{
	public:
		TFunction<void(const FFrameHeader&, const TMap<uint32, FSampleRecord>&)> OnFrame;
		TFunction<void(const FPlayCheckSceneRecordedActor&, bool bAdded)> OnActorEvent;
		TFunction<void(const FPlayCheckSceneLogEntry&)> OnLogLine;
		/** An effect starting (bStarted) or ending, at Frame; an ended one has its EndFrame set. */
		TFunction<void(const FPlayCheckSceneRecordedEffect&, bool bStarted, uint64 Frame)> OnEffect;
		/** Drops each effect once OnEffect has had its end, for a reader that runs as long as the recording. */
		bool bForgetEndedEffects = false;

		/** Starts from a known actor table, for a read that begins at a keyframe. */
		void SeedActors(const TMap<uint32, FPlayCheckSceneRecordedActor>& InActors) { Actors = InActors; }

		/** Reads whole records from Bytes, from StartOffset, until the end or until Stop() is called from OnFrame. */
		TValueOrError<void, FString> Feed(TConstArrayView<uint8> Bytes, int64 StartOffset = 0);

		void Stop() { bStopped = true; }
		bool IsStopped() const { return bStopped; }
		const TMap<uint32, FPlayCheckSceneRecordedActor>& GetActors() const { return Actors; }
		const FPropertyState& GetProperties() const { return Properties; }
		const TMap<uint32, FPlayCheckSceneRecordedEffect>& GetEffects() const { return Effects; }

	private:
		TMap<uint32, FPlayCheckSceneRecordedEffect> Effects;
		TMap<uint32, FPlayCheckSceneRecordedActor> Actors;
		TMap<uint32, FSampleRecord> State;
		FPropertyState Properties;
		bool bStopped = false;
	};

	/**
	 * Scans records without decoding samples, adding to the frame index and the actor table. A frame's index entry
	 * points at its Properties record when it has one, so a read from it starts with the frame's property values.
	 */
	TValueOrError<void, FString> IndexRecords(TConstArrayView<uint8> Bytes, int32 Chunk, TArray<FFrameIndexEntry>& OutIndex, TMap<uint32, FPlayCheckSceneRecordedActor>& OutActors);

	/**
	 * One recorded frame as agents read it, keeping only actors whose name matches Pattern. PropertyNames are the
	 * recording's Options.Properties, which Properties indexes.
	 */
	FPlayCheckSceneFrame MakeFrame(const FFrameHeader& Header, const TMap<uint32, FSampleRecord>& State,
		const TMap<uint32, FPlayCheckSceneRecordedActor>& Actors, const FNamePattern& Pattern,
		const FPropertyState& Properties = {}, TConstArrayView<FString> PropertyNames = {});

	/**
	 * A frame as one JSON line: the same text FJsonObjectConverter writes for FPlayCheckSceneFrame, written by hand
	 * because the converter's object tree made background JSON Lines about four times slower.
	 */
	FString FrameToJsonLine(const FPlayCheckSceneFrame& Frame);

	/**
	 * Selects frames by engine frame range and Every, keeps the latest MaxFrames, and decodes only from the keyframe
	 * before the first of them. Shared by live recordings and files.
	 */
	TValueOrError<FPlayCheckSceneFrames, FString> ReadFrames(const FPlayCheckSceneRecordingInfo& Info, TConstArrayView<TConstArrayView<uint8>> Chunks,
		const TArray<FFrameIndexEntry>& Index, const TMap<uint32, FPlayCheckSceneRecordedActor>& Actors, TOptional<int64> FromFrame,
		TOptional<int64> ToFrame, int32 Every, const FString& NamePattern, int32 MaxFrames);
}
