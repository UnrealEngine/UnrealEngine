// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationWorldSelection.h"

namespace UE::Navigation::Rewind
{
	static FString DescribeWorld(const FNavigationWorldCandidate& World)
	{
		return World.Name.IsEmpty() ? FString::Printf(TEXT("%llu"), World.WorldId) :
			FString::Printf(TEXT("%s (id %llu)"), *World.Name, World.WorldId);
	}
}

const TCHAR* LexToString(ENavigationRecordedWorldRole Role)
{
	switch (Role)
	{
	case ENavigationRecordedWorldRole::Standalone:
		return TEXT("standalone");
	case ENavigationRecordedWorldRole::DedicatedServer:
		return TEXT("dedicated_server");
	case ENavigationRecordedWorldRole::ListenServer:
		return TEXT("listen_server");
	case ENavigationRecordedWorldRole::Client:
		return TEXT("client");
	case ENavigationRecordedWorldRole::NonGame:
		return TEXT("non_game");
	default:
		return TEXT("unknown");
	}
}

const TCHAR* LexToString(ENavigationWorldSelectionReason Reason)
{
	switch (Reason)
	{
	case ENavigationWorldSelectionReason::Native:
		return TEXT("native");
	case ENavigationWorldSelectionReason::ServerFallback:
		return TEXT("server_fallback");
	case ENavigationWorldSelectionReason::StandaloneFallback:
		return TEXT("standalone_fallback");
	case ENavigationWorldSelectionReason::Ambiguous:
		return TEXT("ambiguous");
	case ENavigationWorldSelectionReason::Unknown:
		return TEXT("unknown");
	default:
		return TEXT("stale_session");
	}
}

FNavigationWorldSelectionResult SelectNavigationWorld(
	uint64 RequestGeneration, uint64 CurrentGeneration,
	const FNavigationNativeWorldObservation& Native,
	const TArray<FNavigationWorldCandidate>& Candidates, bool bUnresolvedWorlds)
{
	FNavigationWorldSelectionResult Result;
	Result.Generation = CurrentGeneration;
	if (RequestGeneration != CurrentGeneration)
	{
		return Result;
	}

	Result.Native = Native;
	Result.WorldId = Native.bProviderKnown ? Native.WorldId : 0;
	Result.Reason = ENavigationWorldSelectionReason::Unknown;
	Result.Label = TEXT("Navigation world unavailable");
	TArray<FString> AvailableWorlds;
	const FNavigationWorldCandidate* NativeCandidate = nullptr;
	const FNavigationWorldCandidate* ServerCandidate = nullptr;
	int32 ServerCount = 0;
	bool bUnknownRoles = false;
	for (const FNavigationWorldCandidate& Candidate : Candidates)
	{
		bUnknownRoles |= Candidate.Role == ENavigationRecordedWorldRole::Unknown;
		AvailableWorlds.Add(FString::Printf(TEXT("%s [%s]"),
			*UE::Navigation::Rewind::DescribeWorld(Candidate), LexToString(Candidate.Role)));
		if (Native.bProviderKnown && Candidate.WorldId == Native.WorldId)
		{
			NativeCandidate = &Candidate;
		}

		if (Candidate.Role == ENavigationRecordedWorldRole::DedicatedServer
			|| Candidate.Role == ENavigationRecordedWorldRole::ListenServer)
		{
			ServerCandidate = &Candidate;
			++ServerCount;
		}
	}

	Result.Hint = TEXT("Choose a recorded world in Rewind's Preview-world menu.");
	if (!AvailableWorlds.IsEmpty())
	{
		Result.Hint += TEXT(" Worlds with navmesh data: ") + FString::Join(AvailableWorlds, TEXT(", "));
	}

	if (bUnresolvedWorlds || bUnknownRoles)
	{
		Result.Hint += TEXT(" Some navmesh world metadata is not available yet.");
	}

	if (NativeCandidate)
	{
		Result.Reason = ENavigationWorldSelectionReason::Native;
		Result.Label = TEXT("Showing navmesh from Rewind world ") + UE::Navigation::Rewind::DescribeWorld(*NativeCandidate);
	}
	else if (bUnresolvedWorlds || bUnknownRoles)
	{
		Result.Label = TEXT("Waiting for recorded navigation world metadata");
	}
	else if (ServerCount == 1)
	{
		Result.WorldId = ServerCandidate->WorldId;
		Result.Reason = ENavigationWorldSelectionReason::ServerFallback;
		Result.Label = TEXT("Showing server navmesh (world ") + UE::Navigation::Rewind::DescribeWorld(*ServerCandidate) + TEXT(")");
	}
	else if (ServerCount > 1 || Candidates.Num() > 1)
	{
		Result.Reason = ENavigationWorldSelectionReason::Ambiguous;
		Result.Label = TEXT("Navigation world is ambiguous");
	}
	else if (Candidates.Num() == 1 && Candidates[0].Role == ENavigationRecordedWorldRole::Standalone)
	{
		Result.WorldId = Candidates[0].WorldId;
		Result.Reason = ENavigationWorldSelectionReason::StandaloneFallback;
		Result.Label = TEXT("Showing navmesh from world ") + UE::Navigation::Rewind::DescribeWorld(Candidates[0]);
	}
	else if (Candidates.IsEmpty())
	{
		Result.Reason = ENavigationWorldSelectionReason::Native;
		Result.Label = FString::Printf(TEXT("No navmesh data in Rewind world %llu"), Native.WorldId);
	}

	return Result;
}
