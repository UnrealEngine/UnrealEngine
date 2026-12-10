// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"

namespace BandwidthHelpers
{
	// Incrementer function to manage uint64 rollover
	inline uint64 SafeIncrementForUInt64(const uint64 Base, const uint64 Increase)
	{
		if (Base <= TNumericLimits<uint64>::Max() - Increase)
		{
			// adding is within or at numerical max
			return Base + Increase;
		}
		else
		{
			// adding the average would take us outside the max, so we are capping
			return TNumericLimits<uint64>::Max();
		}
	}
}

struct FBandwidthMeasurementResult
{
	bool bValid = false;

	// value that gets recorded + broadcast
	uint64 BytesPerSecond = 0;

	// SLoPS [Rmin, Rmax]
	TOptional<TPair<uint64, uint64>> RangeBytesPerSecond;   
	TOptional<TPair<uint64, uint64>> GreyRegionBytesPerSecond;

	// data cost of this run
	uint64 BytesConsumed = 0;
	double DurationSeconds = 0.0;
	FName  MethodName;

	// "Converged", "Timeout", "Denied", ...
	FString TerminationReason;
};

class IBandwidthMeasurementMethod
{
public:
	using FOnMeasurementComplete = TFunction<void(const FBandwidthMeasurementResult&)>;

	virtual ~IBandwidthMeasurementMethod() = default;

	virtual FName GetName() const = 0;

	// e.g. SLoPS requires a DS connection
	virtual bool  IsAvailable() const = 0;

	virtual bool  Start(FOnMeasurementComplete&& OnDone) = 0;
	virtual void  Cancel() = 0;
	virtual bool  IsRunning() const = 0;
	virtual float GetTimeNeeded() const = 0;
};