// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InstanceDataObjectFixupDataStorageFactory.h"

#include "Columns/EntityIdentificationColumns.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "Elements/Columns/TedsTypeInfoColumns.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Engine/World.h"
#include "Factories/TedsEditorHierarchyFactory.h"
#include "GameFramework/Actor.h"
#include "Modules/ModuleManager.h"
#include "UObject/PropertyBagRepository.h"
#include "UObject/UObjectHash.h"
#include "Misc/NotNull.h"
#include "InstanceDataObjectFixupToolModule.h"
#include "InstanceDataObjectFixupToolUtils.h"
#include "PlaceholderFixupWidgets.h"
#include "TedsActorTableNames.h"
#include "TedsAlertColumns.h"
#include "TedsAlerts.h"
#include "TedsTypeInfoUtils.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(InstanceDataObjectFixupDataStorageFactory)

#define LOCTEXT_NAMESPACE "InstanceDataObjectFixupDataStorageFactory"

const FName UInstanceDataObjectFixupDataStorageFactory::PlaceholderFixupHierarchyName(TEXT("PlaceholderFixupHierarchy"));

void UInstanceDataObjectFixupDataStorageFactory::RegisterHierarchies(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;

	const FHierarchyRegistrationParams Params
	{
		.Name = PlaceholderFixupHierarchyName,
	};
	DataStorage.RegisterHierarchy(Params);
}

void UInstanceDataObjectFixupDataStorageFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	// Alert visibility is driven by the prescence of the placeholder tag regardless of if the tool is enabled.
	RegisterQueries_ActorPlaceholderAlert(DataStorage);

	if (FInstanceDataObjectFixupToolModule::IsLoosePropertyFixupToolEnabled())
	{
		RegisterLoosePropertyToolQueries(DataStorage);
	}

	if (FInstanceDataObjectFixupToolModule::IsPlaceholderFixupToolEnabled())
	{
		RegisterPlaceholderToolQueries(DataStorage);
	}
}

void UInstanceDataObjectFixupDataStorageFactory::RegisterLoosePropertyToolQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	RegisterQueries_LoosePropertyAlertAction(DataStorage);
}

void UInstanceDataObjectFixupDataStorageFactory::UnregisterLoosePropertyToolQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;

	DataStorage.UnregisterQuery(LoosePropertyAlertActionQueryHandle);
	LoosePropertyAlertActionQueryHandle = InvalidQueryHandle;
}

void UInstanceDataObjectFixupDataStorageFactory::RegisterPlaceholderToolQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	RegisterQueries_PlaceholderAlertAction(DataStorage);
	RegisterQueries_ConnectPlaceholderFixupHierarchy(DataStorage);
	RegisterQueries_PlaceholderCount(DataStorage);
	RegisterQueries_PlaceholderTypeRows(DataStorage);
	RegisterQueries_PlaceholderAdditionObserver(DataStorage);
	RegisterQueries_PlaceholderRemovalObserver(DataStorage);
}

void UInstanceDataObjectFixupDataStorageFactory::UnregisterPlaceholderToolQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;

	DataStorage.UnregisterQuery(PlaceholderAlertActionQueryHandle);
	PlaceholderAlertActionQueryHandle = InvalidQueryHandle;

	DataStorage.UnregisterQuery(EntityHasPlaceholderAlertActionQueryHandle);
	EntityHasPlaceholderAlertActionQueryHandle = InvalidQueryHandle;

	DataStorage.UnregisterQuery(ConnectPlaceholderHierarchyQueryHandle);
	ConnectPlaceholderHierarchyQueryHandle = InvalidQueryHandle;

	DataStorage.UnregisterQuery(ReconnectPlaceholderHierarchyQueryHandle);
	ReconnectPlaceholderHierarchyQueryHandle = InvalidQueryHandle;

	DataStorage.UnregisterQuery(DisconnectPlaceholderHierarchyQueryHandle);
	DisconnectPlaceholderHierarchyQueryHandle = InvalidQueryHandle;

	DataStorage.UnregisterQuery(PlaceholderCountQueryHandle);
	PlaceholderCountQueryHandle = InvalidQueryHandle;

	DataStorage.UnregisterQuery(PlaceholderTypeRowsQueryHandle);
	PlaceholderTypeRowsQueryHandle = InvalidQueryHandle;

	DataStorage.UnregisterQuery(PlaceholderAdditionObserverQueryHandle);
	PlaceholderAdditionObserverQueryHandle = InvalidQueryHandle;

	DataStorage.UnregisterQuery(PlaceholderRemovalObserverQueryHandle);
	PlaceholderRemovalObserverQueryHandle = InvalidQueryHandle;

	DataStorage.UnregisterQuery(ActorHasPlaceholderAlertActionQueryHandle);
	ActorHasPlaceholderAlertActionQueryHandle = InvalidQueryHandle;
}

