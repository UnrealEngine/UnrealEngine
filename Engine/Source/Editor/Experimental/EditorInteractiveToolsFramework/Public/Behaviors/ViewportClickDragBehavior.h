// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MultiButtonClickDragBehavior.h"
#include "Framework/Commands/InputChord.h"
#include "Framework/Commands/UICommandInfo.h"
#include "ViewportClickDragBehavior.generated.h"

class IViewportClickDragBehaviorTarget
{
public:
	virtual ~IViewportClickDragBehaviorTarget() = default;

	/**
	 * Test if target can begin click-drag interaction at this point
	 * @param PressPos device position/ray at click point
	 * @return hit information at this point
	 */
	virtual FInputRayHit CanBeginClickDragSequence(const FInputDeviceRay& PressPos) = 0;

	/**
	 * Notify Target that capture has started
	 * @param InClickPressPos device position/ray at click press point
	 */
	virtual void OnBeginCapture(const FInputDeviceRay& InClickPressPos) {}

	/**
	 * Notify Target that drag has started
	 * @param InDragStartPos device position/ray at drag start point
	 */
	virtual void OnDragStart(const FInputDeviceRay& InDragStartPos) = 0;

	/**
	 * Notify Target that input position has changed
	 * @param DragPos device position/ray at click point
	 */
	virtual void OnDrag(const FInputDeviceRay& DragPos) = 0;

	/**
	 * Notify Target that drag has ended
	 * @param InDragEndPos device position/ray at drag end point
	 */
	virtual void OnDragEnd(const FInputDeviceRay& InDragEndPos) = 0;

	/**
	 * Notify Target button state has changed
	 * @param InInputDeviceState current device position/ray
	 */
	virtual void OnStateUpdated(const FInputDeviceState& InInputDeviceState) = 0;

	/**
	 * Notify Target that click-drag sequence has been explicitly terminated (eg by escape key)
	 */
	virtual void OnTerminateDragSequence() = 0;

	/**
	 * Notify Target that capture is ending
	 */
	virtual void OnForceEndCapture()
	{
	}
};

namespace UE::Editor::ViewportInteractions
{
	struct FButtonBinding
	{
		FButtonBinding(const FKey& InButton)
			: Chord(InButton)
			, Command(nullptr)
		{}
		
		FButtonBinding(const TSharedPtr<FUICommandInfo>& InCommand)
			: Chord()
			, Command(InCommand)
		{}
		
		FButtonBinding(const FButtonBinding& InBinding) = default;
	
		FInputChord Chord;
		TWeakPtr<FUICommandInfo> Command;
		
		// TODO: These could be a flag-based enum, or just bitwise values
		/** This button must be down for the behavior begin capture. */
		bool bRequiredToStart = true;
		/** If any binding is set to true, the behavior can capture when this button is pressed and all required buttons are active. */
		bool bTriggersStart = false;
		/** This button must be down for the behavior to continue capture. Should be a subset of bRequiredToStart. */
		bool bRequiredToContinue = true;
		
		FButtonBinding& TriggersStart(bool bTriggers = true)
		{
			bTriggersStart = bTriggers;
			return *this;
		}
		
		FButtonBinding& Required(bool bRequired = true)
		{
			bRequiredToContinue = bRequired;
			bRequiredToStart = bRequired;
			return *this;
		}
		
		FButtonBinding& RequiredToStart(bool bRequired = true)
		{
			bRequiredToStart = bRequired;
			return *this;
		}
		
		FButtonBinding& RequiredToContinue(bool bRequired = true)
		{
			bRequiredToContinue = bRequired;
			return *this;
		}
	};
}

/**
 * A behavior dedicated to Viewport Drag Interactions, directly supporting threshold-based capture.
 * It can be used when capture stealing e.g. a single click behavior. The
 * IViewportClickDragBehaviorTarget of this behavior will receive OnDragStart and OnDragEnd when drag
 * starts/ends, and not on actual button press/release
 */
