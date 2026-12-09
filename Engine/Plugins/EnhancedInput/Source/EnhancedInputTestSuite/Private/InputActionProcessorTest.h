// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EnhancedPlayerInput.h"
#include "Templates/Function.h"
#include "UObject/ObjectKey.h"

#include "InputActionProcessorTest.generated.h"

/** Processes chosen actions through UEnhancedPlayerInput's processing hooks, registered per action as a subclass in a game would. */
UCLASS(Transient, hidedropdown, NotBlueprintable, NotBlueprintType)
class UInputTestProcessingPlayerInput : public UEnhancedPlayerInput
{
	GENERATED_BODY()

public:
	struct FProcessor
	{
		TFunction<FInputActionValue(const UInputAction& Action, const FInputActionValue& Value)> ProcessValue;
		TFunction<float(const UInputAction& Action, float ElapsedTime)> ProcessElapsedTime;
	};

	void SetProcessor(const UInputAction* Action, FProcessor Processor)
	{
		RestoreUnprocessedElapsedTimes(Action);
		Processors.Add(FObjectKey(Action), MoveTemp(Processor));
	}

	void ClearProcessor(const UInputAction* Action)
	{
		if (Processors.Remove(FObjectKey(Action)) > 0)
		{
			RestoreUnprocessedElapsedTimes(Action);
		}
	}

protected:
	virtual bool HasActionProcessing() const override
	{
		return !Processors.IsEmpty();
	}

	virtual FActionProcessing GetActionProcessing(const UInputAction& Action) const override
	{
		FActionProcessing Processing;
		if (const FProcessor* Processor = Processors.Find(FObjectKey(&Action)))
		{
			Processing.bValue = static_cast<bool>(Processor->ProcessValue);
			Processing.bElapsedTime = static_cast<bool>(Processor->ProcessElapsedTime);
		}
		return Processing;
	}

	virtual FInputActionValue ProcessModifiedActionValue(const UInputAction& Action, const FInputActionValue& Value) const override
	{
		const FProcessor* Processor = Processors.Find(FObjectKey(&Action));
		return (Processor && Processor->ProcessValue) ? Processor->ProcessValue(Action, Value) : Value;
	}

	virtual float ProcessActionElapsedTime(const UInputAction& Action, float ElapsedTime) const override
	{
		const FProcessor* Processor = Processors.Find(FObjectKey(&Action));
		return (Processor && Processor->ProcessElapsedTime) ? Processor->ProcessElapsedTime(Action, ElapsedTime) : ElapsedTime;
	}

private:
	TMap<FObjectKey, FProcessor> Processors;
};
