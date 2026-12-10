// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

namespace UE::Grpc
{
// Canonical gRPC status codes. Numeric values are NORMATIVE: they equal the integer carried in the
// 'grpc-status' HTTP/2 trailer on the wire (0..16). This mirrors the legacy GrpcClient module's
// EGrpcStatus WITHOUT depending on stock grpc::StatusCode.
enum class EGrpcStatus : int32
{
	Ok                 = 0,
	Cancelled          = 1,
	Unknown            = 2,
	InvalidArgument    = 3,
	DeadlineExceeded   = 4,
	NotFound           = 5,
	AlreadyExists      = 6,
	PermissionDenied   = 7,
	ResourceExhausted  = 8,
	FailedPrecondition = 9,
	Aborted            = 10,
	OutOfRange         = 11,
	Unimplemented      = 12,
	Internal           = 13,
	Unavailable        = 14,
	DataLoss           = 15,
	Unauthenticated    = 16,
};

// Canonical gRPC wire status names ("OK", "CANCELLED", ...). The legacy GrpcClient LexToString uses
// PascalCase ("Ok", "Cancelled", ...) instead.
GRPCCORE_API const TCHAR* LexToString(EGrpcStatus Status);

// Parses a wire 'grpc-status' integer. Returns true and sets OutStatus for 0..16; false otherwise
// (OutStatus left untouched on false).
GRPCCORE_API bool LexFromGrpcStatusInt(int32 WireValue, EGrpcStatus& OutStatus);

// Maps a wire 'grpc-status' integer to EGrpcStatus, clamping any out-of-range value to Unknown.
GRPCCORE_API EGrpcStatus GrpcStatusFromInt(int32 WireValue);
}
