// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckSceneRecording.h"
#include "JsonObjectConverter.h"
#include "PlayCheckSceneEffects.h"
#include "PlayCheckSceneSnapshot.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

namespace UE::PlayCheckScene::Private
{
namespace
{
	// Appends one record to Bytes: the type, a length patched in once the payload is written, then the payload.
	template <typename PayloadFunction>
	int32 AppendRecord(TArray<uint8>& Bytes, const ERecordType Type, PayloadFunction&& WritePayload)
	{
		FMemoryWriter Ar(Bytes, /*bIsPersistent=*/true, /*bSetOffset=*/true);
		const int32 RecordStart = static_cast<int32>(Ar.Tell());
		uint8 TypeByte = static_cast<uint8>(Type);
		uint32 Length = 0;
		Ar << TypeByte;
		const int64 LengthAt = Ar.Tell();
		Ar << Length;
		WritePayload(Ar);
		const int64 End = Ar.Tell();
		Length = static_cast<uint32>(End - LengthAt - sizeof(uint32));
		Ar.Seek(LengthAt);
		Ar << Length;
		Ar.Seek(End);
		return RecordStart;
	}

	struct FRecordView
	{
		ERecordType Type = ERecordType::Frame;
		int64 Start = 0;
		int64 PayloadEnd = 0;
	};

	// Reads the next record's type and length, leaving Ar at the payload. False at the end; an error when truncated.
	TValueOrError<bool, FString> NextRecord(FArchive& Ar, FRecordView& OutRecord)
	{
		if (Ar.Tell() >= Ar.TotalSize())
		{
			return MakeValue(false);
		}
		OutRecord.Start = Ar.Tell();
		uint8 Type = 0;
		uint32 Length = 0;
		Ar << Type << Length;
		if (Ar.IsError() || Ar.Tell() + Length > Ar.TotalSize())
		{
			return MakeError(FString::Printf(TEXT("Truncated record at byte %lld."), OutRecord.Start));
		}
		OutRecord.Type = static_cast<ERecordType>(Type);
		OutRecord.PayloadEnd = Ar.Tell() + Length;
		// No string in the payload can be longer than the payload: a corrupt length then fails the read instead of
		// allocating what it claims first.
		Ar.ArMaxSerializeSize = FMath::Max<int64>(Length, 1);
		return MakeValue(true);
	}

	void ReadFrameHeader(FArchive& Ar, FFrameHeader& OutHeader, uint32& OutCount)
	{
		uint8 Flags = 0;
		Ar << OutHeader.Frame << OutHeader.WorldSeconds << OutHeader.ServerWorldSeconds << OutHeader.SubjectLocation << OutHeader.SubjectYaw << Flags << OutCount;
		OutHeader.bKeyframe = (Flags & 1) != 0;
		OutHeader.bHasSubject = (Flags & 2) != 0;
	}

	bool ReadActorAdded(FArchive& Ar, const int64 PayloadEnd, uint32& OutId, FPlayCheckSceneRecordedActor& OutActor)
	{
		uint64 Frame = 0;
		uint8 Kind = 0;
		Ar << Frame << OutId << OutActor.Name << OutActor.Class << Kind;
		if (Ar.Tell() < PayloadEnd)
		{
			Ar << OutActor.ObjectName;
		}
		OutActor.Id = static_cast<int32>(OutId);
		OutActor.AddedFrame = static_cast<int64>(Frame);
		OutActor.Kind = static_cast<EPlayCheckSceneKind>(Kind);
		return !Ar.IsError();
	}

	int64 Milliseconds(const double Seconds)
	{
		return FMath::RoundToInt64(Seconds * 1000.0);
	}

