// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	inline constexpr int32 MaximumAttributionCharacters = 256;

	/// Install the host's game-thread recorder and return the previous recorder for restoration. An empty recorder disables recording.
	TOOLSETREGISTRY_API FRecordEvent SetRecordEvent(FRecordEvent Callback);
	/// Install a game-thread opt-out check for dispatch and delivery. An empty callback permits both when the recorder and switches are active.
	TOOLSETREGISTRY_API FCanRecordEvent SetCanRecordEvent(FCanRecordEvent Callback);
	/// Hash only the identifier's UTF-8 bytes. Client and model attribution receives a second hash at event delivery.
	TOOLSETREGISTRY_API FBlake3Hash HashIdentifier(FStringView Identifier);
}
