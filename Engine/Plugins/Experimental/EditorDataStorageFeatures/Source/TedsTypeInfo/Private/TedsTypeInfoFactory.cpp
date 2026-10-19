// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsTypeInfoFactory.h"

#include "Elements/Columns/TedsTypeInfoColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"

#include "Modules/ModuleManager.h"
#include "ClassViewerFilter.h"
#include "ClassViewerModule.h"

#include "TedsTypeInfoModule.h"
#include "TedsTypeInfoUtils.h"

#include "Containers/VersePath.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementQueryStorageInterfaces.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementRowHandleArrayView.h"
#include "TedsAlerts.h"
#include "TedsAlertColumns.h"
#include "Columns/TedsPropertyNodeColumns.h"

#include "HAL/IConsoleManager.h"
#include "UObject/InstanceDataObjectUtils.h"
#include "UObject/PropertyBagRepository.h"

#include "UObject/UObjectIterator.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMVerseClass.h"

namespace UE::Editor::DataStorage::Internal
{
	// Helper for unmangling verse names. Copied here as there's no shared helper util currently
	static FString UnmanglePropertyName(const FName MaybeMangledName, bool& bOutNameWasMangled)
	{
		FString Result = MaybeMangledName.ToString();
		if (Result.StartsWith(TEXTVIEW("__verse_0x")))
		{
			// chop "__verse_0x" (10 char) + CRC (8 char) + "_" (1 char)
			Result = Result.RightChop(19);
			bOutNameWasMangled = true;
		}
		else
		{
			bOutNameWasMangled = false;
		}
		return Result;
	}

	/** Class viewer filter state shared by every class checked in one pass. */
	struct FClassFilterContext
	{
		explicit FClassFilterContext(FClassViewerModule& ClassViewerModule)
			: GlobalClassFilter(ClassViewerModule.GetGlobalClassViewerFilter())
			, ClassFilterFuncs(ClassViewerModule.CreateFilterFuncs())
		{
		}

		TSharedPtr<IClassViewerFilter> GlobalClassFilter;
		TSharedRef<FClassViewerFilterFuncs> ClassFilterFuncs;
		FClassViewerInitializationOptions ClassViewerOptions;
	};
}

TAutoConsoleVariable<bool> CVarTEDSTypeInfoOnlyVerseProperties(TEXT("TEDS.Feature.TypeInfoIntegration.OnlyStoreVerseProperties"),
	true,
	TEXT("When true we will only store properties of Verse Classes"));

void UTypeInfoFactory::PreRegister(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	DataStorage.OnUpdateCompleted().AddUObject(this, &UTypeInfoFactory::OnDatabaseUpdateCompleted);
}

void UTypeInfoFactory::RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::ICompatibilityProvider& DataStorageCompatability)
{
	using namespace UE::Editor::DataStorage;

	Super::RegisterTables(DataStorage, DataStorageCompatability);

	DataStorage.RegisterTable({
		FTypeInfoTag::StaticStruct(),
		FTypedElementLabelColumn::StaticStruct(),
	}, TypeInfo::TypeTableName);

	PropertyTable = DataStorage.RegisterTable({
		FPropertyInfoTag::StaticStruct(),
		FPropertyNameColumn::StaticStruct(),
		FPropertyOwnerTypeRowHandleColumn::StaticStruct(),
		FPropertyTypeNameInfoColumn::StaticStruct(),
		FPropertyTypeNameColumn::StaticStruct(),
	}, TypeInfo::PropertyTableName);
}

void UTypeInfoFactory::RegisterHierarchies(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;

	const FRelationRegistrationParams TypeRelationParams
	{
		.Name = TypeInfo::TypeInheritsFromRelationName,
		.Traits =
		{
			.Subject = { .bExclusive = false, .DestructionPolicy = FTedsRelationRoleTraits::EDestructionPolicy::CleanUp },
			.Object = { .bExclusive = false, .DestructionPolicy = FTedsRelationRoleTraits::EDestructionPolicy::CleanUp },
			.HierarchyMode = EHierarchyMode::Disabled,
		},
	};

	DataStorage.RegisterRelationType(TypeRelationParams);

	const FHierarchyRegistrationParams PropertyHierarchyParams
	{
		.Name = TypeInfo::PropertyHierarchyName,
	};

	PropertyHierarchyHandle = DataStorage.RegisterHierarchy(PropertyHierarchyParams);
}

void UTypeInfoFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	const RelationTypeHandle TypeRelation = DataStorage.FindRelationType(TypeInfo::TypeInheritsFromRelationName);

	DataStorage.RegisterQuery(
		Select(
			TEXT("Invalidate Type Relations"),
			FProcessor(EQueryTickPhase::DuringPhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::Default))
				.MakeActivatable(TypeInfo::ClassSetupActionName),
			[](IQueryContext& Context, const RowHandle* Rows)
			{
				Context.AddColumns<FTypeInfoRequiresRelationUpdateTag>(
					FRowHandleArrayView(Context.GetRowHandles(), FRowHandleArrayView::EFlags::IsUnique));
			})
			.Where()
				.Any<FClassTypeInfoTag, FTypeInstanceTag>()
				.None<FTypeInfoRequiresRelationUpdateTag>()
			.Compile());

	DataStorage.RegisterQuery(
		Select(
			TEXT("Setup Type Relations"),
			FProcessor(EQueryTickPhase::DuringPhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::Default)),
			[TypeRelation](IQueryContext& Context, RowHandle Row, const FTypedElementClassTypeInfoColumn& ClassTypeColumn)
			{
				const UClass* ClassInfo = ClassTypeColumn.TypeInfo.Get();
				if (!ClassInfo)
				{
					return;
				}

				TArray<RowHandle, TInlineAllocator<8>> ParentRows;
				bool bPendingParent = false;
				auto AddParent = [&Context, &ParentRows, &bPendingParent, Row](const UClass* ParentClass)
				{
					if (!ParentClass)
					{
						return;
					}
					const RowHandle ParentRow = Context.LookupMappedRow(TypeInfo::TypeMappingDomain, FMapKey(ParentClass));
					if (Context.IsRowAssigned(ParentRow) && ParentRow != Row)
					{
						ParentRows.AddUnique(ParentRow);
					}
					else if (Context.IsRowAvailable(ParentRow))
					{
						bPendingParent = true;
					}
				};

				AddParent(ClassInfo->GetSuperClass());
				if (const UVerseClass* VerseClass = Cast<UVerseClass>(ClassInfo))
				{
					for (const TObjectPtr<UVerseClass>& Interface : VerseClass->DirectInterfaces)
					{
						AddParent(Interface.Get());
					}
				}

				// A reserved parent keeps the tag so the row is reconciled again once that parent is assigned.
				Context.SetRelations(TypeRelation, Row, FRowHandleArrayView(ParentRows, FRowHandleArrayView::EFlags::IsUnique));
				if (!bPendingParent)
				{
					Queries::FBuilderScope Scope = Context.CreateStagedBuilderScope(Row);
					Context.ChangeColumns(Scope).Remove<FTypeInfoRequiresRelationUpdateTag>().Commit();
				}
			})
			.Where()
				.All<FTypeInfoRequiresRelationUpdateTag, FClassTypeInfoTag>()
			.Compile());

	DataStorage.RegisterQuery(
		Select(
			TEXT("Setup Type Instance Relations"),
			FProcessor(EQueryTickPhase::DuringPhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::Default)),
			[TypeRelation](IQueryContext& Context, RowHandle Row, const FTypedElementClassTypeInfoColumn& ClassTypeColumn)
			{
				const UClass* ClassInfo = ClassTypeColumn.TypeInfo.Get();
				if (!ClassInfo)
				{
					return;
				}

				const RowHandle ClassRow = Context.LookupMappedRow(TypeInfo::TypeMappingDomain, FMapKey(ClassInfo));
				if (Context.IsRowAvailable(ClassRow) && !Context.IsRowAssigned(ClassRow))
				{
					// A reserved class row keeps the tag so the row is reconciled again once the class row is assigned.
					return;
				}
				if (Context.IsRowAssigned(ClassRow))
				{
					Context.SetRelations(TypeRelation, Row, FRowHandleArrayView({ ClassRow }, FRowHandleArrayView::EFlags::IsUnique));
				}
				Queries::FBuilderScope Scope = Context.CreateStagedBuilderScope(Row);
				Context.ChangeColumns(Scope).Remove<FTypeInfoRequiresRelationUpdateTag>().Commit();
			})
			.Where()
				.All<FTypeInfoRequiresRelationUpdateTag, FTypeInstanceTag>()
			.Compile());

	// Populate our type info on register if our CVar is enabled
	static const auto TedsTypeInfoEnabledCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("TEDS.Feature.TypeInfoIntegration.Enable"));
	if (TedsTypeInfoEnabledCVar && TedsTypeInfoEnabledCVar->GetBool())
	{
		RefreshAllTypeInfo();
	}

	TypeInfo::FTedsTypeInfoModule::GetChecked().SetTypeInfoFactoryEnabled();
}

