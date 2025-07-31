// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BaseBehaviors/BehaviorTargetInterfaces.h"
#include "ViewportInteraction.h"

#include "ViewportFOVInteraction.generated.h"

class UKeyInputBehavior;

/**
 * A viewport interaction used to change the camera Field of View using either keyboard inputs or the mouse wheel
 */
UCLASS(Transient)
class EDITORINTERACTIVETOOLSFRAMEWORK_API UViewportFOVInteraction
	: public UViewportInteraction
	, public IKeyInputBehaviorTarget
{
	GENERATED_BODY()

public:
	UViewportFOVInteraction();
	virtual ~UViewportFOVInteraction() override;

	//~ Begin IKeyInputBehaviorTarget
	virtual void OnKeyPressed(const FKey& InKeyID) override;
	virtual void OnKeyReleased(const FKey& InKeyID) override;
	virtual void OnForceEndCapture() override;
	//~ End IKeyInputBehaviorTarget

	//~ Begin UViewportInteraction
	virtual void Tick(float InDeltaTime) const override;
	virtual void Initialize(UViewportInteractionsBehaviorSource* const InViewportInteractionsBehaviorSource) override;
	//~ End UViewportInteraction

protected:
	//~ Begin UViewportInteractionBase
	virtual void OnCommandChordChanged() override;
	virtual TArray<TSharedPtr<FUICommandInfo>> GetCommands() const override;
	//~ End UViewportInteractionBase

	void UpdateKeyState(const FKey& InKeyID, bool bInIsPressed);
	TArray<FKey> GetKeys() const;
	TArray<FKey> GetNumpadKeys() const;

private:
	void OnMouseLookingChanged(bool bInIsMouseLooking);
	void ResetImpulse();

	bool bUseNumpadKey = true;
	float ZoomOutInImpulse = 0;

	TWeakObjectPtr<UKeyInputBehavior> KeyInputBehaviorWeak;
};
