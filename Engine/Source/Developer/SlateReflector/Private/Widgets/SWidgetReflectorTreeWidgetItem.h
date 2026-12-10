// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Styling/SlateColor.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SWidget.h"
#include "Widgets/Views/STableViewBase.h"
#include "Widgets/Views/STableRow.h"
#include "Widgets/Views/SListView.h"
#include "Models/WidgetReflectorNode.h"

class SWidgetReflector;

/**
 * Widget that visualizes the contents of a FReflectorNode.
 */
class SReflectorTreeWidgetItem
	: public SMultiColumnTableRow<TSharedRef<FWidgetReflectorNodeBase>>
{
public:

	static FName NAME_WidgetName;
	static FName NAME_WidgetInfo;
	static FName NAME_Visibility;
	static FName NAME_Focusable;
	static FName NAME_Enabled;
	static FName NAME_Volatile;
	static FName NAME_HasActiveTimer;
	static FName NAME_Clipping;
	static FName NAME_LayerId;
	static FName NAME_ForegroundColor;
	static FName NAME_Address;
	static FName NAME_ActualSize;
	static FName NAME_DesiredSize;

#if WITH_SLATE_DEBUGGING
	enum class EWidgetUpdatePass : uint8
	{
		Paint,
		Prepass,
	};

	/** @return True if the widget went through the given pass recently, accounting for widgets cached by fast path invalidation roots */
	static bool IsWidgetRecentlyUpdated(const SWidget& InWidget, EWidgetUpdatePass InPass);
#endif

	SLATE_BEGIN_ARGS(SReflectorTreeWidgetItem)
		: _WidgetReflector()
		, _WidgetInfoToVisualize()
		, _SourceCodeAccessor()
		, _AssetAccessor()
	{ }
		SLATE_ARGUMENT(TSharedPtr<SWidgetReflector>, WidgetReflector)
		SLATE_ARGUMENT(TSharedPtr<FWidgetReflectorNodeBase>, WidgetInfoToVisualize)
		SLATE_ARGUMENT(FAccessSourceCode, SourceCodeAccessor)
		SLATE_ARGUMENT(FAccessAsset, AssetAccessor)
		SLATE_ARGUMENT(FAccessDebugObject, DebugObjectAccessor)

	SLATE_END_ARGS()

public:

	/**
	 * Construct child widgets that comprise this widget.
	 *
	 * @param InArgs Declaration from which to construct this widget.
	 */
	void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& InOwnerTableView);

public:

	// SMultiColumnTableRow overrides
	virtual TSharedRef<SWidget> GenerateWidgetForColumn( const FName& ColumnName ) override;

	// Expose parent class protected function.
	using SMultiColumnTableRow<TSharedRef<FWidgetReflectorNodeBase>>::GetWidgetFromColumnId;

protected:

	/** @return The tint of the reflector node */
	FSlateColor GetTint() const
	{
		return WidgetInfo->GetTint();
	}

	void HandleHyperlinkNavigate(bool bAttemptClassDebug);

	/** @return The live widget if it still exists and live update of values is enabled in the reflector, else null */
	TSharedPtr<SWidget> GetLiveUpdatedWidget() const;

	/** @return False if the widget is live updated but was not painted recently, meaning its size is stale */
	bool IsLiveWidgetPainted() const;

	/** @return False if the widget is live updated but was not prepassed recently, meaning its desired size is stale */
	bool IsLiveWidgetPrepassed() const;

	/** @return The size of the widget, live from its last paint when live updated, else from when the item was populated */
	FText GetActualSizeText() const;

	/** @return The desired size of the widget, live when live updated, else from when the item was populated */
	FText GetDesiredSizeText() const;

	/** @return The visibility of the widget, live when live updated, else from when the item was populated */
	FText GetVisibilityText() const;

	/** @return Whether the widget is enabled, live when live updated, else from when the item was populated */
	ECheckBoxState GetEnabledCheckState() const;

	TSharedRef<SWidget> GenerateWidgetForColumn_Internal(const FName& ColumnName);

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

private:
	TWeakPtr<SWidgetReflector> WidgetReflectorWeak;

	/** The info about the widget that we are visualizing. */
	TSharedPtr<FWidgetReflectorNodeBase> WidgetInfo;


	FAccessSourceCode OnAccessSourceCode;
	FAccessAsset OnAccessAsset;
	FAccessDebugObject OnAccessDebugObject;

	mutable TSet<FName> ColumnsToUpdate;
};