void UInstanceDataObjectFixupDataStorageFactory::RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using FPurposeInfo = UE::Editor::DataStorage::IUiProvider::FPurposeInfo;

	DataStorageUi.RegisterWidgetPurpose(
		FPurposeInfo("PlaceholderFixup", "Cell", NAME_None,
			UE::Editor::DataStorage::IUiProvider::EPurposeType::UniqueByNameAndColumn,
			LOCTEXT("PlaceholderFixupCellPurpose", "Cell widgets for the placeholder fixup tool"),
			FPurposeInfo("General", "RowLabel", NAME_None).GeneratePurposeID()));

	DataStorageUi.RegisterWidgetPurpose(
		FPurposeInfo("PlaceholderFixup", "Header", NAME_None,
			UE::Editor::DataStorage::IUiProvider::EPurposeType::UniqueByNameAndColumn,
			LOCTEXT("PlaceholderFixupHeaderPurpose", "Header widgets for the placeholder fixup tool"),
			FPurposeInfo("General", "Header", NAME_None).GeneratePurposeID()));
}

void UInstanceDataObjectFixupDataStorageFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& /*DataStorage*/,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;
	using FPurposeInfo = UE::Editor::DataStorage::IUiProvider::FPurposeInfo;

	const RowHandle PlaceholderFixupCellPurpose = DataStorageUi.FindPurpose(FPurposeInfo("PlaceholderFixup", "Cell", NAME_None).GeneratePurposeID());
	const RowHandle PlaceholderFixupHeaderPurpose = DataStorageUi.FindPurpose(FPurposeInfo("PlaceholderFixup", "Header", NAME_None).GeneratePurposeID());

	DataStorageUi.RegisterWidgetFactory<FPlaceholderFixupRowLabelWidgetConstructor>(
		PlaceholderFixupCellPurpose,
		TColumn<FTypedElementLabelColumn>());

	DataStorageUi.RegisterWidgetFactory<FPlaceholderFixupRowLabelHeaderWidgetConstructor>(
		PlaceholderFixupHeaderPurpose,
		TColumn<FTypedElementLabelColumn>());

	DataStorageUi.RegisterWidgetFactory<FPlaceholderFixupActionButtonsWidgetConstructor>(
		PlaceholderFixupCellPurpose,
		TColumn<FTypedElementUObjectColumn>());

	DataStorageUi.RegisterWidgetFactory<FPlaceholderFixupActionButtonsHeaderWidgetConstructor>(
		PlaceholderFixupHeaderPurpose,
		TColumn<FTypedElementUObjectColumn>());
}

void UInstanceDataObjectFixupDataStorageFactory::RegisterQueries_LoosePropertyAlertAction(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	if (LoosePropertyAlertActionQueryHandle == InvalidQueryHandle)
	{
		LoosePropertyAlertActionQueryHandle = DataStorage.RegisterQuery(
			Select(
				TEXT("Add fix-up tool to serialization loose property alerts"),
				FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage)),
				[](IQueryContext& Context, RowHandle Row)
				{
					static FName AlertName("EntityLoosePropertiesAlert");
					Alerts::UpdateAlertAction(Context, Row, AlertName, ShowFixUpToolForLooseProperties);
				})
			.Where()
				.All<FTypedElementSyncFromWorldTag, FTypedElementUObjectColumn, FTypedElementLoosePropertyTag>()
			.Compile());
	}
}