UCLASS(MinimalAPI)
class UViewportClickDragBehavior : public UInputBehavior
{
	GENERATED_BODY()
public:

	enum class EInputStage
	{
		/** Where the behavior has not yet started. */
		Start,
		/** Where the behavior has started and needs to validate that it can continue. */
		Continue
	};

	EDITORINTERACTIVETOOLSFRAMEWORK_API void Initialize(IViewportClickDragBehaviorTarget* InTarget);

	/**
	 * Set the priority this Drag Behavior will return from GetPriority once the current interaction is confirmed to be a drag.
	 * Should be higher than its DefaultPriority, and higher than the priority of any other behavior it wants to steal capture from
	 */
	EDITORINTERACTIVETOOLSFRAMEWORK_API void SetDragConfirmedPriority(FInputCapturePriority InDragConfirmedPriority);

	EDITORINTERACTIVETOOLSFRAMEWORK_API virtual FInputCapturePriority GetPriority() override;

	EDITORINTERACTIVETOOLSFRAMEWORK_API virtual FInputCaptureRequest WantsCapture(const FInputDeviceState& InputState) override;
	EDITORINTERACTIVETOOLSFRAMEWORK_API virtual FInputCaptureUpdate BeginCapture(
		const FInputDeviceState& InputState, EInputCaptureSide eSide
	) override;
	EDITORINTERACTIVETOOLSFRAMEWORK_API virtual FInputCaptureUpdate UpdateCapture(
		const FInputDeviceState& InputState, const FInputCaptureData& CaptureData
	) override;
	EDITORINTERACTIVETOOLSFRAMEWORK_API virtual void ForceEndCapture(const FInputCaptureData& CaptureData) override;

	EDITORINTERACTIVETOOLSFRAMEWORK_API void SetBindings(const TArray<UE::Editor::ViewportInteractions::FButtonBinding>& InBindings);

	/** @return current 3D world ray and optional 2D position for Target Device */
	EDITORINTERACTIVETOOLSFRAMEWORK_API virtual FInputDeviceRay GetDeviceRay(const FInputDeviceState& InInputDeviceState);

	EDITORINTERACTIVETOOLSFRAMEWORK_API virtual const FVector2D& GetMousePosition(const FInputDeviceState& InInputDeviceState) const;

	EDITORINTERACTIVETOOLSFRAMEWORK_API virtual bool UsesUnboundedCursor() const;

	/**
	 * Call to set the default unbounded cursor attribute.
	 */
	EDITORINTERACTIVETOOLSFRAMEWORK_API void SetUsesUnboundedCursor(TAttribute<bool> InUsesUnboundedCursor);

	bool IsDragging() const { return bDragging; }

protected:

	static void ProcessBinding(EInputStage Stage, const FInputDeviceState& InputDeviceState, const UE::Editor::ViewportInteractions::FButtonBinding& Binding, int32& OutComplexity, bool& bOutTrigger);
	static void ProcessBindingChord(EInputStage Stage, const FInputDeviceState& InputDeviceState, const UE::Editor::ViewportInteractions::FButtonBinding& Binding, const FInputChord& Chord, int32& OutComplexity, bool& bOutTrigger);

	int32 GetBindingComplexity(EInputStage Stage, const FInputDeviceState& InputDeviceState);
	bool DidAnyBindingStateChange(const FInputDeviceState& InputDeviceState) const;

	EDITORINTERACTIVETOOLSFRAMEWORK_API virtual void OnDragStartInternal(const FInputDeviceState& InputState);
	EDITORINTERACTIVETOOLSFRAMEWORK_API virtual void OnClickDragInternal(
		const FInputDeviceState& InputState, const FInputCaptureData& Data
	);
	EDITORINTERACTIVETOOLSFRAMEWORK_API virtual void OnDragEndInternal(
		const FInputDeviceState& InputState, const FInputCaptureData& Data
	);

