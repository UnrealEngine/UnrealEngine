// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/Graph/SMovieGraphModifierCollectionsList.h"

#include "Graph/Nodes/MovieGraphModifierNode.h"
#include "ScopedTransaction.h"

#define LOCTEXT_NAMESPACE "MovieGraphModifierCollectionsList"

void SMovieGraphModifierCollectionsList::Construct(const FArguments& InArgs)
{
	WeakModifierInterface = InArgs._WeakModifierInterface.Get();
	
	OnGetCollections = InArgs._OnGetCollections;
	if (!OnGetCollections.IsBound())
	{
		OnGetCollections.BindLambda([this]()
		{
			return WeakModifierInterface.IsValid() ? WeakModifierInterface.Get()->GetAllCollections() : TArray<FName>();
		});
	}

	OnRemoveCollection = InArgs._OnRemoveCollection;
	if (!OnRemoveCollection.IsBound())
	{
		OnRemoveCollection.BindLambda([this](const FName InCollectionName)
		{
			if (WeakModifierInterface.IsValid())
			{
				WeakModifierInterface.Get()->RemoveCollection(InCollectionName);
			}
		});
	}

	OnGetCollectionEnabled = InArgs._OnGetCollectionEnabled;
	OnSetCollectionEnabled = InArgs._OnSetCollectionEnabled;
	if (!OnGetCollectionEnabled.IsBound() && WeakModifierInterface.IsValid())
	{
		OnGetCollectionEnabled.BindLambda([this](const FName InCollectionName)
		{
			return WeakModifierInterface.IsValid() ? WeakModifierInterface.Get()->IsCollectionEnabled(InCollectionName) : true;
		});

		OnSetCollectionEnabled.BindLambda([this](const FName InCollectionName, const bool bNewEnableState)
		{
			if (WeakModifierInterface.IsValid())
			{
				WeakModifierInterface.Get()->SetCollectionEnabled(InCollectionName, bNewEnableState);
			}
		});
	}

	const FText RemoveCollectionsTransactionText = InArgs._RemoveCollectionsTransactionText.IsEmpty()
		? LOCTEXT("RemoveCollectionsFromModifier", "Remove Collections from Modifier")
		: InArgs._RemoveCollectionsTransactionText;

	ChildSlot
	[
		SAssignNew(CollectionsList, SMovieGraphSimpleList<FName>)
        .DataSource(&ListDataSource)
        .DataType(FText::FromString("Collection"))
        .DataTypePlural(FText::FromString("Collections"))
        .OnDelete_Lambda([this, RemoveCollectionsTransactionText](const TArray<FName> DeletedCollectionNames)
        {
        	const FScopedTransaction Transaction(RemoveCollectionsTransactionText);

        	for (const FName& DeletedCollectionName : DeletedCollectionNames)
        	{
        		OnRemoveCollection.ExecuteIfBound(DeletedCollectionName);
        	}

        	Refresh();
        })
        .OnGetRowText_Static(&GetCollectionRowText)
        .ShowEnableDisable(OnGetCollectionEnabled.IsBound())
        .OnGetRowEnableState_Lambda([this](FName InCollectionName)
        {
        	return OnGetCollectionEnabled.IsBound() ? OnGetCollectionEnabled.Execute(InCollectionName) : true;
        })
        .OnSetRowEnableState_Lambda([this](FName InCollectionName, bool bNewEnableState)
        {
        	if (OnSetCollectionEnabled.IsBound())
        	{
        		const FScopedTransaction Transaction(LOCTEXT("ChangeCollectionEnableState", "Change Collection Enable State"));

        		OnSetCollectionEnabled.Execute(InCollectionName, bNewEnableState);
        	}
        })
        .OnRefreshDataSourceRequested(this, &SMovieGraphModifierCollectionsList::RefreshListDataSource)
	];

	// Make sure the data source is up-to-date initially
	Refresh();
}

void SMovieGraphModifierCollectionsList::Refresh()
{
	RefreshListDataSource();

	if (CollectionsList)
	{
		CollectionsList->Refresh();
	}
}

void SMovieGraphModifierCollectionsList::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	// The collections can also be changed outside of this widget (eg, by a script), so refresh when the list no longer matches them.
	if (OnGetCollections.IsBound() && (OnGetCollections.Execute() != ListDataSource))
	{
		Refresh();
	}
}

FText SMovieGraphModifierCollectionsList::GetCollectionRowText(const FName CollectionName)
{
	return FText::FromName(CollectionName);
}

void SMovieGraphModifierCollectionsList::RefreshListDataSource()
{
	ListDataSource = OnGetCollections.IsBound() ? OnGetCollections.Execute() : TArray<FName>();
}

#undef LOCTEXT_NAMESPACE