void UInstanceDataObjectFixupDataStorageFactory::RegisterQueries_PlaceholderAlertAction(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	if (PlaceholderAlertActionQueryHandle == InvalidQueryHandle)
	{
		PlaceholderAlertActionQueryHandle = DataStorage.RegisterQuery(
			Select(
				TEXT("Add fix-up tool to serialization placeholder alerts"),
				FProcessor(EQueryTickPhase::PostPhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::Default)),
				[](IQueryContext& Context, RowHandle Row)
				{
					static FName AlertName("PlaceholderAlert");
					Alerts::UpdateAlertAction(Context, Row, AlertName, ShowFixUpToolForPlaceholders);
				})
			.Where()
				.All<FTypedElementSyncBackToWorldTag, FTedsAlertColumn, FTypedElementPropertyBagPlaceholderTag>()
			.Compile());
	}

	if (EntityHasPlaceholderAlertActionQueryHandle == InvalidQueryHandle)
	{
		EntityHasPlaceholderAlertActionQueryHandle = DataStorage.RegisterQuery(
			Select(
				TEXT("Add fix-up tool to entity placeholder alerts"),
				FProcessor(EQueryTickPhase::PostPhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::Default)),
				[](IQueryContext& Context, RowHandle Row)
				{
					static FName AlertName("EntityHasPlaceholderAlert");
					Alerts::UpdateAlertAction(Context, Row, AlertName, ShowFixUpToolForPlaceholders);
				})
			.Where()
				.All<FTypedElementSyncBackToWorldTag, FTedsAlertColumn, FEntityTag>()
			.Compile());
	}

	if (ActorHasPlaceholderAlertActionQueryHandle == InvalidQueryHandle)
	{
		ActorHasPlaceholderAlertActionQueryHandle = DataStorage.RegisterQuery(
			Select(
				TEXT("Add fix-up tool to actor placeholder alerts"),
				FProcessor(EQueryTickPhase::PostPhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::Default)),
				[](IQueryContext& Context, RowHandle Row)
				{
					static FName AlertName("ActorHasPlaceholderAlert");
					Alerts::UpdateAlertAction(Context, Row, AlertName, ShowFixUpToolForPlaceholders);
				})
			.From(ActorCompatibility::StandardActorTableName, FQueryDescription::ETableScope::IncludeDerivatives)
			.Where()
				.All<FTypedElementSyncBackToWorldTag, FTedsAlertColumn>()
			.Compile());
	}
}

namespace UE::InstanceDataObjectFixupTool::Placeholders::Private
{
	static void ConnectPlaceholderToClassTypeRow(
		UE::Editor::DataStorage::IQueryContext& Context,
		UE::Editor::DataStorage::RowHandle Row,
		const FTypedElementClassTypeInfoColumn& ClassTypeInfo)
	{
		using namespace UE::Editor::DataStorage;

		if (const UClass* PlaceholderClass = ClassTypeInfo.TypeInfo.Get())
		{
			const FMapKey PlaceholderClassKey(PlaceholderClass);
			const RowHandle PlaceholderClassRow = Context.LookupMappedRow(TypeInfo::TypeMappingDomain, PlaceholderClassKey);

			if (Context.IsRowAvailable(PlaceholderClassRow))
			{
				Context.SetParentRow(Row, PlaceholderClassRow);
			}
			else
			{
				Context.SetUnresolvedParent(Row, PlaceholderClassKey, TypeInfo::TypeMappingDomain);
			}
		}
		else
		{
			Context.SetParentRow(Row, InvalidRowHandle);
		}
	}

	// Dirty the status of the actor that owns the placeholder, if any.
	static void MarkOwningActorPlaceholderStatusDirty(
		UE::Editor::DataStorage::IQueryContext& Context, TNotNull<const UObject*> Placeholder)
	{
		using namespace UE::Editor::DataStorage;

		AActor* OwningActor = Utils::GetOwningActorForPlaceholder(Placeholder);
		if (!IsValid(OwningActor))
		{
			return;
		}

		const RowHandle ActorRow = Context.LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain, FMapKeyView(OwningActor));
		if (Context.IsRowAvailable(ActorRow))
		{
			Context.AddColumns<FActorHasPlaceholderStatusDirtyTag>(ActorRow);
		}
	}
}

