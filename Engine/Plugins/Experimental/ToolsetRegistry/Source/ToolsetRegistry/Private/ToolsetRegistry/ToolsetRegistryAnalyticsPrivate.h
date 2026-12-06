// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ToolsetRegistry/ToolCallContext.h"

namespace UE::ToolsetRegistry::Analytics
{
	bool CanRecordToolCall(FStringView ToolsetName);
	FString CaptureProjectId();
	void QueueToolCall(FString ToolsetName, FString ToolName, TOptional<FCallAttribution> Attribution, FString ProjectId, double DurationSeconds, bool bSuccess);
}
