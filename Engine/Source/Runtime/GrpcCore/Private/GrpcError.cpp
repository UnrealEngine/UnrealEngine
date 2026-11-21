// Copyright Epic Games, Inc. All Rights Reserved.

#include "GrpcCore/GrpcError.h"

namespace UE::Grpc
{
FString FGrpcError::ToString() const
{
	if (Message.IsEmpty())
	{
		return FString(LexToString(Status));
	}
	return FString::Printf(TEXT("%s: %s"), LexToString(Status), *Message);
}
}
