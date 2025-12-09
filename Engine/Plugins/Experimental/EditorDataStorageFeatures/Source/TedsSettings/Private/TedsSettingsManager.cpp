// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsSettingsManager.h"

#include "Containers/Ticker.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "ISettingsCategory.h"
#include "ISettingsContainer.h"
#include "ISettingsModule.h"
#include "ISettingsSection.h"
#include "Logging/LogMacros.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "TedsSettingsColumns.h"
#include "TedsSettingsLog.h"
#include "UObject/UnrealType.h"

namespace UE::Editor::Settings::Private
{
	static UE::Editor::DataStorage::FMapKey GenerateContainerIndexKey(const FName& ContainerName)
	{
		FString Key = "ISettingsContainer: ";
		ContainerName.AppendString(Key);

		return UE::Editor::DataStorage::FMapKey(MoveTemp(Key));
	}

	static UE::Editor::DataStorage::FMapKey GenerateCategoryIndexKey(const FName& ContainerName, const FName& CategoryName)
	{
		FString Key = "ISettingsCategory: ";
		ContainerName.AppendString(Key);
		Key.AppendChar(TEXT(','));
		CategoryName.AppendString(Key);

		return UE::Editor::DataStorage::FMapKey(MoveTemp(Key));
	}

	static UE::Editor::DataStorage::FMapKey GenerateSectionIndexKey(const FName& ContainerName, const FName& CategoryName, const FName& SectionName)
	{
		FString Key = "ISettingsSection: ";
		ContainerName.AppendString(Key);
		Key.AppendChar(TEXT(','));
		CategoryName.AppendString(Key);
		Key.AppendChar(TEXT(','));
		SectionName.AppendString(Key);
	
		return UE::Editor::DataStorage::FMapKey(MoveTemp(Key));
	}
}

FTedsSettingsManager::FTedsSettingsManager()
	: bIsInitialized{ false }
	, SelectAllSettingsQuery{ UE::Editor::DataStorage::InvalidQueryHandle }
	, SettingsContainerTable{ UE::Editor::DataStorage::InvalidTableHandle }
	, SettingsCategoryTable{ UE::Editor::DataStorage::InvalidTableHandle }
	, SettingsPropertyTable{ UE::Editor::DataStorage::InvalidTableHandle }
	, SettingsHierarchy{ }
{
}

void FTedsSettingsManager::Initialize()
{
	if (!bIsInitialized)
	{
		using namespace UE::Editor::DataStorage;
		auto OnDataStorage = [this]
			{
				ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
				check(DataStorage);

				RegisterTables(*DataStorage);
				RegisterHierarchies(*DataStorage);
				RegisterQueries(*DataStorage);
				RegisterActiveSettings();
			};

		if (AreEditorDataStorageFeaturesEnabled())
		{
			OnDataStorage();
		}
		else
		{
			OnEditorDataStorageFeaturesEnabled().AddSPLambda(this, OnDataStorage);
		}

		bIsInitialized = true;
	}
}

void FTedsSettingsManager::Shutdown()
{
	if (bIsInitialized)
	{
		using namespace UE::Editor::DataStorage;
		OnEditorDataStorageFeaturesEnabled().RemoveAll(this);

		if (AreEditorDataStorageFeaturesEnabled())
		{
			ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			check(DataStorage);

			UnregisterActiveSettings();
			UnregisterQueries(*DataStorage);
		}

		bIsInitialized = false;
	}
}

UE::Editor::DataStorage::RowHandle FTedsSettingsManager::FindSettingsContainer(const FName& ContainerName) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::Settings::Private;

	if (bIsInitialized)
	{
		if (const ICoreProvider* DataStorage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName))
		{
			FMapKey ContainerIndexKey = GenerateContainerIndexKey(ContainerName);

			return DataStorage->LookupMappedRow(Settings::MappingDomain, ContainerIndexKey);
		}
	}

	return InvalidRowHandle;
}

UE::Editor::DataStorage::RowHandle FTedsSettingsManager::FindSettingsCategory(const FName& ContainerName, const FName& CategoryName) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::Settings::Private;

	if (bIsInitialized)
	{
		if (const ICoreProvider* DataStorage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName))
		{
			FMapKey CategoryIndexKey = GenerateCategoryIndexKey(ContainerName, CategoryName);

			return DataStorage->LookupMappedRow(Settings::MappingDomain, CategoryIndexKey);
		}
	}

	return InvalidRowHandle;
}

