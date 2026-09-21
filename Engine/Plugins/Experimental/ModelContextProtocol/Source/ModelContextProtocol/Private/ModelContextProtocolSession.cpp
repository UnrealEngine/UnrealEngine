// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModelContextProtocolSession.h"
#include "Dom/JsonValue.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ModelContextProtocolSession)

bool FModelContextProtocolToolRequestId::operator==(const FModelContextProtocolToolRequestId& RHS) const
{
	return IsValid() && RHS.IsValid() && SessionId == RHS.SessionId && InvocationSerial == RHS.InvocationSerial && FJsonValue::CompareEqual(*RequestId, *RHS.RequestId);
}

uint32 GetTypeHash(const FModelContextProtocolToolRequestId& InRequestId)
{
	const uint32 RequestHash = InRequestId.RequestId.IsValid() ? GetTypeHash(InRequestId.RequestId->AsString()) : 0;
	return HashCombineFast(HashCombineFast(RequestHash, GetTypeHash(InRequestId.SessionId)), GetTypeHash(InRequestId.InvocationSerial));
}
