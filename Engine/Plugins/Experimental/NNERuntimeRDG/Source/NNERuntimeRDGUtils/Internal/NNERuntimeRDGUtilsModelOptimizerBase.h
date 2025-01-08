// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"
#include "NNERuntimeRDGUtilsModelOptimizer.h"
#include "NNERuntimeRDGUtilsModelOptimizerInterface.h"
#include "Templates/SharedPointer.h"

struct FNNEModelRaw;

namespace UE::NNERuntimeRDGUtils::Internal
{
class FModelValidatorONNX : public IModelValidator
{
public:
	virtual FString GetName() const override;
	virtual bool ValidateModel(const FNNEModelRaw& InputModel, const FOptimizerOptionsMap& Options) const override;
};

class FModelOptimizerBase : public IModelOptimizer
{
protected:
	FModelOptimizerBase() {}
	TArray<TSharedPtr<IModelOptimizerPass>> OptimizationPasses;
	TArray<TSharedPtr<IModelValidator>> Validators;

	bool IsModelValid(const FNNEModelRaw& ModelToValidate, const FOptimizerOptionsMap& Options);
	bool ApplyAllPassesAndValidations(FNNEModelRaw& OptimizedModel, const FOptimizerOptionsMap& Options);

public:
	virtual void AddOptimizationPass(TSharedPtr<IModelOptimizerPass> ModelOptimizerPass) override;
	virtual void AddValidator(TSharedPtr<IModelValidator> ModelValidator) override;
	virtual bool Optimize(const FNNEModelRaw& InputModel, FNNEModelRaw& OptimizedModel, const FOptimizerOptionsMap& Options) override;
};

} // namespace UE::NNERuntimeRDGUtils::Internal
