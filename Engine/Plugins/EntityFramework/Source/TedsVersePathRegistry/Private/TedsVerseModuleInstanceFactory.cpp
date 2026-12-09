// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsVerseModuleInstanceFactory.h"

#include "Assets/AssetTypes.h"
#include "Containers/Array.h"
#include "Containers/VersePath.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "DataStorage/Queries/Types.h"
#include "Elements/Columns/TedsTypeInfoColumns.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementQueryStorageInterfaces.h"
#include "Misc/StringBuilder.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "TedsAssetDataColumns.h"
#include "TedsVersePathRegistry.h"
#include "TedsVersePathRegistryColumns.h"
#include "TedsVersePathRegistryFactory.h"
#include "Templates/Casts.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectIterator.h"
#include "VerseFields/VerseFieldsAPI.h"
#include "VersePathRowUtils.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMVerseClass.h"

namespace UE::Editor::DataStorage::VerseModuleInstancePrivate
{
	// One module-level Verse instance discovered by GatherModuleLevelInstances.
	struct FModuleInstance
	{
		// Key form used to intern Verse path rows in VersePathMappingDomain.
		FString NormalizedVersePath;
		// "<module>.<name>", matching FVerseModuleLevelInstanceCustomization::GenerateDisplayNameFromInstance.
		FString Label;
		UObject* Instance = nullptr;
	};

	/**
	 * Collects every module-level Verse instance currently in memory.
	 * Mirrors FCompiledPackageRegistry::FCompiledPackage::GatherAllModuleScopedInstances (Solaris).
	 */
	AUTORTFM_DISABLE static void GatherModuleLevelInstances(TArray<FModuleInstance>& OutInstances)
	{
		for (TObjectIterator<UVerseClass> ClassIt; ClassIt; ++ClassIt)
		{
			UVerseClass* ModuleClass = *ClassIt;
			if (!ModuleClass->IsVerseModule())
			{
				continue;
			}

			// The Solaris reference walks a compiled package's RetainedObjects, which only ever holds live types.
			// Iterating all objects instead also turns up module classes superseded by an earlier compile, whose
			// CDOs still hold their old subobjects, so those have to be filtered out by hand. See
			// FUObjectGenerator::UpdateStaleTypeFlags (which sets these flags) and RenameStaleType (which moves the
			// class to the transient package).
			if (ModuleClass->HasAnyClassFlags(CLASS_NewerVersionExists | CLASS_Deprecated))
			{
				continue;
			}
			if (ModuleClass->GetPackage() == GetTransientPackage())
			{
				continue;
			}

			const UE::Core::FVersePath ModuleVersePath = ModuleClass->GetVersePath();
			if (!ModuleVersePath.IsValid())
			{
				continue;
			}

			// Never force the CDO into existence: this runs while the Verse path registry is broadcasting.
			UObject* CDO = ModuleClass->GetDefaultObject(/*bCreateIfNeeded=*/false);
			if (!CDO)
			{
				continue;
			}

			for (TFieldIterator<FObjectProperty> PropIt(ModuleClass, EFieldIteratorFlags::ExcludeSuper); PropIt; ++PropIt)
			{
				UVerseClass* PropertyClass = Cast<UVerseClass>(PropIt->PropertyClass);
				if (PropIt->PropertyClass == UObject::StaticClass())
				{
					// Verse interfaces are typed as UObject; the code generator records the real type in metadata.
					static const FName NAME_ObjectMustImplement(TEXT("ObjectMustImplement"));
					const FString InterfacePath = PropIt->GetOwnerProperty()->GetMetaData(NAME_ObjectMustImplement);
					if (!InterfacePath.IsEmpty())
					{
						PropertyClass = FindObject<UVerseClass>(nullptr, *InterfacePath);
					}
				}

				// Only Verse-typed object properties hold module-level Verse instances.
				if (!PropertyClass)
				{
					continue;
				}

				UObject* Instance = PropIt->GetObjectPropertyValue_InContainer(CDO);
				if (!Instance)
				{
					// InitCDO can be deferred behind an unresolved import_as and completed later by ForceLinking(),
					// which raises no registry event of its own. Treat this as "not ready yet" and pick the
					// instance up on a later sync rather than reporting it as a failure.
					continue;
				}

				// The path segment comes from the property name, not from the subobject name: the subobject is
				// *named after* the property by UVerseClass::RenameDefaultSubobjects, which also uniquifies on
				// collision, so only the property name is stable identity.
				const FString VerseName = ::Verse::Names::UEPropToVerseName(PropIt->GetFName());

				TStringBuilder<256> PathBuilder;
				PathBuilder << ModuleVersePath.AsStringView() << TEXT('/') << VerseName;

				UE::Core::FVersePath InstanceVersePath;
				if (!UE::Core::FVersePath::TryMake(InstanceVersePath, FString(PathBuilder)))
				{
					continue;
				}

				FModuleInstance& Gathered = OutInstances.AddDefaulted_GetRef();
				Gathered.NormalizedVersePath = NormalizeVersePathForLookup(InstanceVersePath.ToString());
				Gathered.Label = FString::Printf(TEXT("%s.%s"), *ModuleClass->GetAuthoredName(), *VerseName);
				Gathered.Instance = Instance;
			}
		}
	}
} // namespace UE::Editor::DataStorage::VerseModuleInstancePrivate

