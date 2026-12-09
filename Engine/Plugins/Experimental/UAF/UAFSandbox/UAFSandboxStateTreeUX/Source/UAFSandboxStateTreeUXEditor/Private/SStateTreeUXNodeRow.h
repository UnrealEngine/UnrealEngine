// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/Guid.h"
#include "UAFSandboxStateTreeUXModel.h"
#include "UObject/WeakObjectPtr.h"
#include "Widgets/SCompoundWidget.h"

class UStateTreeState;
struct FStateTreeEditorNode;

namespace UE::UAF::StateTreeUX
{
	enum class ENodeRowKind : uint8
	{
		EnterCondition,
		TransitionCondition,
		Task,
		Modifier,
	};

	inline bool IsConditionRowKind(uint8 Kind)
	{
		return Kind == static_cast<uint8>(ENodeRowKind::EnterCondition) || Kind == static_cast<uint8>(ENodeRowKind::TransitionCondition);
	}

	/**
	 * Wraps one condition, task or modifier row so it can be dragged. Dropped on another row of the same kind it
	 * reorders (an amber line shows where it lands); a task dropped on a row in another phase box moves there too.
	 * Right-clicking a task offers its phases.
	 */
	class SStateTreeUXNodeRow : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SStateTreeUXNodeRow)
			: _Kind(ENodeRowKind::Task)
			, _ModifierIndex(INDEX_NONE)
			, _Phase(ETaskPhase::EveryPhase)
			, _CanChangePhase(false)
		{}
			SLATE_DEFAULT_SLOT(FArguments, Content)
			SLATE_ARGUMENT(ENodeRowKind, Kind)
			SLATE_ARGUMENT(FGuid, NodeID)
			SLATE_ARGUMENT(int32, ModifierIndex)
			SLATE_ARGUMENT(ETaskPhase, Phase)
			SLATE_ARGUMENT(bool, CanChangePhase)
			SLATE_ARGUMENT(FText, Label)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, UStateTreeState& InState);

		virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		virtual FReply OnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		virtual void OnDragLeave(const FDragDropEvent& DragDropEvent) override;
		virtual FReply OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
		virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

	private:
		enum class EDropZone : uint8
		{
			None,
			Above,
			Below,
		};

		/** True while this row is the one being dragged, so it can dim in place. */
		bool IsLifted() const;
		FLinearColor GetRowColorAndOpacity() const;

		EDropZone GetDropZone(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) const;
		void ShowRowMenu();

		TWeakObjectPtr<UStateTreeState> WeakState;
		ENodeRowKind Kind = ENodeRowKind::Task;
		FGuid NodeID;
		int32 ModifierIndex = INDEX_NONE;
		ETaskPhase Phase = ETaskPhase::EveryPhase;
		bool bCanChangePhase = false;
		FText Label;
		EDropZone DropZone = EDropZone::None;
	};

	/** The kind icon before a condition: Variable, Function or Branch Window. */
	FName GetConditionKindIconName(EConditionKind Kind);

	/** The kind icon's tint: its variable type's colour for a variable test, else its kind's colour. */
	FLinearColor GetConditionMarkColor(const FStateTreeEditorNode& Condition);

	/** The tick and kind icon leading a condition row. The tick flips must-be-true / must-be-false where the condition allows it. */
	TSharedRef<SWidget> MakeConditionMarks(UStateTreeState& State, const FStateTreeEditorNode& Condition, int32 Index);
}
