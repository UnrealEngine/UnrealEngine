// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PreflightData.generated.h"

UENUM()
enum class EPreflightOutcome : uint8
{
	Unspecified = 0,
	Failure,
	Warnings,
	Success
};

UENUM()
enum class EPreflightState : uint8
{
	Unspecified = 0,
	Ready,
	Running,
	Skipped,
	Completed
};

template<typename PreflightEnum>
PreflightEnum ParsePreflightEnum(const FString& String)
{
	UEnum* PreflightOutcomeEnum = StaticEnum<PreflightEnum>();
	check(PreflightOutcomeEnum);

	int64 EnumValue = PreflightOutcomeEnum->GetValueByNameString(String);
	return (PreflightEnum)(EnumValue >= 0 ? EnumValue : 0);
}

USTRUCT()
struct FPreflightResultData
{
	GENERATED_BODY()

	UPROPERTY()
	EPreflightState State = EPreflightState::Unspecified;
	UPROPERTY()
	EPreflightOutcome Outcome = EPreflightOutcome::Unspecified;
	UPROPERTY()
	TArray<FString> Errors;

	bool WasSuccessful() const
	{
		return State == EPreflightState::Completed && Outcome == EPreflightOutcome::Success && Errors.Num() == 0;
	}

	bool operator==(const FPreflightResultData& Other) const
	{
		return State == Other.State && Outcome == Other.Outcome;
	}

	bool operator!=(const FPreflightResultData& Other) const
	{
		return !(*this == Other);
	}
};

USTRUCT()
struct FPFStep
{
	GENERATED_BODY()
				
	UPROPERTY()
	FString ID;
	UPROPERTY()
	FString State;
	UPROPERTY()
	FString Outcome;
	UPROPERTY()
	FString Error;
	UPROPERTY()
	FString RetryByUser;
	UPROPERTY()
	FString Name;


	bool operator==(const FPFStep& other) const = default;
	bool operator!=(const FPFStep& other) const = default;
};

USTRUCT()
struct FPFBatch
{
	GENERATED_BODY()

	UPROPERTY()
	FString ID;
	UPROPERTY()
	FString State;
	UPROPERTY()
	TArray<FPFStep> Steps;


	bool operator==(const FPFBatch& other) const = default;
	bool operator!=(const FPFBatch& other) const = default;
};

USTRUCT()
struct FPFReport
{
	GENERATED_BODY()

	UPROPERTY()
	FString Name;
	UPROPERTY()
	FString Placement;
	UPROPERTY()
	FString Content;


	bool operator==(const FPFReport& other) const = default;
	bool operator!=(const FPFReport& other) const = default;
};

USTRUCT()
struct FPreflightData
{
	GENERATED_BODY()
	
	UPROPERTY()
	FString ID;
	UPROPERTY()
	FString Name;
	UPROPERTY()
	FString TemplateId;
	UPROPERTY()
	FDateTime CreateTime;
	UPROPERTY()
	FDateTime UpdateTime;
	UPROPERTY()
	TArray<FPFBatch> Batches;
	UPROPERTY()
	FString State;
	UPROPERTY()
	TArray<FPFReport> Reports;

	FPreflightResultData CachedResults;

