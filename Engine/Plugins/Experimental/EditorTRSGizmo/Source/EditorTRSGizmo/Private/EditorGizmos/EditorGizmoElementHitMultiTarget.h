// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "BaseGizmos/GizmoElementHitTargets.h"
#include "BaseGizmos/GizmoElementShared.h"

#include "EditorGizmoElementHitMultiTarget.generated.h"

/**
 * An implementation of IGizmoClickMultiTarget with additional rules to determine valid interaction state transitions. 
 */
UCLASS(MinimalAPI)
class UEditorGizmoElementHitMultiTarget : public UGizmoElementHitMultiTarget
{
	GENERATED_BODY()

public:
	UEditorGizmoElementHitMultiTarget();

	virtual FInputRayHit IsHit(const FInputDeviceRay& ClickPos) const override;

	virtual void UpdateHoverState(bool bHovering, uint32 InPartIdentifier) override;

	virtual void UpdateInteractingState(bool bInteracting, uint32 InPartIdentifier) override;

	virtual void UpdateSelectedState(bool bSelected, uint32 InPartIdentifier) override;

	virtual void UpdateSubdueState(bool bSubdued, uint32 InPartIdentifier) override;

	void SetUsePriorityHitTesting(const bool bInUsePriorityHitTesting);
	bool GetUsePriorityHitTesting() const;

public:
	static UEditorGizmoElementHitMultiTarget* Construct(
		UGizmoElementBase* InGizmoElement,
		UGizmoViewContext* InGizmoViewContext,
		UObject* Outer = (UObject*)GetTransientPackage());

private:
	bool IsPartSelected(uint32 InPartIdentifier) const;
	void SetPartSelected(uint32 InPartIdentifier, const bool bInSelected);

	UPROPERTY(Getter = "GetUsePriorityHitTesting", Setter = "SetUsePriorityHitTesting")
	bool bUsePriorityHitTesting = true;

private:
	static constexpr bool bAllowMultiElementParts = true;

	struct FStateRule
	{
		EGizmoElementInteractionState State; // Not strictly necessary, but useful for readability.
		bool bIsExclusive = false; // If true, this state is exclusive, and only the primary + secondary parts can have it.
		uint8 Priority = 0; // Priority of the state, used to determine which state to apply when multiple are available.
		TArray<EGizmoElementInteractionState, TFixedAllocator<static_cast<uint32>(EGizmoElementInteractionState::Max)>> NextValidStates; // Valid next states for this state.
		TArray<EGizmoElementInteractionState, TFixedAllocator<static_cast<uint32>(EGizmoElementInteractionState::Max)>> RemoveStates; // States that will be removed on part when this state is applied, useful when you want to ignore this state being lost to the priority of another.
		TArray<EGizmoElementInteractionState, TFixedAllocator<static_cast<uint32>(EGizmoElementInteractionState::Max)>> RemoveStatesOnOthers; // States that will be removed on other parts when this state is applied.
		TOptional<bool> bSelectFlagOverrideOnOthers; // If set, will override the selection flag of all other parts.
	};

	TArray<FStateRule, TFixedAllocator<static_cast<uint32>(EGizmoElementInteractionState::Max)>> StateRules;

	TBitArray<> PartSelectionState; // Selection state of the part, allowing interaction states to "overlay", ie. Hover can revert to Selected.
};
