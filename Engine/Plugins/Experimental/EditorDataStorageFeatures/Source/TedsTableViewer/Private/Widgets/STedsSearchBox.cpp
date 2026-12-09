// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/STedsSearchBox.h"

#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"

#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "ITedsTableViewer.h"
#include "TedsQueryNode.h"
#include "TedsRowFilterNode.h"
#include "TedsTableViewerUtils.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "STedsSearchBox"

namespace UE::Editor::DataStorage
{
	void STedsSearchBox::Construct(const FArguments& InArgs)
	{
		using namespace UE::Editor::DataStorage::Queries;

		ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(UE::Editor::DataStorage::StorageFeatureName);
		if(!ensureMsgf(Storage, TEXT("Cannot create a TEDS search widget before TEDS is initialized")))
		{
			ChildSlot
			[
				SNew(STextBlock)
					.Text(LOCTEXT("TedsSearchErrorText", "No valid editor data storage available."))
			];
			return;
		}

		OnTextChangedDelegate = InArgs._OnTextChanged;
		
		if(InArgs._OutSearchNode)
		{
			if (InArgs._InSearchableQueryNode)
			{
				TSharedRef<QueryStack::FQuerySearchNode> NewSearchNode = MakeShared<QueryStack::FQuerySearchNode>(
					*Storage, 
					InArgs._InSearchableQueryNode.ToSharedRef(),
					InArgs._InSearchableQueryFlags);
				SearchNode.Emplace<TSharedRef<QueryStack::FQuerySearchNode>>(NewSearchNode);
				*InArgs._OutSearchNode = MoveTemp(NewSearchNode);
			}
			else if (InArgs._InSearchableRowNode)
			{
				TSharedPtr<QueryStack::FRowFilterNode> NewSearchNode;
				if (InArgs._InSearchQueryFunction.Function.IsSet())
				{
					NewSearchNode = MakeShared<QueryStack::FRowFilterNode>(
						Storage, InArgs._InSearchableRowNode, InArgs._InSearchQueryFunction);
				}
				else
				{
					NewSearchNode = MakeShared<QueryStack::FRowFilterNode>(Storage, InArgs._InSearchableRowNode,
						[Widget = AsWeak()](TConstQueryContext<CurrentRowInfo> Context, const FTypedElementLabelColumn& LabelColumn)
						{
							if (TSharedPtr<SWidget> WidgetPtr = Widget.Pin())
							{
								STedsSearchBox& SearchBox = *static_cast<STedsSearchBox*>(WidgetPtr.Get());
								if (!SearchBox.SearchText.IsEmpty())
								{
									TArray<FString> SearchTokens;
									SearchBox.SearchText.ToString().ParseIntoArrayWS(SearchTokens);
									const FString Label = LabelColumn.Label;
									
									for (const FString& SearchToken : SearchTokens)
									{
										if (Label.IsEmpty() || !Label.Contains(SearchToken, ESearchCase::Type::IgnoreCase))
										{
											return false;
										}
									}
								}
							}
							return true;
						});
				}

				SearchNode.Emplace<TSharedPtr<QueryStack::FRowFilterNode>>(NewSearchNode);
				*InArgs._OutSearchNode = MoveTemp(NewSearchNode);
			}
		}
		
		ChildSlot
		[
			SAssignNew(SearchBox, SSearchBox)
				.HintText(InArgs._HintText)
				.OnTextChanged(this, &STedsSearchBox::OnTextChanged)
				.DelayChangeNotificationsWhileTyping(InArgs._DelayChangeNotificationsWhileTyping)
		];
		
		if (InArgs._FocusSearchBoxWhenOpened)
		{
			bPendingFocusNextFrame = true;
		}
	}
	
	void STedsSearchBox::SetSearchText(const FText& InSearchText)
	{
		if (SearchBox)
		{
			SearchBox->SetText(InSearchText);
		}
		OnTextChanged(InSearchText);
	}
	
	void STedsSearchBox::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
	{
		if (bPendingFocusNextFrame && SearchBox->GetVisibility() == EVisibility::Visible)
		{
			FWidgetPath WidgetToFocusPath;
			FSlateApplication::Get().GeneratePathToWidgetUnchecked( SearchBox.ToSharedRef(), WidgetToFocusPath );
			FSlateApplication::Get().SetKeyboardFocus( WidgetToFocusPath, EFocusCause::SetDirectly );
			bPendingFocusNextFrame = false;
		}
	}

	void STedsSearchBox::OnTextChanged(const FText& InSearchText)
	{
		if (SearchText.ToString().Equals(InSearchText.ToString(), ESearchCase::CaseSensitive))
		{
			return;
		}

		SearchText = InSearchText;

		// Call before the node is refreshed, so that a caller holding the text can update it before rows are updated
		OnTextChangedDelegate.ExecuteIfBound(SearchText);

		struct FVisitor
		{
			void operator()(const TSharedPtr<QueryStack::FRowFilterNode>& Node)
			{
				if (Node)
				{
					Node->ForceRefresh();
				}
			}
			
			void operator()(const TSharedPtr<QueryStack::FQuerySearchNode>& Node)
			{
				if (Node)
				{
					if (This->SearchText.IsEmpty())
					{
						Node->ClearSearch();
					}
					else
					{
						Node->StartSearch(This->SearchText.ToString());
					}
				}
			}

			STedsSearchBox* This;
		};

		Visit(FVisitor{ .This = this }, SearchNode);

		SetHighlightText();
	}

	void STedsSearchBox::SetTableViewerOwner(TWeakPtr<ITableViewer> InTableViewerOwner)
	{
		TableViewerOwner = MoveTemp(InTableViewerOwner);

		// Covers owners set after the user has already typed something
		SetHighlightText();
	}

	void STedsSearchBox::SetHighlightText() const
	{
		if (const TSharedPtr<ITableViewer> TableViewer = TableViewerOwner.Pin())
		{
			TableViewerUtils::SetHighlightText(GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName),
				TableViewer->GetWidgetRowHandle(), SearchText);
		}
	}
	
} // namespace UE::Editor::DataStorage

#undef LOCTEXT_NAMESPACE //"STedsSearchBox"
