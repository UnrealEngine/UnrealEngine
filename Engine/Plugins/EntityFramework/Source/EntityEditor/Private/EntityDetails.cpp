// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityDetails.h"

#include "AccessSpecifier/VerseAccessSpecifierWidgets.h"
#include "CardLayoutCvar.h"
#include "ClassViewerModule.h"
#include "ContentBrowserModule.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "DataStorage/Scope/EditorDataScopeWidgetMetaData.h"
#include "Editor/EditorEngine.h" // FAssetReferenceFilterContext
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Engine/Level.h"
#include "EntityTypedElementSupport.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/IConsoleManager.h" // FAutoConsoleVariableRef
#include "IContentBrowserSingleton.h"
#include "ILevelEditor.h"
#include "IDetailTreeNode.h"
#include "IPropertyRowGenerator.h"
#include "IVerseAccessSpecifierProvider.h"
#include "IVerseTagHolder.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Overrides/OverridesUtil.h"
#include "Component.h"
#include "SVerseClassCombo.h"
#include "DetailLayoutBuilder.h"
#include "PropertyHandle.h"
#include "ISCSEditorUICustomization.h"
#include "IVerseTagsModule.h"
#include "LevelEditor.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SToolTip.h"
#include "PropertyPath.h"
#include "SceneGraphEditorUIUtil.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphSubobjectEditorUtil.h"
#include "SceneGraphUtil.h"
#include "SSubobjectEditor.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "SVerseTagDisplayAndEditWidget.h"
#include "SVerseTemplateDialog.h"
#include "TagComponent.h"
#include "TagRegistrationHandler.h"
#include "TransformEntityComponent.h"
#include "SubobjectEditorExtensionContext.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"
#include "VerseTagClipboard.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMVerseClass.h"

#include "SolarisLoadCompilerModule.h"
#include "ISolarisEditorModule.h"
#include "ISolarisModule.h"
#include "ULangUEUtils.h"
#include "EntityEditorUtils/EntityVerseTagHolderWrapper.h"
#include "EntityProxyActor.h"
#include "EntityTypeRegistry.h"
#include "EntityDetailsFilter.h"
#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"
#include "EntityEditorModule.h"
#include "EntityEditorStyle.h"
#include "EntityOwnedComponentClassFilter.h"
#include "IDetailChildrenBuilder.h"
#include "IDocumentation.h"
#include "LevelEntity.h"
#include "SceneGraphUtil.h"
#include "Subsystems/PanelExtensionSubsystem.h"
#include "Widgets/Input/SHyperlink.h"
#include "Misc/Change.h"
#include "Misc/FileHelper.h"
#include "Misc/ITransaction.h"
#include "Misc/MessageDialog.h"
#include "Misc/PathViews.h"
#include "Subsystems/PanelExtensionSubsystem.h"
#include "SolarisEditorUtils.h"
#include "Widgets/Input/SHyperlink.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "VerseVM/VVMPackageName.h"
#include "SVerseSubclassPicker.h"
#include "Components/AssetComponentHelpers.h"
#include "Styling/SlateIconFinder.h"
#include "Selection.h"
#include "Columns/EntityIdentificationColumns.h"
#include "DataStorage/Features.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Overrides/PropertyStateChangeMonitor.h"
#include "Widgets/DetailsItemStatusWidget.h"
#include "Widgets/DetailsItemStatusWidgetBuilder.h"
#include "Widgets/OutlinerIconWidget.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SVerseAssetComponentCombo.h"
#include "SDropTarget.h"
#include "Algo/AllOf.h"
#include "Algo/Transform.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "Elements/Interfaces/TypedElementObjectInterface.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"

#define LOCTEXT_NAMESPACE "EntityDetails"

namespace EntityDetailsLocals
{
	static bool bSelectTransformComponentByDefault = false;
	static FAutoConsoleVariableRef CVarEnableCardLayout(
		TEXT("SceneGraph.SelectTransformComponentByDefault"),
		bSelectTransformComponentByDefault,
		TEXT("When selecting a new entity, assuming no matching component exists on this entity, whether to select the transform component.")
	);

	// Someday this helper will hopefully not be necessary, as the reset-to-default behavior
	//  will be done as part of clearing overrides inside FOverridableManager. 
	void ResetObjectPropertiesToDefault(UObject* Object)
	{
		if (!Object)
		{
			return;
		}

		// TODO: We don't yet have a proper function for resetting to default values, and we use
		//  detail panel machinery to do this elsewhere. Until we write a proper function, we
		//  use a big hack here and create temporary detail panel rows so that we can use their 
		//  ResetToDefault.
		FPropertyEditorModule* PropertyEditorModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor");
		if (!PropertyEditorModule)
		{
			return;
		}
		TSharedRef<IPropertyRowGenerator> RowGenerator = PropertyEditorModule->CreatePropertyRowGenerator(FPropertyRowGeneratorArgs());
		RowGenerator->SetObjects({ Object });
		TArray<TSharedRef<IDetailTreeNode>> Nodes = RowGenerator->GetRootTreeNodes();

		// Our depth-first traversal to go through the detail panel nodes we create
		auto ResetSubtreeToDefault = [](IDetailTreeNode& Node, auto& ResetSubtreeToDefaultFunc) -> void
		{
			// Let's recurse into our children first
			TArray<TSharedRef<IDetailTreeNode>> Children;
			Node.GetChildren(Children);
			for (TSharedRef<IDetailTreeNode>& Child : Children)
			{
				ResetSubtreeToDefaultFunc(*Child, ResetSubtreeToDefaultFunc);
			}
			if (TSharedPtr<IPropertyHandle> PropertyHandle = Node.CreatePropertyHandle())
			{
				PropertyHandle->ResetToDefault();
				PropertyHandle->NotifyPostChange(EPropertyChangeType::ResetToDefault);
			}
		};

		for (TSharedRef<IDetailTreeNode> Node : Nodes)
		{
			ResetSubtreeToDefault(*Node, ResetSubtreeToDefault);
		}
	}

	// Resolve the override-status overlay to draw on top of a subobject row's base icon (entity or component)
	FOverrideBadgeStyle GetSubobjectOverrideBadge(const FSubobjectDataHandle& DataHandle)
	{
		const FSubobjectData* Data = DataHandle.GetData();
		if (!Data)
		{
			return {};
		}

		// Removed-component ghost rows have no override state. Add the removed badge here
		if (UE::SceneGraphEditorUtil::IsRemovedComponentRow(*Data))
		{
			return {
				.Backdrop = FAppStyle::GetBrush("SceneOutliner.OverrideRemovedBase"),
				.Symbol = FAppStyle::GetBrush("SceneOutliner.OverrideRemoved"),
				.Color = FSlateColor::UseSubduedForeground()
			};
		}

		const FSubobjectDataSubsystemContextData_TedsRow* TedsRowAdapter = Data->GetContextData().GetPtr<
			FSubobjectDataSubsystemContextData_TedsRow>();
		if (!TedsRowAdapter)
		{
			return {};
		}

		using namespace UE::Editor::DataStorage;
		const ICoreProvider* CoreProvider = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (!CoreProvider)
		{
			return {};
		}

		// Multi-select aggregate rows show no badge here. In the future this may display a common aggregate override status
		const FSubobjectDataSubsystemRowReferenceCollection* Collection = CoreProvider->GetColumn<
			FSubobjectDataSubsystemRowReferenceCollection>(TedsRowAdapter->GetRow());
		if (!Collection || Collection->Rows.Num() != 1)
		{
			return {};
		}
		const RowHandle RepresentedRow = Collection->Rows[0];

		if (UE::SceneGraphEditorUtil::RepresentsSceneGraphEntity(*CoreProvider, *TedsRowAdapter))
		{
			const FEntityUserFacingOverrideColumn* StateColumn = CoreProvider->GetColumn<FEntityUserFacingOverrideColumn>(RepresentedRow);
			return FOutlinerIconWidgetLogic::GetOverrideBadgeStyle(StateColumn
				? StateColumn->UserFacingOverriddenState
				: EOverriddenState::NoOverrides);
		}
		if (UE::SceneGraphEditorUtil::RepresentsSceneGraphComponent(*CoreProvider, *TedsRowAdapter))
		{
			const FComponentUserFacingOverrideColumn* StateColumn = CoreProvider->GetColumn<FComponentUserFacingOverrideColumn>(RepresentedRow);
			return FOutlinerIconWidgetLogic::GetOverrideBadgeStyle(StateColumn
				? StateColumn->UserFacingOverriddenState
				: EOverriddenState::NoOverrides);
		}
		return {};
	}
}

namespace UE::EntityDetails
{
	static FDelegateHandle OnScriptBuildCompleteHandle;

	static TSharedPtr<FEntityDetailsViewObjectFilter> DetailsViewObjectFilter = nullptr;

	// Bulk-edit capable class filter for the +Component combo button
	// Filters out components that are not capable of being added to the given set of entities
	// This API is to appease the SVerseClassPicker but expect it to become a performance bottleneck in large-selection situations
	class FEntitiesOwnedComponentClassFilter : public IClassViewerFilterWithReason
	{
	public:
		explicit FEntitiesOwnedComponentClassFilter(TWeakObjectPtr<USubobjectEditorExtensionContext> InSubobjectEditorExtensionContext);

		/**
		 * Checks if a class is allowed by this filter.
		 *
		 * @param InClass					The class to be tested.
		 * @param OutFailureReason			The reason the class is not allowed.
		 */
		bool IsClassAllowed(const UClass* InClass, FText* OutFailureReason = nullptr);

		/**
		 * Checks if a class is allowed by this filter.
		 *
		 * @param InInitOptions				The Class Viewer/Picker options.
		 * @param InClass					The class to be tested.
		 * @param InFilterFuncs				Useful functions for filtering.
		 * @param OutFailureReason			The reason the class is not allowed.
		 */
		virtual bool IsClassAllowedWithReason(const FClassViewerInitializationOptions& InInitOptions, const UClass* InClass, TSharedRef<FClassViewerFilterFuncs> InFilterFuncs, FText* OutFailureReason) override;

		/**
		 * Checks if a class is allowed by this filter.
		 *
		 * @param InInitOptions				The Class Viewer/Picker options.
		 * @param InClass					The class to be tested.
		 * @param InFilterFuncs				Useful functions for filtering.
		 */
		virtual bool IsClassAllowed(const FClassViewerInitializationOptions& InInitOptions, const UClass* InClass, TSharedRef< class FClassViewerFilterFuncs > InFilterFuncs) override;

		/**
		* Checks if an unloaded class is allowed by this filter.
		*
		* @param InInitOptions				The Class Viewer/Picker options.
		* @param InUnloadedClassData		The information for the unloaded class to be tested.
		* @param InFilterFuncs				Useful functions for filtering.
		*/
		virtual bool IsUnloadedClassAllowed(const FClassViewerInitializationOptions& InInitOptions, 
									const TSharedRef< const class IUnloadedBlueprintData > InUnloadedClassData, 
									TSharedRef< class FClassViewerFilterFuncs > InFilterFuncs) override;
	private:
		void UpdateDisallowComponentList();
		
		TWeakObjectPtr<USubobjectEditorExtensionContext> SubobjectEditorExtensionContext;
		
		mutable bool bCacheDirty = true;
		// Key will be placed in the disallow list only if all selected entities have the key
		mutable TArray<TWeakObjectPtr<UClass>> DisallowComponentList;
	};

	FEntitiesOwnedComponentClassFilter::FEntitiesOwnedComponentClassFilter(TWeakObjectPtr<USubobjectEditorExtensionContext> InSubobjectEditorExtensionContext)
		: SubobjectEditorExtensionContext(InSubobjectEditorExtensionContext)
	{
	}

	bool FEntitiesOwnedComponentClassFilter::IsClassAllowed(const UClass* InClass, FText* OutFailureReason)
	{
		UpdateDisallowComponentList();

		if (InClass == nullptr)
		{
			if (OutFailureReason)
			{
				*OutFailureReason = LOCTEXT("NullClassFilter", "Class for filtering was nullptr");
			}
			return false;
		}

		if (!InClass->IsChildOf<verse::component>())
		{
			if (OutFailureReason)
			{
				*OutFailureReason = FText::Format(LOCTEXT("ClassNotVerseComponent", "Class {0} not a verse component"), FText::FromString(InClass->GetFullName()));
			}
			return false;
		}
		
		TSubclassOf<verse::component> KeyType = verse::component::GetComponentKeyType(const_cast<UClass*>(InClass));
		auto Contains = [](const TArray<TWeakObjectPtr<UClass>>& Cache, TSubclassOf<verse::component>& ComponentKey)
		{
				for (const TWeakObjectPtr<UClass>& Element : Cache)
				{
					UClass* Key = Element.Get();
					if (Key == nullptr)
					{
						return false;
					}
					if (Key == ComponentKey)
					{
						return true;
					}
				}
				return false;
		};
		
		
		if (Contains(DisallowComponentList, KeyType))
		{
			if (OutFailureReason)
			{
				*OutFailureReason = FText::Format(LOCTEXT("ClassKeyExists", "Class {0} with key {1} exists in all selected entities"), FText::FromString(InClass->GetFullName()), FText::FromString(KeyType->GetFullName()));
			}
			return false;
		}

		return true;
	}

	bool FEntitiesOwnedComponentClassFilter::IsClassAllowedWithReason(const FClassViewerInitializationOptions& InInitOptions, const UClass* InClass,
		TSharedRef<FClassViewerFilterFuncs> InFilterFuncs, FText* OutFailureReason)
	{
		return IsClassAllowed(InClass, OutFailureReason);
	}

	bool FEntitiesOwnedComponentClassFilter::IsClassAllowed(const FClassViewerInitializationOptions& InInitOptions, const UClass* InClass,
		TSharedRef<class FClassViewerFilterFuncs> InFilterFuncs)
	{
		return IsClassAllowed(InClass, nullptr);
	}

	bool FEntitiesOwnedComponentClassFilter::IsUnloadedClassAllowed(const FClassViewerInitializationOptions& InInitOptions,
		const TSharedRef<const class IUnloadedBlueprintData> InUnloadedClassData, TSharedRef<class FClassViewerFilterFuncs> InFilterFuncs)
	{
		return false;
	}

