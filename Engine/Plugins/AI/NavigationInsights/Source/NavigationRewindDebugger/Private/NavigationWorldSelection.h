// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"

enum class ENavigationRecordedWorldRole : uint8
{
	Unknown,
	Standalone,
	DedicatedServer,
	ListenServer,
	Client,
	NonGame
};

enum class ENavigationWorldSelectionReason : uint8
{
	Native,
	ServerFallback,
	StandaloneFallback,
	Ambiguous,
	Unknown,
	StaleSession
};

/** Copied recorded metadata for a world with accepted navigation data. */
struct FNavigationWorldCandidate
{
	uint64 WorldId = 0;
	FString Name;
	ENavigationRecordedWorldRole Role = ENavigationRecordedWorldRole::Unknown;

	bool operator==(const FNavigationWorldCandidate& Other) const = default;
};

/** Public world enumeration can observe a unique native choice, but not its private validity flag. */
struct FNavigationNativeWorldObservation
{
	uint64 WorldId = 0;
	ENavigationRecordedWorldRole Role = ENavigationRecordedWorldRole::Unknown;
	bool bProviderKnown = false;

	bool operator==(const FNavigationNativeWorldObservation& Other) const = default;
};

struct FNavigationWorldSelectionResult
{
	uint64 Generation = 0;
	uint64 WorldId = 0;
	FNavigationNativeWorldObservation Native;
	ENavigationWorldSelectionReason Reason = ENavigationWorldSelectionReason::StaleSession;
	FString Label = TEXT("Navigation analysis session changed");
	FString Hint;
};

/** Selects a navigation display world without changing native Rewind selection. */
FNavigationWorldSelectionResult SelectNavigationWorld(
	uint64 RequestGeneration, uint64 CurrentGeneration,
	const FNavigationNativeWorldObservation& Native,
	const TArray<FNavigationWorldCandidate>& Candidates, bool bUnresolvedWorlds);

const TCHAR* LexToString(ENavigationRecordedWorldRole Role);
const TCHAR* LexToString(ENavigationWorldSelectionReason Reason);

