// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NavigationBreadcrumb.h"
#include "NavigationBreadcrumbWell.h"
#include "TedsNavigationContextController.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Layout/Children.h"
#include "Widgets/NavigationBar.h"
#include "Widgets/NavigationBarStyle.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SlidingPanelArea.h"
#include "Widgets/SPanel.h"

#include "NavigationContextWidgets.generated.h"

class SScrollBox;
class SWidget;

/**
 * Visualizes the entire context pane.
 */
USTRUCT()
struct FNavigationContextPaneConstructor : public FTypedElementWidgetConstructor
{
	GENERATED_BODY()

	FNavigationContextPaneConstructor();
	virtual ~FNavigationContextPaneConstructor() override = default;

protected:
	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments
	) override;
};



/**
 * Displays the current view scope of a navigation context as well as history controls.
 */
USTRUCT()
struct FNavigationContextBarConstructor : public FTypedElementWidgetConstructor
{
	GENERATED_BODY()

	FNavigationContextBarConstructor();
	virtual ~FNavigationContextBarConstructor() override = default;

protected:
	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments
	) override;
};


/**
 * Displays the current view(s) of the navigation context.
 */
USTRUCT()
struct FNavigationContextContentConstructor : public FTypedElementWidgetConstructor
{
	GENERATED_BODY()

	FNavigationContextContentConstructor();
	virtual ~FNavigationContextContentConstructor() override = default;

protected:
	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments
	) override;
};


namespace UE::Editor::DataStorage::NavigationContext
{

class SNavigationPane : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNavigationPane)
		: _DataStorage(nullptr)
		, _DataStorageUi(nullptr)
		, _Row(InvalidRowHandle)
	{}
		SLATE_ARGUMENT(ICoreProvider*, DataStorage)
		SLATE_ARGUMENT(IUiProvider*, DataStorageUi)
		SLATE_ARGUMENT(RowHandle, Row)
	SLATE_END_ARGS()
	
	void Construct(const FArguments& InArgs);
	
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonDoubleClick(const FGeometry& InMyGeometry, const FPointerEvent& InMouseEvent) override;
	
private:
	ICoreProvider* DataStorage = nullptr;
	RowHandle ContextRow = InvalidRowHandle;
};

/**
 * Header of a navigation content panel. Shows the path of the panel's target row, running vertically.
 */
class SNavigationPanelHeader : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNavigationPanelHeader)
		: _TargetRow(InvalidRowHandle)
		, _Style(nullptr)
	{}
		SLATE_ARGUMENT(RowHandle, TargetRow)
		/** The directory portion of the path, shown before the name. */
		SLATE_ARGUMENT(FText, Directory)
		/** The final segment of the path. */
		SLATE_ARGUMENT(FText, Name)
		/** Colors the directory and name to match the breadcrumbs. */
		SLATE_STYLE_ARGUMENT(FNavigationBarStyle, Style)
		/** Whether the panel currently fills the area. Drives the full width toggle's checked state and tooltip. */
		SLATE_ATTRIBUTE(bool, IsFull)
		/** Called when the full width toggle is clicked. */
		SLATE_EVENT(FSimpleDelegate, OnToggleFull)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	RowHandle GetTargetRow() const
	{
		return TargetRow;
	}

	void SetIsCurrent(bool bInIsCurrent);

private:
	const FNavigationBreadcrumbStyle& GetCrumbStyle() const;
	FSlateColor GetDirectoryColor() const;
	FSlateColor GetNameColor() const;

	RowHandle TargetRow = InvalidRowHandle;
	const FNavigationBarStyle* Style = nullptr;
	bool bIsCurrent = false;
};

/**
 * Displays the widgets for the targets displayed by the sub-scope.
 */
class SNavigationContent : public SCompoundWidget
{
public:
	virtual ~SNavigationContent() override;

	SLATE_BEGIN_ARGS(SNavigationContent)
		: _DataStorage(nullptr)
		, _DataStorageUi(nullptr)
		, _Row(InvalidRowHandle)
	{}
	
		SLATE_ARGUMENT(ICoreProvider*, DataStorage)
		SLATE_ARGUMENT(IUiProvider*, DataStorageUi)
		SLATE_ARGUMENT(RowHandle, Row)
	
	SLATE_END_ARGS()
	
	void Construct(const FArguments& InArgs);
	
private:
	using SContentPanelArea = SSlidingPanelArea<SNavigationPanelHeader, SWidget>;

	void OnChanged(RowHandle Handle);
	void OnPanelActivated(int32 PanelIndex);

	/**
	 * Matches the panels to the shown targets of the current view scope, then reveals the current target. The previous
	 * view scope helps decide which side new panels come in from.
	 */
	void UpdatePanels(RowHandle PreviousViewScopeRow);
	TSharedRef<SNavigationPanelHeader> MakeHeader(RowHandle TargetRow);
	TSharedRef<SWidget> GetContentForTarget(RowHandle TargetRow);

	/** @return the index of the panel showing the target, or INDEX_NONE. */
	int32 FindPanelForTarget(RowHandle TargetRow) const;
	bool IsPanelFull(RowHandle TargetRow) const;
	void TogglePanelFull(RowHandle TargetRow);

	ICoreProvider* DataStorage = nullptr;
	IUiProvider* DataStorageUi = nullptr;
	RowHandle ContextRow = InvalidRowHandle;
	
	RowHandle CurrentViewScopeRow = InvalidRowHandle;
	
	struct FViewWidget
	{
		RowHandle TargetRow = InvalidRowHandle;
		/** The TEDS row of the widget, removed along with it. */
		RowHandle WidgetRow = InvalidRowHandle;
		TSharedPtr<SWidget> Widget;
	};

	/** Drops the widgets of targets this context no longer views. @see FNavigationController::CloseTarget */
	void PruneViewWidgets();

	/** Generated widgets keyed from view rows */
	TMap<RowHandle, FViewWidget> ViewWidgets;

	TSharedPtr<SContentPanelArea> PanelArea;
};

}