namespace UE::Editor::DataStorage::VerseModuleInstances
{
	void ReconcileAsset(ICoreProvider& Storage, RowHandle Row, UObject& Instance)
	{
		verse::asset* Asset = Cast<verse::asset>(&Instance);
		if (!Asset)
		{
			return;
		}

		const FSoftObjectPath& AssetPath = Asset->GetSoftObjectPath();
		if (!Storage.HasColumns<FVerseAssetTag>(Row))
		{
			Storage.AddColumn<FVerseAssetTag>(Row);
		}
		if (!Storage.HasColumns<FTypeInstanceTag>(Row))
		{
			Storage.AddColumns<FTypeInstanceTag, FTypeInfoRequiresRelationUpdateTag>(Row);
		}

		// A sync with the same path keeps the relation. Destroying it would leave the row with no asset until the resolve
		// processor links it again, and readers of the relation would see no asset for that time. A new or missing asset
		// row rebuilds the relation
		const RelationTypeHandle AssetRelation = Storage.FindRelationType(UE::Editor::AssetData::VerseTypeAssetRelationName);
		const RowHandle AssetRow = Storage.IsValidRelationType(AssetRelation) && Storage.IsRowAssigned(Row)
			? Storage.GetRelationObject(AssetRelation, Row) : InvalidRowHandle;
		if (Storage.IsRowAssigned(AssetRow))
		{
			if (!AssetPath.IsNull() && AssetRow == Storage.LookupMappedRow(UE::Editor::AssetData::MappingDomain, FMapKeyView(AssetPath)))
			{
				return;
			}
			Storage.DestroyRelation(AssetRelation, Row, AssetRow);
		}

		if (AssetPath.IsNull())
		{
			Storage.RemoveColumns<FUnresolvedVerseAssetRelationColumn>(Row);
		}
		else
		{
			Storage.AddColumn(Row, FUnresolvedVerseAssetRelationColumn{ .AssetPath = AssetPath });
		}
	}
}

UTedsVerseModuleInstanceFactory::UTedsVerseModuleInstanceFactory() = default;
UTedsVerseModuleInstanceFactory::~UTedsVerseModuleInstanceFactory() = default;

