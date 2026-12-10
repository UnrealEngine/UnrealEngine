// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Overrides/PropertyStateChangeMonitor.h"

#include "Component.h"
#include "PrivatePropertyStateChangeMonitor.h"
#include "PropertyPath.h"
#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "EntityEditorUtils/PropertyPathHelpers.h"
#include "Placeholders/PlaceholderUtils.h"
#include "PropertyEditorUtils.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "Subsystems/PropertyVisibilityOverrideSubsystem.h"
#include "TransformEntityComponent.h"
#include "UObject/PropertyStateTracking.h"
#include "UObject/InstanceDataObjectUtils.h"
#include "UObject/PropertyBagRepository.h"
#include "UObject/PropertyPathFunctions.h"
#include "UObject/PropertyPathName.h"
#include "VerseVM/VVMVerseClass.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PropertyStateChangeMonitor)

namespace PropertyStateChangeMonitorLocals
{
	// The object the object property at the end of Path holds on Object, without loading it.
	static UObject* ResolveLeafObjectValue(UObject* Object, const FPropertyPath& Path)
	{
		const TArray<UE::FPropertyPathName> PathNames = Path.ToPropertyPathName();
		UObject* ResolvedObject = UE::ResolveInstanceDataObject(Object);
		for (int32 PathIndex = 0; PathIndex < PathNames.Num(); ++PathIndex)
		{
			const UE::FPropertyValueInContainer Value = UE::TryResolvePropertyPath(PathNames[PathIndex], ResolvedObject);
			const FObjectPropertyBase* ValueObjectProperty = Value ? CastField<FObjectPropertyBase>(Value.Property) : nullptr;
			if (!ValueObjectProperty)
			{
				return nullptr;
			}

			if (PathIndex == PathNames.Num() - 1)
			{
				return ValueObjectProperty->GetObjectPropertyValue_InContainer(Value.Container, Value.ArrayIndex);
			}
			UObject* ValueObject = ValueObjectProperty->LoadObjectPropertyValue_InContainer(Value.Container, Value.ArrayIndex);
			ResolvedObject = UE::ResolveInstanceDataObject(ValueObject);
		}
		return nullptr;
	}
}

void UPropertyStateChangeTedsFactory::RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;
	Super::RegisterTables(DataStorage);

	PropertyWatchTable = DataStorage.RegisterTable(
		TTypedElementColumnTypeList<
			FPropertyState_PropertyPathColumn,
			FPropertyState_ObjectColumn,
			FPropertyState_PropertyState,
			FPropertyState_ChangeId>{},
		TEXT("PropertyStateChange_PropertyWatchTable"));
	
	ObjectWatchTable = DataStorage.RegisterTable(
		TTypedElementColumnTypeList<
			FPropertyState_ObjectColumn,
			FPropertyState_ObjectState,
			FPropertyState_ChangeId>{},
		TEXT("PropertyStateChange_ObjectWatchTable"));
}

void UPropertyStateChangeTedsFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage::Queries;

	FOverridableManager& OverridableManager = FOverridableManager::Get();

	/**
	 * Query responsible for determining the property's override and value set state
	 * Output:
	 *  - FPropertyState_PropertyChainState
	 *  - FPropertyState_ChangeId
	 *
	 *  ChangeID incremented if PropertyChainState changes
	 */
	DataStorage.RegisterQuery(
	Select(
		TEXT("Poll Property State Changes"),
		FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
			.SetExecutionMode(EExecutionMode::GameThread), // Open question about when FOverridableManager can be safely read from arbitrary threads
		[&OverridableManager](
			IQueryContext& Context,
			const RowHandle* Rows,
			const FPropertyState_ObjectColumn* ObjectColumns,
			const FPropertyState_PropertyPathColumn* PropertyChainColumns,
			FPropertyState_PropertyState* StateColumns,
			FPropertyState_ChangeId* ChangeIDs)
		{
			const int32 RowCount = Context.GetRowCount();
			TArrayView<FPropertyState_PropertyState> StateView = MakeArrayView(StateColumns, RowCount);
			TArrayView<const FPropertyState_ObjectColumn> ObjectColumnView = MakeArrayView(ObjectColumns, RowCount);
			TArrayView<const FPropertyState_PropertyPathColumn> PropertyChainColumnView = MakeArrayView(PropertyChainColumns, RowCount);
			TArrayView<FPropertyState_ChangeId> ChangeIDsView = MakeArrayView(ChangeIDs, RowCount);

			// Keep this around because we can reuse the memory each iteration
			TMap<FPropertyChangeEventContainerKey, int32> Map;

			for (int32 RowIndex = 0; RowIndex < RowCount; ++RowIndex)
			{
				UObject* Object = ObjectColumnView[RowIndex].Object.Get();
				
				const TSharedPtr<FPropertyPath>& Path = PropertyChainColumnView[RowIndex].Path;
				
				FPropertyState_PropertyState& ObjectState = StateView[RowIndex];
				
				FPropertyState_PropertyState NewState;
				
				if (Object)
				{
					const bool bOverrideEnabled = OverridableManager.IsEnabled(Object);
					bool bInherited;
					EOverriddenState CurrentState;
					
					if(bOverrideEnabled) // Make sure overrides are enabled for this entity
					{
						// NOTE It is a large amount of expensive and duplicated work to appease the FOverridableManager's API
						FEditPropertyChain Chain;
						PropertyPathHelpers::BuildEditPropertyChain(*Path, &Chain);
						Map.Empty(Map.Num());
						FPropertyChangedEvent Event = PropertyPathHelpers::BuildPropertyChangedEvent(*Path, &Map);

						CurrentState =
							OverridableManager.GetOverriddenState(Object, &UE::PropertyVisibility::ConsiderPropertyForOverriddenState, FPropertyVisitorPath(Event, Chain), &bInherited);
					}
					else
					{
						bInherited = false;
						CurrentState = EOverriddenState::NoOverrides;
					}
					TWeakFieldPtr<FProperty> LeafMostPropertyWeak = Path->GetLeafMostProperty().Property;
					FProperty* LeafMostProperty = LeafMostPropertyWeak.IsValid() ? LeafMostPropertyWeak.Get() : nullptr;

					NewState.bOverrideEnabled = bOverrideEnabled;
					NewState.bInherited = bInherited;
					NewState.State = CurrentState;
					NewState.VerseState = EPropertyVerseState::None;

					if (LeafMostProperty)
					{
						NewState.bHasValueSet = true;
						NewState.bHasDefaultableValue = !LeafMostProperty->HasAnyPropertyFlags(CPF_RequiredParm);
						if (!NewState.bHasDefaultableValue)
						{
							const TArray<UE::FPropertyPathName> PathNames = Path->ToPropertyPathName();
							UObject* ResolvedObject = UE::ResolveInstanceDataObject(Object);
							int32 RemainingPaths = PathNames.Num();
							for (const UE::FPropertyPathName& PathName : PathNames)
							{
								if (const UE::FPropertyValueInContainer Value = UE::TryResolvePropertyPath(PathName, ResolvedObject); ensure(Value))
								{
									if (const bool bIsLastPath = (--RemainingPaths == 0))
									{
										NewState.bHasValueSet = UE::FInitializedPropertyValueState(Value.Struct, Value.Container).IsSet(Value.Property, Value.ArrayIndex);
										continue;
									}
									// Resolve the object to resolve the next path name from.
									if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Value.Property); ensure(ObjectProperty))
									{
										ResolvedObject = ObjectProperty->LoadObjectPropertyValue_InContainer(Value.Container, Value.ArrayIndex);
										ResolvedObject = UE::ResolveInstanceDataObject(ResolvedObject);
										continue;
									}
								}
								break;
							}
						}

						FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(LeafMostProperty);
						if (ObjectProperty)
						{
							const UVerseClass* ObjectPropertyVerseClass = Cast<UVerseClass>(ObjectProperty->PropertyClass);
							if (ObjectPropertyVerseClass)
							{
								NewState.VerseState = ObjectPropertyVerseClass->IsConcrete()
									? EPropertyVerseState::VerseConcrete : EPropertyVerseState::Verse;
							}

							// A required value that nothing can be created for. Components are referenced rather than created, so they're left out.
							const UClass* PropertyClass = ObjectProperty->PropertyClass;
							if (!NewState.bHasDefaultableValue && !NewState.bHasValueSet && PropertyClass && !PropertyClass->IsChildOf<verse::component>())
							{
								const FProperty* BlockingProperty = nullptr;
								if (!PropertyEditorUtils::CanConstructClassOrSubclass(PropertyClass, &BlockingProperty))
								{
									NewState.UncreatableType = PropertyClass;
									NewState.UncreatableTypeBlockingProperty = BlockingProperty ? BlockingProperty->GetFName() : NAME_None;
								}
							}

							// A value this object owns (e.g. created by an array's "+") that can't be completed in the editor.
							// Only a non-concrete Verse class can have a field without a default.
							if (NewState.VerseState == EPropertyVerseState::Verse)
							{
								if (const UObject* ValueObject = PropertyStateChangeMonitorLocals::ResolveLeafObjectValue(Object, *Path); ValueObject && ValueObject->IsIn(Object))
								{
									if (const FProperty* IncompleteProperty = PropertyEditorUtils::FindUnsetUneditableRequiredProperty(ValueObject))
									{
										NewState.IncompleteValueProperty = IncompleteProperty->GetFName();
									}
								}
							}

							if (UE::FPropertyBagRepository::IsPropertyBagPlaceholderObjectSupportEnabled())
							{
								// ObjectProperty->PropertyClass represents the property's declared type and
								// therefore won't match a placeholder type.  To detect a placeholder we must
								// resolve the path to the leaf value and test the object itself.
								// A placeholder object is distinct from its IDO, so check the raw loaded value.
								// IDO resolution is used to walk intermediate path segments.

								const TArray<UE::FPropertyPathName> PathNames = Path->ToPropertyPathName();
								UObject* ResolvedObject = UE::ResolveInstanceDataObject(Object);

								for (int32 PathIndex = 0; PathIndex < PathNames.Num(); ++PathIndex)
								{
									if (const UE::FPropertyValueInContainer Value = UE::TryResolvePropertyPath(PathNames[PathIndex], ResolvedObject))
									{
										if (const FObjectPropertyBase* ValueObjectProperty = CastField<FObjectPropertyBase>(Value.Property))
										{
											UObject* ValueObject = ValueObjectProperty->LoadObjectPropertyValue_InContainer(Value.Container, Value.ArrayIndex);
											if (PathIndex == PathNames.Num() - 1)
											{
												// Leaf: use the raw value for the placeholder check.
												NewState.bIsPlaceholder = UE::FPropertyBagRepository::IsPropertyBagPlaceholderObject(ValueObject);
												break;
											}

											// Intermediate: resolve to navigate the next path segment.
											ResolvedObject = UE::ResolveInstanceDataObject(ValueObject);
										}
									}
								}
							}
						}
					}
					else
					{
						NewState.bHasDefaultableValue = true;
						NewState.bHasValueSet = true;
					}
					NewState.bStateDetermined = true;
				}
				else
				{
					NewState.bOverrideEnabled = false;
					NewState.bInherited = false;
					NewState.State = EOverriddenState::NoOverrides;
					NewState.bHasDefaultableValue = true;
					NewState.bHasValueSet = false;
					NewState.bStateDetermined = false;
				}
				
				if ((ObjectState != NewState) || ChangeIDsView[RowIndex].ChangeId == 0)
				{
					++ChangeIDsView[RowIndex].ChangeId;
					ObjectState = NewState;
				}
				
			}
		})
	.Compile());

	/**
	 * Query responsible for determining the object's override state
	 * Output:
	 *  - FPropertyState_PropertyChainState
	 *  - FPropertyState_ChangeId
	 *
	 *  ChangeID incremented if PropertyChainState changes
	 */
	// Open question about when FOverridableManager can be safely read from arbitrary threads
	// UE::FPropertyBagRepository looks to be not safe from anything but GameThread
	const bool bForceObjectStateChangeToGT = true;
	DataStorage.RegisterQuery(
	Select(
		TEXT("Poll Object State Changes"),
		FProcessor(EQueryTickPhase::PrePhysics, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncExternalToDataStorage))
			.SetExecutionMode(bForceObjectStateChangeToGT ? EExecutionMode::GameThread : EExecutionMode::Threaded),
		[&OverridableManager](
			IQueryContext& Context,
			const RowHandle* Rows,
			const FPropertyState_ObjectColumn* ObjectColumns,
			FPropertyState_ObjectState* ObjectStates,
			FPropertyState_ChangeId* ChangeIDs)
		{
			const int32 RowCount = Context.GetRowCount();
			TArrayView<const FPropertyState_ObjectColumn> ObjectView = MakeArrayView(ObjectColumns, RowCount);
			TArrayView<FPropertyState_ObjectState> ObjectStatesView = MakeArrayView(ObjectStates, RowCount);
			TArrayView<FPropertyState_ChangeId> ChangeIDsView = MakeArrayView(ChangeIDs, RowCount);
			
			UE::FPropertyBagRepository& PropertyBagRepository = UE::FPropertyBagRepository::Get();

			for (int32 RowIndex = 0; RowIndex < RowCount; ++RowIndex)
			{
				UObject* Object = ObjectView[RowIndex].Object.Get();
				FPropertyState_ObjectState& ObjectState = ObjectStatesView[RowIndex];

				FPropertyState_ObjectState NewState;

				if (Object)
				{
					// TODO We can probably do better than poll these each frame
					if (OverridableManager.IsEnabled(Object) && UE::SceneGraphEditorUtil::ShouldShowUserFacingOverrides(Object))
					{
						// An instance root's transform follows the badge rule: placement is not an override.
						verse::transform_component* Transform = Cast<verse::transform_component>(Object);
						NewState.OverriddenState = Transform && UE::SceneGraphUtil::IsPrefabInstanceRoot(Transform->GetEntityChecked())
							? UE::SceneGraphEditorUtil::GetUserFacingOverriddenState(Transform)
							: OverridableManager.GetOverriddenState(Object, &UE::PropertyVisibility::ConsiderPropertyForOverriddenState);
					}
					else
					{
						NewState.OverriddenState = EOverriddenState::NoOverrides;
					}

					NewState.bNeedsIDOFixup = PropertyBagRepository.RequiresFixup(Object);
					NewState.bHasPlaceholder = UE::FPropertyBagRepository::IsPropertyBagPlaceholderObjectSupportEnabled()
						&& (UE::FPropertyBagRepository::IsPropertyBagPlaceholderObject(Object) || PlaceholderUtils::HasPlaceholderReferences(Object));
				}
				else
				{
					NewState.OverriddenState = EOverriddenState::NoOverrides;
					NewState.bNeedsIDOFixup = false;
					NewState.bHasPlaceholder = false;
				}

				if ((ObjectState != NewState) || ChangeIDsView[RowIndex].ChangeId == 0)
				{
					++ChangeIDsView[RowIndex].ChangeId;
					ObjectState = NewState;
				}
			}
		})
		.Where()
			.None<FPropertyState_PropertyPathColumn>()
	.Compile());
}

