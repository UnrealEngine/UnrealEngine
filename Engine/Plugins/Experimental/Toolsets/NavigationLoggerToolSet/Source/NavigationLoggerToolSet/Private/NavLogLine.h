// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "CoreMinimal.h"

struct FNavLogRecord;

namespace NavLogLine
{
	// One concise, single-line summary of a record for the UE_LOGF (Verbose) durable stream.
	// Never includes the callstack (that would flood the log file).
	FString FormatLogLine(const FNavLogRecord& R);
}
