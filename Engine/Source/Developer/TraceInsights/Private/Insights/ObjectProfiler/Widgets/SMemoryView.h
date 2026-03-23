// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

#include "Insights/ObjectProfiler/ViewModels/AssetInfoNode.h"
#include "Insights/Widgets/IObjectProfilerMemoryView.h"

namespace UE::Insights::ObjectProfiler
{

class SObjectDetailsView;
class SObjectTableTreeView;

////////////////////////////////////////////////////////////////////////////////////////////////////

/**
 * A two-panel widget containing an object tree view on the left and an object details view on the right.
 */
class SMemoryView : public SCompoundWidget, public IObjectProfilerMemoryView
{
public:
	/** Default constructor. */
	SMemoryView();

	/** Virtual destructor. */
	virtual ~SMemoryView();

	SLATE_BEGIN_ARGS(SMemoryView) {}
	SLATE_END_ARGS()

	/**
	 * Construct this widget.
	 * @param InArgs - The declaration data for this widget
	 */
	void Construct(const FArguments& InArgs);

	/** Notifies child widgets that the view is closing. */
	void OnClose();

	virtual TSharedRef<SWidget> GetWidget() override { return SharedThis(this); }

	virtual void SetGetActorsDelegate(FGetActors InDelegate) { GetActorsDelegate = MoveTemp(InDelegate); };
	FGetActors GetActorsDelegate;

private:
	/** The object tree view displayed in the left panel. */
	TSharedPtr<SObjectTableTreeView> ObjectTableTreeView;

	/** The object details view displayed in the right panel. */
	TSharedPtr<SObjectDetailsView> ObjectDetailsView;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::ObjectProfiler