void UInstanceDataObjectFixupDataStorageFactory::RegisterQueries_ConnectPlaceholderFixupHierarchy(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::InstanceDataObjectFixupTool::Placeholders::Private;

	if (ConnectPlaceholderHierarchyQueryHandle == InvalidQueryHandle)
	{
		ConnectPlaceholderHierarchyQueryHandle = DataStorage.RegisterQuery(
			Select(
				TEXT("Connect placeholder to class type row"),
				FObserver::OnAdd<FTypedElementPropertyBagPlaceholderTag>().SetExecutionMode(EExecutionMode::GameThread),
				[](IQueryContext& Context, RowHandle Row, const FTypedElementClassTypeInfoColumn& ClassTypeInfo)
				{
					ConnectPlaceholderToClassTypeRow(Context, Row, ClassTypeInfo);
				})
			.AccessesHierarchy(PlaceholderFixupHierarchyName)
			.Compile());
	}

	if (ReconnectPlaceholderHierarchyQueryHandle == InvalidQueryHandle)
	{
		ReconnectPlaceholderHierarchyQueryHandle = DataStorage.RegisterQuery(
			Select(
				TEXT("Reconnect placeholder to class type row on type info refresh"),
				FProcessor(EQueryTickPhase::PostPhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::Default))
					.MakeActivatable(TypeInfo::PostClassSetupActionName)
					.SetExecutionMode(EExecutionMode::GameThread),
				[](IQueryContext& Context, RowHandle Row, const FTypedElementClassTypeInfoColumn& ClassTypeInfo)
				{
					ConnectPlaceholderToClassTypeRow(Context, Row, ClassTypeInfo);
				})
			.AccessesHierarchy(PlaceholderFixupHierarchyName)
			.Where()
				.All<FTypedElementPropertyBagPlaceholderTag>()
			.Compile());
	}

	if (DisconnectPlaceholderHierarchyQueryHandle == InvalidQueryHandle)
	{
		DisconnectPlaceholderHierarchyQueryHandle = DataStorage.RegisterQuery(
			Select(
				TEXT("Disconnect placeholder from class type row"),
				FObserver::OnRemove<FTypedElementPropertyBagPlaceholderTag>().SetExecutionMode(EExecutionMode::GameThread),
				[](IQueryContext& Context, RowHandle Row)
				{
					Context.SetParentRow(Row, InvalidRowHandle);
				})
			.AccessesHierarchy(PlaceholderFixupHierarchyName)
			.Compile());
	}
}

void UInstanceDataObjectFixupDataStorageFactory::RegisterQueries_PlaceholderCount(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	if (PlaceholderCountQueryHandle == InvalidQueryHandle)
	{
		PlaceholderCountQueryHandle = DataStorage.RegisterQuery(
			Count()
			.Where()
				.All<FTypedElementPropertyBagPlaceholderTag>()
			.Compile());
	}
}

void UInstanceDataObjectFixupDataStorageFactory::RegisterQueries_PlaceholderTypeRows(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	if (PlaceholderTypeRowsQueryHandle == InvalidQueryHandle)
	{
		PlaceholderTypeRowsQueryHandle = DataStorage.RegisterQuery(
			Select()
			.Where()
				.All<FPlaceholderTypeTag>()
			.Compile());
	}
}

void UInstanceDataObjectFixupDataStorageFactory::RegisterQueries_PlaceholderAdditionObserver(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	if (PlaceholderAdditionObserverQueryHandle == InvalidQueryHandle)
	{
		PlaceholderAdditionObserverQueryHandle = DataStorage.RegisterQuery(
			Select(
				TEXT("Notify placeholder fix-up tool of placeholder addition"),
				FObserver::OnAdd<FTypedElementPropertyBagPlaceholderTag>().SetExecutionMode(EExecutionMode::GameThread),
				[](IQueryContext&, const RowHandle*)
				{
					// GetModulePtr: the observer outlives the module (it belongs to data storage), so it can fire during teardown.
					if (FInstanceDataObjectFixupToolModule* Module = FModuleManager::GetModulePtr<FInstanceDataObjectFixupToolModule>("InstanceDataObjectFixupTool"))
					{
						Module->RequestOpenTabIfAnyPlaceholders();
					}
				})
			.Compile());
	}
}

