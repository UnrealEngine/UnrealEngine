// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IO/IoHash.h"

namespace ASDTool
{

// Local setup-to-upload contract, bound to the exact baseline manifest bytes.

inline constexpr int32 ASDPublishPlanVersion = 1;
inline constexpr TCHAR ASDPublishPlanFileName[] = TEXT("publish_plan.json");

enum class EASDPublishAction : uint8
{
	Initial,    // No baseline: publish this run's groups as a new manifest
	NoOp,       // Nothing selected for publication (current baseline or downgrade skips)
	Update,     // Same SODB: replace complete groups, retain the other baseline groups
	Replace,    // Different SODB: publish complete new groups only; old groups cannot be reused
};

// Not named LexToString: an ASDTool overload would hide the global LexToString overloads.
const TCHAR* PublishActionToString(EASDPublishAction Action);
bool TryParsePublishAction(const TCHAR* Text, EASDPublishAction& OutAction);

/** One (adapter family, ABI) group compiled by this run. */
struct FASDPublishPlanGroup
{
	FString AdapterFamily;
	uint64  ABI = 0;
	FIoHash CompileInputsId;
	FString CompilerVersion;
	TArray<FString> ExpectedOutputs;   // Unique basenames; order is not significant
};

struct FASDPublishPlan
{
	EASDPublishAction Action = EASDPublishAction::Initial;
	FIoHash BaselineDigest;            // Hash of the exact baseline manifest bytes; zero for Initial
	FIoHash SODBId;
	TArray<FASDPublishPlanGroup> Groups;
};

bool WriteASDPublishPlan(const FString& FilePath, const FASDPublishPlan& Plan, FString& OutError);
bool ReadASDPublishPlan(const FString& FilePath, FASDPublishPlan& OutPlan, FString& OutError);

} // namespace ASDTool
