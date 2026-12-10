// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "GrpcCore/GrpcError.h"
#include "GrpcCore/GrpcStatus.h"
#include "Misc/TVariant.h"

namespace UE::Grpc
{
// The outcome of a (unary) RPC: either the typed response T or an FGrpcError. The variant order is
// FROZEN as <T, FGrpcError>. Default-constructed state is an Unknown error so a moved-from / unset
// result never claims to hold a response.
template <typename T>
struct TGrpcResult
{
	TVariant<T, FGrpcError> Value;

	TGrpcResult() : Value(TInPlaceType<FGrpcError>(), FGrpcError(EGrpcStatus::Unknown)) {}

	static TGrpcResult<T> MakeOk(T&& In)
	{
		TGrpcResult<T> Result;
		Result.Value.template Emplace<T>(MoveTemp(In));
		return Result;
	}

	static TGrpcResult<T> MakeOk(const T& In)
	{
		TGrpcResult<T> Result;
		Result.Value.template Emplace<T>(In);
		return Result;
	}

	static TGrpcResult<T> MakeError(FGrpcError In)
	{
		TGrpcResult<T> Result;
		Result.Value.template Emplace<FGrpcError>(MoveTemp(In));
		return Result;
	}

	bool IsOk() const    { return Value.template IsType<T>(); }
	bool IsError() const { return Value.template IsType<FGrpcError>(); }

	T& GetResponse()             { return Value.template Get<T>(); }
	const T& GetResponse() const { return Value.template Get<T>(); }

	const FGrpcError& GetError() const { return Value.template Get<FGrpcError>(); }

	// Ok when holding a response; otherwise the held error's status.
	EGrpcStatus GetStatus() const
	{
		return IsOk() ? EGrpcStatus::Ok : GetError().Status;
	}
};

// FROZEN public spelling used by generated stubs.
template <typename T>
using FGrpcResult = TGrpcResult<T>;
}
