// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ViewportInteraction.h"
#include "BaseBehaviors/BehaviorTargetInterfaces.h"
#include "ViewportClickInteraction.generated.h"

namespace UE::InteractiveTools
{
enum class EViewportClickButton : uint8
{
	Left,
	Middle,
	Right
};
} 

class HHitProxy;
class USingleClickInputBehavior;
struct FViewportClick;

/**
 *
 */
UCLASS(Abstract)
class EDITORINTERACTIVETOOLSFRAMEWORK_API UViewportClickInteraction
	: public UViewportInteraction
	, public IClickBehaviorTarget
{
	GENERATED_BODY()

public:
	UViewportClickInteraction();

	// ~Begin IClickBehaviorTarget
	virtual FInputRayHit IsHitByClick(const FInputDeviceRay& InClickPos) override;
	virtual void OnClicked(const FInputDeviceRay& InClickPos) override;
	// ~End IClickBehaviorTarget

	FKey MouseButton = EKeys::LeftMouseButton;

protected:
	/** Override this function to provide custom functionality */
	virtual void ProcessClick_Internal(const FViewportClick& InViewportClick, HHitProxy* InHitProxy, FSceneView& View) {}

	virtual FDeviceButtonState GetActiveMouseButtonState(const FInputDeviceState& Input);

	FKey GetMouseKey() const;
	virtual EInputEvent GetMouseEvent() const;

	TWeakObjectPtr<USingleClickInputBehavior> SingleClickInputBehaviorWeak;
};