struct WatchKey
{
	TSharedPtr<FPropertyPath> PropertyPath;
	TWeakObjectPtr<UObject> Object;
};

bool operator==(const WatchKey& Lhs, const WatchKey& Rhs)
{
	return Lhs.PropertyPath == Rhs.PropertyPath && Lhs.Object == Rhs.Object;
}

bool operator!=(const WatchKey& Lhs, const WatchKey& Rhs)
{
	return !(Lhs == Rhs);
}

uint32 GetTypeHash(const WatchKey& Key)
{
	return HashCombine(GetTypeHash(Key.PropertyPath), GetTypeHash(Key.Object));
}

bool operator==(const FPropertyState_PropertyState& Lhs, const FPropertyState_PropertyState& Rhs)
{
	const bool bOverrideEnabledSame = Lhs.bOverrideEnabled == Rhs.bOverrideEnabled;
	const bool bInheritedSame = Lhs.bInherited == Rhs.bInherited;
	const bool OperationSame = Lhs.State == Rhs.State;
	const bool HasDefaultableValueSame = Lhs.bHasDefaultableValue == Rhs.bHasDefaultableValue;
	const bool HasValueSet = Lhs.bHasValueSet == Rhs.bHasValueSet;
	const bool bConcreteSame = Lhs.VerseState == Rhs.VerseState;
	const bool bIsPlaceholderSame = Lhs.bIsPlaceholder == Rhs.bIsPlaceholder;
	const bool bUncreatableSame = Lhs.UncreatableType == Rhs.UncreatableType && Lhs.UncreatableTypeBlockingProperty == Rhs.UncreatableTypeBlockingProperty;
	const bool bIncompleteValueSame = Lhs.IncompleteValueProperty == Rhs.IncompleteValueProperty;
	return bOverrideEnabledSame && bInheritedSame && OperationSame && HasDefaultableValueSame && HasValueSet && bConcreteSame && bIsPlaceholderSame
		&& bUncreatableSame && bIncompleteValueSame;
}

