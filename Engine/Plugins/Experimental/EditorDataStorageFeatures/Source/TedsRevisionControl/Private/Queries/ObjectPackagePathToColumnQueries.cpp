// Copyright Epic Games, Inc. All Rights Reserved.

#include "Queries/ObjectPackagePathToColumnQueries.h"

#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementPackageColumns.h"
#include "Elements/Columns/TypedElementRevisionControlColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Engine/Blueprint.h"
#include "HAL/IConsoleManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ObjectPackagePathToColumnQueries)

namespace UE::Editor::RevisionControl::Private
{
	using namespace UE::Editor::DataStorage;

	static bool bAutoSyncPackageInformation = false;
    FAutoConsoleVariableRef CVarSyncPackageInformation(
    	TEXT("TEDS.RevisionControl.SyncPackageInformation"),
    	bAutoSyncPackageInformation,
    	TEXT("Automatically query package information and fill information into TEDS")
    );

	static void ResolvePackageReference(IQueryContext& Context, const UPackage* Package, const UObject* Object, RowHandle Row, RowHandle PackageRow)
	{
		FTypedElementPackageReference PackageReference;
		PackageReference.Row = PackageRow;
		Context.AddColumn(Row, MoveTemp(PackageReference));

		FTypedElementPackagePathColumn PathColumn;
		FTypedElementPackageLoadedPathColumn LoadedPathColumn;

		Package->GetPathName(nullptr, PathColumn.Path);
		LoadedPathColumn.LoadedPath = Package->GetLoadedPath();

		Context.AddColumn(PackageRow, MoveTemp(PathColumn));
		Context.AddColumn(PackageRow, MoveTemp(LoadedPathColumn));

		if (const UObject* PackageInstance = Package->FindAssetInPackage())
		{
			if (Object == PackageInstance)
			{
				Context.AddColumns<FTedsPrimaryPackageObjectTag>(Row);
			}
			// If the Row Object is a CDO, we have to compare the CDO of the primary package object instead of the object itself
			else if (Context.HasColumn<FTypedElementClassDefaultObjectTag>())
			{
				const UObject* PackageObjectCDO = nullptr;
				// Check if it was BP generated and get the Default Object of that generated class if so
				if(const UBlueprint* PackageObjectBP = Cast<UBlueprint>(Object))
				{
					if (const TSubclassOf<UObject> PackageObjectBPGeneratedClass = PackageObjectBP->GeneratedClass)
					{
						PackageObjectCDO = PackageObjectBPGeneratedClass->GetDefaultObject();
					}
				}
				else
				{
					PackageObjectCDO = Object->GetClass()->GetDefaultObject();
				}
				
				if (Object == PackageObjectCDO)
				{
					Context.AddColumns<FTedsPrimaryPackageObjectTag>(Row);
				}
			}
		}

		Context.SetParentRow(Row, PackageRow);
	};
} // namespace UE::Editor::RevisionControl::Private


void UTypedElementUObjectPackagePathFactory::RegisterHierarchies(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;

	const FHierarchyRegistrationParams Params
	{
		.Name = PackageHierarchyName,
	};

	DataStorage.RegisterHierarchy(Params);
}

void UTypedElementUObjectPackagePathFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage::Queries;
	
	UE::Editor::RevisionControl::Private::CVarSyncPackageInformation->AsVariable()->OnChangedDelegate().AddLambda(
		[this, &DataStorage](IConsoleVariable* AutoPopulate)
		{
			if (AutoPopulate->GetBool())
			{
				RegisterTryAddPackageRef(DataStorage);
			}
			else
			{
				DataStorage.UnregisterQuery(TryAddPackageRef);
			}
		}
	);
	DataStorage.RegisterQuery(
		Select(
			TEXT("Resolve package references"),
			FProcessor(EQueryTickPhase::FrameEnd, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage)),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& Object, const FTypedElementPackageUnresolvedReference& UnresolvedPackageReference)
			{
				RowHandle PackageRow = Context.LookupMappedRow(
					UE::Editor::RevisionControl::MappingDomain, FMapKeyView(UnresolvedPackageReference.PathOnDisk));
				if (!Context.IsRowAvailable(PackageRow))
				{
					return;
				}
				const UObject* ObjectInstance = Object.Object.Get();
				if (!ObjectInstance)
				{
					return;
				}
				const UPackage* Package = ObjectInstance->GetPackage();
				Context.RemoveColumns(Row, { FTypedElementPackageUnresolvedReference::StaticStruct() });

				UE::Editor::RevisionControl::Private::ResolvePackageReference(Context, Package, ObjectInstance, Row, PackageRow);
			})
		.AccessesHierarchy(UE::Editor::DataStorage::PackageHierarchyName)
		.Compile());

	if (UE::Editor::RevisionControl::Private::CVarSyncPackageInformation->GetBool())
	{
		RegisterTryAddPackageRef(DataStorage);
	}
}