void UInstanceDataObjectFixupDataStorageFactory::RegisterQueries_PlaceholderRemovalObserver(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	if (PlaceholderRemovalObserverQueryHandle == InvalidQueryHandle)
	{
		PlaceholderRemovalObserverQueryHandle = DataStorage.RegisterQuery(
			Select(
				TEXT("Notify placeholder fix-up tool of placeholder removal"),
				FObserver::OnRemove<FTypedElementPropertyBagPlaceholderTag>().SetExecutionMode(EExecutionMode::GameThread),
				[](IQueryContext&, const RowHandle*)
				{
					// GetModulePtr: the observer outlives the module (it belongs to data storage), so it can fire during teardown.
					if (FInstanceDataObjectFixupToolModule* Module = FModuleManager::GetModulePtr<FInstanceDataObjectFixupToolModule>("InstanceDataObjectFixupTool"))
					{
						Module->RequestCloseTabIfNoPlaceholders();
					}
				})
			.Compile());
	}
}

void UInstanceDataObjectFixupDataStorageFactory::RegisterQueries_ActorPlaceholderAlert(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;
	using namespace UE::InstanceDataObjectFixupTool::Placeholders::Private;
	using UE::InstanceDataObjectFixupTool::Utils::GetOwningActorForPlaceholder;

	if (MarkActorPlaceholderStatusDirtyOnAddQueryHandle == InvalidQueryHandle)
	{
		MarkActorPlaceholderStatusDirtyOnAddQueryHandle = DataStorage.RegisterQuery(
			Select(
				TEXT("Mark owning actor placeholder status dirty on placeholder added"),
				FObserver::OnAdd<FTypedElementPropertyBagPlaceholderTag>().SetExecutionMode(EExecutionMode::GameThread),
				[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn)
				{
					if (const UObject* Placeholder = ObjectColumn.Object.Get())
					{
						MarkOwningActorPlaceholderStatusDirty(Context, Placeholder);
					}
				})
			.Compile());
	}

	if (MarkActorPlaceholderStatusDirtyOnRemoveQueryHandle == InvalidQueryHandle)
	{
		MarkActorPlaceholderStatusDirtyOnRemoveQueryHandle = DataStorage.RegisterQuery(
			Select(
				TEXT("Mark owning actor placeholder status dirty on placeholder removed"),
				FObserver::OnRemove<FTypedElementPropertyBagPlaceholderTag>().SetExecutionMode(EExecutionMode::GameThread),
				[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn)
				{
					if (const UObject* Placeholder = ObjectColumn.Object.GetEvenIfUnreachable())
					{
						MarkOwningActorPlaceholderStatusDirty(Context, Placeholder);
					}
				})
			.Compile());
	}

	if (PlaceholderObjectQueryHandle == InvalidQueryHandle)
	{
		PlaceholderObjectQueryHandle = DataStorage.RegisterQuery(
			Select()
				.ReadOnly<FTypedElementUObjectColumn>()
			.Where()
				.All<FTypedElementPropertyBagPlaceholderTag>()
			.Compile());
	}

	if (ActorHasPlaceholderAlertQueryHandle == InvalidQueryHandle)
	{
		ActorHasPlaceholderAlertQueryHandle = DataStorage.RegisterQuery(
			Select(
				TEXT("Update actor placeholder alert on dirty actor"),
				FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
					.SetExecutionMode(EExecutionMode::GameThread),
				[](IQueryContext& Context, RowHandle Row, const FTypedElementUObjectColumn& ObjectColumn)
				{
					Context.RemoveColumns<FActorHasPlaceholderStatusDirtyTag>(Row);

					static const FName ActorHasPlaceholderAlertName("ActorHasPlaceholderAlert");

					bool bHasPlaceholder = false;
					if (const AActor* Actor = Cast<AActor>(ObjectColumn.Object.Get()))
					{
						constexpr int32 PlaceholderObjectSubqueryIndex = 0;
						Context.RunSubquery(PlaceholderObjectSubqueryIndex, CreateSubqueryCallbackBinding(
							[Actor, &bHasPlaceholder](ISubqueryContext&, RowHandle, const FTypedElementUObjectColumn& PlaceholderObjectColumn)
							{
								// The subquery has no early return; don't do more work after a match is found.
								if (bHasPlaceholder)
								{
									return;
								}

								const UObject* Placeholder = PlaceholderObjectColumn.Object.Get();
								bHasPlaceholder = Placeholder != nullptr && GetOwningActorForPlaceholder(Placeholder) == Actor;
							}));
					}

					if (bHasPlaceholder)
					{
						constexpr uint8 DefaultAlertPriority = 127;
						Alerts::AddAlert(Context, Row, ActorHasPlaceholderAlertName,
							LOCTEXT("ActorHasPlaceholderAlert",
								"One or more of this actor's subobjects is a placeholder.\n"
								"This is likely due to a Verse compilation error, or a renamed Verse class.\n"
								"You may delete the placeholders or fix your Verse code to recover the unknown class."),
							Columns::FAlertColumnType::Error, DefaultAlertPriority, {},
							UTedsEditorHierarchyFactory::EditorObjectHierarchyName);
					}
					else if (Context.HasColumn<FTedsAlertColumn>(Row))
					{
						Alerts::RemoveAlert(Context, Row, ActorHasPlaceholderAlertName);
					}
				})
			.Where()
				.All<FActorHasPlaceholderStatusDirtyTag>()
			.DependsOn()
				.SubQuery(PlaceholderObjectQueryHandle)
			.Compile());
	}
}