	void RecalculateCachedResults()
	{
		CachedResults = FPreflightResultData();

		TMap<EPreflightState, int32> StateCounts;
		TMap<EPreflightOutcome, int32> OutcomeCounts;
		int32 NumWorkSteps = 0;
		for (const FPFBatch& Batch : Batches)
		{
			for (const FPFStep& Step : Batch.Steps)
			{
				if (!Step.RetryByUser.IsEmpty())
				{
					// This step has been retried. Ignore it.
					continue;
				}

				if (Step.Name != TEXT("Setup Build"))
				{
					NumWorkSteps++;
				}

				StateCounts.FindOrAdd(ParsePreflightEnum<EPreflightState>(Step.State), 0)++;
				OutcomeCounts.FindOrAdd(ParsePreflightEnum<EPreflightOutcome>(Step.Outcome), 0)++;

				if (!Step.Error.IsEmpty() && Step.Error != "None")
				{
					CachedResults.Errors.Add(Step.Error);
				}
			}
		}

		// Build the results.
		const bool bAnyStepsFinished = StateCounts.Contains(EPreflightState::Completed) || StateCounts.Contains(EPreflightState::Skipped);
		const bool bNoUnfinishedSteps = !StateCounts.Contains(EPreflightState::Running) && !StateCounts.Contains(EPreflightState::Ready);
		// Check overall job state completion in case the Setup Build step is the only step
		const bool bJobComplete = State.IsEmpty() ? bAnyStepsFinished : State == TEXT("Complete");
		CachedResults.State = (bJobComplete && bNoUnfinishedSteps) ? EPreflightState::Completed : EPreflightState::Running;
		CachedResults.Outcome = EPreflightOutcome::Unspecified;

		if (CachedResults.State == EPreflightState::Completed)
		{
			auto testOutcome = [this, &OutcomeCounts](EPreflightOutcome OutcomeToTest)
			{
				if (OutcomeCounts.Contains(OutcomeToTest) && OutcomeCounts[OutcomeToTest] > 0)
				{
					CachedResults.Outcome = OutcomeToTest;
				}
			};

			// Override the outcome from the steps in this order.
			testOutcome(EPreflightOutcome::Success);
			testOutcome(EPreflightOutcome::Warnings);
			testOutcome(EPreflightOutcome::Failure);
			testOutcome(EPreflightOutcome::Unspecified);

			if (NumWorkSteps == 0)
			{
				// A job that never ran anything beyond graph setup (e.g. aborted during setup) validated nothing.
				CachedResults.Outcome = EPreflightOutcome::Failure;
				CachedResults.Errors.Add(TEXT("Preflight completed without running any compile or validation steps, it was likely aborted during setup. Run a new preflight."));
			}
		}
	}

	bool ContainsStep(const FString& InNameSubstring, bool bRequireSuccess = true) const
	{
		for (const FPFBatch& Batch : Batches)
		{
			for (const FPFStep& Step : Batch.Steps)
			{
				// This step has been retried, the retry is a separate entry. Ignore it.
				if (!Step.RetryByUser.IsEmpty() || !Step.Name.Contains(InNameSubstring, ESearchCase::IgnoreCase))
				{
					continue;
				}

				// Horde reports Outcome Success on steps it never ran, so the state is what says it executed
				if (ParsePreflightEnum<EPreflightState>(Step.State) != EPreflightState::Completed)
				{
					continue;
				}

				if (!bRequireSuccess)
				{
					return true;
				}

				const EPreflightOutcome StepOutcome = ParsePreflightEnum<EPreflightOutcome>(Step.Outcome);
				if (StepOutcome == EPreflightOutcome::Success || StepOutcome == EPreflightOutcome::Warnings)
				{
					return true;
				}
			}
		}

		return false;
	}

	// Horde publishes reports as a flat list keyed only by name, and other producers share it.
	const FString* FindReportContent(const FString& InReportName) const
	{
		const FPFReport* Found = Reports.FindByPredicate([&InReportName](const FPFReport& InReport) { return InReport.Name.Equals(InReportName, ESearchCase::IgnoreCase); });
		return Found != nullptr ? &Found->Content : nullptr;
	}


	bool operator==(const FPreflightData& other) const = default;
	bool operator!=(const FPreflightData& other) const = default;
};

USTRUCT()
struct FPreflightList
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FPreflightData> PreflightList;

	void Initialize()
	{
		for(FPreflightData& PFData : PreflightList)
		{
			PFData.RecalculateCachedResults();
		}
	}

	bool operator==(const FPreflightList& other) const = default;
	bool operator!=(const FPreflightList& other) const = default;
};

using FOnPreflightDataUpdated = TMulticastDelegate<void(const TUniquePtr<FPreflightList>&, const TMap<FString, FPreflightData>&)>;