	bool ReadEffectStarted(FArchive& Ar, FPlayCheckSceneRecordedEffect& OutEffect)
	{
		uint64 Frame = 0;
		double WorldSeconds = 0.0;
		double ServerWorldSeconds = 0.0;
		uint32 Id = 0;
		uint8 bHasOwner = 0;
		FString Owner;
		FVector3f Location = FVector3f::ZeroVector;
		Ar << Frame << WorldSeconds << ServerWorldSeconds << Id << OutEffect.AssetName << OutEffect.Asset << bHasOwner << Owner << Location;
		OutEffect.Id = static_cast<int32>(Id);
		OutEffect.StartFrame = static_cast<int64>(Frame);
		OutEffect.StartWorldTimeMs = Milliseconds(WorldSeconds);
		OutEffect.StartServerWorldTimeMs = Milliseconds(ServerWorldSeconds);
		if (bHasOwner != 0)
		{
			OutEffect.Owner = MoveTemp(Owner);
		}
		OutEffect.Location = FVector(FMath::RoundToDouble(Location.X) + 0.0, FMath::RoundToDouble(Location.Y) + 0.0, FMath::RoundToDouble(Location.Z) + 0.0);
		return !Ar.IsError();
	}
}

void WriteEffectStarted(TArray<uint8>& Bytes, const FEffectStartedRecord& Effect)
{
	AppendRecord(Bytes, ERecordType::EffectStarted, [&](FArchive& Ar)
	{
		uint64 Frame = Effect.Frame;
		double WorldSeconds = Effect.WorldSeconds;
		double ServerWorldSeconds = Effect.ServerWorldSeconds;
		uint32 Id = Effect.Id;
		FString AssetName = Effect.AssetName;
		FString Asset = Effect.Asset;
		uint8 bHasOwner = Effect.Owner.IsSet() ? 1 : 0;
		FString Owner = Effect.Owner.Get(FString());
		FVector3f Location(Effect.Location);
		Ar << Frame << WorldSeconds << ServerWorldSeconds << Id << AssetName << Asset << bHasOwner << Owner << Location;
	});
}

void WriteEffectEnded(TArray<uint8>& Bytes, uint64 Frame, uint32 Id)
{
	AppendRecord(Bytes, ERecordType::EffectEnded, [&](FArchive& Ar) { Ar << Frame << Id; });
}

TValueOrError<FPlayCheckSceneRecordedEffects, FString> SelectEffects(const FPlayCheckSceneRecordingInfo& Info, TConstArrayView<FPlayCheckSceneRecordedEffect> Effects,
	const TOptional<int64> FromFrame, const TOptional<int64> ToFrame, const FString& AssetPattern, const int32 MaxEffects)
{
	if (!Info.Options.bRecordEffects)
	{
		return MakeError(FString(TEXT("This recording was made with RecordEffects off, so it has no effects; record again with it on.")));
	}
	if (MaxEffects < 1 || MaxEffects > MaxEffectsCeiling)
	{
		return MakeError(FString::Printf(TEXT("MaxEffects must be in 1..%d, got %d."), MaxEffectsCeiling, MaxEffects));
	}
	if (FromFrame.IsSet() && ToFrame.IsSet() && FromFrame.GetValue() > ToFrame.GetValue())
	{
		return MakeError(FString::Printf(TEXT("FromFrame (%lld) is after ToFrame (%lld)."), FromFrame.GetValue(), ToFrame.GetValue()));
	}
	const FNamePattern Pattern(AssetPattern);
	FPlayCheckSceneRecordedEffects Result;
	Result.Recording = Info;
	Result.Stats.EffectsInRecording = Effects.Num();
	TMap<FString, int32> CountsByPath;
	for (const FPlayCheckSceneRecordedEffect& Effect : Effects)
	{
		if ((FromFrame.IsSet() && Effect.StartFrame < FromFrame.GetValue()) || (ToFrame.IsSet() && Effect.StartFrame > ToFrame.GetValue())
			|| (!Pattern.IsEmpty() && !Pattern.Matches(Effect.AssetName)))
		{
			continue;
		}
		++Result.Stats.Matched;
		++CountsByPath.FindOrAdd(Effect.Asset);
		if (Result.Effects.Num() < MaxEffects)
		{
			Result.Effects.Add(Effect);
		}
	}
	TSet<FString> Paths;
	CountsByPath.GetKeys(Paths);
	Result.CountsByAsset = CountsByAsset(CountsByPath, Paths);
	Result.Stats.Returned = Result.Effects.Num();
	Result.Stats.bTruncated = Result.Stats.Matched > Result.Stats.Returned;
	return MakeValue(MoveTemp(Result));
}

void WriteActorAdded(TArray<uint8>& Bytes, uint64 Frame, uint32 Id, const FString& Name, const FString& Class, const EPlayCheckSceneKind Kind, const FString& ObjectName)
{
	AppendRecord(Bytes, ERecordType::ActorAdded, [&](FArchive& Ar)
	{
		FString NameCopy = Name;
		FString ClassCopy = Class;
		FString ObjectNameCopy = ObjectName;
		uint8 KindByte = static_cast<uint8>(Kind);
		Ar << Frame << Id << NameCopy << ClassCopy << KindByte << ObjectNameCopy;
	});
}

void WriteActorRemoved(TArray<uint8>& Bytes, uint64 Frame, uint32 Id)
{
	AppendRecord(Bytes, ERecordType::ActorRemoved, [&](FArchive& Ar) { Ar << Frame << Id; });
}

int32 WriteFrame(TArray<uint8>& Bytes, const FFrameHeader& Header, const TConstArrayView<FSampleRecord> Samples)
{
	return AppendRecord(Bytes, ERecordType::Frame, [&](FArchive& Ar)
	{
		FFrameHeader Copy = Header;
		uint8 Flags = static_cast<uint8>((Header.bKeyframe ? 1 : 0) | (Header.bHasSubject ? 2 : 0));
		uint32 Count = static_cast<uint32>(Samples.Num());
		Ar << Copy.Frame << Copy.WorldSeconds << Copy.ServerWorldSeconds << Copy.SubjectLocation << Copy.SubjectYaw << Flags << Count;
		// In bulk: one copy for the whole frame, whatever the actor count.
		Ar.Serialize(const_cast<FSampleRecord*>(Samples.GetData()), Samples.Num() * sizeof(FSampleRecord));
	});
}

void WriteProperties(TArray<uint8>& Bytes, uint64 Frame, const TConstArrayView<FPropertyRecord> Values)
{
	AppendRecord(Bytes, ERecordType::Properties, [&](FArchive& Ar)
	{
		uint32 Count = static_cast<uint32>(Values.Num());
		Ar << Frame << Count;
		for (const FPropertyRecord& Value : Values)
		{
			uint32 Id = Value.Id;
			uint16 Index = Value.Index;
			uint8 bSet = Value.Value.IsSet() ? 1 : 0;
			Ar << Id << Index << bSet;
			if (Value.Value.IsSet())
			{
				FString Text = Value.Value.GetValue();
				Ar << Text;
			}
		}
	});
}

EPlayCheckSceneLogVerbosity ToSceneVerbosity(const ELogVerbosity::Type Verbosity)
{
	switch (Verbosity & ELogVerbosity::VerbosityMask)
	{
	case ELogVerbosity::Fatal:
	case ELogVerbosity::Error: return EPlayCheckSceneLogVerbosity::Error;
	case ELogVerbosity::Warning: return EPlayCheckSceneLogVerbosity::Warning;
	case ELogVerbosity::Display: return EPlayCheckSceneLogVerbosity::Display;
	case ELogVerbosity::Log: return EPlayCheckSceneLogVerbosity::Log;
	default: return EPlayCheckSceneLogVerbosity::Verbose;
	}
}

ELogVerbosity::Type ToLogVerbosity(const EPlayCheckSceneLogVerbosity Verbosity)
{
	switch (Verbosity)
	{
	case EPlayCheckSceneLogVerbosity::Error: return ELogVerbosity::Error;
	case EPlayCheckSceneLogVerbosity::Warning: return ELogVerbosity::Warning;
	case EPlayCheckSceneLogVerbosity::Display: return ELogVerbosity::Display;
	case EPlayCheckSceneLogVerbosity::Log: return ELogVerbosity::Log;
	default: return ELogVerbosity::Verbose;
	}
}

int32 WriteLogLine(TArray<uint8>& Bytes, const FLogLineRecord& Line)
{
	return AppendRecord(Bytes, ERecordType::LogLine, [&](FArchive& Ar)
	{
		// Saving through FArchive takes non-const references but leaves the strings unchanged.
		static FString Empty;
		const auto Text = [](const FString* const String) -> FString& { return const_cast<FString&>(String != nullptr ? *String : Empty); };
		uint64 Frame = Line.Frame;
		double WorldSeconds = Line.WorldSeconds;
		double ServerWorldSeconds = Line.ServerWorldSeconds;
		uint8 Verbosity = static_cast<uint8>(Line.Verbosity);
		uint8 Flags = (Line.bGameThread ? 1 : 0) | (Line.bTruncated ? 2 : 0);
		int32 PIEInstance = Line.PIEInstance;
		uint8 Kind = static_cast<uint8>(Line.Kind);
		int64 LinesDropped = Line.LinesDropped;
		Ar << Frame << WorldSeconds << ServerWorldSeconds << Verbosity << Flags << PIEInstance << Text(Line.Category) << Text(Line.Message)
			<< Kind << Text(Line.Site) << Text(Line.ExceptionType) << Text(Line.CallStack) << LinesDropped;
	});
}

namespace
{
	// A LogLine record's payload, from Ar at its start.
	bool ReadLogLinePayload(FArchive& Ar, FPlayCheckSceneLogEntry& OutLine)
	{
		uint64 Frame = 0;
		double WorldSeconds = 0.0;
		double ServerWorldSeconds = 0.0;
		uint8 Verbosity = 0;
		uint8 Flags = 0;
		int32 PIEInstance = INDEX_NONE;
		uint8 Kind = 0;
		FString Site;
		FString ExceptionType;
		FString CallStack;
		int64 LinesDropped = 0;
		Ar << Frame << WorldSeconds << ServerWorldSeconds << Verbosity << Flags << PIEInstance << OutLine.Category << OutLine.Message
			<< Kind << Site << ExceptionType << CallStack << LinesDropped;
		if (Ar.IsError())
		{
			return false;
		}
		OutLine.Frame = static_cast<int64>(Frame);
		OutLine.WorldTimeMs = Milliseconds(WorldSeconds);
		OutLine.ServerWorldTimeMs = Milliseconds(ServerWorldSeconds);
		OutLine.Verbosity = ToSceneVerbosity(static_cast<ELogVerbosity::Type>(Verbosity));
		OutLine.bGameThread = (Flags & 1) != 0;
		OutLine.bTruncated = (Flags & 2) != 0;
		OutLine.Kind = static_cast<EPlayCheckSceneLogKind>(Kind);
		if (PIEInstance != INDEX_NONE)
		{
			OutLine.PIEInstance = PIEInstance;
		}
		if (OutLine.Kind == EPlayCheckSceneLogKind::BlueprintException)
		{
			OutLine.Site = MoveTemp(Site);
			OutLine.ExceptionType = MoveTemp(ExceptionType);
			OutLine.CallStack = MoveTemp(CallStack);
		}
		if (OutLine.Kind == EPlayCheckSceneLogKind::LinesDropped)
		{
			OutLine.LinesDropped = LinesDropped;
		}
		return true;
	}
}

TValueOrError<FPlayCheckSceneLogEntry, FString> ReadLogLine(const TConstArrayView<uint8> Bytes, const int32 Offset)
{
	FMemoryReaderView Ar(Bytes, /*bIsPersistent=*/true);
	Ar.Seek(Offset);
	FRecordView Record;
	TValueOrError<bool, FString> Next = NextRecord(Ar, Record);
	if (Next.HasError() || !Next.GetValue() || Record.Type != ERecordType::LogLine)
	{
		return MakeError(FString::Printf(TEXT("No LogLine record at byte %d."), Offset));
	}
	FPlayCheckSceneLogEntry Line;
	if (!ReadLogLinePayload(Ar, Line) || Ar.Tell() > Record.PayloadEnd)
	{
		return MakeError(FString::Printf(TEXT("Malformed LogLine record at byte %d."), Offset));
	}
	return MakeValue(MoveTemp(Line));
}

FLogLineFilter::FLogLineFilter(const TOptional<int64> InFromFrame, const TOptional<int64> InToFrame, const FString& CategoryPattern, const FString& TextPattern,
	const EPlayCheckSceneLogVerbosity InVerbosity, const int32 InMaxLines)
	: FromFrame(InFromFrame)
	, ToFrame(InToFrame)
	, Category(CategoryPattern)
	, Text(TextPattern)
	, Verbosity(InVerbosity)
	, MaxLines(InMaxLines)
{
}

TValueOrError<FLogLineFilter, FString> FLogLineFilter::Make(const TOptional<int64> FromFrame, const TOptional<int64> ToFrame, const FString& CategoryPattern,
	const FString& TextPattern, const EPlayCheckSceneLogVerbosity Verbosity, const int32 MaxLines)
{
	if (MaxLines < 1 || MaxLines > MaxLogLinesCeiling)
	{
		return MakeError(FString::Printf(TEXT("MaxLines must be in 1..%d, got %d."), MaxLogLinesCeiling, MaxLines));
	}
	return MakeValue(FLogLineFilter(FromFrame, ToFrame, CategoryPattern, TextPattern, Verbosity, MaxLines));
}

bool FLogLineFilter::Matches(const FPlayCheckSceneLogEntry& Line) const
{
	return !(FromFrame.IsSet() && Line.Frame < FromFrame.GetValue()) && !(ToFrame.IsSet() && Line.Frame > ToFrame.GetValue())
		&& static_cast<uint8>(Line.Verbosity) <= static_cast<uint8>(Verbosity) && Category.Matches(Line.Category) && Text.Matches(Line.Message);
}

void FLogLineFilter::Offer(FPlayCheckSceneLogEntry&& Line)
{
	++Offered;
	if (!Matches(Line))
	{
		return;
	}
	++Matched;
	Kept.Add(MoveTemp(Line));
	// Trimmed in halves, so keeping the latest lines costs one move per line.
	if (Kept.Num() >= 2 * MaxLines)
	{
		Kept.RemoveAt(0, Kept.Num() - MaxLines, EAllowShrinking::No);
	}
}

FPlayCheckSceneLogsStats FLogLineFilter::Finish(TArray<FPlayCheckSceneLogEntry>& OutLines)
{
	if (Kept.Num() > MaxLines)
	{
		Kept.RemoveAt(0, Kept.Num() - MaxLines);
	}
	FPlayCheckSceneLogsStats Stats;
	Stats.LinesInRecording = Offered;
	Stats.LinesMatched = Matched;
	Stats.LinesReturned = Kept.Num();
	Stats.bTruncated = Matched > Kept.Num();
	OutLines = MoveTemp(Kept);
	return Stats;
}

void WriteFileHeader(FArchive& Ar, const FPlayCheckSceneRecordingInfo& Info)
{
	uint32 Magic = RecordingMagic;
	uint32 Version = RecordingFormatVersion;
	FString HeaderJson = ToJson(Info);
	Ar << Magic << Version << HeaderJson;
}

TValueOrError<FPlayCheckSceneRecordingInfo, FString> ReadFileHeader(FArchive& Ar)
{
	uint32 Magic = 0;
	uint32 Version = 0;
	FString HeaderJson;
	Ar << Magic;
	if (Ar.IsError() || Magic != RecordingMagic)
	{
		return MakeError(FString(TEXT("Not a PlayCheck scene recording (no PCSR magic).")));
	}
	Ar << Version;
	if (Ar.IsError() || Version != RecordingFormatVersion)
	{
		return MakeError(FString::Printf(TEXT("Recording format version %u; this build reads %u."), Version, RecordingFormatVersion));
	}
	Ar.ArMaxSerializeSize = FMath::Max<int64>(Ar.TotalSize() - Ar.Tell(), 1);
	Ar << HeaderJson;
	FPlayCheckSceneRecordingInfo Info;
	if (Ar.IsError() || !FJsonObjectConverter::JsonObjectStringToUStruct(HeaderJson, &Info))
	{
		return MakeError(FString(TEXT("Recording header is truncated or malformed.")));
	}
	// Recordings from before effects were recorded have no such option, and no effects.
	if (!HeaderJson.Contains(TEXT("\"bRecordEffects\""), ESearchCase::CaseSensitive))
	{
		Info.Options.bRecordEffects = false;
	}
	return MakeValue(MoveTemp(Info));
}

TValueOrError<void, FString> FRecordingReader::Feed(const TConstArrayView<uint8> Bytes, const int64 StartOffset)
{
	FMemoryReaderView Ar(Bytes, /*bIsPersistent=*/true);
	Ar.Seek(StartOffset);
	FRecordView Record;
	while (!bStopped)
	{
		TValueOrError<bool, FString> Next = NextRecord(Ar, Record);
		if (Next.HasError())
		{
			return MakeError(Next.StealError());
		}
		if (!Next.GetValue())
		{
			break;
		}
		switch (Record.Type)
		{
		case ERecordType::ActorAdded:
		{
			uint32 Id = 0;
			FPlayCheckSceneRecordedActor Actor;
			if (!ReadActorAdded(Ar, Record.PayloadEnd, Id, Actor) || Ar.Tell() > Record.PayloadEnd)
			{
				return MakeError(FString::Printf(TEXT("Malformed ActorAdded record at byte %lld."), Record.Start));
			}
			const FPlayCheckSceneRecordedActor& Added = Actors.Add(Id, MoveTemp(Actor));
			if (OnActorEvent)
			{
				OnActorEvent(Added, true);
			}
			break;
		}
		case ERecordType::ActorRemoved:
		{
			uint64 Frame = 0;
			uint32 Id = 0;
			Ar << Frame << Id;
			if (Ar.IsError() || Ar.Tell() > Record.PayloadEnd)
			{
				return MakeError(FString::Printf(TEXT("Malformed ActorRemoved record at byte %lld."), Record.Start));
			}
			State.Remove(Id);
			Properties.Remove(Id);
			if (FPlayCheckSceneRecordedActor* const Actor = Actors.Find(Id))
			{
				Actor->RemovedFrame = static_cast<int64>(Frame);
				if (OnActorEvent)
				{
					OnActorEvent(*Actor, false);
				}
			}
			break;
		}
		case ERecordType::Frame:
		{
			FFrameHeader Header;
			uint32 Count = 0;
			ReadFrameHeader(Ar, Header, Count);
			if (Ar.IsError() || Ar.Tell() + static_cast<int64>(Count) * static_cast<int64>(sizeof(FSampleRecord)) > Record.PayloadEnd)
			{
				return MakeError(FString::Printf(TEXT("Malformed Frame record at byte %lld."), Record.Start));
			}
			for (uint32 Index = 0; Index < Count; ++Index)
			{
				FSampleRecord Sample;
				Ar.Serialize(&Sample, sizeof(Sample));
				State.Add(Sample.Id, Sample);
			}
			if (OnFrame)
			{
				OnFrame(Header, State);
			}
			break;
		}
		case ERecordType::Properties:
		{
			uint64 Frame = 0;
			uint32 Count = 0;
			Ar << Frame << Count;
			for (uint32 Entry = 0; Entry < Count && !Ar.IsError(); ++Entry)
			{
				uint32 Id = 0;
				uint16 Index = 0;
				uint8 bSet = 0;
				Ar << Id << Index << bSet;
				TArray<TOptional<FString>>& Values = Properties.FindOrAdd(Id);
				if (Values.Num() <= Index)
				{
					Values.SetNum(Index + 1);
				}
				if (bSet != 0)
				{
					FString Text;
					Ar << Text;
					Values[Index] = MoveTemp(Text);
				}
				else
				{
					Values[Index].Reset();
				}
			}
			if (Ar.IsError() || Ar.Tell() > Record.PayloadEnd)
			{
				return MakeError(FString::Printf(TEXT("Malformed Properties record at byte %lld."), Record.Start));
			}
			break;
		}
		case ERecordType::LogLine:
		{
			FPlayCheckSceneLogEntry Line;
			if (!ReadLogLinePayload(Ar, Line) || Ar.Tell() > Record.PayloadEnd)
			{
				return MakeError(FString::Printf(TEXT("Malformed LogLine record at byte %lld."), Record.Start));
			}
			if (OnLogLine)
			{
				OnLogLine(Line);
			}
			break;
		}
		case ERecordType::EffectStarted:
		{
			FPlayCheckSceneRecordedEffect Effect;
			if (!ReadEffectStarted(Ar, Effect) || Ar.Tell() > Record.PayloadEnd)
			{
				return MakeError(FString::Printf(TEXT("Malformed EffectStarted record at byte %lld."), Record.Start));
			}
			const FPlayCheckSceneRecordedEffect& Started = Effects.Add(static_cast<uint32>(Effect.Id), MoveTemp(Effect));
			if (OnEffect)
			{
				OnEffect(Started, true, static_cast<uint64>(Started.StartFrame));
			}
			break;
		}
		case ERecordType::EffectEnded:
		{
			uint64 Frame = 0;
			uint32 Id = 0;
			Ar << Frame << Id;
			if (Ar.IsError() || Ar.Tell() > Record.PayloadEnd)
			{
				return MakeError(FString::Printf(TEXT("Malformed EffectEnded record at byte %lld."), Record.Start));
			}
			if (FPlayCheckSceneRecordedEffect* const Effect = Effects.Find(Id))
			{
				Effect->EndFrame = static_cast<int64>(Frame);
				if (OnEffect)
				{
					OnEffect(*Effect, false, Frame);
				}
				if (bForgetEndedEffects)
				{
					Effects.Remove(Id);
				}
			}
			break;
		}
		default:
			// A newer writer's record type: skipped whole, by its length.
			break;
		}
		Ar.Seek(Record.PayloadEnd);
	}
	return MakeValue();
}

TValueOrError<void, FString> IndexRecords(const TConstArrayView<uint8> Bytes, const int32 Chunk, TArray<FFrameIndexEntry>& OutIndex, TMap<uint32, FPlayCheckSceneRecordedActor>& OutActors)
{
	FMemoryReaderView Ar(Bytes, /*bIsPersistent=*/true);
	FRecordView Record;
	// Where the next frame's records start, when a Properties record came before its Frame record.
	int64 FrameRecordsStart = INDEX_NONE;
	while (true)
	{
		TValueOrError<bool, FString> Next = NextRecord(Ar, Record);
		if (Next.HasError())
		{
			return MakeError(Next.StealError());
		}
		if (!Next.GetValue())
		{
			return MakeValue();
		}
		if (Record.Type == ERecordType::Frame)
		{
			FFrameHeader Header;
			uint32 Count = 0;
			ReadFrameHeader(Ar, Header, Count);
			const int64 Start = FrameRecordsStart != INDEX_NONE ? FrameRecordsStart : Record.Start;
			OutIndex.Add({ Header.Frame, Chunk, static_cast<int32>(Start), Header.bKeyframe });
			FrameRecordsStart = INDEX_NONE;
		}
		else if (Record.Type == ERecordType::Properties)
		{
			FrameRecordsStart = Record.Start;
		}
		else if (Record.Type == ERecordType::ActorAdded)
		{
			uint32 Id = 0;
			FPlayCheckSceneRecordedActor Actor;
			if (ReadActorAdded(Ar, Record.PayloadEnd, Id, Actor))
			{
				OutActors.Add(Id, MoveTemp(Actor));
			}
		}
		else if (Record.Type == ERecordType::ActorRemoved)
		{
			uint64 Frame = 0;
			uint32 Id = 0;
			Ar << Frame << Id;
			if (FPlayCheckSceneRecordedActor* const Actor = OutActors.Find(Id))
			{
				Actor->RemovedFrame = static_cast<int64>(Frame);
			}
		}
		if (Ar.IsError())
		{
			return MakeError(FString::Printf(TEXT("Malformed record at byte %lld."), Record.Start));
		}
		Ar.Seek(Record.PayloadEnd);
	}
}

FPlayCheckSceneFrame MakeFrame(const FFrameHeader& Header, const TMap<uint32, FSampleRecord>& State,
	const TMap<uint32, FPlayCheckSceneRecordedActor>& Actors, const FNamePattern& Pattern, const FPropertyState& Properties,
	const TConstArrayView<FString> PropertyNames)
{
	FPlayCheckSceneFrame Frame;
	Frame.Frame = static_cast<int64>(Header.Frame);
	Frame.WorldTimeMs = Milliseconds(Header.WorldSeconds);
	Frame.ServerWorldTimeMs = Milliseconds(Header.ServerWorldSeconds);
	const FVector Subject(Header.SubjectLocation);
	if (Header.bHasSubject)
	{
		FPlayCheckSceneFrameSubject& FrameSubject = Frame.Subject.Emplace();
		FrameSubject.Location = Whole(Subject);
		FrameSubject.FacingYaw = Whole(Header.SubjectYaw);
	}
	Frame.Actors.Reserve(State.Num());
	for (const TPair<uint32, FSampleRecord>& Pair : State)
	{
		const FPlayCheckSceneRecordedActor* const Actor = Actors.Find(Pair.Key);
		if (Actor == nullptr || !(Pattern.Matches(Actor->Name) || (!Actor->ObjectName.IsEmpty() && Pattern.Matches(Actor->ObjectName))))
		{
			continue;
		}
		const FSampleRecord& Sample = Pair.Value;
		const FVector Location(Sample.Location);
		const FVector Velocity(Sample.Velocity);
		FPlayCheckSceneFrameActor& Entry = Frame.Actors.AddDefaulted_GetRef();
		Entry.Id = static_cast<int32>(Pair.Key);
		Entry.Name = Actor->Name;
		Entry.Location = Whole(Location);
		Entry.Rotation = Whole(FRotator(Sample.Rotation.X, Sample.Rotation.Y, Sample.Rotation.Z));
		// Always set, zero when still, so a script can read every actor the same way.
		Entry.Velocity = Whole(Velocity);
		Entry.Speed = Whole(Velocity.Size());
		if (Header.bHasSubject)
		{
			const FVector Delta = Location - Subject;
			const double Bearing = BearingDegrees(Delta, Header.SubjectYaw);
			Entry.Distance = Whole(Delta.Size());
			Entry.Bearing = Whole(Bearing);
			Entry.Direction = ToDirection(Bearing);
		}
		if (const TArray<TOptional<FString>>* const Values = Properties.Find(Pair.Key))
		{
			for (int32 Index = 0; Index < Values->Num() && Index < PropertyNames.Num(); ++Index)
			{
				if ((*Values)[Index].IsSet())
				{
					if (!Entry.Properties.IsSet())
					{
						Entry.Properties.Emplace();
					}
					Entry.Properties->Add(PropertyNames[Index], (*Values)[Index].GetValue());
				}
			}
		}
	}
	return Frame;
}

namespace
{
	void AppendJsonString(FStringBuilderBase& Out, const FString& Value)
	{
		Out << TEXT('"');
		for (const TCHAR Character : Value)
		{
			switch (Character)
			{
			case TEXT('"'): Out << TEXT("\\\""); break;
			case TEXT('\\'): Out << TEXT("\\\\"); break;
			case TEXT('\n'): Out << TEXT("\\n"); break;
			case TEXT('\r'): Out << TEXT("\\r"); break;
			case TEXT('\t'): Out << TEXT("\\t"); break;
			default:
				if (Character < 0x20)
				{
					Out.Appendf(TEXT("\\u%04x"), static_cast<uint32>(Character));
				}
				else
				{
					Out.AppendChar(Character);
				}
			}
		}
		Out << TEXT('"');
	}