UE::Editor::DataStorage::RowHandle FTedsSettingsManager::FindSettingsSection(const FName& ContainerName, const FName& CategoryName, const FName& SectionName) const
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::Settings::Private;

	if (bIsInitialized)
	{
		if (const ICoreProvider* DataStorage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName))
		{
			FMapKey SectionIndexKey = GenerateSectionIndexKey(ContainerName, CategoryName, SectionName);

			return DataStorage->LookupMappedRow(Settings::MappingDomain, SectionIndexKey);
		}
	}

	return InvalidRowHandle;
}

bool FTedsSettingsManager::GetSettingsSectionFromRow(UE::Editor::DataStorage::RowHandle Row, FName& OutContainerName, FName& OutCategoryName, FName& OutSectionName)
{
	using namespace UE::Editor::DataStorage;

	if (bIsInitialized)
	{
		if (const ICoreProvider* DataStorage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName))
		{
			if (DataStorage->IsRowAvailable(Row) && (DataStorage->HasColumns<FSettingsSectionTag>(Row)))
			{
				const FSettingsContainerReferenceColumn* ContainerReferenceColumn = DataStorage->GetColumn<FSettingsContainerReferenceColumn>(Row);
				const FSettingsCategoryReferenceColumn* CategoryReferenceColumn = DataStorage->GetColumn<FSettingsCategoryReferenceColumn>(Row);
				const FSettingsNameColumn* NameColumn = DataStorage->GetColumn<FSettingsNameColumn>(Row);

				if (ContainerReferenceColumn && CategoryReferenceColumn && NameColumn)
				{
					OutContainerName = ContainerReferenceColumn->ContainerName;
					OutCategoryName = CategoryReferenceColumn->CategoryName;
					OutSectionName = NameColumn->Name;

					return true;
				}
			}
		}
	}

	return false;
}

bool FTedsSettingsManager::GetSettingsCategoryFromRow(UE::Editor::DataStorage::RowHandle Row, FName& OutContainerName, FName& OutCategoryName)
{
	using namespace UE::Editor::DataStorage;

	if (bIsInitialized)
	{
		if (const ICoreProvider* DataStorage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName))
		{
			if (DataStorage->IsRowAvailable(Row) && DataStorage->HasColumns<FSettingsCategoryTag>(Row))
			{
				const FSettingsContainerReferenceColumn* ContainerReferenceColumn = DataStorage->GetColumn<FSettingsContainerReferenceColumn>(Row);
				const FSettingsNameColumn* NameColumn = DataStorage->GetColumn<FSettingsNameColumn>(Row);

				if (ContainerReferenceColumn && NameColumn)
				{
					OutContainerName = ContainerReferenceColumn->ContainerName;
					OutCategoryName = NameColumn->Name;

					return true;
				}
			}
		}
	}

	return false;
}

void FTedsSettingsManager::RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;

	if (SettingsContainerTable == InvalidTableHandle)
	{
		SettingsContainerTable = DataStorage.RegisterTable(
			TTypedElementColumnTypeList<FSettingsNameColumn, FDisplayNameColumn, FDescriptionColumn, FSettingsContainerTag>(),
			FName(TEXT("Editor_SettingsContainerTable")));
	}

	if (SettingsCategoryTable == InvalidTableHandle)
	{
		SettingsCategoryTable = DataStorage.RegisterTable(
			TTypedElementColumnTypeList<FSettingsContainerReferenceColumn, FSettingsNameColumn, FDisplayNameColumn, FDescriptionColumn, FSettingsCategoryTag>(),
			FName(TEXT("Editor_SettingsCategoryTable")));
	}

	if (SettingsPropertyTable == InvalidTableHandle)
	{
		SettingsPropertyTable = DataStorage.RegisterTable(
			TTypedElementColumnTypeList<FSettingsNameColumn, FDisplayNameColumn, FDescriptionColumn, FSettingsPropertyTag>(),
			FName(TEXT("Editor_SettingsPropertyTable")));
	}
}

void FTedsSettingsManager::RegisterHierarchies(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;

	FHierarchyRegistrationParams HierarchyRegistrationParams
	{
		.Name = UE::Editor::DataStorage::Settings::HierarchyName
	};

	SettingsHierarchy = DataStorage.RegisterHierarchy(HierarchyRegistrationParams);
}