void UTypedElementUObjectPackagePathFactory::RegisterTryAddPackageRef(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	struct FRegisterPackageRowCommand
	{
		void operator()()
		{
			if (CoreProvider)
			{
				// Check in case this row was mapped before this command was pushed 
				RowHandle PackageRow = CoreProvider->LookupMappedRow(UE::Editor::RevisionControl::MappingDomain, FMapKey(PackagePathname));
				if (!CoreProvider->IsRowAvailable(PackageRow))
				{
					const RowHandle RevisionControlTable = CoreProvider->FindTable(FName("Editor_RevisionControlTable"));
					if (RevisionControlTable != InvalidRowHandle)
					{
						RowHandle Row = CoreProvider->AddRow(RevisionControlTable);
						CoreProvider->MapRow(UE::Editor::RevisionControl::MappingDomain, FMapKey(PackagePathname), Row);
						if (bIsMapPackage)
						{
							// Also map to the .uasset path
							CoreProvider->MapRow(
								UE::Editor::RevisionControl::MappingDomain,
								FMapKey(FPaths::ChangeExtension(PackagePathname, FPackageName::GetAssetPackageExtension())),
								Row);
						}
					}
				}
			}
		}
		FString PackagePathname;
		ICoreProvider* CoreProvider = nullptr;
		bool bIsMapPackage = false;
	};
	
	TryAddPackageRef = DataStorage.RegisterQuery(
		Select(
			TEXT("Sync UObject package info to columns"),
			FObserver::OnAdd<FTypedElementUObjectColumn>()
				.SetExecutionMode(EExecutionMode::GameThread),
			[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& Object)
			{
				if (const UObject* ObjectInstance = Object.Object.Get(); ObjectInstance != nullptr)
				{
					if (ObjectInstance->HasAnyFlags(RF_Transient))
					{
						// Don't monitor transient objects since they will never exist on disk.
						return;
					}
					
					const UPackage* Target = ObjectInstance->GetPackage();
					if (Target->HasAnyPackageFlags(PKG_Cooked))
					{
						// Don't monitor objects in cooked packages since they are (likely) not under the source control root,
						// and even if they happen to be, we didn't load the loose asset on disk.
						return;
					}

					// Certain Package utilities don't get the .umap and will return the .uasset instead so we want to map this row to both of those
					FString PackageExtension = FPackageName::GetAssetPackageExtension();

					bool bIsMapPackage = false;
					if (Target->ContainsMap())
					{
						bIsMapPackage = true;
						PackageExtension = FPackageName::GetMapPackageExtension();
					}

					FString Path;
					Target->GetPathName(nullptr, Path);
					if (FString PackageFilename; FPackageName::TryConvertLongPackageNameToFilename(Path, PackageFilename, PackageExtension))
					{
						FPaths::NormalizeFilename(PackageFilename);
						FString FullPackageFilename = FPaths::ConvertRelativePathToFull(PackageFilename);
						FMapKeyView Key = FMapKeyView(FullPackageFilename);
						RowHandle PackageRow = Context.LookupMappedRow(UE::Editor::RevisionControl::MappingDomain, Key);
						if (Context.IsRowAvailable(PackageRow))
						{
							const UPackage* Package = ObjectInstance->GetPackage();
							UE::Editor::RevisionControl::Private::ResolvePackageReference(Context, Package, ObjectInstance, Row, PackageRow);
						}
						else
						{
							FTypedElementPackageUnresolvedReference UnresolvedPackageReference;
							UnresolvedPackageReference.PathOnDisk = FullPackageFilename;
							Context.AddColumn(Row, MoveTemp(UnresolvedPackageReference));

							FRegisterPackageRowCommand Command
							{
								.PackagePathname = FullPackageFilename,
								.CoreProvider = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName),
								.bIsMapPackage = bIsMapPackage
							};
							Context.PushCommand(Command);
						}
					}
				}
			})
		.AccessesHierarchy(PackageHierarchyName)
		.Compile());
}
