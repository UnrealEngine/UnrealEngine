// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseTypeAssetRelationFactory.h"

#include "DataStorage/MapKey.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementQueryStorageInterfaces.h"
#include "TedsAssetDataColumns.h"
#include "TedsVerseTypeAssetRelations.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseTypeAssetRelationFactory)

void UVerseTypeAssetRelationFactory::RegisterHierarchies(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;

	DataStorage.RegisterRelationType(FRelationRegistrationParams{
		.Name = UE::Editor::AssetData::VerseTypeAssetRelationName,
		.Traits = FTedsRelationTraits{
			// A referring row points at exactly one asset. Object is non-exclusive: distinct rows may reference the same asset;
			// reverse lookups (GetRelationSubject) then return the first subject.
			.Subject = {.bExclusive = true, .DestructionPolicy = FTedsRelationRoleTraits::EDestructionPolicy::CleanUp},
			.Object = {.bExclusive = false, .DestructionPolicy = FTedsRelationRoleTraits::EDestructionPolicy::CleanUp},
			.HierarchyMode = EHierarchyMode::Disabled,
		},
	});
}

void UVerseTypeAssetRelationFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	// Registered in RegisterHierarchies, which runs in the factory pass before RegisterQueries.
	const RelationTypeHandle RelationType = DataStorage.FindRelationType(UE::Editor::AssetData::VerseTypeAssetRelationName);
	if (!ensureMsgf(RelationType != InvalidRelationTypeHandle,
		TEXT("VerseTypeAsset relation type is not registered; the resolve query will not be created.")))
	{
		return;
	}

	// Asset rows stream into TEDS over the whole asset registry scan, so pending type rows are polled per tick.
	DataStorage.RegisterQuery(
		Select(
			TEXT("Resolve Verse type asset relations"),
			FProcessor(EQueryTickPhase::PostPhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage)),
			[RelationType](IQueryContext& Context, RowHandle Row, const FUnresolvedVerseTypeAssetColumn& Unresolved)
			{
				const RowHandle AssetRow = Context.LookupMappedRow(UE::Editor::AssetData::MappingDomain, FMapKeyView(Unresolved.AssetPath));
				if (Context.IsRowAvailable(AssetRow))
				{
					Context.SetRelation(RelationType, Row, AssetRow);
					Context.RemoveColumns<FUnresolvedVerseTypeAssetColumn>(Row);
				}
			})
		.Compile());

	UE::Editor::AssetData::InitVerseTypeAssetRelations();
}

void UVerseTypeAssetRelationFactory::PreShutdown(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	UE::Editor::AssetData::ShutdownVerseTypeAssetRelations();
}
