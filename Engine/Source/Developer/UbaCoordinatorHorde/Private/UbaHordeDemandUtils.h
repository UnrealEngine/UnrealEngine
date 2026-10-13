// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Misc/Char.h"
#include "Misc/CString.h"
#include "Dom/JsonObject.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

// The parts of the Horde agent manager's HTTP and agent handling that need no server, so UbaCoordinatorHordeTests can cover them
namespace UbaHordeDemand
{
	// The body of POST api/v2/compute/{cluster}/resource-needs. Sequence numbers WriterId's reports, so a server can ignore one that arrives after a newer one.
	inline FString BuildResourceNeedsBody(const FString& SessionId, const FString& Pool, const TArray<TPair<FString, int32>>& ResourceNeeds, int64 Sequence, const FString& WriterId)
	{
		const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetStringField(TEXT("sessionId"), SessionId);
		Root->SetStringField(TEXT("pool"), Pool);
		const TSharedRef<FJsonObject> Needs = MakeShared<FJsonObject>();
		for (const TPair<FString, int32>& Need : ResourceNeeds)
		{
			Needs->SetNumberField(Need.Key, (double)Need.Value);
		}
		Root->SetObjectField(TEXT("resourceNeeds"), Needs);
		Root->SetNumberField(TEXT("sequence"), (double)Sequence);
		Root->SetStringField(TEXT("writerId"), WriterId);

		FString Body;
		const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Body);
		FJsonSerializer::Serialize(Root, Writer);
		return Body;
	}

	// Whether a line of UbaAgent output is the one saying its session with the host has started, in either connection direction:
	// "Client session <id> started" or "----------- Session <id> started -----------". UnrealBuildTool waits for the same line.
	inline bool IsAgentSessionStarted(const FString& Line)
	{
		for (const TCHAR* Marker : { TEXT("Client session "), TEXT("- Session ") })
		{
			const int32 MarkerIndex = Line.Find(Marker, ESearchCase::CaseSensitive);
			if (MarkerIndex == INDEX_NONE)
			{
				continue;
			}
			int32 IdEnd = MarkerIndex + FCString::Strlen(Marker);
			while (IdEnd < Line.Len() && !FChar::IsWhitespace(Line[IdEnd]))
			{
				++IdEnd;
			}
			const FStringView Rest = FStringView(Line).RightChop(IdEnd);
			if (Rest == TEXT(" started") || Rest.StartsWith(TEXT(" started ")))
			{
				return true;
			}
		}
		return false;
	}

	// Whether a resource needs response says the server ignores a report older than one it holds. Older servers do not say so.
	inline bool ResourceNeedsResponseIsSequenced(int32 ResponseCode, const FString& Body)
	{
		if (ResponseCode < 200 || ResponseCode >= 300)
		{
			return false;
		}
		TSharedPtr<FJsonObject> Json;
		bool bSequenced = false;
		return FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Body), Json) && Json.IsValid() && Json->TryGetBoolField(TEXT("sequenced"), bSequenced) && bSequenced;
	}

	// Agent output arrives in chunks that need not end on a line, so complete lines are taken from a buffer of what has arrived
	class FAgentOutputLines
	{
	public:
		// A partial line longer than this is not one the caller looks for, so it is dropped rather than grown without bound
		static constexpr int32 MaxPartialLineLen = 4096;

		void Append(const FString& Chunk)
		{
			Pending += Chunk;
		}

		bool PopLine(FString& OutLine)
		{
			// Find clamps a start position past the end back onto the last character, so the end is checked first
			const int32 End = Start < Pending.Len() ? Pending.Find(TEXT("\n"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Start) : INDEX_NONE;
			if (End == INDEX_NONE)
			{
				// Consumed lines are dropped once per drain, not once per line
				Pending.RightChopInline(Start);
				Start = 0;
				if (Pending.Len() > MaxPartialLineLen)
				{
					Pending.Reset();
				}
				return false;
			}
			OutLine = Pending.Mid(Start, End - Start);
			OutLine.TrimEndInline(); // A \r before the \n
			Start = End + 1;
			return true;
		}

	private:
		FString Pending;
		int32 Start = 0;
	};

	// How long to wait before asking Horde again: 5 s after an allocation Horde could not serve, at once otherwise. LastFailCycles is 0 when
	// the last request did not fail.
	inline uint32 RetryDelayMs(uint64 LastFailCycles, uint64 NowCycles, double SecondsPerCycle)
	{
		constexpr uint32 BackoffMs = 5000;
		if (LastFailCycles == 0)
		{
			return 0;
		}
		const double SinceFailMs = double(NowCycles - LastFailCycles) * SecondsPerCycle * 1000;
		return SinceFailMs >= BackoffMs ? 0 : uint32(BackoffMs - SinceFailMs);
	}

	// Whether to start another agent request: the target is not met by the cores held or coming, and the worker limit leaves room
	inline bool ShouldRequestAnotherAgent(uint32 EstimatedCores, uint32 TargetCores, int32 AgentCount, int32 MaxWorkers)
	{
		return EstimatedCores < TargetCores && AgentCount < MaxWorkers;
	}

	// The cluster a lookup resolved, or empty if Horde did not resolve one. The caller then requests a machine from the default cluster, as before,
	// but reports no demand until a lookup names a cluster.
	inline FString ParseClusterId(int32 ResponseCode, const FString& Body)
	{
		if (ResponseCode < 200 || ResponseCode >= 300)
		{
			return FString();
		}
		TSharedPtr<FJsonObject> Json;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Body), Json) || !Json.IsValid())
		{
			return FString();
		}
		FString ClusterId;
		Json->TryGetStringField(TEXT("clusterId"), ClusterId);
		return ClusterId;
	}
}
