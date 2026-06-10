// Copyright Epic Games, Inc. All Rights Reserved.

#include "VersePredictsUtils.h"
#include "IVersePredictsModule.h"

bool FPredictedBool::IsClient()
{
	return VersePredicts().IsClientObject(MaybeOwner.Get());
}

FPredictedBool& FPredictedBool::operator=(bool Rhs)
{
	Epoch = FMath::Abs(Epoch) + 1;
	if (!Rhs)
	{
		Epoch = -Epoch;
	}

	if (!IsClient())
	{
		ServerEpoch = Epoch;
		return *this;
	}

	VersePredicts().ClientCancelTimer(ServerEchoTimer);
	ServerEchoTimer = VersePredicts().ClientStartConfirmationTimer(
		MaybeOwner,
		[this, CachedServerEpoch = ServerEpoch]
		{
			if (CachedServerEpoch != ServerEpoch)
			{
				// we got a server epoch update while the timer was ticking; ignore
				return;
			}

			const bool bPrevValue{*this};
			Epoch = ServerEpoch;
			if (bPrevValue != bool{*this})
			{
				RollbackFunc();
			}
		});

	return *this;
}

FPredictedBool::EPredictionState FPredictedBool::OnServerValueChanged(int64 NewServerEpoch)
{
	if (!IsClient())
	{
		Epoch = NewServerEpoch;
		ServerEpoch = NewServerEpoch;
		return EPredictionState::InSync;
	}

	VersePredicts().ClientCancelTimer(ServerEchoTimer);

	ServerEpoch = NewServerEpoch;

	const EPredictionState Prediction = [&]
	{
		if (FMath::Sign(Epoch) != FMath::Sign(ServerEpoch) || FMath::Abs(Epoch) < FMath::Abs(ServerEpoch))
		{
			return EPredictionState::Behind;
		}
		else if (FMath::Abs(ServerEpoch) < FMath::Abs(Epoch))
		{
			return EPredictionState::Ahead;
		}
		else
		{
			return EPredictionState::InSync;
		}
	}();

	if (!IsCorrect(Prediction))
	{
		Epoch = ServerEpoch;
	}

	return Prediction;
}
