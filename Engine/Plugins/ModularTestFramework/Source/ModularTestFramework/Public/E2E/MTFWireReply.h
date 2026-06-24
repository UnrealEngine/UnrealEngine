// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "MTFWireReply.generated.h"

UENUM()
enum class EMTFRemoteFailureSeverity : uint8
{
	Assert,
	Require,
};

USTRUCT()
struct FMTFRemoteFailure
{
	GENERATED_BODY()

	UPROPERTY()
	EMTFRemoteFailureSeverity Severity = EMTFRemoteFailureSeverity::Assert;

	UPROPERTY()
	FString File;

	UPROPERTY()
	int32 Line = 0;

	UPROPERTY()
	FString FormattedMessage;
};

// Public so RunInlineAsync's TFuture<FMTFOpReplyResult> return type is visible to authors
// in inline template instantiations. MarshalledReturn is the raw reply payload; the calling
// template unmarshals it into the lambda's declared TResult.
struct FMTFOpReplyResult
{
	bool bSucceeded = false;
	FString ErrorText;
	TArray<uint8> MarshalledReturn;
	TArray<FMTFRemoteFailure> Failures;
};
