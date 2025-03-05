// Copyright Epic Games, Inc. All Rights Reserved.

#include "SMassEntitiesView.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/SBoxPanel.h"
#include "MassDebugger.h"
#include "MassDebuggerModel.h"
#include "MassEntityQuery.h"
#include "SMassEntitiesList.h"

#define LOCTEXT_NAMESPACE "SMassDebugger"

//----------------------------------------------------------------------//
// SMassEntitiesView
//----------------------------------------------------------------------//
void SMassEntitiesView::Construct(const FArguments& InArgs, TSharedRef<FMassDebuggerModel> InDebuggerModel, uint32 InEntitiesViewIndex)
{
#if WITH_MASSENTITY_DEBUG
	Initialize(InDebuggerModel);

	EntitiesList = SNew(SMassEntitiesList, InDebuggerModel);
	ListLabel = SNew(STextBlock);

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				ListLabel.ToSharedRef()
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.Text(LOCTEXT("RefreshEntityList", "Refresh Entities"))
				.OnClicked(FOnClicked::CreateSP(this, &SMassEntitiesView::RefreshEntityList))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.Text(LOCTEXT("RefreshEntityData", "Refresh Entity Data"))
				.OnClicked(FOnClicked::CreateSP(this, &SMassEntitiesView::RefreshEntityData))
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			[
				SNew(SButton)
				.Text(LOCTEXT("ShowAllEntities", "ShowAllEntities"))
				.OnClicked(FOnClicked::CreateSP(this, &SMassEntitiesView::ShowAllEntities))
			]
		]
		+ SVerticalBox::Slot()
		.FillHeight(1.f)
		[
			EntitiesList.ToSharedRef()
		]
	];

	InDebuggerModel->RegisterEntitiesView(SharedThis(this), InEntitiesViewIndex);

#else
	ChildSlot
	[
		SNew(STextBlock)
		.Text(LOCTEXT("MassEntityDebuggingNotEnabled", "Mass Entity Debugging Not Enabled for this configuration"))
	];
#endif
}

void SMassEntitiesView::ShowEntities(FMassArchetypeHandle InArchetypeHandle)
{
#if WITH_MASSENTITY_DEBUG
	ArchetypeHandle = InArchetypeHandle;
	ShowEntitiesFrom = EShowEntitiesFrom::Archetype;
	RefreshEntityList();
#endif
}

void SMassEntitiesView::ShowEntities(const TArray<FMassEntityHandle>& InEntities)
{
#if WITH_MASSENTITY_DEBUG
	ArchetypeHandle = FMassArchetypeHandle();
	ShowEntitiesFrom = EShowEntitiesFrom::List;
	if (EntitiesList.IsValid())
	{
		EntitiesList->SetEntities(InEntities);
	}
#endif
}

void SMassEntitiesView::ShowEntities(FMassEntityQuery& InQuery)
{
#if WITH_MASSENTITY_DEBUG
	Query = InQuery;
	ShowEntitiesFrom = EShowEntitiesFrom::Query;
	RefreshEntityList();
#endif
}

void SMassEntitiesView::ShowEntities(TConstArrayView<FMassEntityQuery*> InQueries)
{
#if WITH_MASSENTITY_DEBUG
	Queries = InQueries;
	ShowEntitiesFrom = EShowEntitiesFrom::QueryList;
	RefreshEntityList();
#endif
}

FReply SMassEntitiesView::ShowAllEntities()
{
#if WITH_MASSENTITY_DEBUG
	ArchetypeHandle = FMassArchetypeHandle();
	ShowEntitiesFrom = EShowEntitiesFrom::All;
	RefreshEntityList();
#endif
	return FReply::Handled();
}

FReply SMassEntitiesView::RefreshEntityList()
{
#if WITH_MASSENTITY_DEBUG
	if (!EntitiesList.IsValid() || !DebuggerModel.IsValid() || !DebuggerModel->Environment.IsValid() || !DebuggerModel->Environment->EntityManager.IsValid())
	{ 
		return FReply::Handled();
	}
	const FMassEntityManager& EntityManager = *DebuggerModel->Environment->EntityManager.Pin().Get();

	switch (ShowEntitiesFrom)
	{
	case EShowEntitiesFrom::All:
		{
			TArray<FMassArchetypeHandle> Archetypes = FMassDebugger::GetAllArchetypes(EntityManager);
			TempEntityList.Reset();
			for (FMassArchetypeHandle& ArchHandle : Archetypes)
			{
				TempEntityList.Append(FMassDebugger::GetEntitiesOfArchetype(ArchHandle));
			}
			EntitiesList->SetEntities(TempEntityList);
			break;
		}
	case EShowEntitiesFrom::Archetype:
		TempEntityList.Reset();
		TempEntityList.Append(FMassDebugger::GetEntitiesOfArchetype(ArchetypeHandle));
		EntitiesList->SetEntities(TempEntityList);
		break;
	case EShowEntitiesFrom::Query:
		TempEntityList.Reset();
		TempEntityList.Append(FMassDebugger::GetEntitiesMatchingQuery(EntityManager, Query));
		EntitiesList->SetEntities(TempEntityList);
		break;
	case EShowEntitiesFrom::QueryList:
		{
			TempEntityList.Reset();
			for (FMassEntityQuery* QueryInList : Queries)
			{
				if (QueryInList)
				{
					TempEntityList.Append(FMassDebugger::GetEntitiesMatchingQuery(EntityManager, *QueryInList));
				}
			}
			EntitiesList->SetEntities(TempEntityList);
			break;
		}
	case EShowEntitiesFrom::List:
	default:
		break;
	}
#endif
	return FReply::Handled();
}

FReply SMassEntitiesView::RefreshEntityData()
{
#if WITH_MASSENTITY_DEBUG
	if (EntitiesList.IsValid())
	{
		EntitiesList->RefreshEntityData();
	}
#endif
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE

