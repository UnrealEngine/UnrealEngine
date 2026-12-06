// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "Hash/Blake3.h"
#include "Templates/Function.h"

struct FAnalyticsEventAttribute;

namespace UE::ToolsetRegistry::Analytics
{
	using FRecordEvent = TFunction<void(const FString& EventName, const TArray<FAnalyticsEventAttribute>& Attributes)>;
	using FCanRecordEvent = TFunction<bool(FStringView ToolsetName)>;
	using FCaptureProjectId = TFunction<FString()>;

	inline constexpr int32 MaximumAttributionCharacters = 256;

	/// Install the host's game-thread recorder and return the previous recorder for restoration. An empty recorder disables recording.
	TOOLSETREGISTRY_API FRecordEvent SetRecordEvent(FRecordEvent Callback);
	/// Install a game-thread opt-out check for dispatch and delivery. An empty callback permits both when the recorder and switches are active.
	TOOLSETREGISTRY_API FCanRecordEvent SetCanRecordEvent(FCanRecordEvent Callback);
	/// Install the game-thread project lookup used at dispatch so a later project switch cannot change attribution.
	TOOLSETREGISTRY_API FCaptureProjectId SetCaptureProjectId(FCaptureProjectId Callback);
	/// Hash only the identifier's UTF-8 bytes. Client and model attribution receives a second hash at event delivery.
	TOOLSETREGISTRY_API FBlake3Hash HashIdentifier(FStringView Identifier);
}
