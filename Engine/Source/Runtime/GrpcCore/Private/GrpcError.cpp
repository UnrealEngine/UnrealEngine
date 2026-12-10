// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
