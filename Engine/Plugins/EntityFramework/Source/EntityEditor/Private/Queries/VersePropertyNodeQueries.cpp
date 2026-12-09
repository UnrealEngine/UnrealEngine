// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
				// Component fields only reference existing components, so every component type gets the component reference picker. That includes
				// asset-backed types such as mesh_component, which also have the Verse asset column: the component widgets match on more columns,
				// so they win over the Verse asset widgets, which would create a new component with no owning entity.
				else if (VerseClass && VerseClass->IsChildOf(verse::component::StaticClass()))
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
