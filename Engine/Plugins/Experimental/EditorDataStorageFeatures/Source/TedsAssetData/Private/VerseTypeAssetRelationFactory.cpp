// Copyright Epic Games, Inc. All Rights Reserved.

#include "VerseTypeAssetRelationFactory.h"

#include "DataStorage/MapKey.h"
#include "Elements/Columns/TedsTypeInfoColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementQueryStorageInterfaces.h"
#include "TedsAssetDataColumns.h"
#include "TedsTypeInfoUtils.h"
#include "UObject/Class.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseTypeAssetRelationFactory)

namespace UE::Editor::AssetData::Private
{
	/**
	 * Returns the soft path of the content browser asset a digest proxy class was generated from, or a null path when the class carries no asset_proxy attribute. 
         * The lookup walks the super chain so subclasses of a proxy class inherit its backing asset.
	 */
	static FSoftObjectPath ResolveAssetProxyPath(const UClass& TypeClass)
	{
		static const FName AssetProxyMetaDataKey("AssetProxy");

		FString AssetProxyPath;
		if (TypeClass.GetStringMetaDataHierarchical(AssetProxyMetaDataKey, &AssetProxyPath))
		{
			return FSoftObjectPath(AssetProxyPath);
		}

		return FSoftObjectPath();
	}

} // namespace UE::Editor::AssetData::Private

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

	// Type rows are destroyed and recreated on every Verse build; classification rides the PostClassSetup activation the type
	// info factory fires each time it adds type rows, so new rows are classified without any per-domain registration.
	DataStorage.RegisterQuery(
		Select(
			TEXT("Classify Verse asset type rows"),
			FProcessor(EQueryTickPhase::PostPhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
				.MakeActivatable(TypeInfo::PostClassSetupActionName),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementClassTypeInfoColumn& ClassTypeColumn)
			{
				const UClass* TypeClass = ClassTypeColumn.TypeInfo.Get();
				if (!TypeClass)
				{
					return;
				}

				FSoftObjectPath AssetPath = UE::Editor::AssetData::Private::ResolveAssetProxyPath(*TypeClass);
				if (AssetPath.IsNull())
				{
					return;
				}

				Context.AddColumns<FVerseAssetTag>(Row);
				Context.AddColumn(Row, FUnresolvedVerseAssetRelationColumn{ .AssetPath = MoveTemp(AssetPath) });
			})
		.Where()
			.All<FVerseTypeInfoTag>()
			.None<FVerseAssetTag>()
		.Compile());

	// Asset rows stream into TEDS over the whole asset registry scan, so pending type rows are polled per tick.
	DataStorage.RegisterQuery(
		Select(
			TEXT("Resolve Verse type asset relations"),
			FProcessor(EQueryTickPhase::PostPhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage)),
			[RelationType](IQueryContext& Context, RowHandle Row, const FUnresolvedVerseAssetRelationColumn& Unresolved)
			{
				const RowHandle AssetRow = Context.LookupMappedRow(UE::Editor::AssetData::MappingDomain, FMapKeyView(Unresolved.AssetPath));
				if (Context.IsRowAvailable(AssetRow))
				{
					Context.SetRelation(RelationType, Row, AssetRow);
					Context.RemoveColumns<FUnresolvedVerseAssetRelationColumn>(Row);
				}
			})
		.Compile());
}