void UTypeInfoFactory::PreShutdown(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	DataStorage.OnUpdateCompleted().RemoveAll(this);
}

void UTypeInfoFactory::OnDatabaseUpdateCompleted()
{
	if (bRefreshTypeInfoQueued)
	{
		PopulateTypeInfo<UClass>();
		bRefreshTypeInfoQueued = false;
	}
}

void UTypeInfoFactory::ClearAllTypeInfo()
{
	using namespace UE::Editor::DataStorage;
	ClearTypeInfoByTag<FPropertyInfoTag>();
	ClearTypeInfoByTag<FTypeInfoTag>();
}

void UTypeInfoFactory::RefreshAllTypeInfo()
{
	ClearAllTypeInfo();
	bRefreshTypeInfoQueued = true;
}

UE::Editor::DataStorage::RowHandle UTypeInfoFactory::AddTypeInfo(UE::Editor::DataStorage::ICoreProvider& DataStorage, const UStruct* Type)
{
	using namespace UE::Editor::DataStorage;

	if (!IsValid(Type))
	{
		return InvalidRowHandle;
	}

	// Idempotent: if the type is already mapped, return its existing row.
	const RowHandle ExistingRow = DataStorage.LookupMappedRow(TypeInfo::TypeMappingDomain, FMapKey(Type));
	if (DataStorage.IsRowAvailable(ExistingRow))
	{
		return ExistingRow;
	}

	const UE::Editor::DataStorage::Internal::FClassFilterContext ClassFilter(
		FModuleManager::LoadModuleChecked<FClassViewerModule>("ClassViewer"));
	RowHandle NewRow = InvalidRowHandle;
	if (TryAddTypeInfo(DataStorage, ClassFilter, Type, NewRow))
	{
		DataStorage.ActivateQueries(TypeInfo::ClassSetupActionName);
		DataStorage.ActivateQueries(TypeInfo::PostClassSetupActionName);
		TypeInfo::FTedsTypeInfoModule::GetChecked().NotifyTypeInfoPopulated();
	}

	return NewRow;
}

template <class Type>
void UTypeInfoFactory::PopulateTypeInfo()
{
	using namespace UE::Editor::DataStorage;
	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	checkf(DataStorage, TEXT("Attempted to add type info to Teds with a null DataStorage"));

	// Block adding anything to the data table if our CVar is off
	static const auto TedsTypeInfoEnabledCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("TEDS.Feature.TypeInfoIntegration.Enable"));
	if (TedsTypeInfoEnabledCVar && !TedsTypeInfoEnabledCVar->GetBool())
	{
		return;
	}

	bool bOnlyAddVerseProperties = CVarTEDSTypeInfoOnlyVerseProperties.GetValueOnGameThread();

	const UE::Editor::DataStorage::Internal::FClassFilterContext ClassFilter(
		FModuleManager::LoadModuleChecked<FClassViewerModule>("ClassViewer"));
	TArray<TPair<Type*, UE::Editor::DataStorage::RowHandle>> TypesWithPendingPropertyInfo;
	UE::Editor::DataStorage::RowHandle OutRowhandle = UE::Editor::DataStorage::InvalidRowHandle;
	for (TObjectIterator<Type> TypeIterator; TypeIterator; ++TypeIterator)
	{
		Type* CurrentType = *TypeIterator;
		if (CurrentType && TryAddTypeInfo(*DataStorage, ClassFilter, CurrentType, OutRowhandle))
		{
			if (!bOnlyAddVerseProperties || Cast<UVerseClass>(CurrentType))
			{
				TypesWithPendingPropertyInfo.Emplace(CurrentType, OutRowhandle);
			}
		}
	}

	// Separate type info pass from property info pass. We can lookup types during property pass and time slice properties in the future
	for (const TPair<Type*, UE::Editor::DataStorage::RowHandle>& TypeWithPendingPropertyInfo : TypesWithPendingPropertyInfo)
	{
		AddPropertyInfo(*DataStorage, TypeWithPendingPropertyInfo.Value, TypeWithPendingPropertyInfo.Key);
	}

	DataStorage->ActivateQueries(TypeInfo::ClassSetupActionName);
	DataStorage->ActivateQueries(TypeInfo::PostClassSetupActionName);
	TypeInfo::FTedsTypeInfoModule::GetChecked().NotifyTypeInfoPopulated();
}