void FTedsSettingsManager::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage::Queries;

	if (SelectAllSettingsQuery == UE::Editor::DataStorage::InvalidQueryHandle)
	{
		SelectAllSettingsQuery = DataStorage.RegisterQuery(
			Select()
				.ReadOnly<FSettingsContainerReferenceColumn, FSettingsCategoryReferenceColumn, FSettingsNameColumn>()
			.Where()
				.All<FSettingsSectionTag>()
			.Compile());
	}
}

void FTedsSettingsManager::UnregisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	DataStorage.UnregisterQuery(SelectAllSettingsQuery);
	SelectAllSettingsQuery = UE::Editor::DataStorage::InvalidQueryHandle;
}

void FTedsSettingsManager::RegisterActiveSettings()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(TedsSettingsManager.RegisterActiveSettings);

	ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings");
	check(SettingsModule);

	TArray<FName> ContainerNames;
	SettingsModule->GetContainerNames(ContainerNames);

	for (FName ContainerName : ContainerNames)
	{
		RegisterSettingsContainer(ContainerName);
	}

	SettingsModule->OnContainerAdded().AddSP(this, &FTedsSettingsManager::RegisterSettingsContainer);
}

void FTedsSettingsManager::RegisterSettingsContainer(const FName& ContainerName)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::Settings::Private;

	TRACE_CPUPROFILER_EVENT_SCOPE(TedsSettingsManager.RegisterSettingsContainer);

	ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings");
	check(SettingsModule);

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	check(DataStorage);

	UE_LOG(LogTedsSettings, Verbose, TEXT("Register Settings Container : '%s'"), *ContainerName.ToString());

	ISettingsContainerPtr ContainerPtr = SettingsModule->GetContainer(ContainerName);

	FMapKey ContainerIndexKey = GenerateContainerIndexKey(ContainerName);
	RowHandle ContainerRow = DataStorage->LookupMappedRow(Settings::MappingDomain, ContainerIndexKey);
	if (ContainerRow == InvalidRowHandle)
	{
		ContainerRow = DataStorage->AddRow(SettingsContainerTable);
		DataStorage->AddColumn<FSettingsNameColumn>(ContainerRow, { .Name = ContainerName });
		DataStorage->AddColumn<FDisplayNameColumn>(ContainerRow, { .DisplayName = ContainerPtr->GetDisplayName() });
		DataStorage->AddColumn<FDescriptionColumn>(ContainerRow, { .Description = ContainerPtr->GetDescription() });
		DataStorage->AddColumn<FSettingsContainerTag>(ContainerRow);

		DataStorage->MapRow(Settings::MappingDomain, MoveTemp(ContainerIndexKey), ContainerRow);
	}

	TArray<ISettingsCategoryPtr> Categories;
	ContainerPtr->GetCategories(Categories);

	for (ISettingsCategoryPtr CategoryPtr : Categories)
	{
		const bool bQueryExistingRows = false;
		UpdateSettingsCategory(CategoryPtr, ContainerRow, bQueryExistingRows);
	}

	// OnCategoryModified is called at the same time as OnSectionRemoved so we only bind to OnCategoryModified for add / update / remove
	ContainerPtr->OnCategoryModified().AddSPLambda(this, [this, ContainerPtr, ContainerRow](const FName& ModifiedCategoryName)
		{
			UE_LOG(LogTedsSettings, Verbose, TEXT("Settings Category modified : '%s->%s'"), *ContainerPtr->GetName().ToString(), *ModifiedCategoryName.ToString());

			ISettingsCategoryPtr CategoryPtr = ContainerPtr->GetCategory(ModifiedCategoryName);

			UpdateSettingsCategory(CategoryPtr, ContainerRow);
		});
}