	void FEntitiesOwnedComponentClassFilter::UpdateDisallowComponentList()
	{
		// Check if any of the components are null. The cache needs updating then...
		bool bAllAreValid =  Algo::AllOf(DisallowComponentList, [](const TWeakObjectPtr<UClass>& Element)
		{
			return Element.IsValid();
		});
		if (!bCacheDirty && bAllAreValid)
		{
			return;
		}
		bCacheDirty = false;
		DisallowComponentList.Empty();
		
		TStrongObjectPtr<USubobjectEditorExtensionContext> Pinned = SubobjectEditorExtensionContext.Pin();
		if (!Pinned)
		{
			return;
		}

		TSharedPtr<SSubobjectEditor> SubobjectEditor = SubobjectEditorExtensionContext->GetSubobjectEditor().Pin();
		if (!SubobjectEditor)
		{
			return;
		}

		const TArray<FSubobjectEditorTreeNodePtrType>& RootNodes = SubobjectEditor->GetRootNodes();
		FSubobjectDataHandle Handle = !RootNodes.IsEmpty() ? RootNodes[0]->GetDataHandle() : FSubobjectDataHandle();
		if (!Handle.IsValid())
		{
			return;
		}

		auto AsSingleUObject = Handle.GetData()->GetContextData().GetPtr<FSubobjectDataSubsystemContextData_SingleUObjectContextObject>();
		auto AsTedsRow = Handle.GetData()->GetContextData().GetPtr<FSubobjectDataSubsystemContextData_TedsRow>();
		if (AsTedsRow)
		{
			// Pull out the entities from the row
			// Find the union of components bucketed by their "Component Key" - the key is used as a means of preventing similar components from
			// being added to the entity
			TMap<TSubclassOf<verse::component>, int32> ComponentKeyTypeCount;

			using namespace UE::Editor::DataStorage;
			const ICoreProvider* CoreProvider = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
			if (!ensure(CoreProvider))
			{
				return;
			}

			int32 EntityCount = 0;

			if (const FSubobjectDataSubsystemRowReferenceCollection* Collection = CoreProvider->GetColumn<FSubobjectDataSubsystemRowReferenceCollection>(AsTedsRow->GetRow()))
			{
				for (UE::Editor::DataStorage::RowHandle Row : Collection->Rows)
				{
					const FTypedElementUObjectColumn* EntityObjectColumn = CoreProvider->GetColumn<FTypedElementUObjectColumn>(Row);
					if (EntityObjectColumn && CoreProvider->HasColumns<FEntityTag>(Row))
					{
						verse::entity* Entity = Cast<verse::entity>(EntityObjectColumn->Object.Get());
						if (!Entity)
						{
							continue;
						}

						++EntityCount;
						FForEachEntityComponentHelper::ForEachComponent(Entity,  [&ComponentKeyTypeCount](TNotNull<verse::component*> Component)
						{
							TSubclassOf<verse::component> KeyType = verse::component::GetComponentKeyType(Component->GetClass());
							if (int32* Count = ComponentKeyTypeCount.Find(KeyType))
							{
								*Count += 1;
							}
							else
							{
								ComponentKeyTypeCount.Add(KeyType, 1);
							}
							return true;
						});
					}
				}
			}
			

			// Only disallow if all entities have this component type
			for (const TTuple<TSubclassOf<verse::component>, int32>& Entry : ComponentKeyTypeCount)
			{
				if (Entry.Value == EntityCount)
				{
					TWeakObjectPtr<UClass> Weak(Entry.Key.Get());
					DisallowComponentList.Emplace(MoveTemp(Weak));
				}
			}
		}
		
	}

	/**
	 * Initializes the Customization for the Level editor along with the FClassNameListFilter
	 *
	 * @param LevelEditorInstance a TSharedPtr to the ILevelEditor instance for which we are defining the customization
	 * @param Customization a TSharedRef to the ISCSEditorUICustomization for the level editor
	 */ 
	void InitializeLevelEditorCustomization(TSharedPtr<ILevelEditor>& LevelEditorInstance, TSharedRef<ISCSEditorUICustomization> Customization)
	{
		DetailsViewObjectFilter = MakeShared<FEntityDetailsViewObjectFilter>(FEntityDetailsViewObjectFilter::EComponentRedirection::OwnerActor);
		if (LevelEditorInstance.IsValid())
		{	 
			LevelEditorInstance->SetActorDetailsRootCustomization(DetailsViewObjectFilter, TSharedPtr<IDetailRootObjectCustomization>());
			LevelEditorInstance->AddActorDetailsSCSEditorUICustomization(Customization);
		}
	}

	TSharedRef<FEntityDetailsSCSEditorUICustomization> FEntityDetailsSCSEditorUICustomization::GetInstance()
	{
		if (!Instance)
		{
			Instance = MakeShareable(new FEntityDetailsSCSEditorUICustomization());
		}
		return Instance.ToSharedRef();
	}

	bool FEntityDetailsSCSEditorUICustomization::HideAddComponentButton(TArrayView<UObject*> Context) const
	{
		return SelectingEntity(Context);
	}

	bool FEntityDetailsSCSEditorUICustomization::HideBlueprintButtons(TArrayView<UObject*> Context) const
	{
		return SelectingEntity(Context);
	}

	TSubclassOf<UActorComponent> FEntityDetailsSCSEditorUICustomization::GetComponentTypeFilter(TArrayView<UObject*> Context) const
	{
		if (UE::SceneGraph::AreEntityProxyActorsEnabled() && UE::Editor::SceneGraph::IsCardlayoutEnabled())
		{
			// If the CardLayout is disabled, then the SubobjectEditor is NOT provided AEntityProxyActor or proxy components
			// The API for GetComponentTypeFilter doesn't make sense for non Actor based objects and therefore return null
			return SelectingEntity(Context) ? UEntityProxyActorComponent::StaticClass() : nullptr;
		}
		else
		{
			return nullptr;
		}
	}

	bool FEntityDetailsSCSEditorUICustomization::FilterSubobjectData(TArray<FSubobjectDataHandle>& SubobjectData) const
	{
		// Used to get the targeted object per subobject data using the TEDS row.
		using namespace UE::Editor::DataStorage;
		ICoreProvider* CoreProvider = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (!CoreProvider)
		{
			return false;
		}

		// Used in filtering
		FClassViewerModule& ClassViewerModule = FModuleManager::LoadModuleChecked<FClassViewerModule>("ClassViewer");
		const TSharedPtr<IClassViewerFilter>& GlobalClassFilter = ClassViewerModule.GetGlobalClassViewerFilter();
		TSharedRef<FClassViewerFilterFuncs> ClassFilterFuncs = ClassViewerModule.CreateFilterFuncs();

		int32 NumRemoved = SubobjectData.RemoveAll([GlobalClassFilter, ClassFilterFuncs, CoreProvider](const FSubobjectDataHandle& SubobjectDataHandle)
		{
			if (!SubobjectDataHandle.IsValid())
			{
				// Maybe these should be filtered out, but arguably it's not our customization's concern...
				return false;
			}

			// Get the targeted object through the TEDS row (GetObject gives a null pointer for entities)
			const FSubobjectDataSubsystemContextData_TedsRow* TedsRowAdapter = 
				SubobjectDataHandle.GetData()->GetContextData().GetPtr<FSubobjectDataSubsystemContextData_TedsRow>();
			if (!TedsRowAdapter)
			{
				return false;
			}

			// Apply similar filtering as FEntityDetailsViewObjectFilter::FilterObjects_CardLayoutEnabled
			const UClass* Class = UE::SceneGraphEditorUtil::GetRepresentedClass(*CoreProvider, *TedsRowAdapter);

			auto DisconnectNode = [&SubobjectDataHandle]()
			{
				SubobjectDataHandle.GetData()->DisconnectFromParent();
				SubobjectDataHandle.GetData()->DisposeUnsafe();
			};

			if (!Class)
			{
				DisconnectNode();
				return true;
			}

			if (Class->HasAnyClassFlags(CLASS_Hidden) &&
				!UE::FPropertyBagRepository::IsPropertyBagPlaceholderType(Class) && // explicitly allow placeholders even though they're hidden
				!Class->IsChildOf<verse::level_entity>()) // the level_entity class is hidden, but its details are shown when selected via the world root row
			{
				DisconnectNode();
				return true;
			}
			FClassViewerInitializationOptions ClassViewerOptions = {};
			const bool bPassesClassViewerFilter = !GlobalClassFilter.IsValid() || GlobalClassFilter->IsClassAllowed(ClassViewerOptions, Class, ClassFilterFuncs);
			if (!bPassesClassViewerFilter)
			{
				DisconnectNode();
				return true;
			}
			return false;
		});
		return NumRemoved != 0;
	}

	void FEntityDetailsSCSEditorUICustomization::PrePotentialTargetChange(SSubobjectEditor& SubobjectEditor)
	{
		CachedSelectedComponentKeyTypes.Reset();

		using namespace UE::Editor::DataStorage;
		ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (!DataStorage)
		{
			return;
		}

		for (const FSubobjectDataHandle& SelectedHandle : SubobjectEditor.GetSelectedHandles())
		{
			FSubobjectData* SubobjectData = SelectedHandle.GetData();
			if (!SubobjectData)
			{
				continue;
			}
			
			const FSubobjectDataSubsystemContextData_TedsRow* TedsRowsContext = SubobjectData->GetContextData().GetPtr<FSubobjectDataSubsystemContextData_TedsRow>();
			if (!TedsRowsContext)
			{
				continue;
			}

			const TSubclassOf<verse::component> ComponentClass = UE::SceneGraphEditorUtil::GetRepresentedClass(*DataStorage, *TedsRowsContext);
			if (!ComponentClass.Get())
			{
				continue;
			}

			UClass* ComponentKeyType = verse::component::GetComponentKeyType(*ComponentClass).Get();
			if (ComponentKeyType)
			{
				CachedSelectedComponentKeyTypes.Add(ComponentKeyType);
			}
		}
	}

	bool FEntityDetailsSCSEditorUICustomization::SelectDefaultSubobject(SSubobjectEditor& SubobjectEditor)
	{
		using namespace UE::Editor::DataStorage;
		ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (!DataStorage)
		{
			return false;
		}

		// Make sure we're dealing only with scene graph items
		for (const FSubobjectEditorTreeNodePtrType& Node : SubobjectEditor.GetRootNodes())
		{
			FSubobjectData* SubobjectData = Node->GetDataSource();
			if (!ensure(SubobjectData))
			{
				continue;
			}
			const FSubobjectDataSubsystemContextData_TedsRow* ContextData = SubobjectData->GetContextData().GetPtr<FSubobjectDataSubsystemContextData_TedsRow>();
			if (!ContextData || !UE::SceneGraphEditorUtil::RepresentsSceneGraphItem(*DataStorage, *ContextData))
			{
				return false;
			}
		}

		/**
		 * Goes through all subobject editor nodes and calls ActionToPerform on them. Traversal
		 *  is ended early if ActionToPerform returns false.
		 * @param ActionToPerform Lambda of the form
		 *  [](FSubobjectEditorTreeNodePtrType Node, const FSubobjectDataSubsystemContextData_TedsRow& ContextData) -> bool
		 *  Returns true if traversal should continue.
		 */
		auto TraverseSubobjectNodes = [&SubobjectEditor](auto& ActionToPerform)
		{
			// Recursive helper, returns true if we should continue
			auto TraverseTreeDFS = [](FSubobjectEditorTreeNodePtrType Node, auto& ActionToPerform, auto& SelfFunction) -> bool
			{
				if (!Node)
				{
					return true;
				}

				FSubobjectData* SubobjectData = Node->GetDataSource();
				const FSubobjectDataSubsystemContextData_TedsRow* ContextData = SubobjectData ?
					SubobjectData->GetContextData().GetPtr<FSubobjectDataSubsystemContextData_TedsRow>()
					: nullptr;
				if (!ContextData)
				{
					return true;
				}

				if (!ActionToPerform(Node, *ContextData))
				{
					return false;
				}

				for (FSubobjectEditorTreeNodePtrType Child : Node->GetChildren())
				{
					if (!SelfFunction(Child, ActionToPerform, SelfFunction))
					{
						return false;
					}
				}
				return true;
			};
			
			for (const FSubobjectEditorTreeNodePtrType& Node : SubobjectEditor.GetRootNodes())
			{
				if (!TraverseTreeDFS(Node, ActionToPerform, TraverseTreeDFS))
				{
					return;
				}
			}
		};
		
		TArray<FSubobjectEditorTreeNodePtrType> MatchingNodes;
		auto GatherNodeIfMatching = [DataStorage, this, &MatchingNodes](FSubobjectEditorTreeNodePtrType Node, const FSubobjectDataSubsystemContextData_TedsRow& ContextData) -> bool
		{
			// Skip removed-component ghost rows. A ghost shares its key type with the live component that replaced it, so
			// matching by key type would select both the ghost and the live row for the one selected entity
			const FSubobjectData* SubobjectData = Node.IsValid() ? Node->GetDataSource() : nullptr;
			if (SubobjectData && UE::SceneGraphEditorUtil::IsRemovedComponentRow(*SubobjectData))
			{
				return true;
			}

			const TSubclassOf<verse::component> ComponentClass = UE::SceneGraphEditorUtil::GetRepresentedClass(*DataStorage, ContextData);
			if (!ComponentClass.Get())
			{
				return true;
			}
			UClass* ComponentKeyType = verse::component::GetComponentKeyType(*ComponentClass).Get();
			if (ComponentKeyType && CachedSelectedComponentKeyTypes.ContainsByPredicate(
				[ComponentKeyType](const TWeakObjectPtr<UClass>& KeyType) { return KeyType.Get() == ComponentKeyType; }))
			{
				MatchingNodes.Add(Node);
			}
			return true;
		};
		if (!CachedSelectedComponentKeyTypes.IsEmpty())
		{
			TraverseSubobjectNodes(GatherNodeIfMatching);
		}

		if (!MatchingNodes.IsEmpty())
		{
			SubobjectEditor.ClearSelection();
			// As long as we don't try to select the same node twice, Ctrl down is equivalent to adding
			//  to the selection.
			constexpr bool bIsCtrlDown = true;
			for (FSubobjectEditorTreeNodePtrType& Node : MatchingNodes)
			{
				SubobjectEditor.SelectNode(Node, bIsCtrlDown);
			}
			return true;
		}

		// If we got here, we didn't have matching nodes. Try to select the transform component
		bool bSelectionModified = false;
		if (EntityDetailsLocals::bSelectTransformComponentByDefault)
		{
			auto SelectTransformComponent = [DataStorage, &SubobjectEditor, &bSelectionModified](FSubobjectEditorTreeNodePtrType Node, const FSubobjectDataSubsystemContextData_TedsRow& ContextData)
			{
				if (UE::SceneGraphEditorUtil::GetRepresentedClass(*DataStorage, ContextData) == verse::transform_component::StaticClass())
				{
					SubobjectEditor.SelectNode(Node, /*bIsCtrlDown*/ false);
					bSelectionModified = true;
					return false; // Don't continue
				}
				return true;
			};
			TraverseSubobjectNodes(SelectTransformComponent);
		}
		
		return bSelectionModified;	
	}

	FEntityDetailsSCSEditorUICustomization::FEntityDetailsSCSEditorUICustomization() = default;

	bool FEntityDetailsSCSEditorUICustomization::SelectingEntity(TArrayView<UObject*> Context) const
	{
		for (const UObject* Object : Context)
		{
			if (!Object)
			{
				return false;
			}

			
			if (UE::SceneGraph::AreEntityProxyActorsEnabled() && UE::Editor::SceneGraph::IsCardlayoutEnabled()) 
			{
				if (!Object->GetClass()->IsChildOf<AEntityProxyActor>())
				{
					return false;
				}
			}
			else
			{
				// Non-card layout passes entities directly as ContextObjects to the SubobjectEditor
				if (!Object->IsA<verse::entity>())
				{
					return false;
				}
			}
				
		}

		return true;
	}

	const FSlateBrush* FEntityDetailsSCSEditorUICustomization::GetIconBrush(const FSubobjectData& SubobjectData) const
	{
		// Removed-component ghost rows show the component icon. The removed badge is layered on top via GetIconOverlay
		if (UE::SceneGraphEditorUtil::IsRemovedComponentRow(SubobjectData))
		{
			const FName ComponentClassIconName("ClassIcon." + verse::component::StaticClass()->GetName());
			return FEntityEditorStyle::Get().GetBrush(ComponentClassIconName);
		}

		if (const FSubobjectDataSubsystemContextData_TedsRow* TedsRowAdapter = SubobjectData.GetContextData().GetPtr<FSubobjectDataSubsystemContextData_TedsRow>())
		{
			using namespace UE::Editor::DataStorage;
			const ICoreProvider* CoreProvider = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
			if (!CoreProvider)
			{
				return nullptr;
			}

			// TODO Is there a better way to get icon brushes?
			// This is how they are defined in EntityEditorStyle.cpp
			if (UE::SceneGraphEditorUtil::RepresentsSceneGraphComponent(*CoreProvider, *TedsRowAdapter))
			{
				const FName ComponentClassIconName("ClassIcon." + verse::component::StaticClass()->GetName());
				return FEntityEditorStyle::Get().GetBrush(ComponentClassIconName);
			}
			if (UE::SceneGraphEditorUtil::RepresentsSceneGraphEntity(*CoreProvider, *TedsRowAdapter))
			{
				const FName EntityClassIconName("ClassIcon." + verse::entity::StaticClass()->GetName());
				return FEntityEditorStyle::Get().GetBrush(EntityClassIconName);
			}
		}
		return ISCSEditorUICustomization::GetIconBrush(SubobjectData);
	}

