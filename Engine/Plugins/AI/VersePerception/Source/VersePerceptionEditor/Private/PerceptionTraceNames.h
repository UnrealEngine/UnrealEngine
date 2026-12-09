// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"

class IGameplayProvider;

namespace TraceServices
{
	class IAnalysisSession;
}

namespace UE::VersePerception::Editor
{
	/** Name GameplayInsights registers its object provider under. */
	extern const FName GameplayProviderName;

	/** The session's gameplay provider, or null. */
	const IGameplayProvider* FindGameplayProvider(const TraceServices::IAnalysisSession* Session);

	/** Traced name of ObjectId followed by its outer's name, or its id when the trace has none; the caller holds GameplayProvider's read lock. */
	FString GetTracedObjectName(const IGameplayProvider* GameplayProvider, uint64 ObjectId);
}
