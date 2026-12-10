// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VersePredictsUtils.h"
#include "IVersePredictsModule.h"

#if WITH_ENGINE
#include "WorldTickDriver.h"
#endif

bool FPredictedBool::IsClient()
{
	return VersePredicts().IsClientObject(MaybeOwner.Get());
}

bool FPredictedBool::Set(bool bValue)
{
#if WITH_ENGINE
	UObject* Owner = MaybeOwner.Get();
	if (Owner && UE::WorldTickDriver::IsResimulatingFrame(Owner->GetWorld()))
	{
		return false;
	}
#endif

	*this = bValue;
	return true;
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
		[this, CachedPredictedEpoch = Epoch]
		{
			if (CachedPredictedEpoch != Epoch)
			{
				// a newer local write or a server correction superseded this prediction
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

	ServerEpoch = NewServerEpoch;

	const EPredictionState Prediction = [&]
	{
		// The epoch magnitude is the version counter, so a server value carrying a lower version predates our newest write and must not overwrite it even when the two disagree.
		// At equal or newer server versions the server is authoritative.
		const int64 PredictedVersion = FMath::Abs(Epoch);
		const int64 ServerVersion = FMath::Abs(ServerEpoch);

		if (ServerVersion > PredictedVersion)
		{
			return EPredictionState::Behind;
		}
		else if (ServerVersion < PredictedVersion)
		{
			return EPredictionState::Ahead;
		}
		else if (Epoch != ServerEpoch)
		{
			return EPredictionState::Behind;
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

	// Ahead means the server acknowledged an earlier write, so the newest write's timer keeps its original deadline
	if (Prediction != EPredictionState::Ahead)
	{
		VersePredicts().ClientCancelTimer(ServerEchoTimer);
	}

	return Prediction;
}
