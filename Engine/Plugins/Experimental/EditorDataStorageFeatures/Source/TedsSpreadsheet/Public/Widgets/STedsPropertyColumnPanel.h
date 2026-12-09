// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "TedsPinnedPropertyColumns.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/SCompoundWidget.h"

#define UE_API TEDSSPREADSHEET_API

class FPropertyPath;
class IPropertyTreeRow;
class SHeaderRow;
class SPropertyTreeViewImpl;
class SVerticalBox;
class SWidget;
class UClass;
class UObject;
struct FPropertyAndParent;

namespace UE::Editor::DataStorage
{
	/**
	 * The panel listing the properties a spreadsheet's rows offer, with a checkbox per property to pin it as a column
	 */
	class STedsPropertyColumnPanel : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(STedsPropertyColumnPanel)
		{
		}
		
		/** The shared property column set this panel edits */
		SLATE_ARGUMENT(TSharedPtr<FTedsPinnedPropertyColumns>, PinnedColumns)
		
		SLATE_END_ARGS()
		
		UE_API void Construct(const FArguments& InArgs);
		
		/** Set the rows being viewed and rebuild the properties shown */
		UE_API void SetRows(TConstArrayView<RowHandle> InRows, bool bForceRefresh = false);
		
	private:
		/** One property source, and the tree showing it */
		struct FSourceTree
		{
			FName Token;
			FText Label;
			
			TArray<TWeakObjectPtr<UObject>> Objects;
			
			/** Objects' most common derived class */
			UClass* SharedClass = nullptr;
			
			TSharedPtr<SPropertyTreeViewImpl> Tree;
		};
		
		/** A source standing for one tree, for asking the visibility delegate about */
		static FTedsPropertySource MakeRepresentativeSource(const FSourceTree& SourceTree);
		static FTedsPropertySource MakeRepresentativeSource(FName Token, const FText& Label, TConstArrayView<TWeakObjectPtr<UObject>> Objects);
		
		bool IsTreePropertyVisible(const FPropertyAndParent& PropertyAndParent, int32 SourceIndex) const;
		
		void ConstructPinColumnHeader(const TSharedRef<SHeaderRow>& HeaderRow);
		
		/** Push the panel's search text into every tree, so one top search box filters all the sources */
		void HandleSearchTextChanged(const FText& InSearchText);

		/** Remembers which sections the user collapsed, so a forced rebuild doesn't reopen them */
		void HandleSectionExpansionChanged(bool bExpanded, FName Token);
		
		/** The pin checkbox for one tree row */
		TSharedRef<SWidget> ConstructPinColumnCell(const FName& ColumnName, const TSharedRef<IPropertyTreeRow>& Row, int32 SourceIndex);
		
		/** The column a tree row would pin, or unset when the row's path can't be a column */
		TOptional<FTedsPropertyColumnInfo> MakeColumnForRow(const TSharedRef<IPropertyTreeRow>& Row, int32 SourceIndex) const;
		
		void TogglePinForRow(const TSharedPtr<FPropertyPath>& Path, int32 SourceIndex);
		
		TSharedPtr<FTedsPinnedPropertyColumns> PinnedColumns;
		
		/** Holds the per-source trees, rebuilt by SetRows */
		TSharedPtr<SVerticalBox> SourceContainer;
		
		/** Indexed by the SourceIndex captured in each tree's delegates, so a tree can name the source it belongs to */
		TArray<TSharedRef<FSourceTree>> SourceTrees;
		
		FText SearchText;

		/** Tokens of sections the user has collapsed, kept across a forced rebuild */
		TSet<FName> CollapsedSectionTokens;
	};
}

#undef UE_API