bool operator!=(const FPropertyState_PropertyState& Lhs, const FPropertyState_PropertyState& Rhs)
{
	return !(Lhs == Rhs);
}

bool operator==(const FPropertyState_ObjectState& Lhs, const FPropertyState_ObjectState& Rhs)
{
	return Lhs.OverriddenState == Rhs.OverriddenState
		&& Lhs.bNeedsIDOFixup == Rhs.bNeedsIDOFixup
		&& Lhs.bHasPlaceholder == Rhs.bHasPlaceholder;
}

bool operator!=(const FPropertyState_ObjectState& Lhs, const FPropertyState_ObjectState& Rhs)
{
	return !(Lhs == Rhs);
}

/**
 * Helper class held in a SharedPointer uniquely by the Implementation
 * WatchHandle holds by WeakPtr.  Allows WatchHandle to automatically unregister itself
 * from the FPropertyStateChangeMonitor::Implementation without forcing the Implementation to be
 * a SharedPtr externally.
 */
class FPropertyStateChangeMonitor::FWatchDeregister
{
public:
	explicit FWatchDeregister(FPropertyStateChangeMonitor::Implementation& InWatcher)
		: Watcher(InWatcher)
	{}
	
	FPropertyStateChangeMonitor::Implementation& Watcher;
};

