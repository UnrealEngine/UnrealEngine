// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "ViewportInteractor.h"
#include "MouseCursorInteractor.generated.h"

#define UE_API VIEWPORTINTERACTION_API

/**
 * Viewport interactor for a mouse cursor
 */
UCLASS(MinimalAPI)
class UMouseCursorInteractor : public UViewportInteractor
{
	GENERATED_BODY()

public:

	/** Default constructor. */
	UE_API UMouseCursorInteractor();

	/** Initialize default values */
	UE_API void Init();

	// ViewportInteractor overrides
	UE_API virtual void PollInput() override;
	UE_API virtual bool IsModifierPressed() const override;

protected:

	UE_API virtual bool AllowLaserSmoothing() const;

private:

	/** Whether the control key was pressed the last time input was polled */
	bool bIsControlKeyPressed;

};

#undef UE_API
