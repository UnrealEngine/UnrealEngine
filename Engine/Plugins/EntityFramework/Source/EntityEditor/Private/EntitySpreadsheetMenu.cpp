// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntitySpreadsheetMenu.h"

#include "AccessSpecifier/VerseAccessUtil.h"
#include "AssetDefinition.h"
#include "ClassViewerFilter.h"
#include "ClassViewerModule.h"
#include "Columns/EntityIdentificationColumns.h"
#include "Component.h"
#include "Containers/Set.h"
#include "Containers/VersePath.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "DataStorage/Scope/EditorDataScope.h"
#include "DataStorage/Scope/EditorDataScopeColumns.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementPackageColumns.h"
#include "Elements/Framework/TypedElementMetaData.h"
#include "Elements/Framework/TypedElementRowHandleArray.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Entity.h"
#include "EntityEditorModule.h"
#include "EntityPrefab.h"
#include "Framework/Docking/TabManager.h"
#include "HAL/IConsoleManager.h"
#include "IVerseAccessSpecifierProvider.h"
#include "Modules/ModuleManager.h"
#include "QueryStack/TedsStableRowSoftObjectPathNode.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "Styling/AppStyle.h"
#include "TedsObjectPropertyValue.h"
#include "TedsVersePathRegistry.h"
#include "Toolkits/AssetEditorToolkit.h"
#include "Toolkits/AssetEditorToolkitMenuContext.h"
#include "ToolMenus.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"
#include "Verse/VersePathRegistry.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"
#include "VerseVM/VVMVerseClass.h"
#include "VerseVM/VVMVersePropertyMetadata.h"
#include "VerseVM/VVMVerseStruct.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/STedsSpreadsheetWorkspace.h"

#define LOCTEXT_NAMESPACE "EntitySpreadsheetMenu"

TAutoConsoleVariable<bool> CVarShowEntitySpreadsheetMenu(
	TEXT("EntityEditor.EnableEntitySpreadsheet"),
	true,
	TEXT("When true, shows the 'Edit Selection in Spreadsheet' entry in the actor/outliner/prefab editor context menus."));

namespace UE::EntityEditor
{
	namespace Private
	{
		struct FOpenSpreadsheetTab
		{
			TWeakPtr<SDockTab> Tab;
			FDelegateHandle VerseRecompileHandle;
			FDelegateHandle MapChangeHandle;
		};
		TArray<FOpenSpreadsheetTab> OpenSpreadsheetTabs;

		void CloseAllSpreadsheetTabs()
		{
			TArray<FOpenSpreadsheetTab> TabsToClose = MoveTemp(OpenSpreadsheetTabs);
			for (const FOpenSpreadsheetTab& OpenTab : TabsToClose)
			{
				if (const TSharedPtr<SDockTab> Tab = OpenTab.Tab.Pin())
				{
					Tab->RequestCloseTab();
				}
				UE::VersePathRegistry::FVersePathRegistry::Get().OnRegistryUpdated().Remove(OpenTab.VerseRecompileHandle);
				FEditorDelegates::MapChange.Remove(OpenTab.MapChangeHandle);
			}
		}

		verse::entity* ResolveRowEntity(const UE::Editor::DataStorage::ICoreProvider& DataStorage,
			UE::Editor::DataStorage::RowHandle Row)
		{
			if (DataStorage.IsRowAssigned(Row))
			{
				if (const FTypedElementUObjectColumn* ObjectColumn = DataStorage.GetColumn<FTypedElementUObjectColumn>(Row))
				{
					UObject* RowObject = ObjectColumn->Object.Get();
					if (verse::entity* Entity = Cast<verse::entity>(RowObject))
					{
						return Entity;
					}
					if (const UEntityPrefab* Prefab = Cast<UEntityPrefab>(RowObject))
					{
						if (const UClass* GeneratedClass = Prefab->GeneratedClass.Get())
						{
							return Cast<verse::entity>(GeneratedClass->GetDefaultObject());
						}
					}
				}
			}
			return nullptr;
		}

