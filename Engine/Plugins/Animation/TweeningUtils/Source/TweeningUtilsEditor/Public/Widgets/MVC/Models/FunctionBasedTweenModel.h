// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "TweenModel.h"

class FCurveEditor;

namespace UE::TweeningUtilsEditor
{
class ITweenFunction;
	
/** Base class for models that want to implement BlendValues based off of some injectable ITweenFunction. */
class FFunctionBasedTweenModel : public FTweenModel
{
public:

	explicit FFunctionBasedTweenModel(const ITweenFunction& InInitialFunction UE_LIFETIMEBOUND) : TweenFunction(&InInitialFunction) {}

	/** Sets the tween function. You are responsible to make sure it outlives this model. */
	virtual void SetTweenFunction(const ITweenFunction& InTweenFunction UE_LIFETIMEBOUND) { TweenFunction = &InTweenFunction; }
	const ITweenFunction& GetTweenFunction() const { return *TweenFunction; }
	
private:

	/** The tween function the sub-class will use for blending. You are responsible to make sure it outlives this model. */
	const ITweenFunction* TweenFunction;
};
}

