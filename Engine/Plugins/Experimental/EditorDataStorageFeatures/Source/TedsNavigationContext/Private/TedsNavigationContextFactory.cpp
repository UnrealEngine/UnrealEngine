// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "TedsNavigationContextFactory.h"

#include "../Public/TedsNavigationContextColumns.h"
#include "TedsNavigationContext.h"
#include "TedsNavigationContextLinks.h"
#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Misc/ScopeExit.h"
#include "Widgets/NavigationContextWidgets.h"
#include "Widgets/NavigationPurposes.h"

#define LOCTEXT_NAMESPACE "TedsNavigationContext"

void UTedsNavigationContextFactory::RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::NavigationContext;

	Super::RegisterTables(DataStorage);
	
	ViewScopeTable = DataStorage.RegisterTable({
		FNavigationViewScopeColumn::StaticStruct(),
		FNavigationHistoryLinkColumn::StaticStruct()
	}, ViewScopeTableName);
	
	NavigationContextTable = DataStorage.RegisterTable({
		FNavigationHistoryColumn::StaticStruct(),
		FNavigationTargetPurposeColumn::StaticStruct(),
		FOnNavigationRowChangedColumn::StaticStruct()
	}, NavigationContextTableName);

	
	ViewedByRelation = DataStorage.RegisterRelationType({
		.Name = ViewedByRelationName,
	});
}

void UTedsNavigationContextFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::Editor::DataStorage::NavigationContext;

	Super::RegisterQueries(DataStorage);

	NavigationContextQuery = DataStorage.RegisterQuery(
		Select()
			.ReadOnly<FNavigationHistoryColumn>()
		.Compile());

	// Walking a view scope chain means reading link columns on rows other than the one a callback is
	// iterating, which is only possible through a subquery.
	const QueryHandle ViewScopeLinkQuery = DataStorage.RegisterQuery(
		Select()
			.ReadOnly<FNavigationHistoryLinkColumn>()
		.Compile());

	constexpr int32 ViewScopeLinkSubqueryIndex = 0;

	// A view scope is only ever referenced by the history that created it, so it can't outlive that
	// history. Removing in both directions out of Current covers the whole chain: back history, the
	// current scope, and any forward history that hasn't been truncated yet.
	DataStorage.RegisterQuery(
		Select(
			"Remove view scopes along with their navigation history",
			FObserver::OnRemove<FNavigationHistoryColumn>(),
			[](IQueryContext& Context, RowHandle Row, const FNavigationHistoryColumn& History)
			{
				if (History.Current == InvalidRowHandle)
				{
					return;
				}
			
				const int32 RemovedCount = ForEachLinkedRow(History.Current,
					[&Context](RowHandle Row)
					{
						if (!Context.IsRowAvailable(Row))
						{
							return TOptional<FNavigationHistoryLinkColumn>();
						}
						TOptional<FNavigationHistoryLinkColumn> Result;
						Context.RunSubquery(ViewScopeLinkSubqueryIndex, Row,
							CreateSubqueryCallbackBinding([&Result](ISubqueryContext&, RowHandle, const FNavigationHistoryLinkColumn& Link)
							{
								Result = Link;
							}));
						return Result;
					},
					[&Context](RowHandle Row)
					{
						UE_LOGF(LogTedsNavigationContext, VeryVerbose, "Removing linked view scope %llu", Row.AsNumber());
						Context.RemoveRow(Row);
					}
				);

				UE_LOGF(LogTedsNavigationContext, Verbose, "Removing %i of the %i view scope(s) owned by history %llu",
					RemovedCount, History.HistoryLength, Row.AsNumber());
			}
		)
		.DependsOn()
			.SubQuery(ViewScopeLinkQuery)
		.Compile()
	);
}

void UTedsNavigationContextFactory::RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::NavigationContext;

	DataStorageUi.RegisterWidgetPurpose(FPurposes::NavigationBarPurposeInfo());
	DataStorageUi.RegisterWidgetPurpose(FPurposes::NavigationContentPurposeInfo());
	DataStorageUi.RegisterWidgetPurpose(FPurposes::NavigationViewPurposeInfo());
}

void UTedsNavigationContextFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;

	DataStorageUi.RegisterWidgetFactory<FNavigationContextPaneConstructor>(
		DataStorageUi.FindPurpose(DataStorageUi.GetGeneralWidgetPurposeID()),
		TColumn<FNavigationHistoryColumn>()
	);

	DataStorageUi.RegisterWidgetFactory<FNavigationContextBarConstructor>(
		DataStorageUi.FindPurpose(NavigationContext::FPurposes::NavigationBarID),
		TColumn<FNavigationHistoryColumn>()
	);
	
	DataStorageUi.RegisterWidgetFactory<FNavigationContextContentConstructor>(
		DataStorageUi.FindPurpose(NavigationContext::FPurposes::NavigationContentID),
		TColumn<FNavigationHistoryColumn>()
	);
}

#undef LOCTEXT_NAMESPACE
