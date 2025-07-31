// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BaseBehaviors/BehaviorTargetInterfaces.h"
#include "ViewportInteraction.h"

#include "ViewportCameraRotateInteraction.generated.h"

class UKeyInputBehavior;
struct FViewportClientNavigationHelper;

/**
 * A viewport interaction to Rotate the camera using keyboard inputs. Only works while the camera is being controlled using the mouse
 */
UCLASS(Transient)
class EDITORINTERACTIVETOOLSFRAMEWORK_API UViewportCameraRotateInteraction final
	: public UViewportInteraction
	, public IKeyInputBehaviorTarget
{
	GENERATED_BODY()

public:
	UViewportCameraRotateInteraction();

	//~ Begin IKeyInputBehaviorTarget
	virtual void OnKeyPressed(const FKey& InKeyID) override;
	virtual void OnKeyReleased(const FKey& InKeyID) override;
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

	float RotatePitchImpulse = 0.0f;
	float RotateYawImpulse = 0.0f;
};