	TArray<SLayeredImage::ImageLayer> FEntityDetailsSCSEditorUICustomization::GetIconOverlay(const FSubobjectData& SubobjectData) const
	{
		const FSubobjectDataHandle DataHandle = SubobjectData.GetHandle();

		// SLayeredImage handles null brushes by skipping the draw so NoOverrides simply renders nothing
		TArray<SLayeredImage::ImageLayer> Layers;

		// Backdrop badge first
		Layers.Emplace(
			TAttribute<const FSlateBrush*>::CreateLambda([DataHandle]() -> const FSlateBrush*
				{
					return EntityDetailsLocals::GetSubobjectOverrideBadge(DataHandle).Backdrop;
				}),
			TAttribute<FSlateColor>::CreateLambda([DataHandle]() -> FSlateColor
				{
					return EntityDetailsLocals::GetSubobjectOverrideBadge(DataHandle).Color;
				}));

 		// Add/Remove/Modified symbol on top
		Layers.Emplace(
			TAttribute<const FSlateBrush*>::CreateLambda([DataHandle]() -> const FSlateBrush*
				{
					return EntityDetailsLocals::GetSubobjectOverrideBadge(DataHandle).Symbol;
				}),
			TAttribute<FSlateColor>::CreateLambda([DataHandle]() -> FSlateColor
				{
					return EntityDetailsLocals::GetSubobjectOverrideBadge(DataHandle).Color;
				}));

		return Layers;
	}

	FSlateColor FEntityDetailsSCSEditorUICustomization::GetIconColorAndOpacity(const FSubobjectData& SubobjectData) const
	{
		if (UE::SceneGraphEditorUtil::IsRemovedComponentRow(SubobjectData))
		{
			return FSlateColor::UseSubduedForeground();
		}
		return ISCSEditorUICustomization::GetIconColorAndOpacity(SubobjectData);
	}

	FSlateColor FEntityDetailsSCSEditorUICustomization::GetRowNameColorAndOpacity(const FSubobjectData& SubobjectData) const
	{
		if (UE::SceneGraphEditorUtil::IsRemovedComponentRow(SubobjectData))
		{
			return FSlateColor::UseSubduedForeground();
		}
		return ISCSEditorUICustomization::GetRowNameColorAndOpacity(SubobjectData);
	}

	FSlateFontInfo FEntityDetailsSCSEditorUICustomization::GetRowNameFont(const FSubobjectData& SubobjectData) const
	{
		if (UE::SceneGraphEditorUtil::IsRemovedComponentRow(SubobjectData))
		{
			return FAppStyle::GetFontStyle(TEXT("NormalFontItalic"));
		}
		return ISCSEditorUICustomization::GetRowNameFont(SubobjectData);
	}

	bool FEntityDetailsSCSEditorUICustomization::IsRowSelectable(const FSubobjectData& SubobjectData) const
	{
		if (UE::SceneGraphEditorUtil::IsRemovedComponentRow(SubobjectData))
		{
			return false;
		}
		return ISCSEditorUICustomization::IsRowSelectable(SubobjectData);
	}

	class FRefreshSubobjectEditorOnUndoRedo final : public FCommandChange
	{
	public:
		FRefreshSubobjectEditorOnUndoRedo(TWeakPtr<SSubobjectEditor> InSubobjectEditorWeak);

		void Apply(UObject* Object) override;
		void Revert(UObject* Object) override;
		FString ToString() const override;

	private:
		TWeakPtr<SSubobjectEditor> SubobjectEditorWeak;
	};
	
	FRefreshSubobjectEditorOnUndoRedo::FRefreshSubobjectEditorOnUndoRedo(TWeakPtr<SSubobjectEditor> InSubobjectEditorWeak)
		: SubobjectEditorWeak(InSubobjectEditorWeak)
	{
	}