		bool IsComponentVisible(const UE::Editor::DataStorage::ICoreProvider& DataStorage,
			UE::Editor::DataStorage::RowHandle EditingScopeRow, const TSharedPtr<IClassViewerFilter>& GlobalClassFilter,
			const TSharedRef<FClassViewerFilterFuncs>& ClassFilterFuncs, verse::component& Component)
		{
			using namespace UE::Editor::DataStorage;
			
			if (const UClass* ComponentClass = Component.GetClass(); ComponentClass && !ComponentClass->HasAnyClassFlags(CLASS_Hidden))
			{
				FClassViewerInitializationOptions ClassViewerOptions = {};
				if (!GlobalClassFilter.IsValid() || GlobalClassFilter->IsClassAllowed(ClassViewerOptions, ComponentClass, ClassFilterFuncs))
				{
					ICoreProvider& MutableDataStorage = const_cast<ICoreProvider&>(DataStorage);
					const RowHandle ComponentRow = DataStorage.LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain, FMapKey(&Component));
					const RowHandle ScopeVerseRow = UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(MutableDataStorage,
						EditingScopeRow, ComponentRow);

					return UE::EntityEditor::AccessSpecifier::CanReadValueFieldFromScope(MutableDataStorage, ScopeVerseRow,
						ComponentRow, UE::EntityEditor::AccessSpecifier::EVisibleAs::Supertype).bAllowed;
				}
			}
			return false;
		}
		
		bool CanAccessSinglePropertyFromScope(UE::Editor::DataStorage::ICoreProvider& Storage,
			UE::Editor::DataStorage::RowHandle ScopeVersePathRow, const UObject* Object, const FProperty& Property,
			UE::Editor::DataStorage::EVerseAccessVerb Verb)
		{
			using namespace UE::Editor::DataStorage;

			const IVerseAccessSpecifierProvider* Provider = GetVerseAccessSpecifierProvider();
			if (UE::EntityEditor::AccessSpecifier::AreAccessSpecifiersEnforced(Storage) && Provider && Object
				&& ScopeVersePathRow != InvalidRowHandle)
			{
				// The field's Verse path comes from where the property is declared, not from the edited object's runtime class
				const UStruct* OwnerStruct = Property.GetOwnerStruct();
				const UE::Core::FVersePath OwnerPath = OwnerStruct ? OwnerStruct->GetVersePath() : UE::Core::FVersePath();
				bool bWasVerseName = false;
				const FString VerseName = ::Verse::Names::UEPropToVerseName(Property.GetFName(), &bWasVerseName);
				if (OwnerPath.IsValid() && bWasVerseName)
				{
					TStringBuilder<256> PathBuilder;
					PathBuilder << OwnerPath.AsStringView() << TEXT('/') << VerseName;
					const RowHandle TargetRow = ResolveVersePathRow(Storage, PathBuilder.ToView()).GetValueOr(FTedsRowHandle{});
					if (TargetRow != InvalidRowHandle)
					{
						if (Verb == EVerseAccessVerb::Write && HasVersePathFlag(Storage, TargetRow, EVersePathFlag::Final).GetValueOr(false))
						{
							return false;
						}

						const FVerseAccessResult Result = Provider->CanRead(Storage, ScopeVersePathRow, TargetRow);
						if (Result.HasValue())
						{
							return Result.GetValue().bAllowed;
						}
					}
				}
			}
			return true;
		}