	// Values are already whole, so they print as integers, exactly as the converter prints a whole double.
	void AppendWhole(FStringBuilderBase& Out, const double Value)
	{
		Out << static_cast<int64>(Value);
	}

	void AppendVector(FStringBuilderBase& Out, const TCHAR* Key, const FVector& Value)
	{
		Out << TEXT(",\"") << Key << TEXT("\":{\"x\":");
		AppendWhole(Out, Value.X);
		Out << TEXT(",\"y\":");
		AppendWhole(Out, Value.Y);
		Out << TEXT(",\"z\":");
		AppendWhole(Out, Value.Z);
		Out << TEXT('}');
	}
}

FString FrameToJsonLine(const FPlayCheckSceneFrame& Frame)
{
	TStringBuilder<4096> Out;
	Out << TEXT("{\"frame\":") << Frame.Frame << TEXT(",\"worldTimeMs\":") << Frame.WorldTimeMs << TEXT(",\"serverWorldTimeMs\":") << Frame.ServerWorldTimeMs;
	if (Frame.Subject.IsSet())
	{
		Out << TEXT(",\"subject\":{\"location\":{\"x\":");
		AppendWhole(Out, Frame.Subject->Location.X);
		Out << TEXT(",\"y\":");
		AppendWhole(Out, Frame.Subject->Location.Y);
		Out << TEXT(",\"z\":");
		AppendWhole(Out, Frame.Subject->Location.Z);
		Out << TEXT("},\"facingYaw\":") << Frame.Subject->FacingYaw << TEXT('}');
	}
	Out << TEXT(",\"actors\":[");
	for (int32 Index = 0; Index < Frame.Actors.Num(); ++Index)
	{
		const FPlayCheckSceneFrameActor& Actor = Frame.Actors[Index];
		Out << (Index > 0 ? TEXT(",{\"id\":") : TEXT("{\"id\":")) << Actor.Id << TEXT(",\"name\":");
		AppendJsonString(Out, Actor.Name);
		AppendVector(Out, TEXT("location"), Actor.Location);
		Out << TEXT(",\"rotation\":{\"pitch\":");
		AppendWhole(Out, Actor.Rotation.Pitch);
		Out << TEXT(",\"yaw\":");
		AppendWhole(Out, Actor.Rotation.Yaw);
		Out << TEXT(",\"roll\":");
		AppendWhole(Out, Actor.Rotation.Roll);
		Out << TEXT('}');
		if (Actor.Velocity.IsSet())
		{
			AppendVector(Out, TEXT("velocity"), Actor.Velocity.GetValue());
		}
		if (Actor.Speed.IsSet())
		{
			Out << TEXT(",\"speed\":") << Actor.Speed.GetValue();
		}
		if (Actor.Distance.IsSet())
		{
			Out << TEXT(",\"distance\":") << Actor.Distance.GetValue();
		}
		if (Actor.Bearing.IsSet())
		{
			Out << TEXT(",\"bearing\":") << Actor.Bearing.GetValue();
		}
		if (Actor.Direction.IsSet())
		{
			Out << TEXT(",\"direction\":\"") << DirectionName(Actor.Direction.GetValue()) << TEXT('"');
		}
		if (Actor.Properties.IsSet())
		{
			// String keys stay as written: the converter only changes the case of enum and name keys.
			Out << TEXT(",\"properties\":{");
			bool bFirst = true;
			for (const TPair<FString, FString>& Property : Actor.Properties.GetValue())
			{
				Out << (bFirst ? TEXT("") : TEXT(","));
				AppendJsonString(Out, Property.Key);
				Out << TEXT(':');
				AppendJsonString(Out, Property.Value);
				bFirst = false;
			}
			Out << TEXT('}');
		}
		Out << TEXT('}');
	}
	Out << TEXT("]}");
	return FString(Out.ToView());
}

TValueOrError<FPlayCheckSceneFrames, FString> ReadFrames(const FPlayCheckSceneRecordingInfo& Info, const TConstArrayView<TConstArrayView<uint8>> Chunks,
	const TArray<FFrameIndexEntry>& Index, const TMap<uint32, FPlayCheckSceneRecordedActor>& Actors, const TOptional<int64> FromFrame,
	const TOptional<int64> ToFrame, const int32 Every, const FString& NamePattern, const int32 MaxFrames)
{
	if (Every < 1)
	{
		return MakeError(FString::Printf(TEXT("Every must be 1 or more, got %d."), Every));
	}
	if (MaxFrames < 1 || MaxFrames > MaxFramesCeiling)
	{
		return MakeError(FString::Printf(TEXT("MaxFrames must be in 1..%d, got %d."), MaxFramesCeiling, MaxFrames));
	}

	FPlayCheckSceneFrames Result;
	Result.Recording = Info;
	const FNamePattern Pattern(NamePattern);
	for (const TPair<uint32, FPlayCheckSceneRecordedActor>& Pair : Actors)
	{
		if (Pattern.Matches(Pair.Value.Name) || (!Pair.Value.ObjectName.IsEmpty() && Pattern.Matches(Pair.Value.ObjectName)))
		{
			Result.Actors.Add(Pair.Value);
		}
	}
	Result.Actors.Sort([](const FPlayCheckSceneRecordedActor& A, const FPlayCheckSceneRecordedActor& B) { return A.Id < B.Id; });

	// Choose the frames from the index alone: in range, every Nth, the latest MaxFrames.
	TArray<int32> Selected;
	int32 Matched = 0;
	for (int32 Position = 0; Position < Index.Num(); ++Position)
	{
		const int64 Frame = static_cast<int64>(Index[Position].Frame);
		if ((FromFrame.IsSet() && Frame < FromFrame.GetValue()) || (ToFrame.IsSet() && Frame > ToFrame.GetValue()))
		{
			continue;
		}
		if (Matched++ % Every == 0)
		{
			Selected.Add(Position);
		}
	}
	Result.Stats.FramesInRecording = Index.Num();
	Result.Stats.FramesMatched = Matched;
	Result.Stats.bTruncated = Selected.Num() > MaxFrames;
	if (Result.Stats.bTruncated)
	{
		Selected.RemoveAt(0, Selected.Num() - MaxFrames);
	}
	if (Selected.IsEmpty())
	{
		return MakeValue(MoveTemp(Result));
	}

	// Decode from the keyframe before the first chosen frame to the last chosen one.
	int32 Start = Selected[0];
	while (Start > 0 && !Index[Start].bKeyframe)
	{
		--Start;
	}
	const TSet<int32> Wanted(Selected);
	const int32 Last = Selected.Last();
	int32 Position = Start;
	FRecordingReader Reader;
	Reader.SeedActors(Actors);
	Reader.OnFrame = [&](const FFrameHeader& Header, const TMap<uint32, FSampleRecord>& State)
	{
		if (Wanted.Contains(Position))
		{
			Result.Frames.Add(MakeFrame(Header, State, Reader.GetActors(), Pattern, Reader.GetProperties(), Info.Options.Properties));
		}
		++Result.Stats.FramesDecoded;
		if (Position++ >= Last)
		{
			Reader.Stop();
		}
	};
	for (int32 Chunk = Index[Start].Chunk; Chunk < Chunks.Num() && !Reader.IsStopped(); ++Chunk)
	{
		TValueOrError<void, FString> Fed = Reader.Feed(Chunks[Chunk], Chunk == Index[Start].Chunk ? Index[Start].Offset : 0);
		if (Fed.HasError())
		{
			return MakeError(Fed.StealError());
		}
	}
	Result.Stats.FramesReturned = Result.Frames.Num();
	return MakeValue(MoveTemp(Result));
}
}