	void FRefreshSubobjectEditorOnUndoRedo::Apply(UObject* Object)
	{
		if (TSharedPtr<SSubobjectEditor> Pinned = SubobjectEditorWeak.Pin())
		{
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([SubobjectEditorWeak_ = SubobjectEditorWeak](float)->bool
			{
				if (TSharedPtr<SSubobjectEditor> SubobjectEditorPinned_ = SubobjectEditorWeak_.Pin())
				{
					SubobjectEditorPinned_->UpdateTree();
				}
				return false;
			}));
		}
	}

	void FRefreshSubobjectEditorOnUndoRedo::Revert(UObject* Object)
	{
		if (TSharedPtr<SSubobjectEditor> Pinned = SubobjectEditorWeak.Pin())
		{
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([SubobjectEditorWeak_ = SubobjectEditorWeak](float)->bool
			{
				if (TSharedPtr<SSubobjectEditor> SubobjectEditorPinned_ = SubobjectEditorWeak_.Pin())
				{
					SubobjectEditorPinned_->UpdateTree();
				}
				return false;
			}));
		}
	}

	FString FRefreshSubobjectEditorOnUndoRedo::ToString() const
	{
		return TEXT("RefreshSubobjectEditorOnUndoRedo");
	}

	// Adds a removed-component class back to the instanced prefab entity 
	static void RestoreRemovedPrefabComponent(TWeakPtr<SSubobjectEditor> SubobjectEditorWeak, UE::Editor::DataStorage::RowHandle RemovedComponentRow)
	{
		if (!SubobjectEditorWeak.IsValid())
		{
			return;
		}

		using namespace UE::Editor::DataStorage;
		const ICoreProvider* CoreProvider = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (!CoreProvider || !CoreProvider->IsRowAvailable(RemovedComponentRow))
		{
			return;
		}

		// RemovedComponentRow is a display row in SubobjectDataTable, not the tracking row in the PrefabRemovedComponentTable.
		// The class is stored via FSceneGraphSubobjectRepresentedClass, copied from the FPrefabRemovedComponentColumn when the display row was created.
		const FSceneGraphSubobjectRepresentedClass* RepClass = CoreProvider->GetColumn<FSceneGraphSubobjectRepresentedClass>(RemovedComponentRow);
		if (!ensure(RepClass))
		{
			return;
		}
		UClass* ComponentClass = RepClass->RepresentedClass.Get();
		if (!ensure(ComponentClass))
		{
			return;
		}

		// The display row carries the entity rows it was built from so the restore works for both single and multi-select
		const FSubobjectDataSubsystemRowReferenceCollection* EntityCollection = CoreProvider->GetColumn<FSubobjectDataSubsystemRowReferenceCollection>(RemovedComponentRow);
		if (!EntityCollection || EntityCollection->Rows.IsEmpty())
		{
			return;
		}

		// Re-add the component on each of the selected entities 
		const FScopedTransaction Transaction(LOCTEXT("RestoreDeletedComponentTransaction", "Restore component in entity"));
		for (const FTedsRowHandle& EntityRowHandle : EntityCollection->Rows)
		{
			if (!CoreProvider->IsRowAvailable(EntityRowHandle))
			{
				continue;
			}
			const FTypedElementUObjectColumn* UObjectCol = CoreProvider->GetColumn<FTypedElementUObjectColumn>(EntityRowHandle);
			if (!UObjectCol)
			{
				continue;
			}
			verse::entity* InstanceEntity = UE::SceneGraphEditorUtil::CastToEntity(UObjectCol->Object.Get());
			if (!InstanceEntity)
			{
				continue;
			}
			InstanceEntity->Modify();
			UE::SceneGraphAPI::CreateComponent(InstanceEntity, ComponentClass);
		}

		// Refresh the subobject tree on the next tick. By then the OnAdd<FEntityComponentTag> observers pushed commands 
		// will have deleted the removed-component rows so only the newly restored component rows will show
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([SubobjectEditorWeak](float) -> bool
			{
				if (TSharedPtr<SSubobjectEditor> PinnedEditor = SubobjectEditorWeak.Pin())
				{
					PinnedEditor->UpdateTree();
				}
				return false; // run once
			}));
	}

	TSharedPtr<SWidget> FEntityDetailsSCSEditorUICustomization::GetControlsWidget(TSharedRef<SSubobjectEditor>& SubobjectEditor, const FSubobjectData& SubobjectData) const
	{
		if (const FSubobjectDataSubsystemContextData_TedsRow* TedsRowAdapter = SubobjectData.GetContextData().GetPtr<FSubobjectDataSubsystemContextData_TedsRow>())
		{
			// Temporary to be able to display the override status in the subobject editor using the widget that was originally found
			// in the details panel
			using namespace UE::Editor::DataStorage;
			ICoreProvider* CoreProvider = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			if (!CoreProvider)
			{
				return nullptr;
			}

			if (UE::SceneGraphEditorUtil::RepresentsSceneGraphComponent(*CoreProvider, *TedsRowAdapter))
			{
				// Removed component rows: show the standard override "Removed" dot with a restore popup menu
				if (UE::SceneGraphEditorUtil::IsRemovedComponentRow(SubobjectData))
				{
					static const FDetailsItemStatusWidgetStyle RemovedStyle
					{
						.Icon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideRemoved")),
						.HoveredIcon = FAppStyle::GetBrush(TEXT("DetailsView.OverrideRemoved.Hovered")),
						.Tooltip = LOCTEXT("RemovedComponentControlsTooltip", "This component has been removed from this prefab instance. Click to restore it"),
					};

					TWeakPtr<SSubobjectEditor> SubobjectEditorWeak = SubobjectEditor;
					UE::Editor::DataStorage::RowHandle DeletedComponentRow = TedsRowAdapter->GetRow();

					FOnGetContent RestoreMenuContent = FOnGetContent::CreateLambda([SubobjectEditorWeak, DeletedComponentRow]()
						{
							static const IConsoleVariable* RemovedItemRestoreCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("Entity.EnableRemovedItemRestore"));
							const bool bRestoreEnabled = RemovedItemRestoreCVar && RemovedItemRestoreCVar->GetBool();

							FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection=*/ true, nullptr);
							MenuBuilder.AddMenuEntry(
								LOCTEXT("RestoreDeletedComponent_Label", "Restore Deleted Component"),
								bRestoreEnabled
									? LOCTEXT("RestoreDeletedComponent_Tooltip", "Re-add this component to the prefab instance, restoring it from the prefab class.")
									: LOCTEXT("RestoreDeletedComponent_NotSupportedTooltip", "Restore (clearing the remove override) is not yet supported. The component can be manually re-added."),
								FSlateIcon(),
								FUIAction(
									FExecuteAction::CreateStatic(&RestoreRemovedPrefabComponent, SubobjectEditorWeak, DeletedComponentRow),
									FCanExecuteAction::CreateLambda([bRestoreEnabled]() { return bRestoreEnabled; }))
							);
							return MenuBuilder.MakeWidget();
						});

					TSharedPtr<SDetailsItemStatusWidget> RemovedComponentButton;
					SAssignNew(RemovedComponentButton,
						SDetailsItemStatusWidget,
						RemovedStyle,
						FPropertyStateChangeMonitor::FWatchToken(),
						RestoreMenuContent)
					.LookupStyle_Lambda([](const FPropertyStateChangeMonitor::FWatchToken&) -> const FDetailsItemStatusWidgetStyle*
					{
						return &RemovedStyle;
					});
					
					return RemovedComponentButton;
				}

				TArray<UObject*> Objects;
				RowHandle ComponentRowHandle = TedsRowAdapter->GetRow();

				if (const FSubobjectDataSubsystemRowReferenceCollection* Collection = CoreProvider->GetColumn<FSubobjectDataSubsystemRowReferenceCollection>(ComponentRowHandle))
				{
					for (UE::Editor::DataStorage::RowHandle Row : Collection->Rows)
					{
						if (const FTypedElementUObjectColumn* UObjectColumn = CoreProvider->GetColumn<FTypedElementUObjectColumn>(Row))
						{
							Objects.Add(UObjectColumn->Object.Get());
						}
					}
				}
				
				TSharedRef<SWidget> DetailsItemStatusWidget = SNullWidget::NullWidget;
				if (Objects.Num() == 1)
				{
					if (UObject* Component = Objects[0])
					{
						FPropertyStateChangeMonitor& Watcher = FModuleManager::Get().GetModuleChecked<FEntityEditorModule>(TEXT("EntityEditor")).GetPropertyStateChangeWatcher();
						FPropertyStateChangeMonitor::FWatchToken WatchToken = Watcher.RegisterObjectWatch(TNotNull<UObject*>(Component));

						constexpr bool bIsCategoryUpdateWidget = true;
						TSharedPtr<FOverridesMenuBuilder> OverrideContextMenuBuilder =
							MakeShared<FOverridesMenuBuilder>(bIsCategoryUpdateWidget, Component, nullptr).ToSharedPtr();
						TWeakObjectPtr<UObject> ComponentWeak = Component;
						OverrideContextMenuBuilder->Set_ResetToDefault(FExecuteAction::CreateLambda([ComponentWeak]()
						{
							EntityDetailsLocals::ResetObjectPropertiesToDefault(ComponentWeak.Get());

							// TODO: We need to get the associated detail panel to clear its cached state so that it can clear its
							//  "differs from default" (and possibly edit condition) state. However, we don't have a way to identify
							//  our detail panel here in the customization, and until we have a good event to signal, we use this
							//  call on the property editor module, which knows about all details panels.
							FPropertyEditorModule* PropertyEditorModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor");
							if (PropertyEditorModule)
							{
								PropertyEditorModule->RequestRefreshOfAllDetailsPanels();
							}
						}));

						SAssignNew(DetailsItemStatusWidget,
							SDetailsItemStatusWidget,
							*DetailsItemStatusWidget::Private::GetDefaultStyle(),
							MoveTemp(WatchToken),
							FOnGetContent::CreateLambda([OverrideContextMenuBuilder]()
							{
								const TSharedPtr<SWidget> Menu = OverrideContextMenuBuilder->GenerateWidget();
								return Menu.IsValid() ? Menu.ToSharedRef() : SNullWidget::NullWidget;
							}))
							.LookupStyle_Static(&DetailsItemStatusWidget::Private::MatchObjectState);
					}
				}
				
				TSharedRef<SWidget> AssetComponentReplacer = SNullWidget::NullWidget;
				if (!Objects.IsEmpty() && CoreProvider->HasColumns<FSceneGraphSubobjectComponent>(TedsRowAdapter->GetRow()))
				{
					UClass* SubobjectRowRepresentedClass = [&]()->UClass*
						{
							if (FSceneGraphSubobjectRepresentedClass* RepresentedClassColumn = CoreProvider->GetColumn<FSceneGraphSubobjectRepresentedClass>(TedsRowAdapter->GetRow()))
							{
								return RepresentedClassColumn->RepresentedClass.Get();
							}
							else
							{
								return nullptr;
							}
						}();
					UClass* AssetComponentBaseClass = FAssetComponentHelpers::GetAssetComponentBaseClass(SubobjectRowRepresentedClass);
					if (UVerseClass* AssetComponentBaseClassAsVerseClass = Cast<UVerseClass>(AssetComponentBaseClass))
					{
						SAssignNew(AssetComponentReplacer, SVerseAssetComponentComboSimple, AssetComponentBaseClassAsVerseClass)
						.AddMetaData(MakeWidgetScopeMetaData(Scope::GetCurrentScope()))
						.OnNewAssetComponentTypeSelected_Lambda([SubobjectRow_RowHandle = TedsRowAdapter->GetRow(), CoreProvider, WeakSubobjectEditor = SubobjectEditor.ToWeakPtr()](const TSubclassOf<verse::component> ComponentType)
							{
								if (const FSubobjectDataSubsystemRowReferenceCollection* Collection = CoreProvider->GetColumn<FSubobjectDataSubsystemRowReferenceCollection>(SubobjectRow_RowHandle))
								{
									// Cache the components locally since replacing components may cause TEDS table modifications
									TArray<TWeakObjectPtr<verse::component>> Components;
									for (UE::Editor::DataStorage::RowHandle ComponentRowHandle : Collection->Rows)
									{
										if (const FTypedElementUObjectColumn* UObjectColumn = CoreProvider->GetColumn<FTypedElementUObjectColumn>(ComponentRowHandle))
										{
											verse::component* Component = Cast<verse::component>(UObjectColumn->Object.Get());
											if (Component)
											{
												Components.Add(Component);
											}
										}
									}
									
									const FScopedTransaction Transaction(LOCTEXT("ReplaceComponent", "Replace component"));

									bool bStoredUndo = false;
									for (TWeakObjectPtr<verse::component>& ComponentWeak : Components)
									{
										verse::component* Component = ComponentWeak.Get();
										if (Component)
										{
											if (!bStoredUndo)
											{
												// Note: Need an object to store along with the RefreshOnUndo command
												// but we don't need all of them. Store an undo just for the first valid component so the 
												// subobject editor is refreshed
												bStoredUndo = true;
												UObject* Temp = NewObject<UEntityDetailsSubobjectEditorRefreshCommand>();
												GUndo->StoreUndo(Temp, MakeUnique<FRefreshSubobjectEditorOnUndoRedo>(WeakSubobjectEditor));
											}
											TNotNull<verse::entity*> Entity = Component->GetEntityChecked();
											UE::SceneGraphAPI::DestroyComponent(Entity, Component);
											UE::SceneGraphAPI::CreateComponent(Entity, ComponentType);
										}
									}
									
									if (TSharedPtr<SSubobjectEditor> SubobjectEditorPinned = WeakSubobjectEditor.Pin())
									{
										// The component list has changed, queue up a refresh of the subobject editor
										FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakSubobjectEditor](float)->bool
											{
												if (TSharedPtr<SSubobjectEditor> SubobjectEditorPinned_ = WeakSubobjectEditor.Pin())
												{
													SubobjectEditorPinned_->UpdateTree();
												}
												return false;
											}));
										
									}
								}
							});
					}
				}

				TSharedRef<SScrollBox> ScrollBox = SNew(SScrollBox)
				.Orientation(Orient_Horizontal)
				.ScrollBarVisibility(EVisibility::Visible)
				.Style(FAppStyle::Get(), "ScrollBox")
					+ SScrollBox::Slot()
					[
						SNew(SBox)
					.WidthOverride(16.0)
					.HeightOverride(16.0)
						[
							AssetComponentReplacer
						]
					]
					+ SScrollBox::Slot()
					[
						SNew(SBox)
					.WidthOverride(16.0)
					.HeightOverride(16.0)
						[
							DetailsItemStatusWidget
						]
					];
				return ScrollBox.ToSharedPtr();
			}
		}
		return {};
	}

	bool FEntityDetailsSCSEditorUICustomization::OverrideDesiredVisibility(const UE::Editor::FSubobjectEditorContext& Context, EVisibility& VisibilityOut) const
	{
		if (UE::Editor::DataStorage::AreEditorDataStorageFeaturesEnabled())
		{
			UTypedElementSelectionSet* SelectionSet = Context.SelectionSet.Get();
			if (SelectionSet == nullptr)
			{
				return false;
			}
			int32 SelectedEntitiesAndComponentsCount = 0;
			int32 SelectedElementsCount = 0;
			SelectionSet->ForEachSelectedElement<ITypedElementObjectInterface>([&SelectedEntitiesAndComponentsCount, &SelectedElementsCount](const TTypedElement<ITypedElementObjectInterface>& ObjectInterface)
				{
					++SelectedElementsCount;
					if (const verse::entity* const Entity = ObjectInterface.GetObjectAs<verse::entity>())
					{
						SelectedEntitiesAndComponentsCount++;
					}
					else if (const AEntityProxyActor* const ProxyActor = ObjectInterface.GetObjectAs<AEntityProxyActor>())
					{
						SelectedEntitiesAndComponentsCount++;
					}
					else if (const verse::component* const Component = ObjectInterface.GetObjectAs<verse::component>())
					{
						SelectedEntitiesAndComponentsCount++;
					}
					else if (const UEntityProxyActorComponent* const ProxyActorComponent = ObjectInterface.GetObjectAs<UEntityProxyActorComponent>())
					{
						SelectedEntitiesAndComponentsCount++;
					}

					return true;
				});
			

			// Normally, the subobject editor does not show up if you have more than one item selected, but
			//  we want to continue showing it if the selected items are all entities or components and we 
			//  have bulk edit enabled.
			if (UE::Editor::SceneGraph::IsBulkEditWorkflowEnabled())
			{
				// We only have entities in the selection if there are any selected entities and no selected non entities
				if (SelectedEntitiesAndComponentsCount > 0 && SelectedEntitiesAndComponentsCount == SelectedElementsCount)
				{
					VisibilityOut = EVisibility::Visible;
					return true;
				}
			}
			else
			{
				// We only have entities in the selection if there are any selected entities and no selected non entities
				if (SelectedEntitiesAndComponentsCount > 1 && SelectedEntitiesAndComponentsCount == SelectedElementsCount)
				{
					VisibilityOut = EVisibility::Visible;
					return true;
				}
			}
			
		}
		// Otherwise, don't override visibility
		return false;
	}

	bool FEntityDetailsSCSEditorUICustomization::SupportsTreeViewOverlay(const SSubobjectEditor& SubobjectEditor) const
	{
		using namespace UE::Editor::DataStorage;
		const ICoreProvider* CoreProvider = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
		
		FSubobjectData* SubobjectData = SubobjectEditor.GetDataContextHandle();
		if (!SubobjectData || !ensure(CoreProvider))
		{
			return false;
		}

		const FSubobjectDataSubsystemContextData_TedsRow* TedsContextData = SubobjectData->GetContextData().GetPtr<FSubobjectDataSubsystemContextData_TedsRow>();
		return TedsContextData && UE::SceneGraphEditorUtil::RepresentsSceneGraphEntity(*CoreProvider, *TedsContextData);
	}

	// Adds the asset component class to every entity that allows it, replacing an existing component of the same base class. Returns true if any entity changed.
	static bool AddOrReplaceAssetComponent(TConstArrayView<verse::entity*> InEntities, const TSubclassOf<verse::component> InAssetComponentBaseClass, const TSubclassOf<verse::component> InAssetComponentClass, const TWeakPtr<SSubobjectEditor>& InEditor)
	{
		FScopedTransaction Transaction(LOCTEXT("AddOrReplaceComponentTransaction", "Add component"));

		bool bHandled = false;
		for (verse::entity* Entity : InEntities)
		{
			verse::component* TargetComponent = Entity->GetComponentByType(InAssetComponentBaseClass);

			FEntityOwnedComponentClassFilter ClassFilter = TargetComponent != nullptr ? FEntityOwnedComponentClassFilter(TargetComponent) : FEntityOwnedComponentClassFilter(Entity);

			if (!ClassFilter.IsClassAllowed(InAssetComponentClass))
			{
				continue;
			}

			const bool bIsReplacement = TargetComponent != nullptr;
			if (bIsReplacement)
			{
				// The component's typed element only dies at GC, and the Prefab Editor viewport dereferences selected components on
				// its next draw, so the element is removed from every selection set before the component is destroyed.
				if (const FTypedElementHandle ComponentHandle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(TargetComponent, /*bAllowCreate*/false))
				{
					const FTypedElementSelectionOptions SelectionOptions = FTypedElementSelectionOptions().SetAllowHidden(true).SetWarnIfLocked(false);

					for (TObjectIterator<UTypedElementSelectionSet> SelectionSetIt; SelectionSetIt; ++SelectionSetIt)
					{
						SelectionSetIt->DeselectElement(ComponentHandle, SelectionOptions);
					}
				}

				UE::SceneGraphAPI::DestroyComponent(Entity, TargetComponent);
			}

			UE::SceneGraphAPI::CreateComponent(Entity, InAssetComponentClass);

			bHandled = true;
		}

		if (bHandled)
		{
			if (const TSharedPtr<SSubobjectEditor> PinnedEditor = InEditor.Pin())
			{
				PinnedEditor->UpdateTree();
			}

			FLevelEditorModule& LevelEditor = FModuleManager::LoadModuleChecked<FLevelEditorModule>(TEXT("LevelEditor"));

			LevelEditor.BroadcastComponentsEdited();
			LevelEditor.BroadcastRedrawViewports(false);
		}
		else
		{
			Transaction.Cancel();
		}

		return bHandled;
	}

	// Returns false if the asset is an illegal reference for any of the entities, reporting the filter's reason through OutOptionalFailureReason.
	static bool PassesAssetReferenceFilter(TConstArrayView<verse::entity*> InEntities, const FAssetData& InAssetData, FText* OutOptionalFailureReason = nullptr)
	{
		for (verse::entity* Entity : InEntities)
		{
			const TSharedPtr<IAssetReferenceFilter> AssetReferenceFilter = UE::SceneGraphEditorUtil::MakeEntityAssetReferenceFilter(TNotNull<const verse::entity*>(Entity));

			if (AssetReferenceFilter.IsValid() && !AssetReferenceFilter->PassesFilter(InAssetData, OutOptionalFailureReason))
			{
				return false;
			}
		}

		return true;
	}

	// Returns false if the editing scope of any of the entities can't construct the class, reporting why through OutOptionalFailureReason.
	static bool CanConstructClassInEntityScopes(TConstArrayView<verse::entity*> InEntities, const UE::Editor::DataStorage::RowHandle InEditingScopeRow, const UClass* InClass, FText* OutOptionalFailureReason = nullptr)
	{
		using namespace UE::Editor::DataStorage;

		ICoreProvider* const Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (Storage == nullptr)
		{
			return true;
		}

		for (verse::entity* Entity : InEntities)
		{
			const RowHandle EntityRow = Storage->LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain, FMapKey(Entity));
			const RowHandle ScopeVerseRow = UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*Storage, InEditingScopeRow, EntityRow);

			if (!UE::SceneGraphEditorUtil::CanConstructClassFromScope(*Storage, ScopeVerseRow, InClass, EAccessResult::Full))
			{
				if (OutOptionalFailureReason != nullptr)
				{
					const FString ScopeVersePath = UE::SceneGraphEditorUtil::ResolveEditingScopeVersePath(*Storage, InEditingScopeRow, EntityRow);
					*OutOptionalFailureReason = FText::Format(LOCTEXT("ConvertedClassNoConstructAccess", "{0} can't be constructed within the current Verse access path '{1}'."),
						UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(InClass), FText::FromString(ScopeVersePath));
				}

				return false;
			}
		}

		return true;
	}

	// Returns the folder of the asset being edited: the entity's map, or the prefab when the entity lives in the prefab editor's transient preview world.
	// Returns an empty string when that asset has no content folder yet (unsaved map, transient entity).
	static FString GetEditedAssetFolder(TNotNull<const verse::entity*> InEntity)
	{
		// Level entities can be saved in external actor packages, so the level's package is used to name the map.
		const ULevel* const Level = InEntity->GetLevel();
		const UPackage* const LevelPackage = Level != nullptr ? Level->GetPackage() : nullptr;
		const UPackage* const EditedPackage = (LevelPackage != nullptr && LevelPackage != GetTransientPackage()) ? LevelPackage : InEntity->GetPackage();
		if (EditedPackage == GetTransientPackage() || FPackageName::IsTempPackage(EditedPackage->GetName()))
		{
			return FString();
		}

		return FPackageName::GetLongPackagePath(EditedPackage->GetName());
	}

	// Adds the converted asset's generated component class to the entities, or notifies that the asset was created but could not be added.
	static void AddConvertedAssetComponentOrNotify(TConstArrayView<verse::entity*> InEntities, const UE::Editor::DataStorage::RowHandle InEditingScopeRow, const TSubclassOf<verse::component> InAssetComponentBaseClass, const FAssetData& InConvertedAsset, const TSubclassOf<verse::component> InAssetComponentClass, const TWeakPtr<SSubobjectEditor>& InEditor)
	{
		const FText ComponentName = UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(InAssetComponentBaseClass);

		// The generated class only exists once the conversion has finished, so its construct access can't be checked any earlier.
		FText ConstructFailureReason;
		if (!InEntities.IsEmpty() && !CanConstructClassInEntityScopes(InEntities, InEditingScopeRow, InAssetComponentClass.Get(), &ConstructFailureReason))
		{
			UE::SceneGraphEditorUIUtil::ShowFailureNotification(FText::Format(LOCTEXT("ConvertedAssetComponentNoConstructAccess", "'{0}' was created but could not be added as a {1}: {2}"), FText::FromName(InConvertedAsset.AssetName), ComponentName, ConstructFailureReason));

			return;
		}

		// The reference filter runs on the converted asset, since that is the asset the new component ends up referencing.
		if (InEntities.IsEmpty() || !PassesAssetReferenceFilter(InEntities, InConvertedAsset) || !AddOrReplaceAssetComponent(InEntities, InAssetComponentBaseClass, InAssetComponentClass, InEditor))
		{
			UE::SceneGraphEditorUIUtil::ShowFailureNotification(FText::Format(LOCTEXT("ConvertedAssetComponentNotAdded", "'{0}' was created but could not be added as a {1} to the selected entities."), FText::FromName(InConvertedAsset.AssetName), ComponentName));
		}
	}

	// Opens a modal picker for assets the base class's editor utilities can convert (see IAssetComponentEditorUtilities::GetConvertibleAssetClasses).
	static TArray<FAssetData> PickConvertibleAssets(const TSubclassOf<verse::component> InAssetComponentBaseClass)
	{
		TArray<FTopLevelAssetPath> ConvertibleClassPaths;
		Algo::Transform(FAssetComponentHelpers::GetConvertibleAssetClassesForAssetComponentBaseClass(InAssetComponentBaseClass), ConvertibleClassPaths, [](const UClass* InConvertibleAssetClass) { return InConvertibleAssetClass->GetClassPathName(); });

		if (ConvertibleClassPaths.IsEmpty())
		{
			return {};
		}

		FOpenAssetDialogConfig PickerConfig;
		PickerConfig.DialogTitleOverride = FText::Format(LOCTEXT("PickConvertibleAssetsTitleFormat", "Pick assets to create a {0} from"), UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(InAssetComponentBaseClass));
		PickerConfig.AssetClassNames = MoveTemp(ConvertibleClassPaths);
		PickerConfig.bAllowMultipleSelection = true;

		return FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get().CreateModalOpenAssetDialog(PickerConfig);
	}

	TSharedRef<SWidget> FEntityDetailsSCSEditorUICustomization::ConstructTreeViewOverlay(TWeakPtr<SSubobjectEditor> Editor) const
	{
		// Track this editor so TEDS observer changes can refresh it
		TrackedEditors.AddUnique(Editor);

		// The current scope is only set while widgets are built, so the drop handler captures the one this overlay was built in.
		const UE::Editor::DataStorage::RowHandle EditingScopeRow = UE::Editor::DataStorage::Scope::GetCurrentScope();

		// Helper that returns true if the Editor is showing an entity/entities. Optionally outputs the targeted entities.
		auto RepresentsEntity = [Editor](TArray<verse::entity*, TInlineAllocator<1>>* EntitiesOut = nullptr) -> bool
		{
			using namespace UE::Editor::DataStorage;
			const ICoreProvider* CoreProvider = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
			const TSharedPtr<const SSubobjectEditor> PinnedEditor = Editor.Pin();
			if (!PinnedEditor || !ensure(CoreProvider))
			{
				return false;
			}
			FSubobjectData* SubobjectData = PinnedEditor->GetDataContextHandle();
			if (!SubobjectData)
			{
				return false;
			}
			const FSubobjectDataSubsystemContextData_TedsRow* TedsContextData = SubobjectData->GetContextData().GetPtr<FSubobjectDataSubsystemContextData_TedsRow>();
			if (!TedsContextData || !UE::SceneGraphEditorUtil::RepresentsSceneGraphEntity(*CoreProvider, *TedsContextData))
			{
				return false;
			}
			if (EntitiesOut)
			{
				EntitiesOut->Reset();
				for (RowHandle Row : UE::SceneGraphEditorUtil::GetRepresentedItems(*CoreProvider, *TedsContextData))
				{
					verse::entity* Entity = UE::SceneGraphEditorUtil::GetEntityFromTEDSRowHandle(CoreProvider, Row);
					if (ensure(Entity))
					{
						EntitiesOut->Add(Entity);
					}
				}
			}
			return true;
		};

		return SNew(SDropTarget)
			.bOnlyRecognizeOnDragEnter(true)
			.bUseAllowDropCache(true)
			.Visibility_Lambda([RepresentsEntity]()
			{
				if (FSlateApplication::Get().IsDragDropping() && RepresentsEntity())
				{ 
					return EVisibility::Visible;  
				} 
				return EVisibility::Hidden;
			})
			.OnAllowDrop_Lambda([RepresentsEntity](TSharedPtr<FDragDropOperation> InDragOperation) -> bool
			{
				if (InDragOperation.IsValid() && RepresentsEntity())
				{
					if (InDragOperation->IsOfType<FAssetDragDropOp>() == false)
					{
						return false;
					}

					TSharedPtr<FAssetDragDropOp> AssetDragOperation = StaticCastSharedPtr<FAssetDragDropOp>(InDragOperation);
					const TArray<FAssetData>& Assets = AssetDragOperation->GetAssets();
					if (Assets.Num() == 1 && FAssetComponentHelpers::IsAssetComponentAssetClassPath(Assets[0].AssetClassPath))
					{
						return true;
					}

					return FAssetComponentHelpers::FindAssetComponentBaseClassForConvertibleAssets(Assets) != nullptr;
				}
				return false;
			})
			.OnDragEnter_Lambda([RepresentsEntity](const FDragDropEvent& InDragEvent)
			{
				TArray<verse::entity*, TInlineAllocator<1>> Entities;
				if (RepresentsEntity(&Entities) && ensure(!Entities.IsEmpty()))
				{
					TSharedPtr<FAssetDragDropOp> AssetDragOperation = InDragEvent.GetOperationAs<FAssetDragDropOp>();
					if (AssetDragOperation.IsValid() == false)
					{
						return;
					}

					const TArray<FAssetData>& Assets = AssetDragOperation->GetAssets();
					if (const TSubclassOf<verse::component> ConvertibleBaseClass = FAssetComponentHelpers::FindAssetComponentBaseClassForConvertibleAssets(Assets))
					{
						AssetDragOperation->SetToolTip(FText::Format(LOCTEXT("DragConvertToolTipFormat", "Create a {0} from {1} {1}|plural(one=asset,other=assets) and add it to the selected {2}|plural(one=entity,other=entities)."),
							UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(ConvertibleBaseClass), Assets.Num(), Entities.Num()),
						FAppStyle::Get().GetBrush("Icons.Plus"));
						return;
					}

					if (Assets.Num() != 1)
					{
						return;
					}

					const FAssetData& AssetData = Assets[0];
					if (FAssetComponentHelpers::IsAssetComponentAssetClassPath(AssetData.AssetClassPath) == false)
					{
						return;
					}

					FText ReferenceFilterFailureReason;
					if (!PassesAssetReferenceFilter(Entities, AssetData, &ReferenceFilterFailureReason))
					{
						AssetDragOperation->SetToolTip(ReferenceFilterFailureReason, FAppStyle::Get().GetBrush("Icons.ErrorWithColor"));
						return;
					}

					TSubclassOf<verse::component> AssetComponentBaseClass = FAssetComponentHelpers::GetAssetComponentBaseClassForAssetClassPath(AssetData.AssetClassPath);
					if (AssetComponentBaseClass == nullptr)
					{
						return;
					}

					TSubclassOf<verse::component> AssetComponentClass = FAssetComponentHelpers::FindAssetComponentChildClassForAssetData(AssetData);
					if (AssetComponentClass.Get() == nullptr)
					{
						AssetDragOperation->SetToolTip(FText::Format(LOCTEXT("DragNotFoundToolTipFormat", "A component of type {0} for asset {1} could not be found. \nConsider Building Verse and attempting the operation again."),
							UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(AssetComponentBaseClass), FText::FromName(AssetData.AssetName)), FAppStyle::Get().GetBrush("Icons.ErrorWithColor"));
						return;
					}

					bool bClassIsAllowedOnSomeEntity = false;
					bool bComponentExistsOnSomeAllowedEntity = false;
					FText FailureReasonToUse;
					for (verse::entity* Entity : Entities)
					{
						verse::component* TargetComponent = Entity->GetComponentByType(AssetComponentBaseClass);

						FEntityOwnedComponentClassFilter ClassFilter = TargetComponent != nullptr ? FEntityOwnedComponentClassFilter(TargetComponent) : FEntityOwnedComponentClassFilter(Entity);
						FText FailureReason;
						if (ClassFilter.IsClassAllowed(AssetComponentClass, &FailureReason))
						{
							bClassIsAllowedOnSomeEntity = true;
							bComponentExistsOnSomeAllowedEntity = bComponentExistsOnSomeAllowedEntity || TargetComponent != nullptr;
						}
						else if (FailureReasonToUse.IsEmpty())
						{
							FailureReasonToUse = FailureReason;
						}
					}

					if (!bClassIsAllowedOnSomeEntity)
					{
						AssetDragOperation->SetToolTip(FailureReasonToUse, FAppStyle::Get().GetBrush("Icons.ErrorWithColor"));
						return;
					}

					if (Entities.Num() > 1)
					{
						if (bComponentExistsOnSomeAllowedEntity)
						{
							AssetDragOperation->SetToolTip(FText::Format(LOCTEXT("DragReplaceToolTipFormat_Multiple", "Add/replace the {0} on selected entities."),
								UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(AssetComponentBaseClass)),
							FAppStyle::Get().GetBrush("Icons.Convert"));
						}
						else
						{
							AssetDragOperation->SetToolTip(FText::Format(LOCTEXT("DragAddToolTipFormat_Multiple", "Add a {0} to selected entities."),
								UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(AssetComponentBaseClass)),
							FAppStyle::Get().GetBrush("Icons.Plus"));
						}
					}
					else
					{
						if (bComponentExistsOnSomeAllowedEntity)
						{
							AssetDragOperation->SetToolTip(FText::Format(LOCTEXT("DragReplaceToolTipFormat", "Replace the {0} on selected entity."),
								UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(AssetComponentBaseClass)),
							FAppStyle::Get().GetBrush("Icons.Convert"));
						}
						else
						{
							AssetDragOperation->SetToolTip(FText::Format(LOCTEXT("DragAddToolTipFormat", "Add a {0} to selected entity."),
								UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(AssetComponentBaseClass)),
							FAppStyle::Get().GetBrush("Icons.Plus"));
						}
					}
				}
			})
			.OnDropped_Lambda([RepresentsEntity, Editor, EditingScopeRow](const FGeometry& Geometry, const FDragDropEvent& InDropEvent)->FReply
			{
				TArray<verse::entity*, TInlineAllocator<1>> Entities;
				if (RepresentsEntity(&Entities) && ensure(!Entities.IsEmpty()))
				{
					TSharedPtr<FAssetDragDropOp> AssetDragOperation = InDropEvent.GetOperationAs<FAssetDragDropOp>();
					if (AssetDragOperation.IsValid() == false)
					{
						return FReply::Unhandled();
					}

					const TArray<FAssetData>& Assets = AssetDragOperation->GetAssets();
					if (const TSubclassOf<verse::component> ConvertibleBaseClass = FAssetComponentHelpers::FindAssetComponentBaseClassForConvertibleAssets(Assets))
					{
						FAssetComponentHelpers::ConvertDroppedAssets(ConvertibleBaseClass, Assets, GetEditedAssetFolder(TNotNull<const verse::entity*>(Entities[0])), [RepresentsEntity, ConvertibleBaseClass, Editor, EditingScopeRow](const FAssetData& InConvertedAsset, const TSubclassOf<verse::component> InAssetComponentClass)
						{
							// The conversion may have reinstanced the entities, so they are resolved from the panel again rather than captured at drop time.
							TArray<verse::entity*, TInlineAllocator<1>> LiveEntities;
							RepresentsEntity(&LiveEntities);

							AddConvertedAssetComponentOrNotify(LiveEntities, EditingScopeRow, ConvertibleBaseClass, InConvertedAsset, InAssetComponentClass, Editor);
						});

						return FReply::Handled();
					}

					if (Assets.Num() != 1)
					{
						return FReply::Unhandled();
					}

					const FAssetData& AssetData = Assets[0];
					if (FAssetComponentHelpers::IsAssetComponentAssetClassPath(AssetData.AssetClassPath) == false)
					{
						return FReply::Unhandled();
					}

					FText ReferenceFilterFailureReason;
					if (!PassesAssetReferenceFilter(Entities, AssetData, &ReferenceFilterFailureReason))
					{
						return FReply::Unhandled();
					}

					TSubclassOf<verse::component> AssetComponentBaseClass = FAssetComponentHelpers::GetAssetComponentBaseClassForAssetClassPath(AssetData.AssetClassPath);
					if (AssetComponentBaseClass == nullptr)
					{
						return FReply::Unhandled();
					}

					TSubclassOf<verse::component> AssetComponentClass = FAssetComponentHelpers::FindAssetComponentChildClassForAssetData(AssetData);
					if (!AssetComponentClass.Get())
					{
						return FReply::Unhandled();
					}

					return AddOrReplaceAssetComponent(Entities, AssetComponentBaseClass, AssetComponentClass, Editor) ? FReply::Handled() : FReply::Unhandled();
				}
				return FReply::Unhandled();
			});
	}

	void FEntityDetailsSCSEditorUICustomization::RegisterTedsObservers()
	{
		using namespace UE::Editor::DataStorage;
		using namespace UE::Editor::DataStorage::Queries;

		ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (!DataStorage || GhostRowAddedQuery != InvalidQueryHandle)
		{
			return;
		}

		// Removed-component ghost rows update data in PushCommands after the SubobjectEditor updates 
		// Refresh the SubobjectEditor tree on FPrefabRemovedComponentColumn updates once data is up-to-date
		GhostRowAddedQuery = DataStorage->RegisterQuery(
			Select(
				TEXT("Refresh entity subobject editor when a removed-component ghost row is added"),
				FObserver::OnAdd<FPrefabRemovedComponentColumn>().SetExecutionMode(EExecutionMode::GameThread),
				[this](IQueryContext&, RowHandle)
					{
						RequestSubobjectEditorRefresh();
					})
			.Where()
				.None<FSceneGraphSubobjectComponent>() // Excludes the subobjecteditor's own display rows 
			.Compile());

		GhostRowRemovedQuery = DataStorage->RegisterQuery(
			Select(
				TEXT("Refresh entity subobject editor when a removed-component ghost row is removed"),
				FObserver::OnRemove<FPrefabRemovedComponentColumn>().SetExecutionMode(EExecutionMode::GameThread),
				[this](IQueryContext&, RowHandle)
					{
						RequestSubobjectEditorRefresh();
					})
			.Where()
				.None<FSceneGraphSubobjectComponent>() // Excludes the subobjecteditor's own display rows 
			.Compile());
	}

	void FEntityDetailsSCSEditorUICustomization::UnregisterTedsObservers()
	{
		using namespace UE::Editor::DataStorage;

		// Cancel any queued refresh before anything can early-return; the one-shot ticker captures raw 'this'.
		if (GhostRowRefreshTickerHandle.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(GhostRowRefreshTickerHandle);
			GhostRowRefreshTickerHandle.Reset();
		}

		ICoreProvider* DataStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
		if (!DataStorage)
		{
			return;
		}

		if (GhostRowAddedQuery != InvalidQueryHandle)
		{
			DataStorage->UnregisterQuery(GhostRowAddedQuery);
			GhostRowAddedQuery = InvalidQueryHandle;
		}
		if (GhostRowRemovedQuery != InvalidQueryHandle)
		{
			DataStorage->UnregisterQuery(GhostRowRemovedQuery);
			GhostRowRemovedQuery = InvalidQueryHandle;
		}
	}

	void FEntityDetailsSCSEditorUICustomization::RequestSubobjectEditorRefresh() const
	{
		if (GhostRowRefreshTickerHandle.IsValid())
		{
			return;
		}

		// Defer to next tick since some observers still need to finalize column data before the panel re-gathers components
		GhostRowRefreshTickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float) -> bool
			{
				GhostRowRefreshTickerHandle.Reset();
				TrackedEditors.RemoveAll([](const TWeakPtr<SSubobjectEditor>& WeakEditor) { return !WeakEditor.IsValid(); });
				for (const TWeakPtr<SSubobjectEditor>& WeakEditor : TrackedEditors)
				{
					if (TSharedPtr<SSubobjectEditor> PinnedEditor = WeakEditor.Pin())
					{
						PinnedEditor->UpdateTree();
					}
				}
				return false;
			}));
	}

	TSharedPtr<FEntityDetailsSCSEditorUICustomization> FEntityDetailsSCSEditorUICustomization::Instance;

	void OnEntityComponentListChanged(UWorld* World)
	{
		if (World && (World->WorldType == EWorldType::Editor || World->WorldType == EWorldType::PIE || World->WorldType == EWorldType::EditorPreview))
		{
			FLevelEditorModule& LevelEditor = FModuleManager::LoadModuleChecked<FLevelEditorModule>(TEXT("LevelEditor"));
			LevelEditor.BroadcastComponentsEdited();
			LevelEditor.BroadcastRedrawViewports(false);
		}
	}

	TSubclassOf<verse::component> CreateNewVerseEntityComponent(FString& OutNewFilePath, FString DestinationFolder)
	{
		ISolarisEditorModule& SolarisEditorModule = ISolarisEditorModule::Get();
		TConstArrayView<uLang::CUTF8String> ContentDirs = SolarisEditorModule.GetProjectContentDirs();

		// Normalize paths to account for trailing slashes, separators, case or relative vs absolute paths
		FPaths::NormalizeDirectoryName(DestinationFolder);
		const bool bIsKnownContentDir = !DestinationFolder.IsEmpty() && ContentDirs.ContainsByPredicate([&DestinationFolder](const uLang::CUTF8String& ContentDir) -> bool
		{
			FString NormalizedContentDir = FULangConversionUtils::ULangStrToFString(ContentDir);
			FPaths::NormalizeDirectoryName(NormalizedContentDir);
			return FPaths::IsSamePath(NormalizedContentDir, DestinationFolder);
		});
		
		if (!bIsKnownContentDir)
		{
			// fallback to current projects content directory if none provided
			DestinationFolder = !ContentDirs.IsEmpty() ? FULangConversionUtils::ULangStrToFString(ContentDirs[0]) : FString();
		}

		if (DestinationFolder.IsEmpty())
		{
			const FText DialogTitle = LOCTEXT("CreateNewEntityComponentFailed_MissingContentDirHeader", "Unable to create new Verse component");
			const FText ContentText = LOCTEXT("CreateNewEntityComponentFailed_MissingContentDir", "The Verse content path is not set.\nPlease ensure a Verse-enabled target plugin registers its Content folder using the SolarisEditor module.");
			FMessageDialog::Open(EAppMsgType::Ok, ContentText, DialogTitle);
			return nullptr;
		}

		// Prompt the user on what template and class name they would like for the new component
		FVerseTemplateDialogOutput Output;
		FVerseTemplateDialogOptions Options;
		Options.bComponentsOnly = true; // component templates only
		Options.bAllowCreateEmpty = false;
		if (!SVerseTemplateDialog::Show(LOCTEXT("CreateVerseComponent", "Create Verse Component"), Options, Output))
		{
			return nullptr;
		}

		// @note Assuming the name of the class is the same as the suggested verse filename.
		const FString ComponentClassName = MoveTemp(Output.BaseFilename);
		if (!ensure(!ComponentClassName.IsEmpty()))
		{
			return nullptr;
		}

		TSubclassOf<verse::component> NewComponentClass;

		// Create the new verse file on disk
		FString OutFilePathCreated;
		if (FSolarisEditorUtils::SaveVerseFileToDisk(*DestinationFolder, *ComponentClassName, *Output.FileContent, OutFilePathCreated))
		{
			OutNewFilePath = OutFilePathCreated;

			IAssetRegistry& AssetRegistry = IAssetRegistry::GetChecked();

			// Invalidate the package cache and compile Verse
			ISolarisModule::Get().InvalidateCachedAllVersePackages();
			ISolarisEditorModule::Get().BuildScripts();

			// Construct the Class Path out of the new Verse component and grab its UClass
			FString VerseFilePackagePath;
			if (FPackageName::TryConvertFilenameToLongPackageName(OutFilePathCreated, VerseFilePackagePath))
			{
				FString MountPointName = FString(FPathViews::GetMountPointNameFromPath(VerseFilePackagePath));
				TStringBuilder<::Verse::Names::DefaultNameLength> VerseClassPath = ::Verse::Names::GetUPackagePathForContent<TCHAR>(*MountPointName);
				VerseClassPath << TEXT(".") << ComponentClassName;

				NewComponentClass = Cast<UClass>(FindObject<UVerseClass>(nullptr, *VerseClassPath));
			}
		}

		if (!NewComponentClass)
		{
			FNotificationInfo Notif(FText::Format(LOCTEXT("CreateNewVerseComponentFailed", "Failed to create Verse component named {0}"), FText::FromString(ComponentClassName)));
			Notif.ExpireDuration = 8.0f;
			FSlateNotificationManager::Get().AddNotification(Notif)->SetCompletionState(SNotificationItem::CS_Fail);
		}

		return NewComponentClass;
	}

	TSharedRef<SWidget> CreateSCSEditorExtensionWidget(FWeakObjectPtr ExtensionContext)
	{
		auto ForSelectedEntities = [ExtensionContext](TFunctionRef<bool(TNotNull<verse::entity*>)> Predicate) -> void
		{
			if (const USubobjectEditorExtensionContext* SCSEditorExtensionContext = Cast<USubobjectEditorExtensionContext>(ExtensionContext.Get()))
			{
				const TSharedPtr<SSubobjectEditor> SubobjectEditor = SCSEditorExtensionContext->GetSubobjectEditor().Pin();
				if (SubobjectEditor)
				{
					const auto& RootNodes = SubobjectEditor->GetRootNodes();

					if (RootNodes.IsEmpty())
					{
						return;
					}
					const FSubobjectData* SubobjectData = RootNodes[0]->GetDataSource();
					if (!SubobjectData)
					{
						return;
					}

					if (const auto* TedsRowAdapter = SubobjectData->GetContextData().GetPtr<FSubobjectDataSubsystemContextData_TedsRow>())
					{
						using namespace UE::Editor::DataStorage;
						const ICoreProvider* CoreProvider = GetDataStorageFeature<ICoreProvider>(StorageFeatureName);
						if (!CoreProvider)
						{
							return;
						}

						RowHandle ComponentRowHandle = TedsRowAdapter->GetRow();
						// NOTE: This doesn't yet take into account multi-selected entries in the subobject editor, just returns the first one...

						if (const FSubobjectDataSubsystemRowReferenceCollection* Collection = CoreProvider->GetColumn<FSubobjectDataSubsystemRowReferenceCollection>(ComponentRowHandle))
						{
							for (UE::Editor::DataStorage::RowHandle Row : Collection->Rows)
							{
								if (!CoreProvider->HasColumns<FEntityTag, FTypedElementUObjectColumn>(Row))
								{
									continue;
								}
								
								if (const FTypedElementUObjectColumn* UObjectColumn = CoreProvider->GetColumn<FTypedElementUObjectColumn>(Row))
								{
									UObject* Obj = UObjectColumn->Object.Get();
	
									if (Obj)
									{
										TNotNull<verse::entity*> Entity = static_cast<verse::entity*>(Obj);
										const bool bContinue = Predicate(Entity);
										if (!bContinue)
										{
											break;
										}
									}
								}
							}
						}
					}
					
					else if (const auto* SingleUObjectAdapter = SubobjectData->GetContextData().GetPtr<FSubobjectDataSubsystemContextData_SingleUObjectContextObject>())
					{
						// Handle both cases where the context object is either an Entity or the Proxy
						// This is in flux at the moment, eventually the SubobjectEditor will support multiple
						// objects so this whole block will go away
						if (verse::entity* Entity = Cast<verse::entity>(SingleUObjectAdapter->Object))
						{
							Predicate(TNotNull<verse::entity*>(Entity));
						}
						else if (AEntityProxyActor* EntityProxy = Cast<AEntityProxyActor>(SingleUObjectAdapter->Object))
						{
							Entity = EntityProxy->GetEntity();
							if (Entity)
							{
								Predicate(TNotNull<verse::entity*>(Entity));
							}
						}
					}
					return;
				}
			}
		};

		auto GetSelectedEntity = [ForSelectedEntities]() -> verse::entity*
		{
			verse::entity* ReturnVal = nullptr;
			ForSelectedEntities([&ReturnVal](TNotNull<verse::entity*> Entity) -> bool
				{
					ReturnVal = Entity;
					return false; // No need to walk more
				});
			return ReturnVal;
		};

		auto CountSelectedEntities = [ForSelectedEntities]()->int32
		{
			int32 Count = 0;
			ForSelectedEntities(
				[&Count](TNotNull<verse::entity*>)
				{
					++Count;
					return true;
				});
			return Count;
		};

		// Read-only Subobject Editors (e.g. a cooked prefab opened for viewing) disallow adding new components or
		// deriving new prefabs from the current selection, same as they disallow paste/delete/duplicate/rename.
		auto IsSubobjectEditorEditingAllowed = [ExtensionContext]() -> bool
		{
			if (const USubobjectEditorExtensionContext* SCSEditorExtensionContext = Cast<USubobjectEditorExtensionContext>(ExtensionContext.Get()))
			{
				if (const TSharedPtr<SSubobjectEditor> SubobjectEditor = SCSEditorExtensionContext->GetSubobjectEditor().Pin())
				{
					return SubobjectEditor->IsEditingAllowed();
				}
			}
			return true;
		};

		auto ShouldSelectSubclassesPredicate = [](const UClass* EntityComponentClass)
		{
			return EntityComponentClass != nullptr && FAssetComponentHelpers::IsAssetComponentBaseClass(EntityComponentClass);
		};

		auto GetAdditionalIconForClass = [](UClass& EntityComponentClass) -> TSharedPtr<SWidget>
		{
			UClass* AssetComponentBaseClass;
			bool bIsAssetComponentBaseClass;
			if (FAssetComponentHelpers::IsAssetComponentBaseClass(&EntityComponentClass))
			{
				AssetComponentBaseClass = &EntityComponentClass;
				bIsAssetComponentBaseClass = true;
			}
			else
			{
				AssetComponentBaseClass = FAssetComponentHelpers::GetAssetComponentBaseClass(&EntityComponentClass);
				bIsAssetComponentBaseClass = false;
			}
			if (AssetComponentBaseClass != nullptr)
			{
				const UClass* AssetClass = FAssetComponentHelpers::GetFirstAssetClassForAssetComponentBaseClass(AssetComponentBaseClass);
				if (AssetClass != nullptr)
				{
					return SNew(SImage)
						.Image(FSlateIconFinder::FindIconBrushForClass(AssetClass))
						.ToolTipText(bIsAssetComponentBaseClass
							? LOCTEXT("AssetComponentBaseClassIconToolTip", "Asset component base class")
							: FText::Format(LOCTEXT("AssetComponentSubclassIconToolTipFormat", "Subclass of {0}"), UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(AssetComponentBaseClass)));
				}
			}
			return TSharedPtr<SWidget>();
		};

		auto EntityComponentClassSelectedLambda = [GetSelectedEntity, ForSelectedEntities, ExtensionContext](UClass* EntityComponentClass, EVerseClassCreateAction::Type ComponentCreateAction, UObject* /*AssetOverride*/, const UE::Editor::DataStorage::RowHandle InEditingScopeRow) -> void
		{
			// The conversion flows add the generated component class asynchronously in their callback, so they do not fall through to the synchronous add below.
			if (ComponentCreateAction == EVerseClassCreateAction::ConvertAssets || ComponentCreateAction == EVerseClassCreateAction::ConvertSelectedAssets)
			{
				const TSubclassOf<verse::component> AssetComponentBaseClass(EntityComponentClass);

				// Like the regular add path below, entities outside a level or already owning a component of the base class are skipped.
				const auto GatherReceivingEntities = [ForSelectedEntities, AssetComponentBaseClass]() -> TArray<verse::entity*>
				{
					TArray<verse::entity*> ReceivingEntities;
					ForSelectedEntities([&ReceivingEntities, &AssetComponentBaseClass](TNotNull<verse::entity*> Entity) -> bool
					{
						if (ALevelEntity::GetLevelEntityActor(Entity) != nullptr && Entity->GetComponentByType(AssetComponentBaseClass) == nullptr)
						{
							ReceivingEntities.Add(Entity);
						}

						return true;
					});

					return ReceivingEntities;
				};

				// Nothing is created when no selected entity could receive the component.
				const TArray<verse::entity*> InitialReceivingEntities = GatherReceivingEntities();
				if (InitialReceivingEntities.IsEmpty())
				{
					UE::SceneGraphEditorUIUtil::ShowFailureNotification(FText::Format(LOCTEXT("NoEntityCanReceiveConvertedComponent", "None of the selected entities can receive a {0}."), UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(AssetComponentBaseClass)));

					return;
				}

				const FString DefaultPackagePath = GetEditedAssetFolder(TNotNull<const verse::entity*>(InitialReceivingEntities[0]));

				const auto AddConvertedComponent = [GatherReceivingEntities, ExtensionContext, AssetComponentBaseClass, InEditingScopeRow](const FAssetData& InConvertedAsset, const TSubclassOf<verse::component> InAssetComponentClass)
				{
					TWeakPtr<SSubobjectEditor> Editor;
					if (const USubobjectEditorExtensionContext* SCSEditorExtensionContext = Cast<USubobjectEditorExtensionContext>(ExtensionContext.Get()))
					{
						Editor = SCSEditorExtensionContext->GetSubobjectEditor();
					}

					// The conversion may have reinstanced the entities, so they are resolved from the current selection rather than captured up front.
					AddConvertedAssetComponentOrNotify(GatherReceivingEntities(), InEditingScopeRow, AssetComponentBaseClass, InConvertedAsset, InAssetComponentClass, Editor);
				};

				// The created asset references the source assets, so they are checked against the receiving entities' reference filters before anything is created.
				const auto PassesSourceAssetReferenceFilter = [GatherReceivingEntities](TConstArrayView<FAssetData> InSourceAssets) -> bool
				{
					const TArray<verse::entity*> ReceivingEntities = GatherReceivingEntities();

					for (const FAssetData& SourceAsset : InSourceAssets)
					{
						FText FailureReason;
						if (!PassesAssetReferenceFilter(ReceivingEntities, SourceAsset, &FailureReason))
						{
							UE::SceneGraphEditorUIUtil::ShowFailureNotification(!FailureReason.IsEmpty() ? FailureReason : FText::Format(LOCTEXT("SourceAssetNotReferenceable", "'{0}' can't be referenced by the selected entities."), FText::FromName(SourceAsset.AssetName)));

							return false;
						}
					}

					return true;
				};

				if (ComponentCreateAction == EVerseClassCreateAction::ConvertSelectedAssets)
				{
					// The Content Browser selection can't change while the menu is open, so the entry's assets are re-queried rather than stored in the entry.
					const TArray<FAssetData> SelectedAssets = FAssetComponentHelpers::GetConvertibleAssetsFromContentBrowserSelection(AssetComponentBaseClass);
					if (!SelectedAssets.IsEmpty() && PassesSourceAssetReferenceFilter(SelectedAssets))
					{
						FAssetComponentHelpers::ConvertDroppedAssets(AssetComponentBaseClass, SelectedAssets, DefaultPackagePath, AddConvertedComponent);
					}

					return;
				}

				// The preset base menu opens first at the invoking click; the wave picker dialog runs once a base is chosen. Empty results cancel the flow.
				const auto PickAssets = [AssetComponentBaseClass, PassesSourceAssetReferenceFilter]() -> TArray<FAssetData>
				{
					TArray<FAssetData> PickedAssets = PickConvertibleAssets(AssetComponentBaseClass);
					if (!PickedAssets.IsEmpty() && FAssetComponentHelpers::FindAssetComponentBaseClassForConvertibleAssets(PickedAssets) != AssetComponentBaseClass)
					{
						UE::SceneGraphEditorUIUtil::ShowFailureNotification(FText::Format(LOCTEXT("PickedAssetsNotConvertible", "The selected assets can't be converted into an asset for a {0}."), UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(AssetComponentBaseClass)));
						PickedAssets.Reset();
					}
					else if (!PickedAssets.IsEmpty() && !PassesSourceAssetReferenceFilter(PickedAssets))
					{
						PickedAssets.Reset();
					}

					return PickedAssets;
				};

				FAssetComponentHelpers::ConvertPickedAssets(AssetComponentBaseClass, PickAssets, DefaultPackagePath, AddConvertedComponent);

				return;
			}

			if (ComponentCreateAction == EVerseClassCreateAction::CreateNewVerseClass)
			{
				// Determine which content directory the entity's class belongs to
				FString ContentDir;
				if (verse::entity* Entity = GetSelectedEntity())
				{
					if (UClass* EntityClass = Entity->GetClass())
					{
						if (UPackage* EntityClassPackage = EntityClass->GetPackage())
						{
							FString EntityClassPackageName = EntityClassPackage->GetName();
							FString MountPointName = FString(FPathViews::GetMountPointNameFromPath(EntityClassPackageName));
							if (!MountPointName.IsEmpty())
							{
								FPackageName::TryConvertLongPackageNameToFilename(FString::Printf(TEXT("/%s/"), *MountPointName), ContentDir);
							}
						}
					}
				}

				FString OutNewFilePath;
				EntityComponentClass = CreateNewVerseEntityComponent(OutNewFilePath, FPaths::ConvertRelativePathToFull(ContentDir));
				if (!EntityComponentClass)
				{
					return;
				}

				if (UPackage* ComponentPackage = EntityComponentClass->GetPackage())
				{
					ISolarisEditorModule::Get().EditVerseFile(FPaths::ConvertRelativePathToFull(OutNewFilePath));
				}
			}

			FScopedTransaction AddComponentTransaction(LOCTEXT("AddComponent", "Add Component"));
			TArray<TNotNull<verse::entity*>> Entities;
			TSubclassOf<verse::component> ComponentClass(EntityComponentClass);
			ForSelectedEntities([&Entities, &ComponentClass](TNotNull<verse::entity*> Entity) -> bool
			{
				ALevelEntity* LevelEntity = ALevelEntity::GetLevelEntityActor(Entity);
				if (!LevelEntity)
				{
					return true;
				}

				if (!Entity->HasComponentOfType(ComponentClass))
				{
					Entities.Add(Entity);
				}
				return true;
			});
			
			
			for (TNotNull<verse::entity*> Entity : Entities) //-V1078
			{
				UE::SceneGraphAPI::CreateComponent(Entity, ComponentClass);
			}
				
			FLevelEditorModule& LevelEditor = FModuleManager::LoadModuleChecked<FLevelEditorModule>(TEXT("LevelEditor"));
			LevelEditor.BroadcastComponentsEdited();
			LevelEditor.BroadcastRedrawViewports(false);

			if (UE::SceneGraph::AreEntityProxyActorsEnabled())
			{
				// Fake a selection change by rebuilding it so that comp viz are updated
				if (GEditor)
				{
					if (USelection* Selection = GEditor->GetSelectedActors())
					{
						if (UTypedElementSelectionSet* SelectionSet = Selection->GetElementSelectionSet())
						{
							TArray<FTypedElementHandle> NewEditorSelection;
							SelectionSet->ForEachSelectedObject<AActor>([&NewEditorSelection](AActor* InActor)
							{
								NewEditorSelection.Add(UEngineElementsLibrary::AcquireEditorActorElementHandle(InActor));
								return true;
							});
			
							SelectionSet->ClearSelection(FTypedElementSelectionOptions());
							SelectionSet->SelectElements(NewEditorSelection, FTypedElementSelectionOptions());
							SelectionSet->NotifyPendingChanges();
						}
					}
				}
			}
			else
			{
				if (const USubobjectEditorExtensionContext* SCSEditorExtensionContext = Cast<USubobjectEditorExtensionContext>(ExtensionContext.Get()))
				{
					UTypedElementSelectionSet* SelectionSet = nullptr;
					if (const TSharedPtr<SSubobjectEditor> SubobjectEditor = SCSEditorExtensionContext->GetSubobjectEditor().Pin())
					{
						SelectionSet = SubobjectEditor->GetSelectionSet();
					}
					
					if (SelectionSet)
					{
						TArray<FTypedElementHandle> NewEditorSelection;
						FTypedElementListConstRef ElementListRef = SelectionSet->GetElementList();
						ElementListRef->GetElementHandles(NewEditorSelection);
						
						SelectionSet->ClearSelection(FTypedElementSelectionOptions());
						SelectionSet->SelectElements(NewEditorSelection, FTypedElementSelectionOptions());
						SelectionSet->NotifyPendingChanges();
					}
				}
			}
		};

		auto IsCreatePrefabVisible = [GetSelectedEntity, CountSelectedEntities, IsSubobjectEditorEditingAllowed]() -> bool
		{
			if (!IsSubobjectEditorEditingAllowed())
			{
				return false;
			}

			if (!UE::Editor::SceneGraph::IsCardlayoutEnabled())
			{
				const int32 Count = CountSelectedEntities();
				if (Count == 1)
				{
					return true;
				}
			}
			else
			{
				if (verse::entity* Entity = GetSelectedEntity())
				{
					return true;
				}
			}
		
			return false;
		};

		auto CreatePrefabClickedLambda = [GetSelectedEntity]() -> FReply
		{
			if (verse::entity* Entity = GetSelectedEntity())
			{
				SceneGraphEditorUtil::CreatePrefabFromEntity_UIAction(Entity);
				return FReply::Handled();
			}
			return FReply::Unhandled();
		};

		auto IsEditVisible = [GetSelectedEntity]() -> bool
		{
			if (verse::entity* Entity = GetSelectedEntity())
			{
				return SceneGraphEditorUtil::CanOpenPrefabEditor(Entity);
			}
			return false;
		};

		auto IsEditSuperclassVisible = [GetSelectedEntity]() -> bool
		{
			if (verse::entity* Entity = GetSelectedEntity())
			{
				return Entity->HasAnyFlags(RF_ClassDefaultObject) && SceneGraphEditorUtil::CanOpenPrefabEditor(Entity);
			}
			return false;
		};

		auto EditClickedLambda = [GetSelectedEntity]() -> void
		{
			if (verse::entity* Entity = GetSelectedEntity())
			{
				SceneGraphEditorUtil::OpenPrefabEditor(Entity);
			}
		};

		auto EntityIsDefaultObject = [GetSelectedEntity]() -> bool
		{
			if (verse::entity* Entity = GetSelectedEntity())
			{
				return Entity->HasAllFlags(RF_ClassDefaultObject);
			}
			return false;
		};

		auto GenerateAddEntityComponentButton =
			[
				ExtensionContext,
				GetSelectedEntity,
				ShouldSelectSubclassesPredicate,
				EntityComponentClassSelectedLambda,
				GetAdditionalIconForClass,
				CountSelectedEntities,
				IsSubobjectEditorEditingAllowed
			]()->TSharedRef<SVerseClassCombo>
		{
			// The current scope is only set while the button is built, so it is captured for the selection handler and the combo's scope metadata.
			const UE::Editor::DataStorage::RowHandle ScopeRow = UE::Editor::DataStorage::Scope::GetCurrentScope();

			if (UE::Editor::SceneGraph::IsCardlayoutEnabled())
			{
				auto GetAddClassFilter = [ ExtensionContext ]() -> TSharedPtr<IClassViewerFilterWithReason>
					{
						verse::entity* Entity = nullptr;

						if (const USubobjectEditorExtensionContext* SCSEditorExtensionContext = Cast<USubobjectEditorExtensionContext>(ExtensionContext.Get()))
						{
							if ( SCSEditorExtensionContext && SCSEditorExtensionContext->GetSubobjectEditor().IsValid() )
							{
								const TSharedPtr<SSubobjectEditor> SubObjectEditor = SCSEditorExtensionContext->GetSubobjectEditor().Pin();				
								Entity = SceneGraphEditorUtil::CastToEntity( SubObjectEditor->GetObjectContext() ); 
							}
						}
						return MakeShared<FEntityOwnedComponentClassFilter>(Entity);
					};
				return
					SNew(SVerseClassCombo)
						.InName(LOCTEXT("AddEntityComponent", "Component"))
						.InClassTypeRegistry(&FEntityComponentTypeRegistry::Get())
						.AllowAssetConversion(true)
						.ClassViewerFilter_Lambda([GetAddClassFilter]() { return GetAddClassFilter(); })
						.ShouldSelectSubclassesPredicate(FClassPickerClassPredicate::CreateLambda(ShouldSelectSubclassesPredicate))
						.Visibility_Lambda([GetSelectedEntity, IsSubobjectEditorEditingAllowed]() {return (GetSelectedEntity() && IsSubobjectEditorEditingAllowed()) ? EVisibility::Visible : EVisibility::Collapsed; })
						.AddMetaData<FTagMetaData>(FTagMetaData(TEXT("Entity.AddEntityComponent")))
						.OnVerseClassSelected(FVerseClassSelected::CreateLambda(EntityComponentClassSelectedLambda, ScopeRow))
						.ToolTipText(LOCTEXT("AddComponent_Tooltip", "Add a new component to this entity."))
						.ClassListEmptyMessage(LOCTEXT("VerseClassListEmpty", "There are no component classes available. Build verse to populate the component list."))
						.SubclassListEmptyMessage(LOCTEXT("VerseSubclassListEmpty", "There are no subclasses available for the selected component class.  For asset components you may need to add the content to your project folder, or you may need to add a verse class to your project and build verse."))
						.OnGetAdditionalClassIcon(FOnGetAdditionalClassIcon::CreateLambda(GetAdditionalIconForClass));
			}
			else
			{

				using namespace UE::Editor::DataStorage;

				auto GetAddClassFilter = [ ExtensionContext ]() -> TSharedPtr<IClassViewerFilterWithReason>
				{
					TWeakObjectPtr<USubobjectEditorExtensionContext> Context = Cast<USubobjectEditorExtensionContext>(ExtensionContext.Get());
					return MakeShared<FEntitiesOwnedComponentClassFilter>(Context);
				};

				return
					SNew(SVerseClassCombo)
						.AddMetaData(MakeWidgetScopeMetaData(ScopeRow))
						.InName(LOCTEXT("AddEntityComponent", "Component"))
						.InClassTypeRegistry(&FEntityComponentTypeRegistry::Get())
						.AllowAssetConversion(true)
						.ClassViewerFilter_Lambda([GetAddClassFilter]() { return GetAddClassFilter(); })
						.ShouldSelectSubclassesPredicate(FClassPickerClassPredicate::CreateLambda(ShouldSelectSubclassesPredicate))
						.Visibility_Lambda([CountSelectedEntities, IsSubobjectEditorEditingAllowed]() { return (CountSelectedEntities() > 0 && IsSubobjectEditorEditingAllowed()) ? EVisibility::Visible : EVisibility::Collapsed; })
						.AddMetaData<FTagMetaData>(FTagMetaData(TEXT("Entity.AddEntityComponent")))
						.OnVerseClassSelected(FVerseClassSelected::CreateLambda(EntityComponentClassSelectedLambda, ScopeRow))
						.ToolTipText(LOCTEXT("AddComponent_Tooltip", "Add a new component to this entity."))
						.ClassListEmptyMessage(LOCTEXT("VerseClassListEmpty", "There are no component classes available. Build verse to populate the component list."))
						.SubclassListEmptyMessage(LOCTEXT("VerseSubclassListEmpty", "There are no subclasses available for the selected component class.  For asset components you may need to add the content to your project folder, or you may need to add a verse class to your project and build verse."))
						.OnGetAdditionalClassIcon(FOnGetAdditionalClassIcon::CreateLambda(GetAdditionalIconForClass));
			}
		};

		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			  .Padding(3.0f, 6.0f)
			  .AutoWidth()
			  .HAlign(HAlign_Left)
			[
				SNew(SHyperlink)
				.Style(FAppStyle::Get(), "Common.GotoBlueprintHyperlink")
				.OnNavigate(FSimpleDelegate::CreateLambda(EditClickedLambda))
				.Text_Lambda([IsEditSuperclassVisible]() {
					return IsEditSuperclassVisible()
						? LOCTEXT("EditSuperclassLabel", "Edit Superclass")
						: LOCTEXT("EditLabel", "Edit Prefab");
				})
				.ToolTipText_Lambda([IsEditSuperclassVisible]() {
					return IsEditSuperclassVisible()
						? LOCTEXT("EditSuperclass_ToolTip", "Click to open the superclass prefab asset in the Prefab Editor.")
						: LOCTEXT("EditPrefab_ToolTip", "Click to open the prefab asset in the Prefab Editor.");
				})
				.Visibility_Lambda([IsEditVisible]() { return IsEditVisible() ? EVisibility::Visible : EVisibility::Collapsed; })
			]
			+ SHorizontalBox::Slot()
			  .Padding(3.0f, 3.0f)
			  .AutoWidth()
			  .HAlign(HAlign_Left)
			[
				GenerateAddEntityComponentButton()
			]
			+ SHorizontalBox::Slot()
			  .VAlign(VAlign_Center)
			  .AutoWidth()
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "DetailsView.NameAreaButton")
				.ContentPadding(0)
				.HAlign(HAlign_Center)
				.VAlign(VAlign_Center)
				.AddMetaData<FTagMetaData>(FTagMetaData(TEXT("Actor.ConvertToBlueprint")))
				.Visibility_Lambda([IsCreatePrefabVisible]() { return IsCreatePrefabVisible() ? EVisibility::Visible : EVisibility::Collapsed; })
				.OnClicked_Lambda(CreatePrefabClickedLambda)
				.ToolTip(IDocumentation::Get()->CreateToolTip(
					MakeAttributeLambda([EntityIsDefaultObject]()
						{
							return EntityIsDefaultObject() ?
								LOCTEXT("CreateSubclassPrefabTooltip", "Create a new prefab subclass that contains this entity.") :
								LOCTEXT("CreatePrefabTooltip", "Create a new reusable prefab asset that contains this entity.");
						}),
					    nullptr,
					    TEXT("Shared/LevelEditor"),
					    TEXT("CreatePrefab")))
				[
					SNew(SImage)
					.Image(FEntityEditorStyle::Get().GetBrush("Icons.Entity"))
				]
			]
			;
	}

	void EnableEntityDetails(bool bEnable)
	{
		if (GEditor && bEnable)
		{
			UPanelExtensionSubsystem* PanelExtensionSubsystem = GEditor->GetEditorSubsystem<UPanelExtensionSubsystem>();
			if (PanelExtensionSubsystem)
			{
				const FName SCSEditorExtensionIdentifier("EntitySCSEditorExtension");

				if (!PanelExtensionSubsystem->IsPanelFactoryRegistered(SCSEditorExtensionIdentifier))
				{
					FPanelExtensionFactory SCSEditorExtensionWidget;
					SCSEditorExtensionWidget.CreateExtensionWidget = FPanelExtensionFactory::FCreateExtensionWidget::CreateStatic(&EntityDetails::CreateSCSEditorExtensionWidget);
					SCSEditorExtensionWidget.Identifier = SCSEditorExtensionIdentifier;

					PanelExtensionSubsystem->RegisterPanelFactory("SCSEditor.NextToAddComponentButton", SCSEditorExtensionWidget);
				}
			}
		}

		// Register/unregister TEDS observers for the customization class
		if (bEnable)
		{
			FEntityDetailsSCSEditorUICustomization::GetInstance()->RegisterTedsObservers();
		}
		else
		{
			FEntityDetailsSCSEditorUICustomization::GetInstance()->UnregisterTedsObservers();
		}

		if (FLevelEditorModule* LevelEditor = FModuleManager::GetModulePtr<FLevelEditorModule>("LevelEditor"))
		{
			TSharedPtr<ILevelEditor> LevelEditorInstance = LevelEditor->GetFirstLevelEditor();
			if (LevelEditorInstance.IsValid())
			{
				if (bEnable)
				{
					InitializeLevelEditorCustomization(LevelEditorInstance, FEntityDetailsSCSEditorUICustomization::GetInstance());
				}
				else
				{
					LevelEditorInstance->SetActorDetailsRootCustomization(nullptr, nullptr);
					LevelEditorInstance->RemoveActorDetailsSCSEditorUICustomization(FEntityDetailsSCSEditorUICustomization::GetInstance());
				}
			}
		}
	}

	void OnLevelEditorCreated(TSharedPtr<ILevelEditor> /*InLevelEditor*/)
	{
		EnableEntityDetails(/*bEnable*/true);
	}


	void OnScriptCompileCompleted(const TSharedRef<FSolBuildResults>& /*BuildResults*/)
	{
		// Cached classes could be invalid, force a refresh on all the details panels
		FLevelEditorModule& LevelEditor = FModuleManager::LoadModuleChecked<FLevelEditorModule>(TEXT("LevelEditor"));
		LevelEditor.BroadcastComponentsEdited();
		LevelEditor.BroadcastRedrawViewports(false);
	}


	TSharedRef<IDetailCustomization> FEntityDetailsCustomization::MakeInstance()
	{
		return MakeShared<FEntityDetailsCustomization>();
	}

	FEntityDetailsCustomization::~FEntityDetailsCustomization()
	{
		if (GEditor)
		{
			GEditor->UnregisterForUndo(this);
		}

		IVerseTagsModule* Module = FModuleManager::GetModulePtr<IVerseTagsModule>("VerseTags");
		UTagRegistrationHandler* TagRegistrationHandler = Module ? Module->GetTagRegistrationHandler() : nullptr;
		if (TagRegistrationHandler)
		{
			TagRegistrationHandler->OnRootTagsGathered.RemoveAll(this);
		}
	}

	void FEntityDetailsCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailLayoutBuilder)
	{
		using namespace UE::VerseTagsEditorUIUtil;
		using namespace UE::SceneGraphEditorUIUtil;

		TArray<TSharedPtr<IVerseTagHolder>> TagHolders;
		TArray<TWeakObjectPtr<UObject>> Objects;
		DetailLayoutBuilder.GetObjectsBeingCustomized(Objects);
		for (TWeakObjectPtr<UObject>& Object : Objects)
		{
			if (verse::entity* Entity = Cast<verse::entity>(Object.Get()))
			{
				TagHolders.Add(MakeShared<FEntityVerseTagHolderWrapper>(Entity));
			}
			else
			{
				ensure(false);
				return;
			}
		}

		UE::EntityEditor::AccessSpecifier::TryAddAccessCategory(DetailLayoutBuilder);

		TSharedPtr<SVerticalBox> WidgetContent;
		IDetailCategoryBuilder& CategoryBuilder = DetailLayoutBuilder.EditCategory(TEXT("Tags"));
		FDetailWidgetRow& Row = CategoryBuilder.AddCustomRow(LOCTEXT("TagRowSearchString", "Tags"))
			.WholeRowWidget
			[
				SAssignNew(WidgetContent, SVerticalBox)
			];

		TSharedRef<IPropertyUtilities> ProperyUtilities = DetailLayoutBuilder.GetPropertyUtilities();
		PropertyUtilitiesWeak = ProperyUtilities;

		auto AddTagData_Handler = [TagHolders, ProperyUtilities]() mutable
		{
			const FScopedTransaction Transaction(LOCTEXT("AddTagDataTransaction", "Add Tag Data"));
			for (TSharedPtr<IVerseTagHolder>& TagHolder : TagHolders)
			{
				if (ensure(TagHolder) && TagHolder->IsValid())
				{
					TagHolder->InitializeTagData();
				}
			}
			ProperyUtilities->RequestForceRefresh();
			return FReply::Handled();
		};
		auto RemoveTagData_Handler = [TagHolders, ProperyUtilities]() mutable
		{
			const FScopedTransaction Transaction(LOCTEXT("RemoveTagDataTransaction", "Remove Tag Data"));
			for (TSharedPtr<IVerseTagHolder>& TagHolder : TagHolders)
			{
				if (ensure(TagHolder) && TagHolder->IsValid())
				{
					TagHolder->RemoveTagData();
				}
			}
			ProperyUtilities->RequestForceRefresh();
			return FReply::Handled();
		};
		// Determine presence of tag_component in selected entities
		bool bAnyEntitiesHaveTagData = false;
		bool bAllEntitiesHaveTagData = true;
		for (TSharedPtr<IVerseTagHolder>& TagHolder : TagHolders)
		{
			if (ensure(TagHolder) && TagHolder->IsValid())
			{
				if (TagHolder->HasTagData())
				{
					bAnyEntitiesHaveTagData = true;
				}
				else
				{
					bAllEntitiesHaveTagData = false;
				}
			}
		}
		bAllEntitiesHaveTagData = bAllEntitiesHaveTagData && bAnyEntitiesHaveTagData;

		Row.CopyAction(FUIAction(FExecuteAction::CreateLambda([TagHolders]()
		{
			UE::VerseTagsEditorUIUtil::Clipboard::CopyTagTypes(TagHolders);
		})));
		Row.PasteAction(FUIAction(
			FExecuteAction::CreateLambda([TagHolders, ProperyUtilities]()
			{
				if (UE::VerseTagsEditorUIUtil::Clipboard::PasteTagTypes(TagHolders))
				{
					ProperyUtilities->RequestForceRefresh();
				}
			}),
			FCanExecuteAction::CreateLambda([bAllEntitiesHaveTagData]()
			{
				return bAllEntitiesHaveTagData && UE::VerseTagsEditorUIUtil::Clipboard::CanPasteTagTypes();
			})));

		if (!bAllEntitiesHaveTagData)
		{
			if (bAnyEntitiesHaveTagData)
			{
				// Explain that we're not showing the tags because some entities don't have tag data.
				WidgetContent->AddSlot()
					.Padding(2.0f)
					.AutoHeight()
				[
					SNew(STextBlock)
					.Justification(ETextJustify::Center)
					.Text(LOCTEXT("NotAllEntitiesHaveTagData", "Not all selected entities have tag data."))
				];
			}
		}
		else // if all entities do have tag data
		{
			// Show the tags
			WidgetContent->AddSlot()
				.Padding(2.0f)
				.AutoHeight()
			[
				SAssignNew(TagWidget, SVerseTagDisplayAndEditWidget, TagHolders)
					// TODO: When should this be readonly?
					.ReadOnly(false)
					.InitializeAssetReferenceFilterContext(
						SVerseTagDisplayAndEditWidget::FInitializeAssetReferenceFilterContext::CreateSPLambda(this,
							[Objects](FAssetReferenceFilterContext& AssetReferenceFilterContext)
							{
								for (const TWeakObjectPtr<UObject>& Object : Objects)
								{
									if (Object.IsValid())
									{
										AssetReferenceFilterContext.AddReferencingAsset(Object.Get());
									}
								}
							}))
			];

			// Add override control
			// TODO: Currently we do this only for single selection
			if (Objects.Num() == 1 && ensure(TagHolders.Num() == 1))
			{
				verse::entity* Entity = Cast<verse::entity>(Objects[0].Get());
				
				// Note: This will need adjustment if tags are stored differently
				verse::tag_component* TagComponent = Entity ? Entity->GetComponentByType<verse::tag_component>() : nullptr;
				if (TagComponent)
				{
					FProperty* Property = FindFProperty<FProperty>(TagComponent->GetClass(), ::Verse::Names::VersePropToUEFName(TEXT("InternalTags")));
					TSharedRef<FPropertyPath> PropertyPathRef = FPropertyPath::Create(Property);
					
					FPropertyRowExtensionButton Button;
					UE::SceneGraphEditorUIUtil::InitializeDetailPanelOverrideButton(TagComponent, PropertyPathRef, 
						[TagComponentWeak = TWeakObjectPtr<verse::tag_component>(TagComponent), PropertyUtilitiesWeakCopy = PropertyUtilitiesWeak]()
						{
							if (TagComponentWeak.IsValid())
							{
								EntityDetailsLocals::ResetObjectPropertiesToDefault(TagComponentWeak.Get());
								if (PropertyUtilitiesWeakCopy.IsValid())
								{
									PropertyUtilitiesWeakCopy.Pin()->RequestForceRefresh();
								}
							}
						}, Button);

					FSlimHorizontalToolBarBuilder ToolbarBuilder(TSharedPtr<FUICommandList>(), FMultiBoxCustomization::None);
					ToolbarBuilder.SetLabelVisibility(EVisibility::Collapsed);
					ToolbarBuilder.SetStyle(&FAppStyle::Get(), "DetailsView.ExtensionToolBar");
					ToolbarBuilder.SetIsFocusable(false);
					ToolbarBuilder.AddToolBarButton(Button.UIAction, NAME_None, Button.Label, Button.ToolTip, Button.Icon);

					Row.ResetToDefaultContent()
					[
						ToolbarBuilder.MakeWidget()
					];
				}
			}
		}
		// On a separate row, add buttons for adding/clearing tag data
		if (!bAllEntitiesHaveTagData || bAnyEntitiesHaveTagData)
		{
			TSharedPtr<SHorizontalBox> HorizontalBox;
			WidgetContent->AddSlot()
			[
				SAssignNew(HorizontalBox, SHorizontalBox)
			];
			if (!bAllEntitiesHaveTagData)
			{
				// Show the button for adding tag data
				HorizontalBox->AddSlot()
					.Padding(2.0f)
					.AutoWidth()
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "Button")
					.OnClicked_Lambda(AddTagData_Handler)
					.Text(LOCTEXT("EditTagDataButton", "Edit Tags"))
					.ToolTipText(LOCTEXT("EditTagDataButton_Tooltip", "Edit tags for selected entities."))
					.ContentPadding(0.0f)
					.IsFocusable(false)
				];
			}
			if (bAnyEntitiesHaveTagData)
			{
				// Show the remove tag data button
				HorizontalBox->AddSlot()
					.Padding(2.0f)
					.AutoWidth()
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "Button")
					.OnClicked_Lambda(RemoveTagData_Handler)
					.Text(LOCTEXT("RemoveTagDataButton", "Remove All Tags"))
					.ToolTipText(LOCTEXT("RemoveTagDataButton_Tooltip", "Remove all tag data from selected entities."))
					.ContentPadding(0.0f)
					.IsFocusable(false)
				];
			}
		}

		if (GEditor)
		{
			GEditor->RegisterForUndo(this);
		}

		// Bind to any changes (e.g. script recompile)
		IVerseTagsModule& Module = FModuleManager::GetModuleChecked<IVerseTagsModule>("VerseTags");
		if (UTagRegistrationHandler* TagRegistrationHandler = Module.GetTagRegistrationHandler())
		{
			TagRegistrationHandler->OnRootTagsGathered.AddSP(this, &FEntityDetailsCustomization::OnNewRootTagsSet);
		}
	}//end FEntityDetailsCustomization::CustomizeDetails

	void FEntityDetailsCustomization::PostUndo(bool bSuccess)
	{
		if (bSuccess && PropertyUtilitiesWeak.IsValid())
		{
			PropertyUtilitiesWeak.Pin()->RequestForceRefresh();
		}
	}

	void FEntityDetailsCustomization::PostRedo(bool bSuccess)
	{
		if (bSuccess && PropertyUtilitiesWeak.IsValid())
		{
			PropertyUtilitiesWeak.Pin()->RequestForceRefresh();
		}
	}

	void FEntityDetailsCustomization::OnNewRootTagsSet(const TArray<TSharedRef<FVerseTagNode>>& RootTags)
	{
		if (TagWidget.IsValid())
		{
			TagWidget.Pin()->OnNewRootTagsSet(RootTags);
		}
	}
} // UE::EntityDetails