bool UTypeInfoFactory::TryAddTypeInfo(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	const UE::Editor::DataStorage::Internal::FClassFilterContext& ClassFilter, const UStruct* InTypeInfo,
	UE::Editor::DataStorage::RowHandle& OutTypeRowHandle)
{
	if (!IsValid(InTypeInfo) || InTypeInfo->HasAnyFlags(RF_BeginDestroyed | RF_FinishDestroyed))
	{
		return false;
	}

	// Do not include InstanceDataObject types in TEDS
	if (UE::IsClassOfInstanceDataObjectClass(InTypeInfo))
	{
		return false;
	}

	using namespace UE::Editor::DataStorage;

	ICompatibilityProvider* Compatibility = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	checkf(Compatibility, TEXT("Attempted to add type info to Teds with a null CompatibilityProvider"));

	// We have 2 major type cases: Classes and Structs

	// Case 1: Classes and Verse Classes
	const UClass* ClassInfo = Cast<UClass>(InTypeInfo);
	if (ClassInfo && FilterClassInfo(ClassFilter, ClassInfo))
	{
		const UVerseClass* VerseClassInfo = Cast<UVerseClass>(ClassInfo);

		if (RowHandle TypeRowHandle = Compatibility->AddCompatibleObject(const_cast<UStruct*>(InTypeInfo)))
		{
			// The row is only reserved at this point, so every separate column change would queue its own deferred command.
			Queries::FBuilderScope Scope = DataStorage.CreateBuilderScope(TypeRowHandle);
			AddCommonColumns(DataStorage, Scope, ClassInfo);
			AddClassColumns(DataStorage, Scope, ClassInfo);
			AddPlaceholderColumns(DataStorage, Scope, ClassInfo);

			if (VerseClassInfo)
			{
				AddVerseColumns(DataStorage, Scope, VerseClassInfo);
				AddIdoColumns(DataStorage, Scope, TypeRowHandle, VerseClassInfo);
			}

			DataStorage.MapRow(TypeInfo::TypeMappingDomain, FMapKey(ClassInfo), TypeRowHandle);
			OutTypeRowHandle = TypeRowHandle;

			return true;
		}
	}

	// Case 2: Structs
	// Currently unsupported as filter will return false
	const UScriptStruct* StructData = Cast<UScriptStruct>(InTypeInfo);
	if (StructData && FilterStructInfo(StructData))
	{
		if (RowHandle TypeRowHandle = Compatibility->AddCompatibleObject(const_cast<UStruct*>(InTypeInfo)))
		{
			Queries::FBuilderScope Scope = DataStorage.CreateBuilderScope(TypeRowHandle);
			AddCommonColumns(DataStorage, Scope, StructData);
			AddStructColumns(DataStorage, Scope, StructData);

			DataStorage.MapRow(TypeInfo::TypeMappingDomain, FMapKey(StructData), TypeRowHandle);
			OutTypeRowHandle = TypeRowHandle;

			return true;
		}
	}

	return false;
}

void UTypeInfoFactory::AddPropertyInfo(UE::Editor::DataStorage::ICoreProvider& DataStorage, UE::Editor::DataStorage::RowHandle OwnerTypeRowHandle, const UStruct* InTypeInfo)
{
	using namespace UE::Editor::DataStorage;
	checkf(InTypeInfo, TEXT("Attempted to add property info row(s) with null TypeInfo"));

	const bool bIsVerseType = Cast<UVerseClass>(InTypeInfo) != nullptr;

	// Use a TFieldIterator with IncludeSuper and IncludeInterface properties default off
	// We only want to store the immediate properties per class and will reference interface and super through class hierarchy
	for (TFieldIterator<FProperty> CurrentPropertyIt(InTypeInfo); CurrentPropertyIt; ++CurrentPropertyIt)
	{
		if (RowHandle PropertyRowHandle = DataStorage.AddRow(PropertyTable))
		{
			// TODO: Cleanup property rows when associated type row is destroyed
			// We get away with it for now because Verse Properties are destroyed during compiles and we refresh the whole type info table then
			DataStorage.SetParentRow(PropertyHierarchyHandle, PropertyRowHandle, OwnerTypeRowHandle);

			Queries::FBuilderScope Scope = DataStorage.CreateBuilderScope(PropertyRowHandle);
			if (bIsVerseType)
			{
				DataStorage.ChangeColumns(Scope).AddZeroed<FVersePropertyTag>().Commit();
			}

			AddCommonPropertyColumns(DataStorage, Scope, OwnerTypeRowHandle, *CurrentPropertyIt);
		}
	}
}