void FTedsSettingsManager::UnregisterActiveSettings()
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::Settings::Private;

	TRACE_CPUPROFILER_EVENT_SCOPE(TedsSettingsManager.UnregisterActiveSettings);

	ISettingsModule* SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>("Settings");
	check(SettingsModule);

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	check(DataStorage);

	ICompatibilityProvider* DataStorageCompatibility = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	check(DataStorageCompatibility);

	SettingsModule->OnContainerAdded().RemoveAll(this);

	TArray<FName> ContainerNames;
	SettingsModule->GetContainerNames(ContainerNames);

	for (FName ContainerName : ContainerNames)
	{
		UE_LOG(LogTedsSettings, Verbose, TEXT("Unregister Settings Container : '%s'"), *ContainerName.ToString());

		ISettingsContainerPtr ContainerPtr = SettingsModule->GetContainer(ContainerName);

		ContainerPtr->OnCategoryModified().RemoveAll(this);

		FMapKey ContainerIndexKey = GenerateContainerIndexKey(ContainerName);
		RowHandle ContainerRow = DataStorage->LookupMappedRow(Settings::MappingDomain, ContainerIndexKey);
		if (ContainerRow != InvalidRowHandle)
		{
			TArray<TWeakObjectPtr<UObject>> ObjectsToRemove;
			FRowHandleArray RowsToRemove;
			auto VisitRow = [DataStorage, DataStorageCompatibility, &RowsToRemove, &ObjectsToRemove](const ICoreProvider&, RowHandle, RowHandle TargetRow)
			{
				if (FTypedElementUObjectColumn* UObjectColumn = DataStorage->GetColumn<FTypedElementUObjectColumn>(TargetRow))
				{
					ObjectsToRemove.Add(UObjectColumn->Object);
				}
				else
				{
					RowsToRemove.Add(TargetRow);
				}
			};

			DataStorage->WalkDepthFirst(SettingsHierarchy, ContainerRow, VisitRow);
			DataStorage->BatchRemoveRows(RowsToRemove.GetRows());

			for (TWeakObjectPtr<UObject> ObjectToRemove : ObjectsToRemove)
			{
				DataStorageCompatibility->RemoveCompatibleObject(ObjectToRemove);
			}
		}
	}
}

