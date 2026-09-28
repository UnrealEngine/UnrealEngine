// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NavigationBreadcrumb.h"
#include "NavigationBreadcrumbWell.h"
#include "TedsNavigationContextController.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Layout/Children.h"
#include "Widgets/NavigationBarStyle.h"
#include "Widgets/SCompoundWidget.h"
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

class SNavigationBar : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SNavigationBar)
		: _DataStorage(nullptr)
		, _Row(InvalidRowHandle)
		, _Style(nullptr)
	{}
		SLATE_ARGUMENT(ICoreProvider*, DataStorage)
		SLATE_ARGUMENT(RowHandle, Row)
		SLATE_STYLE_ARGUMENT(FNavigationBarStyle, Style)

	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:

	bool CanGoBack() const;
	bool CanGoForward() const;
	FReply OnGoBack();
	FReply OnGoForward();

	void OnSelectedBreadcrumbChanged(const TSharedPtr<SBreadcrumb>& InBreadcrumb);

	ICoreProvider* DataStorage = nullptr;
	RowHandle ContextRow = InvalidRowHandle;
	
	const FNavigationBarStyle* Style = nullptr;

	TSharedPtr<SScrollBox> BreadcrumbScrollBox;
};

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
	void OnChanged(RowHandle Handle);
	TSharedRef<SWidget> GetContentForCurrentScope();

	ICoreProvider* DataStorage = nullptr;
	IUiProvider* DataStorageUi = nullptr;
	RowHandle ContextRow = InvalidRowHandle;
	
	RowHandle CurrentViewScopeRow = InvalidRowHandle;
	
	/** Generated widgets keyed from view rows */
	TMap<RowHandle, TSharedPtr<SWidget>> ViewWidgets;
};

}
