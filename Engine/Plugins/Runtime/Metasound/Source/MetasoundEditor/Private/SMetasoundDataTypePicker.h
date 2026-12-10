// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Delegates/Delegate.h"
#include "Misc/Attribute.h"
#include "Templates/SharedPointer.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

// Forward Declarations
class ITableRow;
class SSearchBox;
class STableViewBase;

namespace Metasound::Editor
{
	DECLARE_DELEGATE_OneParam(FOnMetaSoundDataTypePicked, FName /* DataTypeName */);

	/** A searchable list of MetaSound data types, sorted by name, each with a dot in its pin color. Built for menu content. */
	class SMetaSoundDataTypePicker : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SMetaSoundDataTypePicker) { }
			SLATE_ARGUMENT(TArray<FName>, DataTypes)
			SLATE_ATTRIBUTE(FName, SelectedDataType)
			SLATE_EVENT(FOnMetaSoundDataTypePicked, OnDataTypePicked)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

		/** The search box. A menu focuses it on open so typing filters at once. */
		TSharedPtr<SWidget> GetWidgetToFocus() const;

		/** Returns the data types whose names contain every word of the filter, ignoring case, sorted by name. */
		static TArray<FName> FilterDataTypes(TConstArrayView<FName> InDataTypes, const FString& InFilter);

		/** A dot in the data type's pin color. */
		static TSharedRef<SWidget> MakeDataTypeDot(TAttribute<FName> InDataTypeName);

	private:
		using FItem = TSharedPtr<FName>;

		void RefreshItems();
		void Pick(const FItem& InItem);
		TSharedRef<ITableRow> MakeRow(FItem InItem, const TSharedRef<STableViewBase>& InOwnerTable);
		void OnFilterTextChanged(const FText& InText);
		void OnFilterTextCommitted(const FText& InText, ETextCommit::Type InCommitType);
		FReply OnFilterKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent);
		void OnSelectionChanged(FItem InItem, ESelectInfo::Type InSelectInfo);

		TArray<FName> AllDataTypes;
		TArray<FItem> Items;
		FText FilterText;
		TAttribute<FName> SelectedDataType;
		FOnMetaSoundDataTypePicked OnDataTypePicked;
		TSharedPtr<SSearchBox> SearchBox;
		TSharedPtr<SListView<FItem>> ListView;
	};
} // namespace Metasound::Editor
