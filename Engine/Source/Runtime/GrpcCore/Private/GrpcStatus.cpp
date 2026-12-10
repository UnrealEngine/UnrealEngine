// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GrpcCore/GrpcStatus.h"
#include "GrpcCore/IGrpcTransport.h"

namespace UE::Grpc
{
const TCHAR* LexToString(EGrpcStatus Status)
{
	switch (Status)
	{
	case EGrpcStatus::Ok:                 return TEXT("OK");
	case EGrpcStatus::Cancelled:          return TEXT("CANCELLED");
	case EGrpcStatus::Unknown:            return TEXT("UNKNOWN");
	case EGrpcStatus::InvalidArgument:    return TEXT("INVALID_ARGUMENT");
	case EGrpcStatus::DeadlineExceeded:   return TEXT("DEADLINE_EXCEEDED");
	case EGrpcStatus::NotFound:           return TEXT("NOT_FOUND");
	case EGrpcStatus::AlreadyExists:      return TEXT("ALREADY_EXISTS");
	case EGrpcStatus::PermissionDenied:   return TEXT("PERMISSION_DENIED");
	case EGrpcStatus::ResourceExhausted:  return TEXT("RESOURCE_EXHAUSTED");
	case EGrpcStatus::FailedPrecondition: return TEXT("FAILED_PRECONDITION");
	case EGrpcStatus::Aborted:            return TEXT("ABORTED");
	case EGrpcStatus::OutOfRange:         return TEXT("OUT_OF_RANGE");
	case EGrpcStatus::Unimplemented:      return TEXT("UNIMPLEMENTED");
	case EGrpcStatus::Internal:           return TEXT("INTERNAL");
	case EGrpcStatus::Unavailable:        return TEXT("UNAVAILABLE");
	case EGrpcStatus::DataLoss:           return TEXT("DATA_LOSS");
	case EGrpcStatus::Unauthenticated:    return TEXT("UNAUTHENTICATED");
	default:                              return TEXT("UNKNOWN");
	}
}

const TCHAR* LexToString(EGrpcConnectivityState State)
{
	switch (State)
	{
	case EGrpcConnectivityState::Idle:             return TEXT("Idle");
	case EGrpcConnectivityState::Connecting:       return TEXT("Connecting");
	case EGrpcConnectivityState::Ready:            return TEXT("Ready");
	case EGrpcConnectivityState::TransientFailure: return TEXT("TransientFailure");
	case EGrpcConnectivityState::Shutdown:         return TEXT("Shutdown");
	default:                                       return TEXT("Unknown");
	}
}

bool LexFromGrpcStatusInt(int32 WireValue, EGrpcStatus& OutStatus)
{
	if (WireValue >= static_cast<int32>(EGrpcStatus::Ok) && WireValue <= static_cast<int32>(EGrpcStatus::Unauthenticated))
	{
		OutStatus = static_cast<EGrpcStatus>(WireValue);
		return true;
	}
	return false;
}

EGrpcStatus GrpcStatusFromInt(int32 WireValue)
{
	EGrpcStatus Status = EGrpcStatus::Unknown;
	LexFromGrpcStatusInt(WireValue, Status);
	return Status;
}
}
