// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VersePredictsTypes.h"

#define UE_API VERSEPREDICTS_API

class FPredictedBool
{
public:
	// this class represents a server-authoritative client-predicted `bool` value

	using RollbackFuncType = TFunction<void()>;

	explicit FPredictedBool(TWeakObjectPtr<UObject> InOwner, RollbackFuncType InRollbackFunc)
		: MaybeOwner{::MoveTemp(InOwner)}, RollbackFunc{::MoveTemp(InRollbackFunc)}
	{
	}

	enum class EPredictionState { Behind, InSync, Ahead };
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
