// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/ContiguousKeyMapping.h"
#include "Templates/SharedPointer.h"
#include "TweenModel.h"

namespace UE::TweeningUtilsEditor
{
	class ITweenFunction;
}

class FCurveEditor;

namespace UE::TweeningUtilsEditor
{
/** Base class for models that want to implement BlendValues based off of some injectable ITweenFunction. */
class FFunctionBasedTweenModel : public FTweenModel
{
public:

	explicit FFunctionBasedTweenModel(const TSharedRef<ITweenFunction>& InTweenFunction) : TweenFunction(InTweenFunction) {}

	void SetTweenFunction(const TSharedRef<ITweenFunction>& InTweenFunction) { TweenFunction = InTweenFunction; }
	const TSharedRef<ITweenFunction>& GetTweenFunction() const { return TweenFunction; }
	
private:

	/** The tween function the sub-class will use for blending. */
	TSharedRef<ITweenFunction> TweenFunction;
};
}

