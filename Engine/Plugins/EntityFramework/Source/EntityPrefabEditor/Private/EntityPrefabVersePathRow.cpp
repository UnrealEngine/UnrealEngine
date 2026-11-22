// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityPrefabVersePathRow.h"

#include "Containers/VersePath.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "EntityPrefab.h"
#include "TedsVersePathClassRow.h"
#include "TedsVersePathRegistry.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

DEFINE_LOG_CATEGORY_STATIC(LogEntityPrefabVersePathRow, Log, All);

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

					// A private prefab is readable only from its own enclosing module.
					const UClass* Class = Prefab.GeneratedClass.Get();
					const UE::Core::FVersePath ClassVersePath = Class ? Class->GetVersePath() : UE::Core::FVersePath();
					if (ClassVersePath.IsValid())
					{
						FString EnclosingModulePath = GetParentVersePath(ClassVersePath.ToString());
						if (!EnclosingModulePath.IsEmpty())
						{
							Params.ReadGrantPaths.Add(MoveTemp(EnclosingModulePath));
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

		void LogVersePathClassRowError(const UE::UnifiedError::FError& Error, const UEntityPrefab& Prefab)
		{
			namespace Errors = UE::Editor::DataStorage::VersePathRegistry;

			const FString Message = Error.CreateErrorMessage().ToString();
			// A prefab with no Verse path, or before the registry is up, is expected; anything else needs attention.
			if (Error == Errors::InvalidVersePath || Error == Errors::RegistryNotReady)
			{
				UE_LOGF(LogEntityPrefabVersePathRow, Verbose, "Verse path row of '%ls' not updated: %ls", *Prefab.GetPathName(), *Message);
			}
			else
			{
				UE_LOGF(LogEntityPrefabVersePathRow, Warning, "Verse path row of '%ls' not updated: %ls", *Prefab.GetPathName(), *Message);
			}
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

		// An error means the class has no Verse path, so there is no row to find or create.
		const TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> ExistingRow = ResolveClassVersePathRow(Storage, *GeneratedClass);
		if (ExistingRow.HasError())
		{
			return InvalidRowHandle;
		}
		if (ExistingRow.GetValue() != InvalidRowHandle)
		{
			return ExistingRow.GetValue();
		}

		const TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> Created =
			CreateVersePathClassRow(Storage, *GeneratedClass, MakeParamsForPrefab(Prefab));
		LogVersePathClassRowFailure(Created, Prefab);
		return Created.GetValueOr(InvalidRowHandle);
	}

	void LogVersePathClassRowFailure(const TValueOrError<FTedsRowHandle, UE::UnifiedError::FError>& Result, const UEntityPrefab& Prefab)
	{
		if (Result.HasError())
		{
			Private::LogVersePathClassRowError(Result.GetError(), Prefab);
		}
	}

	void LogVersePathClassRowFailure(const TValueOrError<void, UE::UnifiedError::FError>& Result, const UEntityPrefab& Prefab)
	{
		if (Result.HasError())
		{
			Private::LogVersePathClassRowError(Result.GetError(), Prefab);
		}
	}
}
