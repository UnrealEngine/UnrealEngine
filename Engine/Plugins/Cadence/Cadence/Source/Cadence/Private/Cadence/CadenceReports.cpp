// Copyright Epic Games, Inc. All Rights Reserved.

#include "Cadence/CadenceReports.h"

#include "HAL/IConsoleManager.h"

namespace UE::Cadence::Reports
{
	static TAutoConsoleVariable<int32> CVarCadenceReports(
		TEXT("cadence.Debug.Reports"),
		0,
		TEXT("1 = broadcast UE::Cadence::Reports: each authoritative state a client compares with its prediction (position and rotation\n")
		TEXT("error, or whether opaque state matched) and each game-thread resim (rewind frame, frames replayed, CPU time). 0 = off."),
		ECVF_Default);

	bool IsEnabled()
	{
		return CVarCadenceReports.GetValueOnGameThread() != 0;
	}

	FOnCorrection& OnCorrection()
	{
		static FOnCorrection Delegate;
		return Delegate;
	}

	FOnResim& OnResim()
	{
		static FOnResim Delegate;
		return Delegate;
	}

	void BroadcastCorrection(const FCadenceCorrectionReport& Report)
	{
		if (IsEnabled())
		{
			OnCorrection().Broadcast(Report);
		}
	}

	void BroadcastResim(const FCadenceResimReport& Report)
	{
		if (IsEnabled())
		{
			OnResim().Broadcast(Report);
		}
	}
}
