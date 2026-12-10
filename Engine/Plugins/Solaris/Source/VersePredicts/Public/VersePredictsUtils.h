// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VersePredictsTypes.h"

#define UE_API VERSEPREDICTS_API

/** Transpose Count elements of ElementSize bytes into ElementSize consecutive byte planes, or back. Source and Dest must not overlap. */
UE_API void PredictsByteShuffle(const uint8* Source, uint8* Dest, SIZE_T Count, SIZE_T ElementSize);
UE_API void PredictsByteUnshuffle(const uint8* Source, uint8* Dest, SIZE_T Count, SIZE_T ElementSize);

class FPredictedBool
{
public:
	// this class represents a server-authoritative client-predicted `bool` value

	using RollbackFuncType = TFunction<void()>;

	explicit FPredictedBool(TWeakObjectPtr<UObject> InOwner, RollbackFuncType InRollbackFunc)
		: MaybeOwner{::MoveTemp(InOwner)}, RollbackFunc{::MoveTemp(InRollbackFunc)}
	{
	}

	/**
	 * How our epoch compares to the one the server just reported, by version (epoch magnitude):
	 * Behind - the server is at a later version, or resolved our version to the opposite value
	 * InSync - the server has caught up to us and agrees
	 * Ahead  - we hold writes the server has not acknowledged yet
	 */
	enum class EPredictionState { Behind, InSync, Ahead };
	// Returns whether to apply the request; resimulation suppresses it, and repeated values still apply.
	UE_API bool Set(bool bValue);
	UE_API FPredictedBool& operator=(bool Rhs);
	UE_API EPredictionState OnServerValueChanged(int64 NewServerEpoch);

	static bool IsCorrect(EPredictionState State)
	{
		switch (State)
		{
		case EPredictionState::InSync:
		case EPredictionState::Ahead:
			return true;
		case EPredictionState::Behind:
		default:
			return false;
		}
	}

	explicit operator bool() const
	{
		return Epoch > 0;
	}


	int64 GetEpoch() const
	{
		return Epoch;
	}

	int64 GetServerEpoch() const
	{
		return ServerEpoch;
	}

private:
	UE_API bool IsClient();

	TWeakObjectPtr<UObject> MaybeOwner;
	RollbackFuncType RollbackFunc;
	int64 Epoch{-1};
	int64 ServerEpoch{-1};
	FVersePredictsTimer ServerEchoTimer;
};

#undef UE_API