bool UTypeInfoFactory::FilterStructInfo(const UStruct* /*StructInfo*/)
{
	// Structs not supported currently
	return false;
}

bool UTypeInfoFactory::FilterClassInfo(const UE::Editor::DataStorage::Internal::FClassFilterContext& ClassFilter, const UClass* ClassInfo)
{
	// Exclude reinstanced (REINST_) trash classes, Blueprint/Verse editor-only skeleton stubs (SKEL_) and dead Verse classes. None are
	// intended to appear as selectable type-info rows. These checks go first because they're cheaper than the class viewer filter.
	bool bPassesFilter = ClassInfo && !ClassInfo->HasAnyClassFlags(CLASS_NewerVersionExists);

	const bool bIsVerseClass = bPassesFilter && Cast<UVerseClass>(ClassInfo) != nullptr;
	if (bPassesFilter && (ClassInfo->ClassGeneratedBy || bIsVerseClass))
	{
		const FNameBuilder ClassName(ClassInfo->GetFName());
		const FStringView ClassNameView = ClassName.ToView();
		if (ClassInfo->ClassGeneratedBy && ClassNameView.StartsWith(TEXT("SKEL_")))
		{
			bPassesFilter = false;
		}
		if (bIsVerseClass && Verse::Names::HasVerseDeadPrefix(ClassNameView))
		{
			bPassesFilter = false;
		}
	}

	if (bPassesFilter && ClassFilter.GlobalClassFilter.IsValid())
	{
		bPassesFilter =
			ClassFilter.GlobalClassFilter->IsClassAllowed(ClassFilter.ClassViewerOptions, ClassInfo, ClassFilter.ClassFilterFuncs);
	}

	return bPassesFilter;
}

void UTypeInfoFactory::AddCommonColumns(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::Queries::FBuilderScope& Scope, const UStruct* InTypeInfo)
{
	using namespace UE::Editor::DataStorage;
	checkf(InTypeInfo, TEXT("Attempted to add type info columns with null TypeInfo"));

	DataStorage.ChangeColumns(Scope)
		.AddData(
			FTypedElementLabelColumn{ .Label = InTypeInfo->GetDisplayNameText().ToString() },
			FTypeInfoObjectPathColumn{ .ObjectPath = InTypeInfo->GetPathName() },
			FTypeInfoVersePathColumn{ .VersePath = InTypeInfo->GetVersePath().AsText() })
		.AddZeroed<FTypeInfoTag, FTypeInfoRequiresRelationUpdateTag>()
		.Commit();
}

void UTypeInfoFactory::AddStructColumns(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::Queries::FBuilderScope& Scope, const UScriptStruct* InStructInfo)
{
	using namespace UE::Editor::DataStorage;
	checkf(InStructInfo, TEXT("Attempted to add type info columns with null StructInfo"));

	DataStorage.ChangeColumns(Scope)
		.AddData(FTypedElementScriptStructTypeInfoColumn{ .TypeInfo = InStructInfo })
		.AddZeroed<FStructTypeInfoTag>()
		.Commit();
}

void UTypeInfoFactory::AddClassColumns(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::Queries::FBuilderScope& Scope, const UClass* InClassInfo)
{
	using namespace UE::Editor::DataStorage;
	checkf(InClassInfo, TEXT("Attempted to add type info columns with null ClassInfo"));

	DataStorage.ChangeColumns(Scope)
		.AddData(FTypedElementClassTypeInfoColumn{ .TypeInfo = InClassInfo })
		.AddZeroed<FClassTypeInfoTag>()
		.Commit();

	if (InClassInfo->HasAnyClassFlags(CLASS_Interface))
	{
		DataStorage.ChangeColumns(Scope).AddZeroed<FTypeInfoInterfaceTag>().Commit();
	}
}

void UTypeInfoFactory::AddPlaceholderColumns(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::Queries::FBuilderScope& Scope, const UClass* InClassInfo)
{
	using namespace UE::Editor::DataStorage;
	checkf(InClassInfo, TEXT("Attempted to add type info columns with null ClassInfo"));

	if (UE::FPropertyBagRepository::IsPropertyBagPlaceholderType(InClassInfo))
	{
		DataStorage.ChangeColumns(Scope).AddZeroed<FPlaceholderTypeTag>().Commit();
	}
}

