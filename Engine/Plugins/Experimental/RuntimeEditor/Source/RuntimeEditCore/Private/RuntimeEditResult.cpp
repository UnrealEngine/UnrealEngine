// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RuntimeEditCore/RuntimeEditResult.h"

FString FRuntimeEditResult::DescribeRefusals() const
{
	TArray<FString> Parts;
	Parts.Reserve(Refusals.Num());
	for (const FRuntimeEditRefusal& Refusal : Refusals)
	{
		Parts.Add(FString::Printf(TEXT("%s: %s"), *Refusal.Reason.ToString(), *Refusal.Message));
	}
	return FString::Join(Parts, TEXT("; "));
}

namespace UE::RuntimeEdit
{
	FRuntimeEditRefusal MakeRefusal(FName Reason, FString Message, FRuntimeEditTargetId Target)
	{
		FRuntimeEditRefusal Refusal;
		Refusal.Target = MoveTemp(Target);
		Refusal.Reason = Reason;
		Refusal.Message = MoveTemp(Message);
		return Refusal;
	}
}