void FTedsSettingsManager::UpdateSettingsCategory(TSharedPtr<ISettingsCategory> SettingsCategory, UE::Editor::DataStorage::RowHandle ContainerRow, const bool bQueryExistingRows)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::Settings::Private;

	TRACE_CPUPROFILER_EVENT_SCOPE(TedsSettingsManager.UpdateSettingsCategory);

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	check(DataStorage);

	ICompatibilityProvider* DataStorageCompatibility = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	check(DataStorageCompatibility);

	const FName& ContainerName = DataStorage->GetColumn<FSettingsNameColumn>(ContainerRow)->Name;
	const FName& CategoryName = SettingsCategory->GetName();

	UE_LOG(LogTedsSettings, Verbose, TEXT("Update Settings Category: '%s->%s'"), *ContainerName.ToString(), *CategoryName.ToString());

	FMapKey CategoryIndexKey = GenerateCategoryIndexKey(ContainerName, CategoryName);

	RowHandle CategoryRow = DataStorage->LookupMappedRow(Settings::MappingDomain, CategoryIndexKey);
	if (CategoryRow == InvalidRowHandle)
	{
		CategoryRow = DataStorage->AddRow(SettingsCategoryTable);

		DataStorage->AddColumn<FSettingsContainerReferenceColumn>(CategoryRow, { .ContainerName = ContainerName, .ContainerRow = ContainerRow });
		DataStorage->AddColumn<FSettingsNameColumn>(CategoryRow, { .Name = CategoryName });
		DataStorage->AddColumn<FDisplayNameColumn>(CategoryRow, { .DisplayName = SettingsCategory->GetDisplayName() });
		DataStorage->AddColumn<FDescriptionColumn>(CategoryRow, { .Description = SettingsCategory->GetDescription() });
		DataStorage->AddColumn<FSettingsCategoryTag>(CategoryRow);

		DataStorage->SetParentRow(SettingsHierarchy, CategoryRow, ContainerRow);

		DataStorage->MapRow(Settings::MappingDomain, MoveTemp(CategoryIndexKey), CategoryRow);
	}

	TArray<RowHandle> OldRowHandles;
	TArray<FName> OldSectionNames;

	// Gather all existing section rows for the given { ContainerName, CategoryName } pair.
	if (bQueryExistingRows)
	{
		using namespace UE::Editor::DataStorage::Queries;

		DataStorage->RunQuery(SelectAllSettingsQuery, CreateDirectQueryCallbackBinding(
			[&OldRowHandles, &OldSectionNames, &ContainerName, &CategoryName](
				IDirectQueryContext& Context,
				const FSettingsContainerReferenceColumn* ContainerColumns,
				const FSettingsCategoryReferenceColumn* CategoryColumns,
				const FSettingsNameColumn* SectionNameColumns)
			{
				const uint32 RowCount = Context.GetRowCount();

				for (uint32 RowIndex = 0; RowIndex < RowCount; ++RowIndex)
				{
					const FName& TempContainerName = ContainerColumns[RowIndex].ContainerName;
					const FName& TempCategoryName = CategoryColumns[RowIndex].CategoryName;
					if (TempContainerName == ContainerName &&
						TempCategoryName == CategoryName)
					{
						OldRowHandles.Emplace(Context.GetRowHandles()[RowIndex]);
						OldSectionNames.Emplace(SectionNameColumns[RowIndex].Name);
					}
				}
			}));
	}

	TArray<FName> NewSectionNames;
	TArray<ISettingsSectionPtr> NewSections;

	const bool bIgnoreVisibility = true;
	SettingsCategory->GetSections(NewSections, bIgnoreVisibility);

	// Iterate the category and add rows for all sections ( replace any existing row for the section as its object may have changed )
	for (ISettingsSectionPtr SectionPtr : NewSections)
	{
		const FName& SectionName = SectionPtr->GetName();

		if (TStrongObjectPtr<UObject> SettingsObjectPtr = SectionPtr->GetSettingsObject().Pin(); SettingsObjectPtr)
		{
			NewSectionNames.Emplace(SectionName);

			FMapKey SectionIndexKey = GenerateSectionIndexKey(ContainerName, CategoryName, SectionName);

			RowHandle OldSectionRow = DataStorage->LookupMappedRow(Settings::MappingDomain, SectionIndexKey);
			if (OldSectionRow != InvalidRowHandle)
			{
				UE_LOG(LogTedsSettings, Verbose, TEXT("Settings Section : '%s' is already in data storage"), *SectionName.ToString());
			}

			RowHandle NewSectionRow = DataStorageCompatibility->AddCompatibleObject(SettingsObjectPtr);

			DataStorage->AddColumn<FSettingsSectionTag>(NewSectionRow);
			DataStorage->AddColumn<FSettingsContainerReferenceColumn>(NewSectionRow, { .ContainerName = ContainerName, .ContainerRow = ContainerRow });
			DataStorage->AddColumn<FSettingsCategoryReferenceColumn>(NewSectionRow, { .CategoryName = CategoryName, .CategoryRow = CategoryRow });
			DataStorage->AddColumn<FSettingsNameColumn>(NewSectionRow, { .Name = SectionName });
			DataStorage->AddColumn<FDisplayNameColumn>(NewSectionRow, { .DisplayName = SectionPtr->GetDisplayName() });
			DataStorage->AddColumn<FDescriptionColumn>(NewSectionRow, { .Description = SectionPtr->GetDescription() });
			
			if (OldSectionRow != InvalidRowHandle && OldSectionRow != NewSectionRow)
			{
				// Remove the old section row and any child property rows.
				FRowHandleArray RowsToRemove;
				auto VisitRow = [DataStorage, OldSectionRow, &RowsToRemove](const ICoreProvider&, RowHandle, RowHandle TargetRow)
				{
					if (TargetRow != OldSectionRow)
					{
						RowsToRemove.Add(TargetRow);
					}
				};

				DataStorage->WalkDepthFirst(SettingsHierarchy, OldSectionRow, VisitRow);
				DataStorage->BatchRemoveRows(RowsToRemove.GetRows());

				if (FTypedElementUObjectColumn* UObjectColumn = DataStorage->GetColumn<FTypedElementUObjectColumn>(OldSectionRow))
				{
					DataStorageCompatibility->RemoveCompatibleObject(UObjectColumn->Object);
				}
				else
				{
					DataStorage->RemoveRow(OldSectionRow);
				}

				UE_LOG(LogTedsSettings, Verbose, TEXT("Removed Settings Section : '%s'"), *SectionName.ToString());
			}
			
			UE_CLOG(OldSectionRow != NewSectionRow, LogTedsSettings, Verbose, TEXT("Added Settings Section : '%s'"), *SectionName.ToString());
			UE_CLOG(OldSectionRow == NewSectionRow, LogTedsSettings, Verbose, TEXT("Updated Settings Section : '%s'"), *SectionName.ToString());

			SetParentRowOnceBothRowsAreAssigned(SettingsHierarchy, NewSectionRow, CategoryRow);
			
			DataStorage->MapRow(Settings::MappingDomain, MoveTemp(SectionIndexKey), NewSectionRow);

			if (OldSectionRow != NewSectionRow)
			{
				for (FProperty* Property = SettingsObjectPtr->GetClass()->PropertyLink; Property; Property = Property->PropertyLinkNext)
				{
					if (Property->HasAnyPropertyFlags(CPF_Transient) || !Property->HasAnyPropertyFlags(CPF_Edit))
					{
						continue;
					}

					RowHandle NewPropertyRow = DataStorage->AddRow(SettingsPropertyTable);

					DataStorage->AddColumn<FSettingsPropertyTag>(NewPropertyRow);
					DataStorage->AddColumn<FSettingsNameColumn>(NewPropertyRow, { .Name = Property->GetFName() });
					DataStorage->AddColumn<FDisplayNameColumn>(NewPropertyRow, { .DisplayName = Property->GetDisplayNameText() });
					DataStorage->AddColumn<FDescriptionColumn>(NewPropertyRow, { .Description = Property->GetToolTipText() });

					DataStorage->SetParentRow(SettingsHierarchy, NewPropertyRow, NewSectionRow);
				}
			}
		}
	}

	// Iterate the old sections and remove rows not in the new sections list.
	for (int32 RowIndex = 0; RowIndex < OldSectionNames.Num(); ++RowIndex)
	{
		const FName& OldSectionName = OldSectionNames[RowIndex];

		if (NewSectionNames.Contains(OldSectionName))
		{
			continue;
		}

		RowHandle OldSectionRow = OldRowHandles[RowIndex];
		check(OldSectionRow != InvalidRowHandle);

		// Remove the old section row and any child property rows.
		FRowHandleArray RowsToRemove;
		auto VisitRow = [DataStorage, OldSectionRow, &RowsToRemove](const ICoreProvider&, RowHandle, RowHandle TargetRow)
			{
				if (TargetRow != OldSectionRow)
				{
					RowsToRemove.Add(TargetRow);
				}
			};

		DataStorage->WalkDepthFirst(SettingsHierarchy, OldSectionRow, VisitRow);
		DataStorage->BatchRemoveRows(RowsToRemove.GetRows());

		if (FTypedElementUObjectColumn* UObjectColumn = DataStorage->GetColumn<FTypedElementUObjectColumn>(OldSectionRow))
		{
			DataStorageCompatibility->RemoveCompatibleObject(UObjectColumn->Object);
		}
		else
		{
			DataStorage->RemoveRow(OldSectionRow);
		}

		UE_LOG(LogTedsSettings, Verbose, TEXT("Removed Settings Section : '%s'"), *OldSectionName.ToString());
	}
}