void UTypeInfoFactory::AddVerseColumns(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::Queries::FBuilderScope& Scope, const UVerseClass* InVerseTypeInfo)
{
	using namespace UE::Editor::DataStorage;
	checkf(InVerseTypeInfo, TEXT("Attempted to add type info columns with null VerseTypeInfo"));

	DataStorage.ChangeColumns(Scope).AddZeroed<FVerseTypeInfoTag>().Commit();

	if (InVerseTypeInfo->IsUniversallyAccessible())
	{
		DataStorage.ChangeColumns(Scope).AddZeroed<FVerseTypeInfoAccessLevel>(FName("Public")).Commit();
	}
	else if (InVerseTypeInfo->IsEpicInternal())
	{
		DataStorage.ChangeColumns(Scope).AddZeroed<FVerseTypeInfoAccessLevel>(FName("Epic_Internal")).Commit();
	}
}

void UTypeInfoFactory::AddIdoColumns(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::Queries::FBuilderScope& Scope, UE::Editor::DataStorage::RowHandle TypeRowHandle,
	const UVerseClass* InVerseTypeInfo)
{
	using namespace UE::Editor::DataStorage;


	checkf(InVerseTypeInfo, TEXT("Attempted to add type info columns with null VerseTypeInfo"));

	// Try find an InstanceDataObject from type
	if (UE::FPropertyBagRepository::Get().FindFirstInstanceThatNeedsFixup(InVerseTypeInfo) != nullptr)
	{
		DataStorage.ChangeColumns(Scope).AddZeroed<FHasUnknownPropertiesTag>().Commit();

		TArray<UObject*> AllInstances;
		GetObjectsOfClass(InVerseTypeInfo, AllInstances, /*bIncludeDerivedClasses =*/ false);

		uint8 InstanceWithUnknownPropertiesCount = 0;
		for (UObject* Instance : AllInstances)
		{
			if (UE::FPropertyBagRepository::Get().RequiresFixup(Instance))
			{
				++InstanceWithUnknownPropertiesCount;
			}
		}

		const FText AlertMessagePattern = NSLOCTEXT("InstanceDataObjectTypes", "UnknownPropertiesAlertMessage",
			"Unknown properties found in {InstanceCount} {InstanceCount}|plural(one=instance, other=instances).");

		FFormatNamedArguments AlertMessageArgs;
		AlertMessageArgs.Add(TEXT("InstanceCount"), InstanceWithUnknownPropertiesCount);

		const FText AlertMessage = FText::Format(AlertMessagePattern, AlertMessageArgs);

		static FName AlertName("UnknownPropertiesAlert");

		Alerts::AddAlert(DataStorage, TypeRowHandle, AlertName, AlertMessage, Columns::FAlertColumnType::Warning);
	}
}

void UTypeInfoFactory::AddCommonPropertyColumns(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::Queries::FBuilderScope& Scope, UE::Editor::DataStorage::RowHandle OwnerTypeRowHandle,
	const FProperty* InPropertyInfo)
{
	using namespace UE::Editor::DataStorage;

	checkf(InPropertyInfo, TEXT("Attempted to add property info columns with null PropertyInfo"));

	bool bNameWasMangled = false;
	FString PropertyName = UE::Editor::DataStorage::Internal::UnmanglePropertyName(InPropertyInfo->GetFName(), bNameWasMangled);

	UE::FPropertyTypeName PropertyTypeNameInfo(InPropertyInfo);
	DataStorage.ChangeColumns(Scope)
		.AddData(
			FPropertyNameColumn{ .PropertyName = FName(PropertyName) },
			FPropertyOwnerTypeRowHandleColumn{ .PropertyOwnerTypeRowHandle = OwnerTypeRowHandle },
			FPropertyTypeNameColumn{ .PropertyTypeName = FText::FromString(PropertyTypeNameInfo.GetName().ToString()) },
			FPropertyTypeNameInfoColumn{ .PropertyTypeNameInfo = PropertyTypeNameInfo })
		.AddZeroed<FPropertyInfoTag>()
		.Commit();

	if (!InPropertyInfo->HasAnyPropertyFlags(CPF_BlueprintReadOnly))
	{
		DataStorage.ChangeColumns(Scope).AddZeroed<FPropertyMutableTag>().Commit();
	}
}

template <class TagToClear>
void UTypeInfoFactory::ClearTypeInfoByTag()
{
	using namespace UE::Editor::DataStorage;
	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);

	checkf(DataStorage, TEXT("Attempted to clear type info from Teds with a null DataStorage"));

	DataStorage->RemoveAllRowsWith<TagToClear>();
}
