// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsVerseTypeAssetRelations.h"

#include "Containers/ArrayView.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Modules/ModuleManager.h"
#include "TedsAssetDataColumns.h"
#include "TedsTypeInfoModule.h"
#include "UObject/Class.h"
#include "UObject/ObjectKey.h"
#include "UObject/UObjectHash.h"
#include "VerseTypeAssetRelationFactory.h"
#include "Elements/Columns/TedsTypeInfoColumns.h"

namespace UE::Editor::AssetData::Private
{
	struct FVerseTypeAssetRelationProvider
	{
		TObjectKey<const UClass> BaseTypeKey;
		FVerseTypeAssetPathResolver Resolver;
	};

	struct FVerseTypeAssetRelationState
	{
		TArray<FVerseTypeAssetRelationProvider> Providers;
		FDelegateHandle TypeInfoPopulatedHandle;

		static FVerseTypeAssetRelationState& Get()
		{
			static FVerseTypeAssetRelationState Instance;
			return Instance;
		}
	};

	static void UpdateRelationForTypeClass(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::RelationTypeHandle RelationType, const FVerseTypeAssetPathResolver& Resolver,
		const UClass& TypeClass)
	{
		using namespace UE::Editor::DataStorage;

		// Cheap row lookup first: classes filtered out of TEDS have no mapped row and never reach the resolver.
		const RowHandle TypeRow = DataStorage.LookupMappedRow(TypeInfo::TypeMappingDomain, FMapKey(&TypeClass));
		if (!DataStorage.IsRowAvailable(TypeRow))
		{
			return;
		}

		const FSoftObjectPath AssetPath = Resolver(TypeClass);
		if (AssetPath.IsNull())
		{
			return;
		}

		// If both rows are fully in TEDS, set the relation immediately instead of going through the resolve processor.
		const RowHandle AssetRow = DataStorage.LookupMappedRow(AssetData::MappingDomain, FMapKeyView(AssetPath));
		if (DataStorage.IsRowAssigned(TypeRow) && DataStorage.IsRowAssigned(AssetRow))
		{
			const RowHandle ExistingObject = DataStorage.GetRelationObject(RelationType, TypeRow);
			if (ExistingObject == AssetRow)
			{
				// Drop any pending resolve for an outdated path so it can't overwrite the relation.
				DataStorage.RemoveColumn<FUnresolvedVerseTypeAssetColumn>(TypeRow);
				return;
			}

			// Drop any stale relation before creating the new one.
			if (DataStorage.IsRowAvailable(ExistingObject))
			{
				DataStorage.DestroyRelation(RelationType, TypeRow, ExistingObject);
			}

			if (DataStorage.CreateRelation(RelationType, TypeRow, AssetRow) != InvalidRowHandle)
			{
				// Drop any pending resolve for an outdated path so it can't overwrite the relation just set.
				DataStorage.RemoveColumn<FUnresolvedVerseTypeAssetColumn>(TypeRow);
				return;
			}
		}

		// Add to the resolve processor queue.
		DataStorage.AddColumn(TypeRow, FUnresolvedVerseTypeAssetColumn{ .AssetPath = AssetPath });
	}

	static void UpdateRelationsForProvider(UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::RelationTypeHandle RelationType, const FVerseTypeAssetRelationProvider& Provider)
	{
		const UClass* BaseType = Provider.BaseTypeKey.ResolveObjectPtr();
		if (!BaseType)
		{
			return;
		}

		UpdateRelationForTypeClass(DataStorage, RelationType, Provider.Resolver, *BaseType);

		TArray<UClass*> DerivedClasses;
		GetDerivedClasses(BaseType, DerivedClasses, /*bRecursive*/ true);
		for (const UClass* DerivedClass : DerivedClasses)
		{
			if (DerivedClass)
			{
				UpdateRelationForTypeClass(DataStorage, RelationType, Provider.Resolver, *DerivedClass);
			}
		}
	}

	static void UpdateRelations(TConstArrayView<FVerseTypeAssetRelationProvider> Providers)
	{
		using namespace UE::Editor::DataStorage;

		if (Providers.IsEmpty())
		{
			return;
		}

		ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (!DataStorage)
		{
			return;
		}

		const RelationTypeHandle RelationType = DataStorage->FindRelationType(VerseTypeAssetRelationName);
		if (RelationType == InvalidRelationTypeHandle)
		{
			return;
		}

		for (const FVerseTypeAssetRelationProvider& Provider : Providers)
		{
			UpdateRelationsForProvider(*DataStorage, RelationType, Provider);
		}
	}

} // namespace UE::Editor::AssetData::Private

namespace UE::Editor::AssetData
{
	void RegisterVerseTypeAssetRelationProvider(TNotNull<const UClass*> BaseType, FVerseTypeAssetPathResolver Resolver)
	{
		Private::FVerseTypeAssetRelationState& State = Private::FVerseTypeAssetRelationState::Get();

		// Update from a local copy rather than a reference into Providers
		Private::FVerseTypeAssetRelationProvider Provider;
		Provider.BaseTypeKey = BaseType;
		Provider.Resolver = MoveTemp(Resolver);
		State.Providers.Add(Provider);

		// One shot Update in case the rows already exist in TEDS.
		Private::UpdateRelations(MakeConstArrayView(&Provider, 1));
	}

	void UnregisterVerseTypeAssetRelationProvider(TNotNull<const UClass*> BaseType)
	{
		// The object key still compares equal after the class has been garbage collected.
		const TObjectKey<const UClass> BaseTypeKey(BaseType);
		Private::FVerseTypeAssetRelationState::Get().Providers.RemoveAll(
			[BaseTypeKey](const Private::FVerseTypeAssetRelationProvider& Provider)
			{
				return Provider.BaseTypeKey == BaseTypeKey;
			});
	}

	void InitVerseTypeAssetRelations()
	{
		Private::FVerseTypeAssetRelationState& State = Private::FVerseTypeAssetRelationState::Get();

		// Guard against double Init: drop any previous binding so it isn't orphaned by the overwrite below.
		if (State.TypeInfoPopulatedHandle.IsValid())
		{
			UE::Editor::DataStorage::TypeInfo::FTedsTypeInfoModule::GetChecked().OnTypeInfoPopulated().Remove(State.TypeInfoPopulatedHandle);
		}

		// Type rows are destroyed and recreated on every Verse build, so re-mark them each time.
		State.TypeInfoPopulatedHandle =
			UE::Editor::DataStorage::TypeInfo::FTedsTypeInfoModule::GetChecked().OnTypeInfoPopulated().AddLambda([]()
			{
				// Update from a copy: a resolver may register another provider re-entrantly, which would reallocate the array under the iteration.
				const TArray<Private::FVerseTypeAssetRelationProvider> Providers =
					Private::FVerseTypeAssetRelationState::Get().Providers;
				Private::UpdateRelations(Providers);
			});
	}

	void ShutdownVerseTypeAssetRelations()
	{
		Private::FVerseTypeAssetRelationState& State = Private::FVerseTypeAssetRelationState::Get();

		if (UE::Editor::DataStorage::TypeInfo::FTedsTypeInfoModule* TypeInfoModule =
			FModuleManager::Get().GetModulePtr<UE::Editor::DataStorage::TypeInfo::FTedsTypeInfoModule>(TEXT("TedsTypeInfo")))
		{
			TypeInfoModule->OnTypeInfoPopulated().Remove(State.TypeInfoPopulatedHandle);
		}
		State.TypeInfoPopulatedHandle.Reset();
		State.Providers.Empty();
	}
} // namespace UE::Editor::AssetData
