// Copyright Epic Games, Inc. All Rights Reserved.

#include "Queries/VersePropertyNodeQueries.h"

#include "Columns/TedsPropertyNodeColumns.h"
#include "Component.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Entity.h"
#include "Origin.h"
#include "VerseVM/VVMVerseClass.h"

void UVersePropertyNodeQueries::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	// The observers below run while the property row is being added, so the tags are in place before its widgets are matched.
	// They stage their changes, so the tags from all of them are added to the row in a single change.
	DataStorage.RegisterQuery(
		Select(
			TEXT("Tag verse object property rows"),
			FObserver::OnAdd<FPropertyVerseClassColumn>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle PropertyRow, const FPropertyVerseClassColumn& VerseClassColumn)
			{
				const UVerseClass* VerseClass = VerseClassColumn.VerseClass.Get();
				if (VerseClass && VerseClass->IsChildOf(verse::entity::StaticClass()))
				{
					FBuilderScope StagedScope = Context.CreateStagedBuilderScope(PropertyRow);
					Context.ChangeColumns(StagedScope).AddZeroed<FVerseEntityPropertyTag>().Commit();
				}
				// The component base always has the Verse asset column, since some component subtypes are backed by assets, so it's tagged here
				// rather than by the component query below.
				else if (VerseClass == verse::component::StaticClass())
				{
					FBuilderScope StagedScope = Context.CreateStagedBuilderScope(PropertyRow);
					Context.ChangeColumns(StagedScope).AddZeroed<FVerseComponentPropertyTag>().Commit();
				}
				// Since entity implements origin, any asset backed entity subclass causes origin to get FPropertyVerseAssetColumn and
				// not get included by the query below this. So we manually add the columns for origin for now.
				else if (VerseClass == verse::origin::StaticClass())
				{
					FBuilderScope StagedScope = Context.CreateStagedBuilderScope(PropertyRow);
					Context.ChangeColumns(StagedScope).AddZeroed<FVerseInterfacePropertyTag, FVerseOriginPropertyTag>().Commit();
				}
			})
		.Compile());

	// Component subtypes that a Verse asset type derives from keep the Verse asset widgets, which create a new component from the asset.
	DataStorage.RegisterQuery(
		Select(
			TEXT("Tag verse component property rows"),
			FObserver::OnAdd<FPropertyVerseClassColumn>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle PropertyRow, const FPropertyVerseClassColumn& VerseClassColumn)
			{
				const UVerseClass* VerseClass = VerseClassColumn.VerseClass.Get();
				if (VerseClass && VerseClass != verse::component::StaticClass() && VerseClass->IsChildOf(verse::component::StaticClass()))
				{
					FBuilderScope StagedScope = Context.CreateStagedBuilderScope(PropertyRow);
					Context.ChangeColumns(StagedScope).AddZeroed<FVerseComponentPropertyTag>().Commit();
				}
			})
		.Where()
			.None<FPropertyVerseAssetColumn>()
		.Compile());

	// Separate from the query above so the asset filter only applies to interfaces.
	DataStorage.RegisterQuery(
		Select(
			TEXT("Tag verse interface property rows"),
			FObserver::OnAdd<FPropertyVerseClassColumn>().SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle PropertyRow, const FPropertyVerseClassColumn& VerseClassColumn)
			{
				const UVerseClass* VerseClass = VerseClassColumn.VerseClass.Get();
				if (VerseClass && VerseClass->HasAnyClassFlags(CLASS_Interface))
				{
					FBuilderScope StagedScope = Context.CreateStagedBuilderScope(PropertyRow);
					Context.ChangeColumns(StagedScope).AddZeroed<FVerseInterfacePropertyTag>().Commit();
				}
			})
		.Where()
			.None<FPropertyVerseAssetColumn>()
		.Compile());
}