void UTedsVerseModuleInstanceFactory::RegisterQueries(ICoreProvider& InDataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	// TEDS Relations currently requires both the object and the subject rows to be assigned to a table, but registering the value row for module
	// level instances with TEDS Compat only reserves the row and the assign is deferred. This means we manually need to reconcile the relation
	// between the two rows once the object row has been assigned to a table.
	LinkQuery = InDataStorage.RegisterQuery(
		Select(
			TEXT("Link Verse module instance to its Verse path row"),
			FProcessor(EQueryTickPhase::PostPhysics, InDataStorage.GetQueryTickGroupName(EQueryTickGroups::Update))
				.SetExecutionMode(EExecutionMode::GameThread),
			[this](IQueryContext& Context, RowHandle Row, const FVerseModuleInstancePendingLinkColumn& PendingLink)
			{
				if (ValueOfRelation == InvalidRelationTypeHandle)
				{
					return;
				}

				// VerseFieldValueOf: Subject = value row, Object = declaration row. 
				Context.SetRelation(ValueOfRelation, Row, PendingLink.FieldRow);
				Context.RemoveColumns(Row, { FVerseModuleInstancePendingLinkColumn::StaticStruct() });
			})
		.Where()
			.All<FVerseModuleInstanceTag>()
		.Compile());

	// Run directly from the stale sweep.
	ModuleInstanceRowsQuery = InDataStorage.RegisterQuery(
		Select()
			.ReadOnly<FTypedElementUObjectColumn>()
			.Where()
				.All<FVerseModuleInstanceTag>()
		.Compile());
}

void UTedsVerseModuleInstanceFactory::PostRegister(ICoreProvider& InDataStorage)
{
	using namespace UE::Editor::DataStorage;

	DataStorage = &InDataStorage;

	// Every factory has finished registering by the time PostRegister runs, so the relation registered by
	// UVerseEntityFieldsFactory::RegisterHierarchies is resolvable now. Resolving it during RegisterQueries would
	// depend on factory ordering.
	ValueOfRelation = UE::EntityEditor::VerseFields::FindFieldValueOfRelationType(InDataStorage);

	if (UTedsVersePathRegistryFactory* RegistryFactory = InDataStorage.FindFactory<UTedsVersePathRegistryFactory>())
	{
		RowsSyncedHandle = RegistryFactory->OnVersePathRowsSynced().AddLambda(
			[this]()
			{
				if (DataStorage)
				{
					ReconcileModuleInstances(*DataStorage);
				}
			});
	}
}

void UTedsVerseModuleInstanceFactory::PreShutdown(ICoreProvider& InDataStorage)
{
	using namespace UE::Editor::DataStorage;

	if (RowsSyncedHandle.IsValid())
	{
		// PreShutdown runs in reverse registration order, so the registry factory is still alive here.
		if (UTedsVersePathRegistryFactory* RegistryFactory = InDataStorage.FindFactory<UTedsVersePathRegistryFactory>())
		{
			RegistryFactory->OnVersePathRowsSynced().Remove(RowsSyncedHandle);
		}
		RowsSyncedHandle.Reset();
	}

	if (LinkQuery != InvalidQueryHandle)
	{
		InDataStorage.UnregisterQuery(LinkQuery);
		LinkQuery = InvalidQueryHandle;
	}
	if (ModuleInstanceRowsQuery != InvalidQueryHandle)
	{
		InDataStorage.UnregisterQuery(ModuleInstanceRowsQuery);
		ModuleInstanceRowsQuery = InvalidQueryHandle;
	}

	ValueOfRelation = InvalidRelationTypeHandle;
	DataStorage = nullptr;
}

