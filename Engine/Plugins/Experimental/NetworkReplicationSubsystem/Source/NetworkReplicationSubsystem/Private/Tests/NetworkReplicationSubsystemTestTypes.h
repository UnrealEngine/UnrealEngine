// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Net/NetworkMetricsDatabase.h"
#include "Net/NetworkMetricsMutators.h"
#include "Templates/Function.h"
#include "UObject/Object.h"

#include "NetworkReplicationSubsystemTestTypes.generated.h"

/** A mutator for UNetworkReplicationSubsystem tests that sums a metric over every frame it processes: Int64 for an integer metric, Float for a float one. */
USTRUCT()
struct FNetworkMetricsSubsystemTestSumMutator : public FNetworkMetricsMutator
{
	GENERATED_BODY()

public:
	virtual void ProcessFrame(const UE::Net::FNetworkMetricSnapshot& Snapshot) override
	{
		for (const UE::Net::FNetworkMetric<int64>& Metric : Snapshot.MetricInts)
		{
			Sum += Metric.Value;
		}

		for (const UE::Net::FNetworkMetric<float>& Metric : Snapshot.MetricFloats)
		{
			FloatSum += Metric.Value;
			bSawFloat = true;
		}
	}

	virtual void Reset() override
	{
		Sum = 0;
		FloatSum = 0.0;
		bSawFloat = false;
	}

	virtual FValueVariant GetValue() const override
	{
		if (bSawFloat)
		{
			// Summing a float metric that can be FLT_MAX, like MinPing with no connections, can exceed the float range.
			const double Total = FMath::Clamp(static_cast<double>(Sum) + FloatSum, -static_cast<double>(TNumericLimits<float>::Max()), static_cast<double>(TNumericLimits<float>::Max()));
			return FValueVariant(TInPlaceType<float>(), static_cast<float>(Total));
		}

		return FValueVariant(TInPlaceType<int64>(), Sum);
	}

	virtual TArrayView<const FName> GetAllMetricNames() const override
	{
		return MakeConstArrayView(&MetricName, 1);
	}

	/** The metric to sum. */
	UPROPERTY(Config, meta = (PythonReadWrite))
	FName MetricName;

private:
	virtual FName GetNameInternal() const override
	{
		return FName(MetricName.ToString() + TEXT("Sum"));
	}

	int64 Sum = 0;
	double FloatSum = 0.0;
	bool bSawFloat = false;
};

/** A mutator for UNetworkReplicationSubsystem tests that reports an integer metric's value on the last frame it processed. */
USTRUCT()
struct FNetworkMetricsSubsystemTestLastMutator : public FNetworkMetricsMutator
{
	GENERATED_BODY()

public:
	virtual void ProcessFrame(const UE::Net::FNetworkMetricSnapshot& Snapshot) override
	{
		for (const UE::Net::FNetworkMetric<int64>& Metric : Snapshot.MetricInts)
		{
			Last = Metric.Value;
		}
	}

	virtual void Reset() override
	{
		Last = 0;
	}

	virtual FValueVariant GetValue() const override
	{
		return FValueVariant(TInPlaceType<int64>(), Last);
	}

	virtual TArrayView<const FName> GetAllMetricNames() const override
	{
		return MakeConstArrayView(&MetricName, 1);
	}

	/** The integer metric to report the last value of. */
	UPROPERTY(Config, meta = (PythonReadWrite))
	FName MetricName;

private:
	virtual FName GetNameInternal() const override
	{
		return FName(MetricName.ToString() + TEXT("Last"));
	}

	int64 Last = 0;
};

/** Runs a callback when an async function result completes, since OnCompleted only takes dynamic delegates. */
UCLASS(Transient)
class UNetworkReplicationSubsystemTestCompletionHandler : public UObject
{
	GENERATED_BODY()

public:
	/** Binds this handler to Result's OnCompleted. */
	void Listen(UAsyncFunctionResult* Result)
	{
		Result->OnCompleted.AddDynamic(this, &UNetworkReplicationSubsystemTestCompletionHandler::HandleCompleted);
		Result->BroadcastOnCompletedIfComplete();
	}

	TFunction<void(UAsyncFunctionResult*)> OnCompleted;

	int32 NumCompletions = 0;

private:
	UFUNCTION()
	void HandleCompleted(UAsyncFunctionResult* Result)
	{
		++NumCompletions;
		if (OnCompleted)
		{
			OnCompleted(Result);
		}
	}
};
