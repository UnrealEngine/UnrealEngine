// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ITweenFunction.h"
#include "KeyBlendingAbstraction.h"

namespace UE::TweeningUtilsEditor
{
/** Evaluates a blend function that is identified by EBlendFunction. */
class FBuiltInTweenFunction : public ITweenFunction
{
public:

	explicit FBuiltInTweenFunction(EBlendFunction InBlendFunction) : BlendFunction(InBlendFunction) {}

	EBlendFunction GetBlendFunction() const { return BlendFunction; }
	void SetBlendFunction(EBlendFunction InValue) { BlendFunction = InValue; }
	
	//~ Begin ITweenFunction Interface
	virtual double Blend(const TweeningUtils::FKeyBlendInfo& InBlendInfo) const override { return EvaluateBlend(BlendFunction, InBlendInfo); }
	//~ End ITweenFunction Interface

private:

	EBlendFunction BlendFunction;
};
}