	virtual void OnStateUpdatedInternal(const FInputDeviceState& InInputDeviceState);
	
	/** Distance after which a drag is considered such */
	float ClickDistanceThreshold = 2.0f;
	
	bool HasMovedEnoughForDrag() const;
	
	/** Cached cursor position */
	FVector2D MouseDownPosition;

	TOptional<float> MouseTraveledDistance;

	/**
	 * This is essentially a hack. When this behavior knows it doesn't want an input event, it falls back to this priority.
	 * This works around behavioral awkwardness with how capture stealing is currently implemented.
	 */
	FInputCapturePriority NoCapturePriority = FInputCapturePriority(INT32_MAX);

	/**
	 * The priority this Drag Behavior will return from GetPriority once the current interaction is confirmed to be a drag.
	 * Should be higher than its DefaultPriority, and higher than the priority of any other behavior it wants to steal capture from
	 */
	FInputCapturePriority DragConfirmedPriority;

	IViewportClickDragBehaviorTarget* Target = nullptr;

	TArray<UE::Editor::ViewportInteractions::FButtonBinding> Bindings;
	bool bRequiresTrigger = false;
	
	int32 ActiveBindingComplexity = 0;

	/** True when capturing and dragging */
	bool bDragging = false;

	TAttribute<bool> UnboundedCursor;
};

/**
 * An implementation of UViewportClickDragBehavior that also implements IViewportClickDragBehaviorTarget directly, using
 * a set of local lambda functions.
 */
UCLASS(MinimalAPI)
class ULocalViewportClickDragBehavior
	: public UViewportClickDragBehavior
	, public IViewportClickDragBehaviorTarget
{
	GENERATED_BODY()
protected:
	using UViewportClickDragBehavior::Initialize;

public:
	/** Call this to initialize the class */
	virtual void Initialize()
	{
		Initialize(this);
	}

	/** lambda implementation of CanBeginClickDragSequence */
	TUniqueFunction<FInputRayHit(const FInputDeviceRay& PressPos)> CanBeginClickDragFunc = [](const FInputDeviceRay&)
	{
		return FInputRayHit();
	};

	/** lambda implementation of OnDragStart */
	TUniqueFunction<void(const FInputDeviceRay& PressPos)> OnDragStartFunc = [](const FInputDeviceRay&)
	{
	};

	/** lambda implementation of OnClickDrag */
	TUniqueFunction<void(const FInputDeviceRay& PressPos)> OnClickDragFunc = [](const FInputDeviceRay&)
	{
	};

	/** lambda implementation of OnDragEnd */
	TUniqueFunction<void(const FInputDeviceRay& ReleasePos)> OnDragEndFunc = [](const FInputDeviceRay&)
	{
	};

	/** lambda implementation of OnTerminateDragSequence */
	TUniqueFunction<void()> OnTerminateFunc = []()
	{
	};

	/** lambda implementation of OnStateUpdated */
	TUniqueFunction<void(const FInputDeviceState& Input)> OnStateUpdatedFunc = [](const FInputDeviceState&)
	{
	};

	virtual FInputRayHit CanBeginClickDragSequence(const FInputDeviceRay& PressPos) override
	{
		return CanBeginClickDragFunc(PressPos);
	}

	virtual void OnDragStart(const FInputDeviceRay& InDragStartPos) override
	{
		OnDragStartFunc(InDragStartPos);
	}

	virtual void OnDrag(const FInputDeviceRay& DragPos) override
	{
		OnClickDragFunc(DragPos);
	}

	virtual void OnDragEnd(const FInputDeviceRay& InDragEndPos) override
	{
		OnDragEndFunc(InDragEndPos);
	}

	virtual void OnStateUpdated(const FInputDeviceState& InInputDeviceState) override
	{
		OnStateUpdatedFunc(InInputDeviceState);
	}

	virtual void OnTerminateDragSequence() override
	{
		OnTerminateFunc();
	}
};