void FTedsSettingsManager::SetParentRowOnceBothRowsAreAssigned(
	UE::Editor::DataStorage::FHierarchyHandle Hierarchy,
	UE::Editor::DataStorage::RowHandle Target,
	UE::Editor::DataStorage::RowHandle Parent)
{
	using namespace UE::Editor::DataStorage;

	TRACE_CPUPROFILER_EVENT_SCOPE(TedsSettingsManager.SetParentRowOnceBothRowsAreAssigned);

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);

	// If the hierarchy is no longer valid or either row is no longer available, then we abort the attempt to establish the relationship.
	if (!DataStorage ||
		!DataStorage->IsValidHierarchyHandle(Hierarchy) ||
		!DataStorage->IsRowAvailable(Target) ||
		!DataStorage->IsRowAvailable(Parent))
	{
		return;
	}

	// If both rows are assigned, then it is now safe to establish the relationship.
	if (DataStorage->IsRowAssigned(Target) && DataStorage->IsRowAssigned(Parent))
	{
		DataStorage->SetParentRow(Hierarchy, Target, Parent);
	}
	// Else one of the rows must be available but not yet assigned, so defer another tick and try again.
	else
	{
		ExecuteOnGameThread(UE_SOURCE_LOCATION, [WeakThis = SharedThis(this).ToWeakPtr(), Hierarchy, Target, Parent]()
		{
			if (TSharedPtr<FTedsSettingsManager> This = WeakThis.Pin())
			{
				This->SetParentRowOnceBothRowsAreAssigned(Hierarchy, Target, Parent);
			}
		});
	}
}
