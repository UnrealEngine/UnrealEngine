// Copyright Epic Games, Inc. All Rights Reserved.


#include "TedsNavigationContextFactory.h"

#include "../Public/TedsNavigationContextColumns.h"
#include "TedsNavigationContext.h"
#include "TedsNavigationContextLinks.h"
#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Misc/ScopeExit.h"
#include "TedsTypeInfo/Public/Elements/Columns/TedsTypeInfoColumns.h"
#include "Widgets/NavigationContextWidgets.h"
#include "Widgets/NavigationPurposes.h"

#define LOCTEXT_NAMESPACE "TedsNavigationContext"

// The warnings were getting in the way of normal operations.
constexpr bool bLogPathWarnings = false;

void UTedsNavigationContextFactory::RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::NavigationContext;

	Super::RegisterTables(DataStorage);
	
	NavigationLocationTable = DataStorage.RegisterTable({
		FNavigationPathColumn::StaticStruct()
	}, NavigationLocationTableName);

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
						UE_LOGF(LogTedsNavigationContext, VeryVerbose, "Removing linked view scope %llu", Row);
						Context.RemoveRow(Row);
					}
				);

				UE_LOGF(LogTedsNavigationContext, Verbose, "Removing %i of the %i view scope(s) owned by history %llu",
					RemovedCount, History.HistoryLength, Row);
			}
		)
		.DependsOn()
			.SubQuery(ViewScopeLinkQuery)
		.Compile()
	);
	
	{
		struct FRegisterVersePathCommand
		{
			void operator()()
			{
				if (ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
				{
					if (const FDataStorageTypeInfoVersePathColumn* Column = DataStorage->GetColumn<FDataStorageTypeInfoVersePathColumn>(Row))
					{
						if (!Column->VersePath.IsEmpty())
						{
							const FMapKey Key(Column->VersePath.ToString());
							const RowHandle Existing = DataStorage->LookupMappedRow(NavigationTargetMappingDomain, Key); 
							if (DataStorage->IsRowAvailable(Existing))
							{
								UE_CLOGF(bLogPathWarnings, LogTedsNavigationContext, Warning, "Multiple rows contain the verse path \"%ls\": %llu & %llu", *Column->VersePath.ToString(), Existing, Row);
							}
							else
							{
								DataStorage->MapRow(NavigationTargetMappingDomain, Key, Row);
							}
						}
					}
				}
			}
	
			RowHandle Row;
		};
	
		struct FRemovePathCommand
		{
			void operator()()
			{
				if (ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
				{
					const FMapKey Key(Path);
					if (DataStorage->LookupMappedRow(NavigationTargetMappingDomain, Key) == Row)
					{
						DataStorage->RemoveRowMapping(NavigationTargetMappingDomain, Key);
					}
				}
			}
	
			RowHandle Row;
			FString Path;
		};
		
		DataStorage.RegisterQuery(
			Select(
				"Verse Paths automatically key themselves based on their path",
				FObserver::OnAdd<FDataStorageTypeInfoVersePathColumn>(),
				[](IQueryContext& Context, RowHandle Row, const FDataStorageTypeInfoVersePathColumn& Path)
				{
					if (!Path.VersePath.IsEmpty())
					{
						Context.PushCommand(FRegisterVersePathCommand { .Row = Row });
					}
				}
			)
			.Compile()
		);
	
		DataStorage.RegisterQuery(
			Select(
				"Verse Paths automatically drop their path mappings",
				FObserver::OnRemove<FDataStorageTypeInfoVersePathColumn>(),
				[](IQueryContext& Context, RowHandle Row, const FDataStorageTypeInfoVersePathColumn& Path)
				{
					if (!Path.VersePath.IsEmpty())
					{
						Context.PushCommand(FRemovePathCommand { .Row = Row, .Path = Path.VersePath.ToString() });
					}
				}
			)
			.Compile()
		);
	
		struct FRegisterObjectPathCommand
		{
			void operator()()
			{
				if (ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
				{
					if (const FDataStorageTypeInfoObjectPathColumn* Column = DataStorage->GetColumn<FDataStorageTypeInfoObjectPathColumn>(Row))
					{
						if (!Column->ObjectPath.IsEmpty())
						{
							const FMapKey Key(Column->ObjectPath);
							const RowHandle Existing = DataStorage->LookupMappedRow(NavigationTargetMappingDomain, Key); 
							if (DataStorage->IsRowAvailable(Existing))
							{
								UE_CLOGF(bLogPathWarnings, LogTedsNavigationContext, Warning, "Multiple rows contain the object path \"%ls\": %llu & %llu", *Column->ObjectPath, Existing, Row);
							}
							else
							{
								DataStorage->MapRow(NavigationTargetMappingDomain, Key, Row);
							}
						}
					}
				}
			}
	
			RowHandle Row;
		};

		DataStorage.RegisterQuery(
			Select(
				"Object Paths automatically key themselves based on their path",
				FObserver::OnAdd<FDataStorageTypeInfoObjectPathColumn>(),
				[](IQueryContext& Context, RowHandle Row, const FDataStorageTypeInfoObjectPathColumn& Path)
				{
					if (!Path.ObjectPath.IsEmpty())
					{
						Context.PushCommand(FRegisterObjectPathCommand { .Row = Row });
					}
				}
			)
			.Compile()
		);
	
		DataStorage.RegisterQuery(
			Select(
				"Object Paths automatically drop their path mappings",
				FObserver::OnRemove<FDataStorageTypeInfoObjectPathColumn>(),
				[](IQueryContext& Context, RowHandle Row, const FDataStorageTypeInfoObjectPathColumn& Path)
				{
					if (!Path.ObjectPath.IsEmpty())
					{
						Context.PushCommand(FRemovePathCommand { .Row = Row, .Path = Path.ObjectPath });
					}
				}
			)
			.Compile()
		);
	}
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