		bool CanAccessStructMembersFromScope(UE::Editor::DataStorage::ICoreProvider& Storage,
			UE::Editor::DataStorage::RowHandle ScopeVersePathRow, const UObject* Object, const UStruct* Struct,
			UE::Editor::DataStorage::EVerseAccessVerb Verb, TSet<const UStruct*>& Visited)
		{
			if (Struct && !Visited.Contains(Struct))
			{
				Visited.Add(Struct);
				for (TFieldIterator<FProperty> It(Struct); It; ++It)
				{
					if (!CanAccessSinglePropertyFromScope(Storage, ScopeVersePathRow, Object, **It, Verb))
					{
						return false;
					}
					if (const FStructProperty* NestedStruct = CastField<FStructProperty>(*It))
					{
						if (!CanAccessStructMembersFromScope(Storage, ScopeVersePathRow, Object, NestedStruct->Struct, Verb, Visited))
						{
							return false;
						}
					}
				}
			}
			return true;
		}

		bool CanAccessObjectPropertyFromScope(UE::Editor::DataStorage::ICoreProvider& Storage,
			UE::Editor::DataStorage::RowHandle ScopeVersePathRow, const UObject* Object,
			TConstArrayView<const FProperty*> ParentProperties, const FProperty& Property,
			UE::Editor::DataStorage::EVerseAccessVerb Verb)
		{
			for (const FProperty* ParentProperty : ParentProperties)
			{
				if (ParentProperty && !CanAccessSinglePropertyFromScope(Storage, ScopeVersePathRow, Object, *ParentProperty, Verb))
				{
					return false;
				}
			}
			if (!CanAccessSinglePropertyFromScope(Storage, ScopeVersePathRow, Object, Property, Verb))
			{
				return false;
			}
			if (Verb == UE::Editor::DataStorage::EVerseAccessVerb::Read)
			{
				if (const FStructProperty* StructProperty = CastField<FStructProperty>(&Property))
				{
					TSet<const UStruct*> Visited;
					return CanAccessStructMembersFromScope(Storage, ScopeVersePathRow, Object, StructProperty->Struct, Verb, Visited);
				}
			}
			return true;
		}

		const FVersePropertyMetadata* FindVersePropertyMetadata(const FProperty& Property)
		{
			const UStruct* OwnerStruct = Property.GetOwnerStruct();
			FProperty* Key = const_cast<FProperty*>(&Property);

			if (const UVerseClass* VerseClass = Cast<UVerseClass>(OwnerStruct))
			{
				return VerseClass->PropertyMetadata.Find(Key);
			}
			if (const UVerseStruct* VerseStruct = Cast<UVerseStruct>(OwnerStruct))
			{
				return VerseStruct->PropertyMetadata.Find(Key);
			}
			return nullptr;
		}
		
		FName ResolveCurrentSelectionSet()
		{
			using namespace UE::Editor::DataStorage;
			if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
			{
				if (const FEditorModeToolsScope* ModeToolsScope = Storage->GetScopeData<FEditorModeToolsScope>(Scope::GetCurrentScope()))
				{
					if (const TSharedPtr<FEditorModeTools> ModeTools = ModeToolsScope->ModeTools.Pin())
					{
						if (const UTypedElementSelectionSet* SelectionSet = ModeTools->GetEditorSelectionSet())
						{
							return SelectionSet->GetNameForTedsIntegration();
						}
					}
				}
			}
			return NAME_None;
		}
		
		// SPREADSHEET DELEGATES
		
