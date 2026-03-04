// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Internationalization/Text.h"
#include "Misc/DateTime.h"

namespace UE::AnimGen::Editor
{
	enum class ETrainingStatus : uint8
	{
		NotStarted = 0,
		Preparing = 1,
		Training = 2,
		Done = 3,
	};

	struct ITrainingModel
	{
		virtual void Retrain() {}
		virtual void FineTune() {}
		virtual void Distill() {}
		virtual void Stop() {}
		virtual bool IsEmpty() const { return true; }
		virtual bool IsTraining() const { return false; }
		virtual bool SupportsDistill() const { return false; }
		virtual bool SupportsFinetune() const { return false; }
		virtual int32 GetIterationNum() const { return 0; }
		virtual int32 GetMaxIterationNum() const { return 0; }
		virtual ETrainingStatus GetTrainingStatus() const { return ETrainingStatus::NotStarted; }
		virtual float GetTrainingLoss() const { return 0.0f; }
		virtual FText GetErrorMessage() const { return FText(); }
		virtual TOptional<FTimespan> GetEstimateTimeRemaining() const { return TOptional<FTimespan>(); };
	};
}