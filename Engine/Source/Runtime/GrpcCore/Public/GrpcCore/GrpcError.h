// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GrpcCore/GrpcStatus.h"

namespace UE::Grpc
{
// An RPC failure: a gRPC status code plus an optional human-readable message (the percent-decoded
// 'grpc-message' trailer). The error variant of every FGrpcResult / streaming completion.
struct FGrpcError
{
	EGrpcStatus Status = EGrpcStatus::Unknown;
	FString Message; // grpc-message trailer, percent-decoded

	FGrpcError() = default;
	FGrpcError(EGrpcStatus InStatus) : Status(InStatus) {}
	FGrpcError(EGrpcStatus InStatus, FString InMessage) : Status(InStatus), Message(MoveTemp(InMessage)) {}

	bool IsOk() const { return Status == EGrpcStatus::Ok; }

	// "UNAVAILABLE: connection reset" — code name, then ": <message>" when a message is present.
	GRPCCORE_API FString ToString() const;
};
}