		void GetEntityPropertySources(const UE::Editor::DataStorage::ICoreProvider& DataStorage,
			UE::Editor::DataStorage::RowHandle Row, UE::Editor::DataStorage::RowHandle EditingScopeRow, TArray<FTedsPropertySource>& OutSources)
		{
			using namespace UE::Editor::DataStorage;

			if (verse::entity* Entity = ResolveRowEntity(DataStorage, Row))
			{
				OutSources.Add(FTedsPropertySource
				{
					.Token = NAME_None,
					.Label = FText::GetEmpty(),
					.Object = Entity
				});

				FClassViewerModule& ClassViewerModule = FModuleManager::LoadModuleChecked<FClassViewerModule>("ClassViewer");
				const TSharedPtr<IClassViewerFilter>& GlobalClassFilter = ClassViewerModule.GetGlobalClassViewerFilter();
				const TSharedRef<FClassViewerFilterFuncs> ClassFilterFuncs = ClassViewerModule.CreateFilterFuncs();

				TArray<TNonNullPtr<verse::component>> EntityComponents;
				Entity->GetComponents(EntityComponents);
				for (TNonNullPtr<verse::component> ComponentPtr : EntityComponents)
				{
					verse::component* Component = ComponentPtr;
					if (IsComponentVisible(DataStorage, EditingScopeRow, GlobalClassFilter, ClassFilterFuncs, *Component))
					{
						const TSubclassOf<verse::component> KeyType = Component->GetComponentKeyType();
						const UClass* TokenClass = KeyType ? KeyType.Get() : Component->GetClass();
						if (TokenClass)
						{
							OutSources.Add(FTedsPropertySource
							{
								.Token = FName(*TokenClass->GetPathName()),
								.Label = Component->GetClass()->GetDisplayNameText(),
								.Object = Component
							});
						}
					}
				}
			}
		}
		
		bool IsEntityPropertyVisible(const FTedsPropertySource& Source, const FProperty& Property,
			TConstArrayView<const FProperty*> ParentProperties, UE::Editor::DataStorage::RowHandle EditingScopeRow)
		{
			using namespace UE::Editor::DataStorage;
			
			const FEntityEditorModule& EntityEditorModule = FModuleManager::LoadModuleChecked<FEntityEditorModule>("EntityEditor");
			const UStruct* OwnerStruct = Property.GetOwnerStruct();
			if (const UVerseClass* OwnerVerseClass = Cast<UVerseClass>(OwnerStruct))
			{
				if (OwnerVerseClass->IsEpicInternal() && !EntityEditorModule.IsClassExemptFromInternalFilters(OwnerVerseClass))
				{
					return false;
				}
			}

			if (const FVersePropertyMetadata* Metadata = FindVersePropertyMetadata(Property))
			{
				const TOptional<EVerseAccessLevel> Access = Metadata->AccessSpecifier.GetAccess();
				if (Access.IsSet() && *Access == EVerseAccessLevel::EpicInternal)
				{
					return false;
				}
			}
			
			if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
			{
				const RowHandle OwnerRow = Storage->LookupMappedRow(ICompatibilityProvider::ObjectMappingDomain, FMapKey(Source.Object.Get()));
				const RowHandle ScopeVprRow = UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*Storage, EditingScopeRow, OwnerRow);
				if (!CanAccessObjectPropertyFromScope(*Storage, ScopeVprRow, Source.Object.Get(), ParentProperties, Property, EVerseAccessVerb::Read))
				{
					return false;
				}
			}

