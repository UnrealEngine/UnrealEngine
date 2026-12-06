// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ToolsetRegistry/ToolCallContext.h"

namespace UE::ToolsetRegistry::Analytics
{
	bool CanRecordToolCall(FStringView ToolsetName);
	void QueueToolCall(FString ToolsetName, FString ToolName, TOptional<FCallAttribution> Attribution, double DurationSeconds, bool bSuccess);
}
