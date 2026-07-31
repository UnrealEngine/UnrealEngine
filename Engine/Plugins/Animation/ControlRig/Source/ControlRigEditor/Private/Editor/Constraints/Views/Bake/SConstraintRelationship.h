// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Internationalization/Text.h"
#include "Misc/Attribute.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::ControlRigEditor
{
class FConstraintListItem;

/** Visual summary of a constraint: type icon, child (constrained) label, an arrow, and the parent (constraining) label. */
class SConstraintRelationship : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SConstraintRelationship) {}
		/** Whether the row hosting this widget is currently selected; drives the background tint. */
		SLATE_ATTRIBUTE(bool, IsSelected)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedPtr<FConstraintListItem>& InItem);

private:

	/** The item this widget describes. */
	TSharedPtr<FConstraintListItem> Item;

	/** Whether the hosting row is selected. */
	TAttribute<bool> IsSelected;

	/** Live text accessors for the constraint's child and parent labels. */
	FText GetChildLabelText() const;
	FText GetParentLabelText() const;

	/** Background brush for the relationship box, based on the constraint's active state and the row's selection. */
	const FSlateBrush* GetBackgroundBrush() const;
	FText GetToolTipText() const;
};
}