			return true;
		}
		
		bool IsEntityPropertyAccessible(UE::Editor::DataStorage::RowHandle OwnerRow, const FProperty& Property,
			TConstArrayView<const FProperty*> ParentProperties, UE::Editor::DataStorage::ECellAccess Verb,
			UE::Editor::DataStorage::RowHandle EditingScopeRow)
		{
			using namespace UE::Editor::DataStorage;
			if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName); Storage && Storage->IsRowAvailable(OwnerRow))
			{
				if (const FTypedElementUObjectColumn* ObjectColumn = Storage->GetColumn<FTypedElementUObjectColumn>(OwnerRow))
				{
					if (UObject* Object = ObjectColumn->Object.Get())
					{
						if (Verb == ECellAccess::Write && Property.GetOwnerStruct() == FTypedElementLabelColumn::StaticStruct())
						{
							if (const verse::entity* Entity = Cast<verse::entity>(Object))
							{
								if (!UE::SceneGraphUtil::CanRenameEntity(Entity))
								{
									return false;
								}
							}
						}

						const RowHandle ScopeVprRow = UE::SceneGraphEditorUtil::ResolveEditingScopeVerseRow(*Storage, EditingScopeRow, OwnerRow);
						const EVerseAccessVerb VerseVerb = Verb == ECellAccess::Write ? EVerseAccessVerb::Write : EVerseAccessVerb::Read;
						return CanAccessObjectPropertyFromScope(*Storage, ScopeVprRow, Object, ParentProperties, Property, VerseVerb);
					}
				}
			}
			return true;
		}
		
		bool ResolveEntityCellOwnerAndProperty(const UE::Editor::DataStorage::ICoreProvider& DataStorage,
			UE::Editor::DataStorage::RowHandle Row, FName SourceToken, const TArray<FName>& PropertyPath,
			UE::Editor::DataStorage::RowHandle EditingScopeRow, UE::Editor::DataStorage::FTedsCellOwnerAndProperty& OutResult)
		{
			using namespace UE::Editor::DataStorage;

			TArray<FTedsPropertySource> Sources;
			GetEntityPropertySources(DataStorage, Row, EditingScopeRow, Sources);

			UObject* Object = nullptr;
			for (const FTedsPropertySource& Source : Sources)
			{
				if (Source.Token == SourceToken)
				{
					Object = Source.Object.Get();
					break;
				}
			}

			TArray<const FProperty*> PropertyChain;
			FTedsObjectPropertyValue::GetPropertyChain(Object, PropertyPath, PropertyChain);
			OutResult.Property = PropertyChain.IsEmpty() ? nullptr : PropertyChain.Last();
			if (!OutResult.Property)
			{
				return false;
			}

			PropertyChain.Pop();
			OutResult.ParentProperties = MoveTemp(PropertyChain);

			if (const FTypedElementUObjectColumn* ObjectColumn = DataStorage.GetColumn<FTypedElementUObjectColumn>(Row))
			{
				if (ObjectColumn->Object.Get() == Object)
				{
					OutResult.OwnerRow = Row;
					return true;
				}
			}
			if (const ICompatibilityProvider* Compatibility = GetDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName))
			{
				OutResult.OwnerRow = Compatibility->FindRowWithCompatibleObject(Object);
			}
			return OutResult.OwnerRow != InvalidRowHandle;
		}

		void OpenSpreadsheetForSelectedEntities(FName SelectionSet, UE::Editor::DataStorage::RowHandle EditingScopeRow)
		{
			using namespace UE::Editor::DataStorage;

			FRowHandleArray Rows;
			UE::SceneGraphEditorUtil::ForEachSelectedEntityInTEDS(
				[&Rows](TNotNull<verse::entity*> Entity, RowHandle Row)
				{
					if (Row != InvalidRowHandle)
					{
						Rows.Add(Row);
					}
				},
				SelectionSet);

			if (!Rows.IsEmpty())
			{
				const int32 EntityCount = Rows.Num();
				// Make it so you can't paste over the labels since it will wipe the GUID off the label
				TSharedRef<FColumnMetaData> LabelMetaData = MakeShared<FColumnMetaData>(FTypedElementLabelColumn::StaticStruct(),
					FColumnMetaData::EFlags::IsMutable);
				LabelMetaData->AddImmutableData(SpreadsheetCellPasteableMetaDataName, false);
				TSharedRef<FColumnMetaData> UnsavedMetaData = MakeShared<FColumnMetaData>(FTedsPrimaryPackageObjectTag::StaticStruct(),
					FColumnMetaData::EFlags::None);
				UnsavedMetaData->AddImmutableData(SpreadsheetCellSelectableMetaDataName, false);

				TSharedRef<FTedsStableRowSoftObjectPathNode> RowNode = MakeShared<FTedsStableRowSoftObjectPathNode>(Rows.GetRows());
				TSharedRef<SDockTab> MajorTab = SNew(SDockTab)
					.TabRole(ETabRole::MajorTab)
					.Label(FText::Format(LOCTEXT("EntitySpreadsheetTabLabel", "Bulk Entity Editor ({0})"), FText::AsNumber(EntityCount)));

				MajorTab->SetTabIcon(FAppStyle::GetBrush("DetailsView.EditRawProperties"));

				FGlobalTabmanager::Get()->InsertNewDocumentTab(TEXT("StandaloneToolkit"), FTabManager::FLiveTabSearch(), MajorTab);
				const TSharedRef<FTabManager> TabManager = FGlobalTabmanager::Get()->NewTabManager(MajorTab);
				const TSharedRef<STedsSpreadsheetWorkspace> Workspace =
					SNew(STedsSpreadsheetWorkspace)
						.SpreadsheetIdentifier(TEXT("EntitySpreadsheet"))
						.QueryStack(RowNode)
						.Columns({ FTedsPrimaryPackageObjectTag::StaticStruct(), FTypedElementLabelColumn::StaticStruct(), 
							FEntityTag::StaticStruct() })
						.PrimaryColumn(FTypedElementLabelColumn::StaticStruct())
						.ColumnMetaData({ LabelMetaData, UnsavedMetaData })
						.ListSelectionMode(ESelectionMode::Multi)
						.GetPropertySources_Lambda([EditingScopeRow](const ICoreProvider& DataStorage, RowHandle Row, TArray<FTedsPropertySource>& OutSources)
						{
							GetEntityPropertySources(DataStorage, Row, EditingScopeRow, OutSources);
						})
						.IsPropertyVisible_Lambda([EditingScopeRow](const FTedsPropertySource& Source, const FProperty& Property, TConstArrayView<const FProperty*> ParentProperties)
						{
							return IsEntityPropertyVisible(Source, Property, ParentProperties, EditingScopeRow);
						})
						.CellAccessibilityDelegate_Lambda([EditingScopeRow](RowHandle OwnerRow, const FProperty& Property,
							TConstArrayView<const FProperty*> ParentProperties, ECellAccess Verb)
						{
							return IsEntityPropertyAccessible(OwnerRow, Property, ParentProperties, Verb, EditingScopeRow);
						})
						.ResolveCellOwnerAndProperty_Lambda([EditingScopeRow](const ICoreProvider& DataStorage, RowHandle Row,
							FName SourceToken, const TArray<FName>& PropertyPath, FTedsCellOwnerAndProperty& OutResult)
						{
							return ResolveEntityCellOwnerAndProperty(DataStorage, Row, SourceToken, PropertyPath, EditingScopeRow, OutResult);
						})
						.EmptyRowsMessage(LOCTEXT("EntitySpreadsheetEmpty", "No entities to show."))
						.TabManager(TabManager);
				MajorTab->SetContent(Workspace);

				// Force a refresh on a Verse recompile
				const TWeakPtr<STedsSpreadsheetWorkspace> WeakWorkspace = Workspace;
				const FDelegateHandle VerseRecompileHandle = UE::VersePathRegistry::FVersePathRegistry::Get().OnRegistryUpdated().AddLambda(
					[WeakWorkspace](const UE::VersePathRegistry::FRegistryEvents&)
					{
						if (const TSharedPtr<STedsSpreadsheetWorkspace> PinnedWorkspace = WeakWorkspace.Pin())
						{
							PinnedWorkspace->RequestForceRefresh();
						}
					});
				// The rows belong to the current world, so close the tab when it goes away
				const TWeakPtr<SDockTab> WeakTab = MajorTab;
				const FDelegateHandle MapChangeHandle = FEditorDelegates::MapChange.AddLambda(
					[WeakTab](uint32 MapChangeFlags)
					{
						if (MapChangeFlags & (MapChangeEventFlags::NewMap | MapChangeEventFlags::WorldTornDown))
						{
							if (const TSharedPtr<SDockTab> Tab = WeakTab.Pin())
							{
								Tab->RequestCloseTab();
							}
						}
					});
				MajorTab->SetOnTabClosed(SDockTab::FOnTabClosedCallback::CreateLambda(
					[VerseRecompileHandle, MapChangeHandle](TSharedRef<SDockTab> ClosedTab)
					{
						UE::VersePathRegistry::FVersePathRegistry::Get().OnRegistryUpdated().Remove(VerseRecompileHandle);
						FEditorDelegates::MapChange.Remove(MapChangeHandle);
						Private::OpenSpreadsheetTabs.RemoveAll([&ClosedTab](const Private::FOpenSpreadsheetTab& OpenTab)
							{
								const TSharedPtr<SDockTab> Tab = OpenTab.Tab.Pin();
								return !Tab.IsValid() || Tab == ClosedTab;
							});
					}));
				OpenSpreadsheetTabs.Add(Private::FOpenSpreadsheetTab{
					.Tab = MajorTab, .VerseRecompileHandle = VerseRecompileHandle, .MapChangeHandle = MapChangeHandle });
			}
		}
	}

	void FEntitySpreadsheetMenu::RegisterContextMenu()
	{
		FToolMenuOwnerScoped OwnerScoped(this);

		if (UToolMenus* const ToolMenus = UToolMenus::Get(); ensure(ToolMenus))
		{
			FNewToolMenuDelegate SectionBuilder = FNewToolMenuDelegate::CreateLambda([](UToolMenu* InMenu)
			{
				// The spreadsheet edits the selection, so skip asset editors that aren't open for Edit
				if (const UAssetEditorToolkitMenuContext* ToolkitMenuContext = InMenu->FindContext<UAssetEditorToolkitMenuContext>())
				{
					const TSharedPtr<FAssetEditorToolkit> Toolkit = ToolkitMenuContext->Toolkit.Pin();
					if (Toolkit && Toolkit->GetOpenMethod() != EAssetOpenMethod::Edit)
					{
						return;
					}
				}

				const FName SelectionSet = Private::ResolveCurrentSelectionSet();
				if (CVarShowEntitySpreadsheetMenu.GetValueOnAnyThread() && UE::SceneGraphEditorUtil::IsSomeEntitySelectedInTEDS(SelectionSet) &&
					!UE::SceneGraphEditorUtil::IsSomeNonEntitySelectedInTEDS(SelectionSet))
				{
					FToolMenuSection& Section = InMenu->FindOrAddSection("BulkEdit", LOCTEXT("BulkEditHeading", "Bulk Editing"));

					const UE::Editor::DataStorage::RowHandle EditingScopeRow = UE::Editor::DataStorage::Scope::GetCurrentScope();

					Section.AddMenuEntry(
						"OpenBulkEntityEditor",
						LOCTEXT("OpenEntitySpreadsheetLabel", "Edit Selection in Spreadsheet"),
						LOCTEXT("OpenEntitySpreadsheetTooltip",
							"Open the selected entities in a spreadsheet, with a column per editable property on each entity and its components."),
						FSlateIcon(FAppStyle::GetAppStyleSetName(), "DetailsView.EditRawProperties"),
						FUIAction(FExecuteAction::CreateStatic(&Private::OpenSpreadsheetForSelectedEntities, SelectionSet, EditingScopeRow)));
				}
			});
			const FName MenuNames[] = { TEXT("LevelEditor.ActorContextMenu"), TEXT("TedsOutlinerContextMenu"), TEXT("EntityPrefabEditor.ContextMenu") };

			for (const FName& MenuName : MenuNames)
			{
				if (UToolMenu* Menu = ToolMenus->ExtendMenu(MenuName))
				{
					Menu->AddDynamicSection("EntitySpreadsheetDynamic", SectionBuilder);
				}
			}
		}
	}

	void FEntitySpreadsheetMenu::UnregisterContextMenu()
	{
		Private::CloseAllSpreadsheetTabs();
		UToolMenus::UnregisterOwner(this);
	}
}

#undef LOCTEXT_NAMESPACE
