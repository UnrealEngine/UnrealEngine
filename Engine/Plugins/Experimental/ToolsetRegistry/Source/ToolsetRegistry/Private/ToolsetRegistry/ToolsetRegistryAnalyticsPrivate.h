// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ToolsetRegistry/ToolCallContext.h"

namespace UE::ToolsetRegistry::Analytics
{
	bool CanRecordToolCall(FStringView ToolsetName);
	void QueueToolCall(FString ToolsetName, FString ToolName, TOptional<FCallAttribution> Attribution, double DurationSeconds, bool bSuccess);
}