void UTedsVerseModuleInstanceFactory::ReconcileModuleInstances(ICoreProvider& Storage)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UTedsVerseModuleInstanceFactory::ReconcileModuleInstances);

	using namespace UE::Editor::DataStorage;

	ICompatibilityProvider* Compatibility = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
	if (!Compatibility)
	{
		return;
	}

	TArray<VerseModuleInstancePrivate::FModuleInstance> Instances;
	AutoRTFM::UnreachableIfClosed();
	VerseModuleInstancePrivate::GatherModuleLevelInstances(Instances);

	TSet<RowHandle> LiveRows;
	LiveRows.Reserve(Instances.Num());

	for (const VerseModuleInstancePrivate::FModuleInstance& Gathered : Instances)
	{
		const RowHandle FieldRow = Storage.LookupMappedRow(VersePathMappingDomain, FMapKeyView(Gathered.NormalizedVersePath));
		if (!Storage.IsRowAvailable(FieldRow))
		{
			// Declaration rows are written one Verse package at a time, so a path that is missing now may well
			// arrive on a later sync within the same compile.
			continue;
		}

		RowHandle Row = Compatibility->FindRowWithCompatibleObject(Gathered.Instance);
		if (!Storage.IsRowAvailable(Row))
		{
			Row = Compatibility->AddCompatibleObject(Gathered.Instance);
		}
		if (!Storage.IsRowAvailable(Row))
		{
			// A registration filter can refuse an object outright.
			continue;
		}

		// Setup the columns on the value row.
		Storage.AddColumn<FVerseModuleInstanceTag>(Row);
		Storage.AddColumn(Row, FTypedElementLabelColumn{ .Label = Gathered.Label });
		VerseModuleInstances::ReconcileAsset(Storage, Row, *Gathered.Instance);

		// Relations require both the subject and the object to be assigned to a table, so we defer the link until TEDS compat has processed the row
		FVerseModuleInstancePendingLinkColumn PendingLink;
		PendingLink.FieldRow = FieldRow;
		Storage.AddColumn(Row, MoveTemp(PendingLink));

		LiveRows.Add(Row);
	}

	SweepStaleModuleInstances(Storage, LiveRows);
}

void UTedsVerseModuleInstanceFactory::SweepStaleModuleInstances(ICoreProvider& Storage, const TSet<RowHandle>& LiveRows)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	if (ModuleInstanceRowsQuery == InvalidQueryHandle)
	{
		return;
	}

	// Collect before mutating: rows must not be edited while the query that produced them is iterating.
	FRowHandleArray StaleRows;
	Storage.RunQuery(ModuleInstanceRowsQuery, CreateDirectQueryCallbackBinding(
		[&LiveRows, &StaleRows](IDirectQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn)
		{
			// A row missing from LiveRows is not on its own evidence of staleness, the reconcile also skips an
			// instance whose declaration row has not been written yet. Requiring the object to be gone as well
			// keeps those cases alive until a later sync can claim them.
			if (!LiveRows.Contains(Row) && !ObjectColumn.Object.IsValid())
			{
				StaleRows.Add(Row);
			}
		}));

	for (RowHandle Row : StaleRows.GetRows())
	{
		// Sever the value side of the link and drop our own columns. The row itself belongs to the compatibility
		// layer, which retires it when the object is destroyed, so it is deliberately not removed here.
		if (ValueOfRelation != InvalidRelationTypeHandle)
		{
			VersePathRowUtils::ClearRelationsWhereSubject(Storage, ValueOfRelation, Row);
		}
		const RelationTypeHandle AssetRelation = Storage.FindRelationType(UE::Editor::AssetData::VerseTypeAssetRelationName);
		if (Storage.IsValidRelationType(AssetRelation))
		{
			VersePathRowUtils::ClearRelationsWhereSubject(Storage, AssetRelation, Row);
		}
		const RelationTypeHandle TypeRelation = Storage.FindRelationType(TypeInfo::TypeInheritsFromRelationName);
		if (Storage.IsValidRelationType(TypeRelation))
		{
			VersePathRowUtils::ClearRelationsWhereSubject(Storage, TypeRelation, Row);
		}
		Storage.RemoveColumns<FVerseAssetTag, FUnresolvedVerseAssetRelationColumn, FTypeInstanceTag, FTypeInfoRequiresRelationUpdateTag>(Row);
		Storage.RemoveColumns<FVerseModuleInstancePendingLinkColumn, FVerseModuleInstanceTag>(Row);
	}
}
