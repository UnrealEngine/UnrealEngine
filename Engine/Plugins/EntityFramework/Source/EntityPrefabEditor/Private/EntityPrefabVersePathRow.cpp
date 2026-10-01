// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityPrefabVersePathRow.h"

#include "Containers/VersePath.h"
#include "DataStorage/MapKey.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "EntityPrefab.h"
#include "IVerseAccessSpecifierProvider.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

namespace UE::EntityPrefabEditor
{
	namespace Private
	{
		// Mirrors the legacy path, where the generated code's access specifiers were derived from the
		// package's flags.
		UE::Editor::DataStorage::FVersePathClassRowParams MakeDerivedParamsForPrefab(const UEntityPrefab& Prefab)
		{
			using namespace UE::Editor::DataStorage;

			FVersePathClassRowParams Params;
			Params.ConstructorAccess = EVerseAccessLevel::Public;

			const UPackage* Package = Prefab.GetOutermost();
			const EAssetAccessSpecifier AccessSpecifier = Package
				? Package->GetAssetAccessSpecifier()
				: EAssetAccessSpecifier::Public;
			switch (AccessSpecifier)
			{
			case EAssetAccessSpecifier::EpicInternal:
				Params.ReadAccess = EVerseAccessLevel::EpicInternal;
				break;

			case EAssetAccessSpecifier::Private:
				{
					Params.ReadAccess = EVerseAccessLevel::Scoped;

					// The grant path is the class's own enclosing module, i.e. CreateVersePathClassRow's
					// NormalizedPath with its last segment stripped; ApplyAccessGrants resolves this to the
					// same row that EnsureAncestorChain wires up as the class row's VersePathChildOf parent.
					const UClass* Class = Prefab.GeneratedClass.Get();
					const UE::Core::FVersePath ClassVersePath = Class ? Class->GetVersePath() : UE::Core::FVersePath();
					if (ClassVersePath.IsValid())
					{
						const FString NormalizedClassPath = NormalizeVersePathForLookup(ClassVersePath.ToString());
						const int32 SeparatorIndex = FindLastVersePathSeparator(NormalizedClassPath);
						if (SeparatorIndex != INDEX_NONE)
						{
							Params.ReadGrantPaths.Add(NormalizedClassPath.Left(SeparatorIndex));
						}
					}
				}
				break;

			case EAssetAccessSpecifier::Public:
			default:
				Params.ReadAccess = EVerseAccessLevel::Public;
				break;
			}
			return Params;
		}
	}

	UE::Editor::DataStorage::FVersePathClassRowParams MakeParamsForPrefab(const UEntityPrefab& Prefab)
	{
		using namespace UE::Editor::DataStorage;

		const FVerseAccessSpecifier& ReadAccess = Prefab.GetReadAccess();
		const FVerseAccessSpecifier& ConstructAccess = Prefab.GetConstructAccess();
		const TOptional<EVerseAccessLevel> ReadLevel = ReadAccess.GetAccess();
		const TOptional<EVerseAccessLevel> ConstructLevel = ConstructAccess.GetAccess();

		// An axis nobody has set keeps the value derived from the package flags.
		FVersePathClassRowParams Params = Private::MakeDerivedParamsForPrefab(Prefab);
		if (ReadLevel.IsSet())
		{
			Params.bAuthored = true;
			Params.ReadAccess = ReadLevel.GetValue();
			Params.ReadGrantPaths = (Params.ReadAccess == EVerseAccessLevel::Scoped)
				? TArray<FString>(ReadAccess.GetAccessScopes())
				: TArray<FString>();
		}
		if (ConstructLevel.IsSet())
		{
			Params.bAuthored = true;
			Params.ConstructorAccess = ConstructLevel.GetValue();
			Params.ConstructGrantPaths = (Params.ConstructorAccess == EVerseAccessLevel::Scoped)
				? TArray<FString>(ConstructAccess.GetAccessScopes())
				: TArray<FString>();
		}
		return Params;
	}

	UE::Editor::DataStorage::RowHandle FindOrCreateVersePathRow(
		UE::Editor::DataStorage::ICoreProvider& Storage,
		const UEntityPrefab& Prefab)
	{
		using namespace UE::Editor::DataStorage;

		const UClass* GeneratedClass = Prefab.GeneratedClass.Get();
		if (GeneratedClass == nullptr)
		{
			return InvalidRowHandle;
		}

		const UE::Core::FVersePath VersePath = GeneratedClass->GetVersePath();
		if (!VersePath.IsValid())
		{
			return InvalidRowHandle;
		}

		const FString NormalizedPath = NormalizeVersePathForLookup(VersePath.ToString());
		const RowHandle ExistingRow = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(FStringView(NormalizedPath)));
		if (Storage.IsRowAvailable(ExistingRow))
		{
			return ExistingRow;
		}

		return CreateVersePathClassRow(Storage, *GeneratedClass, MakeParamsForPrefab(Prefab));
	}
}
