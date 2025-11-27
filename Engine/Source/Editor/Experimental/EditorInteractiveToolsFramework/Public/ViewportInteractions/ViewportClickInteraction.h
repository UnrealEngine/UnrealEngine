// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ViewportInteraction.h"
#include "BaseBehaviors/BehaviorTargetInterfaces.h"
#include "ViewportClickInteraction.generated.h"

#define UE_API EDITORINTERACTIVETOOLSFRAMEWORK_API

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
UCLASS(MinimalAPI, Abstract)
class UViewportClickInteraction
	: public UViewportInteraction
	, public IClickBehaviorTarget
{
	GENERATED_BODY()

public:
	UE_API UViewportClickInteraction();

	// ~Begin IClickBehaviorTarget
	UE_API virtual FInputRayHit IsHitByClick(const FInputDeviceRay& InClickPos) override;
	UE_API virtual void OnClicked(const FInputDeviceRay& InClickPos) override;
	// ~End IClickBehaviorTarget

	FKey MouseButton = EKeys::LeftMouseButton;

protected:
	/** Override this function to provide custom functionality */
	virtual void ProcessClick_Internal(const FViewportClick& InViewportClick, HHitProxy* InHitProxy, FSceneView& View) {}

	UE_API virtual FDeviceButtonState GetActiveMouseButtonState(const FInputDeviceState& Input);

	UE_API FKey GetMouseKey() const;
	UE_API virtual EInputEvent GetMouseEvent() const;

	TWeakObjectPtr<USingleClickInputBehavior> SingleClickInputBehaviorWeak;
};

#undef UE_API