TSharedRef<IDetailCustomization> FEntityActorDetailsCustomization::MakeInstance()
{
	return MakeShared<FEntityActorDetailsCustomization>();
}

void FEntityActorDetailsCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailLayoutBuilder)
{
	//// Hide every default actor category. 
	TArray<FName> CategoryNames;
	DetailLayoutBuilder.GetCategoryNames(CategoryNames);
	for (FName Category : CategoryNames)
	{
		DetailLayoutBuilder.HideCategory(Category);
	}

	TArray<TWeakObjectPtr<UObject>> CustomizingObjects;
	DetailLayoutBuilder.GetObjectsBeingCustomized(CustomizingObjects);

	TMap<TPair<TNotNull<UClass*>, FName>, TArray<UObject*>> CustomizingObjectsPerClassType;

	for (TWeakObjectPtr<UObject> CustomizingObject : CustomizingObjects)
	{
		if (AEntityProxyActor* Proxy = Cast<AEntityProxyActor>(CustomizingObject))
		{
			if (verse::entity* Entity = Proxy->GetEntity())
			{
				const TPair<TNotNull<UClass*>, FName> ObjectSetKey(Entity->GetClass(), Verse::Names::UEPropToVerseFName(Entity->GetClass()->GetFName()));
				CustomizingObjectsPerClassType.FindOrAdd(ObjectSetKey).Add(Entity);

				FForEachEntityComponentHelper::ForEachComponent(Entity, [&CustomizingObjectsPerClassType](TNotNull<verse::component*> Component)
				{
					const TPair<TNotNull<UClass*>, FName> ComponentSetKey(Component->GetClass(), Verse::Names::UEPropToVerseFName(Component->GetFName()));
					CustomizingObjectsPerClassType.FindOrAdd(ComponentSetKey).Add(Component);
					return true;
				});
			}
		}
		else if (UEntityProxyActorComponent* ProxyComp = Cast<UEntityProxyActorComponent>(CustomizingObject))
		{
			if (verse::component* Component = ProxyComp->GetEntityComponent())
			{
				const TPair<TNotNull<UClass*>, FName> ComponentSetKey(Component->GetClass(), Verse::Names::UEPropToVerseFName(Component->GetFName()));
				CustomizingObjectsPerClassType.FindOrAdd(ComponentSetKey).Add(Component);
			}
		}
	}

	{
		TArray<TWeakObjectPtr<UObject>> WrappedObjectsForAccess;
		for (const auto& Pair : CustomizingObjectsPerClassType)
		{
			for (UObject* Object : Pair.Value)
			{
				WrappedObjectsForAccess.Emplace(Object);
			}
		}
		UE::EntityEditor::AccessSpecifier::TryAddAccessCategory(DetailLayoutBuilder, WrappedObjectsForAccess);
	}

	FAddPropertyParams Params;
	Params.HideRootObjectNode(true);
	Params.CreateCategoryNodes(false);

	// Build object list
	for (auto& Pair : CustomizingObjectsPerClassType)
	{
		TNotNull<const UClass*> CommonClass = Pair.Key.Key;
		TArray<UObject*>& Objects = Pair.Value;

		FString ObjectName = Verse::Names::UEPropToVerseName(Objects[0]->GetFName());
		const int32 NumObjects = Objects.Num();

		FText ObjectDisplayName;
		FText ObjectTypeDisplayName;
		if (NumObjects == 1)
		{
			ObjectDisplayName = FText::FromString(ObjectName);
			ObjectTypeDisplayName = FText::FromString(CommonClass->GetName());
		}
		else
		{
			ObjectDisplayName = UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(CommonClass);
			ObjectTypeDisplayName = FText::GetEmpty();
		}

		FText CategoryDisplayName;
		if (NumObjects == 1)
		{
			CategoryDisplayName = FText::Format(NSLOCTEXT("EntityActorDetails", "ObjectSingleObjectFormat", "{0} {1}"), ObjectDisplayName, ObjectTypeDisplayName);
		}
		else
		{
			CategoryDisplayName = FText::Format(NSLOCTEXT("EntityActorDetails", "ObjectMultipleObjectFormat", "{0} {1}({2})"), ObjectDisplayName, ObjectTypeDisplayName, NumObjects);
		}

		IDetailCategoryBuilder& ObjectCategory = DetailLayoutBuilder.EditCategory(*CategoryDisplayName.ToString(), CategoryDisplayName);
		ObjectCategory.AddExternalObjects(Objects, EPropertyLocation::Default, Params);
	}
}

