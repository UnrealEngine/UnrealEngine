// Copyright Epic Games, Inc. All Rights Reserved.

#include "Queries/VersePropertyNodeQueries.h"

#include "Columns/TedsPropertyNodeColumns.h"
#include "Component.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Entity.h"
#include "VerseVM/VVMVerseClass.h"

void UVersePropertyNodeQueries::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	// Runs while the property row is being added, so the tags are in place before its widgets are matched.
	DataStorage.RegisterQuery(
		Select(
			TEXT("Tag verse object property rows"),
			FObserver::OnAdd<FPropertyVerseClassColumn>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle PropertyRow, const FPropertyVerseClassColumn& VerseClassColumn)
			{
				const UVerseClass* VerseClass = VerseClassColumn.VerseClass.Get();
				if (VerseClass && VerseClass->IsChildOf(verse::entity::StaticClass()))
				{
					Context.AddColumns<FVerseEntityPropertyTag>(PropertyRow);
				}
				// Only the base itself: component subtypes that hold an asset keep the Verse asset widgets.
				else if (VerseClass == verse::component::StaticClass())
				{
					Context.AddColumns<FVerseComponentBasePropertyTag>(PropertyRow);
				}
			})
		.Compile());
}
