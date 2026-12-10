// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DNA3ScriptResult.h"

#include "UObject/Class.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DNA3ScriptResult)

FString UE::DNA3Module::DescribeScriptResult(const FDNA3ScriptResult& Result)
{
	const FString StatusName = StaticEnum<EDNA3ScriptStatus>()->GetNameStringByValue(static_cast<int64>(Result.Status));
	return Result.Message.IsEmpty() ? StatusName : FString::Printf(TEXT("%s: %s"), *StatusName, *Result.Message);
}

void UDNA3AsyncResult::Complete(FDNA3ScriptResult&& InValue)
{
	if (InValue.Status != EDNA3ScriptStatus::Ok)
	{
		UE::DNA3Module::CompleteRefused(*this, Value, MoveTemp(InValue), InValue);
		return;
	}
	check(IsInGameThread());
	MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
}
