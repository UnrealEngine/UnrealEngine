// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "RpcMessage.h"
#include "MessageRpcTestMessages.generated.h"

/*
 * RPC message types used only by the MessagingRpc automation tests (MessageRpcSpec.cpp). UHT does not allow
 * reflected types inside WITH_TESTS, so these are compiled into every configuration; they are never sent outside
 * a test's private message bus.
 */

/** Echo request: the test handler answers with Value (or whatever the test configures). */
USTRUCT()
struct FMessageRpcTestEchoRequest
	: public FRpcMessage
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY()
	int32 Value = 0;

	FMessageRpcTestEchoRequest() { }
	FMessageRpcTestEchoRequest(int32 InValue)
		: Value(InValue)
	{ }
};


USTRUCT()
struct FMessageRpcTestEchoResponse
	: public FRpcMessage
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY()
	int32 Result = 0;

	FMessageRpcTestEchoResponse() { }
	FMessageRpcTestEchoResponse(int32 InResult)
		: Result(InResult)
	{ }
};


/** A second request type, which the test server does not register a handler for up front. */
USTRUCT()
struct FMessageRpcTestOtherRequest
	: public FRpcMessage
{
	GENERATED_USTRUCT_BODY()

	FMessageRpcTestOtherRequest() { }
};


USTRUCT()
struct FMessageRpcTestOtherResponse
	: public FRpcMessage
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY()
	bool Result = false;

	FMessageRpcTestOtherResponse() { }
	FMessageRpcTestOtherResponse(bool InResult)
		: Result(InResult)
	{ }
};


DECLARE_RPC(FMessageRpcTestEcho, int32)
DECLARE_RPC(FMessageRpcTestOther, bool)