class FPropertyStateChangeMonitor::Implementation
{
public:
	using DataSourceIndexType = int32;
	
	void Initialize();
	void Uninitialize();

	FWatchToken RegisterPropertyWatch(
		TNotNull<UObject*> Object,
		const TSharedRef<FPropertyPath>& PropertyPath);

	FWatchToken RegisterObjectWatch(
		TNotNull<UObject*> Object);

	/**
	 * API for a WatchToken to unregister itself
	 */
	void UnregisterPropertyWatch(FWatchToken& InHandle);
private:
	/**
	 * Helper to map the type of watch that was registered with the TEDS
	 * table the queries use to update the watch state
	 */
	UE::Editor::DataStorage::TableHandle ChooseTable(EWatchType Key) const;
	
	FWatchToken RegisterWatch(
		TNotNull<UObject*> Object,
		const TSharedPtr<FPropertyPath>& PropertyPath,
		EWatchType WatchType);

	/**
	 * Helper to initialize the row for a given watch type
	 */
	void InitializeRow(
		UE::Editor::DataStorage::ICoreProvider& DataStorage,
		FTedsRowHandle Row,
		const WatchKey& Key,
		EWatchType WatchType) const;

	/**
	 * Reference to a data source that this class is responsible for updating
	 */
	struct FDataSource
	{
		FDataSource() = default;
		explicit FDataSource(FTedsRowHandle InRow)
			: Row(InRow)
		{}
		
		FTedsRowHandle Row = UE::Editor::DataStorage::InvalidRowHandle;
		/**
		 * Track number of watches for a given watch type.
		 * Allow clients to register for the same watch without duplicating work in
		 * the queries.
		 * Watches are unregistered if references decremented to 0
		 */
		uint32 References = 0;
	};

	const UPropertyStateChangeTedsFactory* Factory = nullptr;
	/**
	 * Map from the key internally constructed from different watch types
	 * to an index into the DataSources array
	 */
	TMap<WatchKey, DataSourceIndexType> DataSourceLookup;
	TSparseArray<FDataSource> DataSources;

	/**
	 * Used by the WatchHandle to allow for automatic unregisteration RAII style
	 * without subjecting the FPropertyStateChangeMonitor to use TSharedPtr externally
	 */
	TSharedPtr<FWatchDeregister> WatchDeregister;
};

void FPropertyStateChangeMonitor::Implementation::Initialize()
{
	using namespace UE::Editor::DataStorage;
	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!DataStorage)
	{
		return;
	}
	Factory = DataStorage->FindFactory<UPropertyStateChangeTedsFactory>();
	WatchDeregister = MakeShared<FWatchDeregister>(*this);
	check(Factory);
}

void FPropertyStateChangeMonitor::Implementation::Uninitialize()
{
}

/**
 * Helper to allow single definition for RegisterWatch
 */
