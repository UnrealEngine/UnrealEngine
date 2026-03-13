// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Widgets/SCompoundWidget.h"
#include "Templates/SharedPointerFwd.h"
#include "Internationalization/Text.h"

class ITableRow;
class SWidgetSwitcher;
class SSearchBox;
class STableViewBase;
template <typename ItemType> class SListView;
namespace ELogVerbosity { enum Type : uint8; }

namespace UE::RewindDebugger
{
struct FLogCategoryVerbosity;

class SLogCategoryFilter : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SLogCategoryFilter) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	TSharedRef<ITableRow> OnGenerateRow(TSharedPtr<FLogCategoryVerbosity> InItem, const TSharedRef<STableViewBase>& InTable);
	void SyncVerbosityLevels();
	TSharedRef<SWidget> OnGetMenuContent();
	void OnSearchTextChanged(const FText& InText);

	void RefreshCategoryList();

	void SetUseVerbosityLevelFiltering(bool bEnable);

	bool CanChangeCategoryVerbosity(FName InCategoryName) const;
	void SetCategoryVerbosity(FName InCategoryName, ELogVerbosity::Type InVerbosity) const;
	ELogVerbosity::Type GetCategoryVerbosity(FName InCategoryName) const;

	TSharedPtr<SSearchBox> SearchBox;
	TSharedPtr<SListView<TSharedPtr<FLogCategoryVerbosity>>> ListView;
	TSharedPtr<SWidgetSwitcher> Switcher;

	TArray<TSharedPtr<FLogCategoryVerbosity>> AllCategories;
	TArray<TSharedPtr<FLogCategoryVerbosity>> FilteredCategories;
	TArray<TSharedPtr<ELogVerbosity::Type>> VerbosityOptions;
	FText SearchText;

	bool bUsingVerbosityFilterWhenRecording = false;
	static constexpr int32 SwitcherSlotIndexForWaitingState = 0;
	static constexpr int32 SwitcherSlotIndexForReadyState = 1;
	static constexpr int32 SwitcherSlotIndexForNoConnectionState = 2;
};

} // UE::RewindDebugger

