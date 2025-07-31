// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BaseBehaviors/BehaviorTargetInterfaces.h"
#include "ViewportInteraction.h"

#include "ViewportCameraTranslateInteraction.generated.h"

class FUICommandInfo;
class UKeyInputBehavior;
struct FViewportClientNavigationHelper;

/**
 * A viewport interaction used to Translate the camera using keyboard inputs while the camera is being moved using the mouse
 */
UCLASS(Transient)
class EDITORINTERACTIVETOOLSFRAMEWORK_API UViewportCameraTranslateInteraction final
	: public UViewportInteraction
	, public IKeyInputBehaviorTarget
{
	GENERATED_BODY()

public:
	UViewportCameraTranslateInteraction();

	//~ Begin IKeyInputBehaviorTarget
	virtual void OnKeyPressed(const FKey& InKeyID) override;
	virtual void OnKeyReleased(const FKey& InKeyID) override;
	virtual void OnForceEndCapture() override;
	//~ End IKeyInputBehaviorTarget

	//~ Begin UViewportInteraction
	virtual void Tick(float InDeltaTime) const override;
	//~ End UViewportInteraction

protected:
	//~ Begin UViewportInteractionBase
	virtual void OnCommandChordChanged() override;
	virtual TArray<TSharedPtr<FUICommandInfo>> GetCommands() const override;
	//~ End UViewportInteractionBase

	void UpdateKeyState(const FKey& InKeyID, bool bInIsPressed);
	TArray<FKey> GetKeys() const;

private:
	TWeakObjectPtr<UKeyInputBehavior> KeyInputBehaviorWeak;

	bool bUseNumpadKey = true;

	float ForwardBackwardImpulse = 0.0f;
	float RightLeftImpulse = 0.0f;
	float WorldUpDownImpulse = 0.0f;
	float LocalUpDownImpulse = 0.0f;
};