void FEntityActorDetailsCustomization::Startup()
{
	// Dependencies
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	FModuleManager::LoadModuleChecked<IModuleInterface>("Entity");
	FModuleManager::LoadModuleChecked<IModuleInterface>("EntityLevel");
	FLevelEditorModule& LevelEditor = FModuleManager::LoadModuleChecked<FLevelEditorModule>("LevelEditor");
	LevelEditor.OnLevelEditorCreated().AddStatic(&UE::EntityDetails::OnLevelEditorCreated);

	if (ISolarisLoadCompilerModule::IsLoaded())
	{
		ISolarisLoadCompilerModule& CompilerModule = ISolarisLoadCompilerModule::Get();
		UE::EntityDetails::OnScriptBuildCompleteHandle = CompilerModule.OnBuildComplete().AddStatic(&UE::EntityDetails::OnScriptCompileCompleted);
	}

	// Register the details customizer (only used for proxy actors, but we'll register it 
	//  unconditionally so toggling works)
	const FName EntityActorClassName = AEntityProxyActor::StaticClass()->GetFName();
	const FName EntityActorComponentClassName = UEntityProxyActorComponent::StaticClass()->GetFName();
	PropertyEditorModule.RegisterCustomClassLayout(EntityActorClassName, FOnGetDetailCustomizationInstance::CreateStatic(&FEntityActorDetailsCustomization::MakeInstance));
	PropertyEditorModule.RegisterCustomClassLayout(EntityActorComponentClassName, FOnGetDetailCustomizationInstance::CreateStatic(&FEntityActorDetailsCustomization::MakeInstance));
}

void FEntityActorDetailsCustomization::Shutdown()
{
	if (UObjectInitialized() && !IsEngineExitRequested())
	{
		FPropertyEditorModule* PropertyEditorModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor");
		if (PropertyEditorModule)
		{
			// Unregister the proxy details customizer
			const FName EntityActorClassName = AEntityProxyActor::StaticClass()->GetFName();
			const FName EntityActorComponentClassName = UEntityProxyActorComponent::StaticClass()->GetFName();
			PropertyEditorModule->UnregisterCustomClassLayout(EntityActorComponentClassName);
			PropertyEditorModule->UnregisterCustomClassLayout(EntityActorClassName);
		}
	}

	UE::EntityDetails::EnableEntityDetails(/*bEnable*/false);
	if (ISolarisLoadCompilerModule::IsLoaded())
	{
		ISolarisLoadCompilerModule& CompilerModule = ISolarisLoadCompilerModule::Get();
		CompilerModule.OnBuildComplete().Remove(UE::EntityDetails::OnScriptBuildCompleteHandle);
	}
}

#undef LOCTEXT_NAMESPACE