UE::Editor::DataStorage::TableHandle FPropertyStateChangeMonitor::Implementation::ChooseTable(EWatchType WatchType) const
{
	switch(WatchType)
	{
	case EWatchType::Property:
		return Factory->GetPropertyWatchTable();
	case EWatchType::Object:
		return Factory->GetObjectWatchTable();
	case EWatchType::Invalid:
	default:
		return UE::Editor::DataStorage::InvalidTableHandle;
	}
}

void FPropertyStateChangeMonitor::Implementation::InitializeRow(
	UE::Editor::DataStorage::ICoreProvider& DataStorage,
	FTedsRowHandle Row,
	const WatchKey& Key,
	EWatchType WatchType) const
{
	switch(WatchType)
	{
	case EWatchType::Property:
		{
			/**
			 * Inputs
			 */
			DataStorage.AddColumn(Row, FPropertyState_ObjectColumn{.Object = Key.Object});
			DataStorage.AddColumn(Row, FPropertyState_PropertyPathColumn{.Path = Key.PropertyPath});
			/**
			 * Outputs
			 */
			DataStorage.AddColumns<FPropertyState_PropertyState, FPropertyState_ChangeId>(Row);
			break;
		}
	case EWatchType::Object:
		{
			/**
			 * Inputs
			 */
			DataStorage.AddColumn(Row, FPropertyState_ObjectColumn{.Object = Key.Object});
			/**
			 * Outputs
			 */
			DataStorage.AddColumns<FPropertyState_ObjectState, FPropertyState_ChangeId>(Row);
			break;
		}
	case EWatchType::Invalid:
	default:
		check(false);
	}
}

FPropertyStateChangeMonitor::FWatchToken FPropertyStateChangeMonitor::Implementation::RegisterPropertyWatch(TNotNull<UObject*> Object, const TSharedRef<FPropertyPath>& PropertyPath)
{
	return RegisterWatch(Object, PropertyPath.ToSharedPtr(), EWatchType::Property);
}

FPropertyStateChangeMonitor::FWatchToken FPropertyStateChangeMonitor::Implementation::RegisterObjectWatch(TNotNull<UObject*> Object)
{
	return RegisterWatch(Object, nullptr, EWatchType::Object);
}

FPropertyStateChangeMonitor::FWatchToken FPropertyStateChangeMonitor::Implementation::RegisterWatch(TNotNull<UObject*> Object, const TSharedPtr<FPropertyPath>& PropertyPath, EWatchType WatchType)
{
	TWeakObjectPtr<UObject> WeakObject(Object);
	
	WatchKey Key{PropertyPath, WeakObject};

	using namespace UE::Editor::DataStorage;
	ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
	if (!DataStorage)
	{
		return FPropertyStateChangeMonitor::FWatchToken();
	}

	DataSourceIndexType DataSourceIndex;
	RowHandle Row;
	{
		const DataSourceIndexType* DataSourceIndexPtr = DataSourceLookup.Find(Key);
		
		if (DataSourceIndexPtr != nullptr)
		{
			// Reuse the same registered watch if another client is watching the same data
			DataSourceIndex = *DataSourceIndexPtr;
			check(DataSources.IsValidIndex(DataSourceIndex));
			Row = DataSources[DataSourceIndex].Row;
		}
		else
		{
			// Create a new row since we haven't started watching this property yet
			TableHandle Table = ChooseTable(WatchType);
			if (Table == UE::Editor::DataStorage::InvalidTableHandle)
			{
				return FPropertyStateChangeMonitor::FWatchToken();
			}
			Row = DataStorage->AddRow(Table);
			FDataSource DataSource(Row);
			DataSourceIndex = DataSources.Emplace(DataSource);
			DataSourceLookup.Add(Key, DataSourceIndex);
			
			InitializeRow(*DataStorage, Row, Key, WatchType);
		}
	}

	DataSources[DataSourceIndex].References++;

	FWatchToken WatchToken;
	static_assert(std::is_same_v<decltype(FWatchToken::DataSourceIndex), DataSourceIndexType>);
	WatchToken.DataSourceIndex = DataSourceIndex;
	WatchToken.Row = Row;
	WatchToken.WatchType = WatchType;
	WatchToken.WatchDeregister = WatchDeregister;
	
	return WatchToken;
}