void UInstanceDataObjectFixupDataStorageFactory::ShowFixUpToolForPlaceholders(UE::Editor::DataStorage::RowHandle Row)
{
	using namespace UE::Editor::DataStorage;

	RowHandle RowToSelect = InvalidRowHandle;

	if (const ICoreProvider* DataStorage = GetDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		if (DataStorage->HasColumns<FTypedElementPropertyBagPlaceholderTag>(Row))
		{
			RowToSelect = Row;
		}
		else if (const FTypedElementUObjectColumn* ObjectColumn = DataStorage->GetColumn<FTypedElementUObjectColumn>(Row))
		{
			// The row may be the owner (actor or entity) showing an alert for one or more of its subobject placeholders.
			// Select the first placeholder found under the owner.

			const UObject* Owner = ObjectColumn->Object.Get();
			const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);

			if (Owner != nullptr && Compatibility != nullptr)
			{
				ForEachObjectWithOuterBreakable(Owner,
					[DataStorage, Compatibility, &RowToSelect](UObject* Subobject)
					{
						if (UE::FPropertyBagRepository::IsPropertyBagPlaceholderObject(Subobject))
						{
							const RowHandle PlaceholderRow = Compatibility->FindRowWithCompatibleObject(Subobject);
							if (DataStorage->HasColumns<FTypedElementPropertyBagPlaceholderTag>(PlaceholderRow))
							{
								RowToSelect = PlaceholderRow;
								return false;
							}
						}
						return true;
					},
					EGetObjectsFlags::IncludeNestedObjects, RF_ClassDefaultObject | RF_Transient, EInternalObjectFlags::Garbage);
			}
		}
	}

	FInstanceDataObjectFixupToolModule::Get().OpenPlaceholderFixupTool(RowToSelect);
}

void UInstanceDataObjectFixupDataStorageFactory::ShowFixUpToolForLooseProperties(UE::Editor::DataStorage::RowHandle Row)
{
	using namespace UE::Editor::DataStorage;

	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (const FTypedElementUObjectColumn* ObjectColumn = DataStorage->GetColumn<FTypedElementUObjectColumn>(Row))
	{
		UObject* Owner = ObjectColumn->Object.Get();
		TOptional<FTopLevelAssetPath> ClassPath;

		UE::FPropertyBagRepository::Get().FindNestedInstanceDataObject(Owner, true,
			[Owner, &ClassPath](UObject*)
			{
				ClassPath = Owner->GetClass()->GetClassPathName();
			});

		FInstanceDataObjectFixupToolModule::Get().OpenLoosePropertyFixupTool(ClassPath);
	}
}
#undef LOCTEXT_NAMESPACE
