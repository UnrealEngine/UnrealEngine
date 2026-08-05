// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NavigationBreadcrumb.h"
#include "TedsNavigationContextController.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Layout/Children.h"
#include "Widgets/NavigationBarStyle.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SPanel.h"

#include "NavigationContextWidgets.generated.h"

class SWidget;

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

namespace UE::Editor::DataStorage::NavigationContext
{

class SNavigationBar : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SNavigationBar)
		: _Row(InvalidRowHandle)
		, _Style(nullptr)
	{}

		SLATE_ARGUMENT(RowHandle, Row)
		SLATE_STYLE_ARGUMENT(FNavigationBarStyle, Style)

	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, ICoreProvider* InDataStorage);

private:

	bool CanGoBack() const;
	bool CanGoForward() const;
	FReply OnGoBack();
	FReply OnGoForward();

	ICoreProvider* DataStorage = nullptr;
	RowHandle HistoryRow = InvalidRowHandle;
	
	const FNavigationBarStyle* Style = nullptr;
};

}