void FPropertyStateChangeMonitor::Implementation::UnregisterPropertyWatch(FWatchToken& InHandle)
{
	using namespace UE::Editor::DataStorage;
	if (DataSources.IsValidIndex(InHandle.DataSourceIndex))
	{
		FDataSource& DataSource = DataSources[InHandle.DataSourceIndex];
		DataSource.References--;

		// Clear out the watch if there is no-one looking at it
		if (DataSource.References == 0)
		{
			ICoreProvider& DataStorage = *GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);

			// Construct a Key to remove from the lookup
			const FPropertyState_ObjectColumn* ObjectColumn = DataStorage.GetColumn<FPropertyState_ObjectColumn>(DataSource.Row);
			const FPropertyState_PropertyPathColumn* PropertyChainColumn = DataStorage.GetColumn<FPropertyState_PropertyPathColumn>(DataSource.Row);
			
			TSharedPtr<FPropertyPath> Path;
			if (PropertyChainColumn)
			{
				Path = PropertyChainColumn->Path;
			}
			
			WatchKey Key{Path, ObjectColumn->Object};
			DataSourceLookup.Remove(Key);
			RowHandle Row = DataSource.Row;
			DataSources.RemoveAt(InHandle.DataSourceIndex);
			DataStorage.RemoveRow(Row);
		}
	}
}

FPropertyStateChangeMonitor::FWatchToken::~FWatchToken()
{
	TSharedPtr<FWatchDeregister> Pinned = WatchDeregister.Pin();
	if (Pinned)
	{
		Pinned->Watcher.UnregisterPropertyWatch(*this);
	}
}

FPropertyStateChangeMonitor::FWatchToken::FWatchToken(FWatchToken&& Other) noexcept
	: DataSourceIndex(Other.DataSourceIndex)
	, WatchType(Other.WatchType)
	, Row(Other.Row)
	, WatchDeregister(MoveTemp(Other.WatchDeregister))
{
	Other.DataSourceIndex = INDEX_NONE;
	Other.WatchType = EWatchType::Invalid;
	Other.Row = UE::Editor::DataStorage::InvalidRowHandle;
}

FPropertyStateChangeMonitor::FWatchToken& FPropertyStateChangeMonitor::FWatchToken::operator=(FWatchToken&& Other) noexcept
{
	if (this != &Other)
	{
		TSharedPtr<FWatchDeregister> Pinned = WatchDeregister.Pin();
		if (Pinned)
		{
			Pinned->Watcher.UnregisterPropertyWatch(*this);
		}
		
		DataSourceIndex = Other.DataSourceIndex;
		WatchType = Other.WatchType;
		Row = Other.Row;
		WatchDeregister = MoveTemp(Other.WatchDeregister);
		Other.DataSourceIndex = INDEX_NONE;
		Other.WatchType = EWatchType::Invalid;
		Other.Row = UE::Editor::DataStorage::InvalidRowHandle;
	}
	return *this;
}

UE::Editor::DataStorage::RowHandle FPropertyStateChangeMonitor::FWatchToken::GetRow() const
{
	return Row;
}

FPropertyStateChangeMonitor::EWatchType FPropertyStateChangeMonitor::FWatchToken::GetWatchType() const
{
	return WatchType;
}

bool FPropertyStateChangeMonitor::FWatchToken::IsValid() const
{
	return WatchType != EWatchType::Invalid;
}

FPropertyStateChangeMonitor::FPropertyStateChangeMonitor()
	: Impl(new Implementation())
{
}

FPropertyStateChangeMonitor::~FPropertyStateChangeMonitor()
{
	delete Impl;
}

void FPropertyStateChangeMonitor::Initialize()
{
	Impl->Initialize();
}

void FPropertyStateChangeMonitor::Uninitialize()
{
	Impl->Uninitialize();
}

FPropertyStateChangeMonitor::FWatchToken FPropertyStateChangeMonitor::RegisterPropertyWatch(TNotNull<UObject*> Object, const TSharedRef<FPropertyPath>& PropertyPath)
{
	return Impl->RegisterPropertyWatch(Object, PropertyPath);
}

FPropertyStateChangeMonitor::FWatchToken FPropertyStateChangeMonitor::RegisterObjectWatch(TNotNull<UObject*> Object)
{
	return Impl->RegisterObjectWatch(Object);
}
