// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlaceholderFixupWidgets.h"

#include "Blueprint/BlueprintSupport.h"
#include "Columns/SlateHeaderColumns.h"
#include "Containers/Ticker.h"
#include "Context/TedsPickerContextUtil.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "Elements/Columns/TedsTypeInfoColumns.h"
#include "Elements/Columns/TedsVersePathRegistryColumns.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementQueryContext.h"
#include "Elements/Framework/TypedElementRowHandleArray.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Elements/Framework/TypedElementSorter.h"
#include "Elements/Interfaces/TypedElementDataStorageCompatibilityInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityNameHelpers.h"
#include "EntityPrefab.h"
#include "EntityTypedElementSupport.h"
#include "Factories/TedsEditorHierarchyFactory.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "InstanceDataObjectFixupDataStorageFactory.h"
#include "LevelEditorSubsystem.h"
#include "LevelEntity.h"
#include "Misc/MessageDialog.h"
#include "Misc/NotNull.h"
#include "ObjectTools.h"
#include "SceneGraphUtil.h"
#include "Settings/EditorStyleSettings.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateColor.h"
#include "Styling/SlateIconFinder.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "TedsQueryNode.h"
#include "TedsRowArrayNode.h"
#include "TedsRowFilterNode.h"
#include "TedsRowQueryResultsNode.h"
#include "TedsTableViewerUtils.h"
#include "Toolkits/AssetEditorToolkit.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"
#include "VerseVM/VVMNames.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SEverythingPicker.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Text/STextBlock.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PlaceholderFixupWidgets)

#define LOCTEXT_NAMESPACE "PlaceholderFixupWidgets"

namespace UE::InstanceDataObjectFixupTool::Placeholders::Private
{
	using namespace UE::Editor::DataStorage;

	// Resolves the row representing a placeholder's logical parent/owner.
	// For entity and component placeholders, this returns its parent row in the EditorObjectHierarchy.
	// For subobject placeholders, this returns the row of the nearest verse::component up it's outer chain, if any.
	// Returns the row itself if none of the above cases apply and a parent row can't be resolved.
	RowHandle ResolvePlaceholderParentRow(const ICoreProvider& Storage, RowHandle Row)
	{
		if (!Storage.HasColumns<FTypedElementPropertyBagPlaceholderTag>(Row))
		{
			return Row;
		}

		const FHierarchyHandle EditorObjectHierarchy =
			Storage.FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName);
		if (Storage.IsValidHierarchyHandle(EditorObjectHierarchy))
		{
			const RowHandle ParentRow = Storage.GetParentRow(EditorObjectHierarchy, Row);
			if (Storage.IsRowAvailable(ParentRow))
			{
				return ParentRow;
			}
		}

		if (const FTypedElementUObjectColumn* ObjectColumn = Storage.GetColumn<FTypedElementUObjectColumn>(Row))
		{
			if (UObject* PlaceholderObject = ObjectColumn->Object.Get())
			{
				if (verse::component* OwningComponent = PlaceholderObject->GetTypedOuter<verse::component>())
				{
					const RowHandle ComponentRow = Storage.LookupMappedRow(
						ICompatibilityProvider::ObjectMappingDomain,
						FMapKeyView(OwningComponent));
					if (Storage.IsRowAvailable(ComponentRow))
					{
						return ComponentRow;
					}
				}
			}
		}

		return Row;
	}

	class FPlaceholderFixupRowLabelSorter final 
		: public TCachingColumnSorterInterface<FColumnSorterInterface::ESortType::HybridSort, FPlaceholderFixupRowLabelScratch>
	{
	public:
		virtual FText GetShortName() const override { return LOCTEXT("InstanceDataObjectFixupRowLabelSorter", "IDO Fixup Row Label Sorter"); }
		virtual FName GetIdentifier() const override { return "InstanceDataObjectFixupTool.RowLabel"; }
	protected:
		virtual void OnCacheScratch(const ICoreProvider& Storage, RowHandle Row, FPlaceholderFixupRowLabelScratch& OutScratch) const override
		{
			FString Label;
			if (ExtractLabel(Storage, Row, Label))
			{
				OutScratch.SortKey = Label;
			}
		}
		
		virtual FPrefixInfo OnCalculatePrefix(const ICoreProvider& Storage, RowHandle Row, 
			const FPlaceholderFixupRowLabelScratch& Scratch, uint32 ByteIndex) const override
		{
			return !Scratch.SortKey.IsEmpty() ? 
				CreateSortPrefix(ByteIndex, TSortStringView(FSortCaseInsensitive{}, Scratch.SortKey))
				: FPrefixInfo{};
		}
		
		virtual int32 OnCompare(const ICoreProvider& Storage, RowHandle Left, const FPlaceholderFixupRowLabelScratch& LeftScratch, 
			RowHandle Right, const FPlaceholderFixupRowLabelScratch& RightScratch) const override
		{
			const bool bLeftFound = !LeftScratch.SortKey.IsEmpty();
			const bool bRightFound = !RightScratch.SortKey.IsEmpty();

			return (bLeftFound && bRightFound)
				? LeftScratch.SortKey.Compare(RightScratch.SortKey, ESearchCase::IgnoreCase)
				: (static_cast<int32>(bRightFound) - static_cast<int32>(bLeftFound));
		}

	private:
		bool ExtractLabel(const ICoreProvider& Storage, RowHandle Row, FString& OutLabel) const
		{
			// Placeholder rows sort by object path, which follows their breadcrumb trail.
			if (Storage.HasColumns<FTypedElementPropertyBagPlaceholderTag>(Row))
			{
				if (const FTypedElementUObjectColumn* ObjectColumn = Storage.GetColumn<FTypedElementUObjectColumn>(Row))
				{
					if (const UObject* PlaceholderObject = ObjectColumn->Object.Get())
					{
						OutLabel = PlaceholderObject->GetPathName();
						return true;
					}
				}
			}
			// Placeholder class type rows sort by their class name.
			else if (const FTypedElementClassTypeInfoColumn* ClassTypeInfo = Storage.GetColumn<FTypedElementClassTypeInfoColumn>(Row))
			{
				if (const UClass* PlaceholderClass = ClassTypeInfo->TypeInfo.Get())
				{
					OutLabel = PlaceholderClass->GetName();
					return true;
				}
			}

			return false;
		}
	};

	FText GetLabelName(const FString& Label)
	{
		UE::EntityNameHelpers::FUniversallyUniqueObjectNameResult Result;
		return UE::EntityNameHelpers::IsUniversallyUniqueObjectName(FName(Label), &Result)
			? FText::FromString(Label.Left(Result.SuffixIndex))
			: FText::FromString(Label);
	}

	FText GetLabelSuffix(const FString& Label)
	{
		UE::EntityNameHelpers::FUniversallyUniqueObjectNameResult Result;
		return UE::EntityNameHelpers::IsUniversallyUniqueObjectName(FName(Label), &Result)
			? FText::FromString(Label.RightChop(Result.SuffixIndex))
			: FText::GetEmpty();
	}

	// One element of a placeholder row's owner chain breadcrumb trail.
	struct FOwnerChainBreadcrumbElement
	{
		// Set if the object in the owner chain has a corresponding row in TEDS.
		RowHandle Row = InvalidRowHandle;
		// Set if the object in the owner chain has no row in TEDS; unused when Row is valid.
		FString StaticLabel;
		const FSlateBrush* Icon = nullptr;
	};

	// Builds a breadcrumb trail for the placeholder row's owner chain from the top down:
	// The trail starts from a level or prefab as root element and ends at the nearest owning entity or component.
	TArray<FOwnerChainBreadcrumbElement> BuildOwnerBreadcrumbTrail(ICoreProvider& DataStorage, RowHandle PlaceholderRow)
	{
		const FTypedElementUObjectColumn* ObjectColumn = DataStorage.GetColumn<FTypedElementUObjectColumn>(PlaceholderRow);
		UObject* PlaceholderObject = ObjectColumn ? ObjectColumn->Object.Get() : nullptr;
		if (!IsValid(PlaceholderObject))
		{
			return {};
		}

		TArray<const UObject*> OwnerChainFromBottomUp;

		verse::entity* OwningEntity = nullptr;
		if (verse::entity* PlaceholderEntity = Cast<verse::entity>(PlaceholderObject))
		{
			OwningEntity = PlaceholderEntity->GetParentNative();
		}
		else if (verse::component* PlaceholderComponent = Cast<verse::component>(PlaceholderObject))
		{
			OwningEntity = PlaceholderComponent->GetEntity();
		}
		else if (verse::component* OwningComponent = PlaceholderObject->GetTypedOuter<verse::component>())
		{
			OwningEntity = OwningComponent->GetEntity();

			OwnerChainFromBottomUp.Add(OwningComponent);
		}

		if (!IsValid(OwningEntity))
		{
			return {};
		}	

		for (verse::entity* CurrentEntity = OwningEntity; IsValid(CurrentEntity); CurrentEntity = CurrentEntity->GetParentNative())
		{
			if (UE::SceneGraphUtil::IsPrefabRoot(CurrentEntity))
			{
				if (const UEntityPrefab* Prefab = UE::SceneGraphUtil::GetPrefab(CurrentEntity))
				{
					OwnerChainFromBottomUp.Add(Prefab);
				}
				break;
			}
			
			if (CurrentEntity->IsRootEntity())
			{
				if (const ALevelEntity* LevelEntityActor = ALevelEntity::GetLevelEntityActor(CurrentEntity))
				{
					if (const UWorld* World = LevelEntityActor->GetTypedOuter<UWorld>())
					{
						OwnerChainFromBottomUp.Add(World);
					}
				}
				break;
			}

			OwnerChainFromBottomUp.Add(CurrentEntity);
		}

		const auto GetStaticLabel = [](TNotNull<const UObject*> Object) -> FString
		{
			if (Object->IsA<verse::component>() || Object->IsA<verse::entity>())
			{
				return Object->GetClass()->GetDisplayNameText().ToString();
			}
			return ::Verse::Names::UEPropToVerseName(Object->GetFName());
		};

		const auto MakeBreadcrumbElement = [&DataStorage, GetStaticLabel](const UObject* Object) -> FOwnerChainBreadcrumbElement
		{
			const RowHandle ObjectRow = DataStorage.LookupMappedRow(
				ICompatibilityProvider::ObjectMappingDomain, FMapKeyView(Object));

			if (DataStorage.IsRowAvailable(ObjectRow))
			{
				return FOwnerChainBreadcrumbElement
				{
					.Row = ObjectRow,
					.Icon = TableViewerUtils::GetIconForRow(&DataStorage, ObjectRow)
				};
			}
			return FOwnerChainBreadcrumbElement
			{
				.StaticLabel = GetStaticLabel(Object),
				.Icon = FSlateIconFinder::FindIconBrushForClass(Object->GetClass())
			};
		};

		TArray<FOwnerChainBreadcrumbElement> BreadcrumbTrail;
		BreadcrumbTrail.Reserve(OwnerChainFromBottomUp.Num());

		for (int32 Index = OwnerChainFromBottomUp.Num() - 1; Index >= 0; --Index)
		{
			BreadcrumbTrail.Add(MakeBreadcrumbElement(OwnerChainFromBottomUp[Index]));
		}

		return BreadcrumbTrail;
	}

	void DeleteSubobjectPlaceholders(
		ICoreProvider& DataStorage,
		ICompatibilityProvider& Compatibility,
		const TArray<RowHandle>& PlaceholderRows)
	{
		TArray<UObject*> Placeholders;
		Placeholders.Reserve(PlaceholderRows.Num());
		for (const RowHandle PlaceholderRow : PlaceholderRows)
		{
			const FTypedElementUObjectColumn* ObjectColumn =
				DataStorage.GetColumn<FTypedElementUObjectColumn>(PlaceholderRow);
			if (UObject* Placeholder = ObjectColumn ? ObjectColumn->Object.Get() : nullptr)
			{
				Placeholders.Add(Placeholder);
			}
		}
		if (Placeholders.IsEmpty())
		{
			return;
		}

		// Null every reference to the placeholders that the engine knows about, including open details panels and the
		// property-bag IDO side-table (ReassociateObjects). One scan for the whole batch.
		ObjectTools::ForceReplaceReferences(/*ObjectToReplaceWith*/ nullptr, Placeholders);

		for (UObject* Placeholder : Placeholders)
		{
			// Drop the TEDS row immediately; the post-GC sweep would also clean it up, but that would leave a stale row until then.
			Compatibility.RemoveCompatibleObject(Placeholder);

			Placeholder->MarkAsGarbage();
		}
	}

	void DeleteEntityPlaceholders(
		ICoreProvider& DataStorage,
		ICompatibilityProvider& Compatibility,
		const TArray<RowHandle>& PlaceholderRows)
	{
		for (const RowHandle PlaceholderRow : PlaceholderRows)
		{
			const FTypedElementUObjectColumn* ObjectColumn =
				DataStorage.GetColumn<FTypedElementUObjectColumn>(PlaceholderRow);
			verse::entity* EntityPlaceholder = ObjectColumn ? Cast<verse::entity>(ObjectColumn->Object.Get()) : nullptr;
			verse::entity* OwningEntity = EntityPlaceholder ? EntityPlaceholder->GetParentNative() : nullptr;
			if (!OwningEntity)
			{
				continue;
			}

			UE::SceneGraphAPI::RemoveOwnedEntity(OwningEntity, EntityPlaceholder);

			if (ALevelEntity* LevelEntityActor = ALevelEntity::GetLevelEntityActor(OwningEntity))
			{
				LevelEntityActor->DestroyEntity(EntityPlaceholder);
			}
			else
			{
				// No level context (e.g. prefab-CDO-owned placeholder).

				// Drop the TEDS row immediately; the post-GC sweep would also clean it up, but that would leave a stale row until then.
				Compatibility.RemoveCompatibleObject(EntityPlaceholder);
				
				EntityPlaceholder->MarkAsGarbage();
			}
		}
	}

	void DeleteComponentPlaceholders(ICoreProvider& DataStorage, const TArray<RowHandle>& PlaceholderRows)
	{
		for (const RowHandle PlaceholderRow : PlaceholderRows)
		{
			const FTypedElementUObjectColumn* ObjectColumn =
				DataStorage.GetColumn<FTypedElementUObjectColumn>(PlaceholderRow);
			verse::component* ComponentPlaceholder = ObjectColumn ? Cast<verse::component>(ObjectColumn->Object.Get()) : nullptr;
			verse::entity* OwningEntity = ComponentPlaceholder ? ComponentPlaceholder->GetEntity() : nullptr;
			if (OwningEntity)
			{
				UE::SceneGraphAPI::DestroyComponent(OwningEntity, ComponentPlaceholder);
			}			
		}
	}

	void DeleteAllPlaceholdersOfType(
		ICoreProvider& DataStorage,
		FHierarchyHandle PlaceholderFixupHierarchy,
		RowHandle ClassTypeRow,
		TNotNull<const UClass*> PlaceholderClass)
	{
		ICompatibilityProvider* Compatibility =
			GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
		if (!Compatibility)
		{
			return;
		}

		TArray<RowHandle> PlaceholderRows;
		DataStorage.IterateChildren(PlaceholderFixupHierarchy, ClassTypeRow,
			[&PlaceholderRows](const ICoreProvider& /*Context*/, RowHandle Child) -> bool
			{
				PlaceholderRows.Add(Child);
				return true;
			});

		if (PlaceholderClass->IsChildOf<verse::entity>())
		{
			DeleteEntityPlaceholders(DataStorage, *Compatibility, PlaceholderRows);
		}
		else if (PlaceholderClass->IsChildOf<verse::component>())
		{
			DeleteComponentPlaceholders(DataStorage, PlaceholderRows);
		}
		else
		{
			DeleteSubobjectPlaceholders(DataStorage, *Compatibility, PlaceholderRows);
		}
	}

	// Counts the placeholders grouped under a class-type row (its children in the placeholder fixup hierarchy).
	int32 CountPlaceholdersOfType(
		ICoreProvider& DataStorage, FHierarchyHandle PlaceholderFixupHierarchy, RowHandle ClassTypeRow)
	{
		int32 ReferenceCount = 0;
		if (DataStorage.IsValidHierarchyHandle(PlaceholderFixupHierarchy))
		{
			DataStorage.IterateChildren(PlaceholderFixupHierarchy, ClassTypeRow,
				[&ReferenceCount](const ICoreProvider& /*Context*/, RowHandle /*Child*/) -> bool
				{
					++ReferenceCount;
					return true;
				});
		}
		return ReferenceCount;
	}

	// Counts the placeholder type rows that have one ore more children (placeholders) in the fixup hierarchy.
	uint32 CountPlaceholderTypeRows(ICoreProvider& DataStorage, FHierarchyHandle PlaceholderFixupHierarchy)
	{
		const UInstanceDataObjectFixupDataStorageFactory* Factory =
			DataStorage.FindFactory<UInstanceDataObjectFixupDataStorageFactory>();
		if (!Factory || !DataStorage.IsValidHierarchyHandle(PlaceholderFixupHierarchy))
		{
			return 0;
		}

		FRowHandleArray TypeRows;
		DataStorage.RunQuery(Factory->GetPlaceholderTypeRowsQueryHandle(),
			[&TypeRows](const FQueryDescription&, IDirectQueryContext& Context)
			{
				TypeRows.Append(Context.GetRowHandles());
			});

		uint32 TypeRowCount = 0;
		for (const RowHandle TypeRow : TypeRows.GetRows())
		{
			if (DataStorage.HasChildren(PlaceholderFixupHierarchy, TypeRow))
			{
				++TypeRowCount;
			}
		}

		return TypeRowCount;
	}

	void ConfirmAndDeleteAllPlaceholdersOfType(
		ICoreProvider& DataStorage,
		FHierarchyHandle PlaceholderFixupHierarchy,
		RowHandle ClassTypeRow)
	{
		const FTypedElementClassTypeInfoColumn* ClassTypeInfo = DataStorage.GetColumn<FTypedElementClassTypeInfoColumn>(ClassTypeRow);
		const UClass* PlaceholderClass = ClassTypeInfo ? ClassTypeInfo->TypeInfo.Get() : nullptr;
		if (!IsValid(PlaceholderClass))
		{
			return;
		}

		const int32 AffectedCount = CountPlaceholdersOfType(DataStorage, PlaceholderFixupHierarchy, ClassTypeRow);

		const FText Message = FText::Format(
			LOCTEXT("DeletePlaceholdersPrompt",
				"Delete {0} {0}|plural(one=reference,other=references) to '{1}'?\n\n"
				"This deletes every reference from the loaded assets and cannot be undone."),
			AffectedCount,
			FText::FromString(PlaceholderClass->GetName()));

		if (FMessageDialog::Open(EAppMsgType::YesNo, Message,
				LOCTEXT("DeletePlaceholdersTitle", "Delete Placeholders")) != EAppReturnType::Yes)
		{
			return;
		}

		DeleteAllPlaceholdersOfType(DataStorage, PlaceholderFixupHierarchy, ClassTypeRow, PlaceholderClass);
	}

	// Opens (or focuses) the prefab editor and selects the given component (if any) and the given entity.
	void NavigateToPlaceholderInPrefab(verse::entity* OwningEntity, verse::component* OwningComponent = nullptr)
	{
		UEntityPrefab* Prefab = UE::SceneGraphUtil::GetPrefab(OwningEntity);
		if (!Prefab)
		{
			return;
		}

		UAssetEditorSubsystem* AssetEditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
		if (!AssetEditorSubsystem)
		{
			return;
		}

		AssetEditorSubsystem->OpenEditorForAsset(Prefab);

		constexpr bool bFocusIfOpen = false;
		IAssetEditorInstance* EditorInstance = AssetEditorSubsystem->FindEditorForAsset(Prefab, bFocusIfOpen);
		if (!EditorInstance)
		{
			return;
		}

		UTypedElementSelectionSet* SelectionSet =
			static_cast<FAssetEditorToolkit*>(EditorInstance)->GetEditorModeManager().GetEditorSelectionSet();
		if (!SelectionSet)
		{
			return;
		}

		constexpr bool bAllowCreate = true;
		if (OwningComponent)
		{
			// Select the owning component first and then select the owning entity next tick.
			// The component selection will be preserved in the subobject editor and the entity will be selected in the outliner.
			// We do this because the user may have the "Show Components" filter turned off in the outliner.

			if (FTypedElementHandle ComponentHandle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(OwningComponent, bAllowCreate))
			{
				SelectionSet->SetSelection(TArray<FTypedElementHandle>{ ComponentHandle }, FTypedElementSelectionOptions());
			}

			if (FTypedElementHandle EntityHandle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(OwningEntity, bAllowCreate))
			{
				ExecuteOnGameThread(UE_SOURCE_LOCATION,
					[EntityHandle, WeakSelectionSet = TWeakObjectPtr<UTypedElementSelectionSet>(SelectionSet)]()
				{
					if (UTypedElementSelectionSet* PinnedSelectionSet = WeakSelectionSet.Get())
					{
						PinnedSelectionSet->SetSelection(TArray<FTypedElementHandle>{ EntityHandle }, FTypedElementSelectionOptions());
					}
				});
			}
		}
		else
		{
			if (FTypedElementHandle EntityHandle = UE::EntityTypedElementSupport::AcquireTypedElementHandle(OwningEntity, bAllowCreate))
			{
				SelectionSet->SetSelection(TArray<FTypedElementHandle>{ EntityHandle }, FTypedElementSelectionOptions());
			}
		}
	}

	// Selects a placeholder's owning component (if any) and owning entity in either the level editor or the prefab editor.
	void NavigateToPlaceholder(ICoreProvider& DataStorage, RowHandle PlaceholderRow)
	{
		const FTypedElementUObjectColumn* PlaceholderObjectColumn =
			DataStorage.GetColumn<FTypedElementUObjectColumn>(PlaceholderRow);
		if (!PlaceholderObjectColumn)
		{
			return;
		}

		UObject* PlaceholderObject = PlaceholderObjectColumn->Object.Get();
		if (!PlaceholderObject)
		{
			return;
		}

		verse::entity* OwningEntity = nullptr;
		verse::component* OwningComponent = nullptr;
		if (verse::entity* PlaceholderEntity = Cast<verse::entity>(PlaceholderObject))
		{
			OwningEntity = PlaceholderEntity;
		}
		else if (verse::component* PlaceholderComponent = Cast<verse::component>(PlaceholderObject))
		{
			OwningComponent = PlaceholderComponent;
			OwningEntity = PlaceholderComponent->GetEntity();
		}
		else if (OwningComponent = PlaceholderObject->GetTypedOuter<verse::component>(); OwningComponent != nullptr)
		{
			OwningEntity = OwningComponent->GetEntity();
		}

		if (!OwningEntity)
		{
			return;
		}

		// Prefab-asset (CDO-tree) owners can't be selected in the level editor — open the prefab editor and select there.
		if (OwningEntity->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
		{
			NavigateToPlaceholderInPrefab(OwningEntity, OwningComponent);
			return;
		}

		FGlobalTabmanager::Get()->TryInvokeTab(FTabId("LevelEditor"));

		// TODO: investigate a way to select the owning component (if any) in the level editor.

		const FTypedElementHandle EntityHandle = UE::EntityTypedElementSupport::GetEntitySelectionElement(OwningEntity);
		if (!EntityHandle)
		{
			return;
		}

		if (GEditor)
		{
			if (ULevelEditorSubsystem* LevelEditorSubsystem = GEditor->GetEditorSubsystem<ULevelEditorSubsystem>())
			{
				if (UTypedElementSelectionSet* SelectionSet = LevelEditorSubsystem->GetSelectionSet())
				{
					SelectionSet->SetSelection(TArray<FTypedElementHandle>{ EntityHandle }, FTypedElementSelectionOptions());
					SelectionSet->NotifyPendingChanges();
				}
			}			
		}		
	}

	void ReplaceAllPlaceholdersOfType(TNotNull<UClass*> PlaceholderClass, TNotNull<UClass*> PickedClass)
	{
		if (PlaceholderClass == PickedClass)
		{
			return;
		}

		// ReparentHierarchies leaves a clean package clean, so dirty the affected packages after the call.
		TSet<UPackage*> Packages;
		ForEachObjectOfClass(PlaceholderClass, [&Packages](const UObject* Placeholder)
		{
			Packages.Add(Placeholder->GetPackage());
		}, /*bIncludeDerivedClasses*/ true, RF_ClassDefaultObject, EInternalObjectFlags::Garbage);

		const TMap<UClass*, UClass*> OldClassToNewClass{ {PlaceholderClass, PickedClass} };
		FBlueprintSupport::ReparentHierarchies(OldClassToNewClass);

		for (UPackage* Package : Packages)
		{
			Package->MarkPackageDirty();
		}
	}

	void ConfirmAndReplaceAllPlaceholdersOfType(
		ICoreProvider& DataStorage,
		FHierarchyHandle PlaceholderFixupHierarchy,
		RowHandle ClassTypeRow,
		TNotNull<UClass*> PickedClass)
	{
		const FTypedElementClassTypeInfoColumn* ClassTypeInfo = DataStorage.GetColumn<FTypedElementClassTypeInfoColumn>(ClassTypeRow);
		const UClass* PlaceholderClass = ClassTypeInfo ? ClassTypeInfo->TypeInfo.Get() : nullptr;
		if (!IsValid(PlaceholderClass))
		{
			return;
		}

		const int32 AffectedCount = CountPlaceholdersOfType(DataStorage, PlaceholderFixupHierarchy, ClassTypeRow);

		const FText Message = FText::Format(
			LOCTEXT("ReplacePlaceholdersPrompt",
				"Replace {0} {0}|plural(one=reference,other=references) to '{1}' with '{2}'?\n\n"
				"This replaces every reference and cannot be undone."),
			AffectedCount,
			FText::FromString(PlaceholderClass->GetName()),
			FText::FromString(PickedClass->GetDisplayNameText().ToString()));		

		if (FMessageDialog::Open(EAppMsgType::YesNo, Message,
				LOCTEXT("ReplacePlaceholdersTitle", "Replace Placeholders")) != EAppReturnType::Yes)
		{
			return;
		}

		ReplaceAllPlaceholdersOfType(const_cast<UClass*>(PlaceholderClass), PickedClass);
	}

	TSharedRef<SWidget> MakeReplaceTypePicker(
		ICoreProvider& DataStorage, FHierarchyHandle PlaceholderFixupHierarchy, RowHandle ClassTypeRow)
	{
		const FTypedElementClassTypeInfoColumn* ClassTypeInfo = DataStorage.GetColumn<FTypedElementClassTypeInfoColumn>(ClassTypeRow);
		const UClass* PlaceholderClass = ClassTypeInfo ? ClassTypeInfo->TypeInfo.Get() : nullptr;
		UStruct* BaseType = IsValid(PlaceholderClass) ? PlaceholderClass->GetSuperStruct() : nullptr;
		if (!IsValid(BaseType))
		{
			return SNullWidget::NullWidget;
		}

		// TODO: Consider Verse access specifiers when filtering the types.

		TSharedRef<QueryStack::FQueryNode> QueryNode = MakeShared<QueryStack::FQueryNode>(
			DataStorage,
			Queries::Select()
			.Where()
				.All<FClassTypeInfoTag>()
				.None<FPlaceholderTypeTag, FVersePathIsAbstractTag>()
			.Compile());

		TSharedRef<QueryStack::FRowQueryResultsNode> QueryResultsNode = MakeShared<QueryStack::FRowQueryResultsNode>(
			DataStorage, QueryNode, QueryStack::FRowQueryResultsNode::ESyncActions::RefreshOnUpdate);

		TSharedPtr<QueryStack::IRowNode> FilterNode = MakeShared<QueryStack::FRowFilterNode>(&DataStorage, QueryResultsNode,
			[](Queries::TConstQueryContext<Queries::CurrentRowInfo> /*Context*/, const FTypedElementClassTypeInfoColumn& TypeInfoColumn)
			{
				const UClass* Class = TypeInfoColumn.TypeInfo.Get();
				return IsValid(Class) && !Class->HasAnyClassFlags(EClassFlags::CLASS_Hidden | EClassFlags::CLASS_Abstract);
			});

		return SNew(Picker::SEverythingPicker)
			.WidthOverride(400.f)
			.HeightOverride(400.f)
			+ Picker::SEverythingPicker::Context()
			.Label(LOCTEXT("ReplaceWithContext", "Replace With"))
			[
				SNew(Picker::STypeListContextView)
				.QueryStack(FilterNode)
				.BaseType(BaseType)
				.ShowBaseType(true)
				.SearchingEnabled(true)
				.OnSelectionChanged(Picker::FOnSelectionChanged::CreateLambda(
					[&DataStorage, PlaceholderFixupHierarchy, ClassTypeRow](RowHandle PickedRow, ESelectInfo::Type)
					{
						FSlateApplication::Get().DismissAllMenus();

						const FTypedElementClassTypeInfoColumn* TypeInfoColumn = DataStorage.GetColumn<FTypedElementClassTypeInfoColumn>(PickedRow);
						if (!TypeInfoColumn)
						{
							return;
						}

						UClass* PickedClass = const_cast<UClass*>(TypeInfoColumn->TypeInfo.Get());
						if (!IsValid(PickedClass))
						{
							return;
						}

						ConfirmAndReplaceAllPlaceholdersOfType(DataStorage, PlaceholderFixupHierarchy, ClassTypeRow, PickedClass);
					}))
			];
	}
}

FPlaceholderFixupRowLabelWidgetConstructor::FPlaceholderFixupRowLabelWidgetConstructor()
	: Super(StaticStruct())
{
}

FText FPlaceholderFixupRowLabelWidgetConstructor::CreateWidgetDisplayNameText(
	UE::Editor::DataStorage::ICoreProvider* /*DataStorage*/,
	UE::Editor::DataStorage::RowHandle /*Row*/) const
{
	return LOCTEXT("PlaceholderColumnDisplayName", "Errors");
}

TSharedPtr<SWidget> FPlaceholderFixupRowLabelWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* /*DataStorageUi*/,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& /*Arguments*/)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::InstanceDataObjectFixupTool::Placeholders::Private;

	const RowHandle LabelSourceRow = ResolvePlaceholderParentRow(*DataStorage, TargetRow);

	// Placeholder leaf rows render the owner chain as a breadcrumb trail from the level or prefab to the owning entity or component.
	if (DataStorage->HasColumns<FTypedElementPropertyBagPlaceholderTag>(TargetRow))
	{
		const TAttribute<FSlateColor> ForegroundColor = FSlateColor::UseForeground();
		const TOptional<ETextOverflowPolicy> OverflowPolicy = GetDefault<UEditorStyleSettings>()->bEnableMiddleEllipsis
			? ETextOverflowPolicy::MiddleEllipsis 
			: TOptional<ETextOverflowPolicy>();

		FAttributeBinder TargetBinder(TargetRow, DataStorage);

		const TAttribute<FText> PlaceholderPathTooltip = TargetBinder.BindData(
			&FTypedElementUObjectColumn::Object,
			[](const TWeakObjectPtr<UObject>& Object) -> FText
			{
				return FText::FromString(GetPathNameSafe(Object.Get()));
			});

		TArray<FOwnerChainBreadcrumbElement> BreadcrumbTrail = BuildOwnerBreadcrumbTrail(*DataStorage, TargetRow);
		if (BreadcrumbTrail.IsEmpty())
		{
			// Fall back to the resolved label source row as a single breadcrumb element.
			BreadcrumbTrail.Add(FOwnerChainBreadcrumbElement
			{
				.Row = LabelSourceRow,
				.Icon = TableViewerUtils::GetIconForRow(DataStorage, LabelSourceRow)
			});
		}

		const TSharedRef<SHorizontalBox> BreadcrumbBox = SNew(SHorizontalBox)
			.ToolTipText(PlaceholderPathTooltip);

		for (int32 ElementIndex = 0; ElementIndex < BreadcrumbTrail.Num(); ++ElementIndex)
		{
			const FOwnerChainBreadcrumbElement& Element = BreadcrumbTrail[ElementIndex];

			if (ElementIndex > 0)
			{
				BreadcrumbBox->AddSlot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(FMargin(2.f, 0.f))
					[
						SNew(SImage)
						.Image(FAppStyle::GetBrush("BreadcrumbTrail.Delimiter"))
					];
			}

			BreadcrumbBox->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SImage)
					.Image(Element.Icon)
					.ColorAndOpacity(ForegroundColor)
					.DesiredSizeOverride(FVector2D(16.f, 16.f))
				];
			BreadcrumbBox->AddSlot()
				.AutoWidth()
				[
					SNew(SSpacer)
					.Size(FVector2D(5.f, 0.f))
				];
			
			// Row-backed elements bind the label to the row (detects renames, etc...).
			// Elements without a row (e.g. terminal elements) render their static label.
			TAttribute<FText> NameText;
			TAttribute<FText> SuffixText;
			if (DataStorage->IsRowAvailable(Element.Row))
			{
				FAttributeBinder ElementBinder(Element.Row, DataStorage);
				NameText = ElementBinder.BindData(&FTypedElementLabelColumn::Label, &GetLabelName);
				SuffixText = ElementBinder.BindData(&FTypedElementLabelColumn::Label, &GetLabelSuffix);
			}
			else
			{
				NameText = GetLabelName(Element.StaticLabel);
				SuffixText = GetLabelSuffix(Element.StaticLabel);
			}

			// Grow coefficient 0 freezes each text slot at desired size so slack collects after the last
			// element rather than opening gaps between elements; the suffix's much larger shrink coefficient
			// makes every suffix ellipsize before any name as the column narrows.
			BreadcrumbBox->AddSlot()
				.FillContentWidth(0.f, 1.f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(NameText)
					.ColorAndOpacity(ForegroundColor)
					.OverflowPolicy(OverflowPolicy)
				];
			BreadcrumbBox->AddSlot()
				.FillContentWidth(0.f, 1000.f)
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(SuffixText)
					.OverflowPolicy(OverflowPolicy)
					.IsEnabled(false)
				];
		}

		return BreadcrumbBox;
	}
	else if (const FTypedElementClassTypeInfoColumn * ClassTypeInfo = DataStorage->GetColumn<FTypedElementClassTypeInfoColumn>(TargetRow))
	{
		// Placeholder class type rows render a 'Missing Class' label and a reference count text.
		if (const UClass* PlaceholderClass = ClassTypeInfo->TypeInfo.Get(); IsValid(PlaceholderClass))
		{
			const FText MissingClassLabel = FText::Format(
				LOCTEXT("MissingClassLabel", "Missing Class: {0}"),
				FText::FromString(PlaceholderClass->GetName()));

			// Reference count is a bound attribute so that it updates as placeholders of this type are added / removed.
			const FHierarchyHandle PlaceholderFixupHierarchy =
				DataStorage->FindHierarchyByName(UInstanceDataObjectFixupDataStorageFactory::PlaceholderFixupHierarchyName);
			const TAttribute<FText> ReferenceCountText = TAttribute<FText>::CreateLambda(
				[DataStorage, PlaceholderFixupHierarchy, TargetRow]()
				{
					return FText::Format(
						LOCTEXT("MissingClassReferenceCount",
							"{0} {0}|plural(one=reference,other=references) found across the loaded assets"),
						CountPlaceholdersOfType(*DataStorage, PlaceholderFixupHierarchy, TargetRow));
				});

			return SNew(SBox)
				.Padding(FMargin(0.f, 4.f))
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						SNew(SImage)
						.Image(FAppStyle::GetBrush("Icons.Error.Solid"))
						.DesiredSizeOverride(FVector2D(16.f, 16.f))
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SSpacer)
						.Size(FVector2D(8.f, 0.f))
					]
					+ SHorizontalBox::Slot()
					.FillWidth(1.f)
					.VAlign(VAlign_Center)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							SNew(STextBlock)
							.Text(MissingClassLabel)
							.ToolTipText(MissingClassLabel)
						]
						+ SVerticalBox::Slot()
						.AutoHeight()
						[
							SNew(STextBlock)
							.Text(ReferenceCountText)
							.ToolTipText(ReferenceCountText)
							.IsEnabled(false)
						]
					]
				];
		}
	}

	// The TargetRow is neither a placeholder row nor a placeholder class type row; this is unexpected.
	// Render the row's label rather than an empty cell to help identify it for investigation.
	FAttributeBinder Binder(LabelSourceRow, DataStorage);
	return SNew(STextBlock)
		.Text(Binder.BindText(&FTypedElementLabelColumn::Label));
}

TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> FPlaceholderFixupRowLabelWidgetConstructor::ConstructColumnSorters(
	UE::Editor::DataStorage::ICoreProvider* /*DataStorage*/,
	UE::Editor::DataStorage::IUiProvider* /*DataStorageUi*/,
	const UE::Editor::DataStorage::FMetaDataView& /*Arguments*/)
{
	using namespace UE::Editor::DataStorage;
	return TArray<TSharedPtr<const FColumnSorterInterface>>({ MakeShared<UE::InstanceDataObjectFixupTool::Placeholders::Private::FPlaceholderFixupRowLabelSorter>() });
}

FPlaceholderFixupActionButtonsWidgetConstructor::FPlaceholderFixupActionButtonsWidgetConstructor()
	: Super(StaticStruct())
{
}

FText FPlaceholderFixupActionButtonsWidgetConstructor::CreateWidgetDisplayNameText(
	UE::Editor::DataStorage::ICoreProvider* /*DataStorage*/,
	UE::Editor::DataStorage::RowHandle /*Row*/) const
{
	return LOCTEXT("ActionsColumnDisplayName", "Actions");
}

TSharedPtr<SWidget> FPlaceholderFixupActionButtonsWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* /*DataStorageUi*/,
	UE::Editor::DataStorage::RowHandle TargetRow,
	UE::Editor::DataStorage::RowHandle /*WidgetRow*/,
	const UE::Editor::DataStorage::FMetaDataView& /*Arguments*/)
{
	using namespace UE::Editor::DataStorage;

	if (DataStorage->HasColumns<FTypedElementPropertyBagPlaceholderTag>(TargetRow))
	{
		// Placeholder leaf rows get a navigate-to-placeholder button.

		return SNew(SBox)
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Center)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.ToolTipText(LOCTEXT("NavigateToPlaceholderTooltip", "Navigate to this placeholder"))
					.ContentPadding(0.f)
					.OnClicked_Lambda([DataStorage, TargetRow]()
					{
						UE::InstanceDataObjectFixupTool::Placeholders::Private::NavigateToPlaceholder(*DataStorage, TargetRow);
						return FReply::Handled();
					})
					[
						SNew(SImage)
						.Image(FAppStyle::GetBrush("Icons.BrowseContent"))
						.ColorAndOpacity(FSlateColor::UseForeground())
						.DesiredSizeOverride(FVector2D(16.f, 16.f))
					]
				]
			];
	}
	else if (const FHierarchyHandle PlaceholderFixupHierarchy =
		DataStorage->FindHierarchyByName(UInstanceDataObjectFixupDataStorageFactory::PlaceholderFixupHierarchyName);
		DataStorage->IsValidHierarchyHandle(PlaceholderFixupHierarchy))
	{
		// Placeholder class type rows get the bulk actions: replace-all and delete-all for the type.

		return SNew(SBox)
			.HAlign(HAlign_Right)
			.VAlign(VAlign_Center)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SComboButton)
					.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButton")
					.HasDownArrow(false)
					.ContentPadding(0.f)
					.ToolTipText(LOCTEXT("ReplaceAllOfType", "Replace all placeholders of this type"))
					.OnGetMenuContent_Lambda([DataStorage, PlaceholderFixupHierarchy, TargetRow]()
					{
						return UE::InstanceDataObjectFixupTool::Placeholders::Private::MakeReplaceTypePicker(
							*DataStorage, PlaceholderFixupHierarchy, TargetRow);
					})
					.ButtonContent()
					[
						SNew(SImage)
						.Image(FAppStyle::GetBrush("Icons.Swap"))
						.ColorAndOpacity(FSlateColor::UseForeground())
						.DesiredSizeOverride(FVector2D(16.f, 16.f))
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(SButton)
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.ToolTipText(LOCTEXT("DeleteAllOfType", "Delete all placeholders of this type"))
					.ContentPadding(0.f)
					.OnClicked_Lambda([DataStorage, PlaceholderFixupHierarchy, TargetRow]()
					{
						UE::InstanceDataObjectFixupTool::Placeholders::Private::ConfirmAndDeleteAllPlaceholdersOfType(
							*DataStorage, PlaceholderFixupHierarchy, TargetRow);
						return FReply::Handled();
					})
					[
						SNew(SImage)
						.Image(FAppStyle::GetBrush("Icons.Delete"))
						.ColorAndOpacity(FSlateColor::UseForeground())
						.DesiredSizeOverride(FVector2D(16.f, 16.f))
					]
				]
			];
	}

	return SNullWidget::NullWidget;
}

TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> FPlaceholderFixupActionButtonsWidgetConstructor::ConstructColumnSorters(
	UE::Editor::DataStorage::ICoreProvider* /*DataStorage*/,
	UE::Editor::DataStorage::IUiProvider* /*DataStorageUi*/,
	const UE::Editor::DataStorage::FMetaDataView& /*Arguments*/)
{
	// No sortable data in the action-buttons column.
	return {};
}

FPlaceholderFixupActionButtonsHeaderWidgetConstructor::FPlaceholderFixupActionButtonsHeaderWidgetConstructor()
	: Super(StaticStruct())
{
}

TSharedPtr<SWidget> FPlaceholderFixupActionButtonsHeaderWidgetConstructor::CreateWidget(
	const UE::Editor::DataStorage::FMetaDataView& /*Arguments*/)
{
	return SNullWidget::NullWidget;
}

bool FPlaceholderFixupActionButtonsHeaderWidgetConstructor::FinalizeWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* /*DataStorageUi*/,
	UE::Editor::DataStorage::RowHandle Row,
	const TSharedPtr<SWidget>& /*Widget*/)
{
	DataStorage->AddColumn(Row, FHeaderWidgetSizeColumn
	{
		.ColumnSizeMode = EColumnSizeMode::Fixed,
		.Width = 48.0f
	});
	return true;
}

FPlaceholderFixupRowLabelHeaderWidgetConstructor::FPlaceholderFixupRowLabelHeaderWidgetConstructor()
	: Super(StaticStruct())
{
}

TSharedPtr<SWidget> FPlaceholderFixupRowLabelHeaderWidgetConstructor::CreateWidget(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* /*DataStorageUi*/,
	UE::Editor::DataStorage::RowHandle /*TargetRow*/,
	UE::Editor::DataStorage::RowHandle /*WidgetRow*/,
	const UE::Editor::DataStorage::FMetaDataView& /*Arguments*/)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::InstanceDataObjectFixupTool::Placeholders::Private;

	const FHierarchyHandle PlaceholderFixupHierarchy =
		DataStorage->FindHierarchyByName(UInstanceDataObjectFixupDataStorageFactory::PlaceholderFixupHierarchyName);

	const TAttribute<FText> HeaderText = TAttribute<FText>::CreateLambda(
		[DataStorage, PlaceholderFixupHierarchy]()
		{
			return FText::Format(
				LOCTEXT("PlaceholderColumnHeaderFormat", "Errors ({0})"),
				CountPlaceholderTypeRows(*DataStorage, PlaceholderFixupHierarchy));
		});

	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(0.f, 0.f, 4.f, 0.f)
		[
			SNew(SImage)
			.Image(FAppStyle::GetBrush("Icons.Alert.Solid"))
			.DesiredSizeOverride(FVector2D(16.f, 16.f))
		]
		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(HeaderText)
		];
}

TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> FPlaceholderFixupRowLabelHeaderWidgetConstructor::ConstructColumnSorters(
	UE::Editor::DataStorage::ICoreProvider* /*DataStorage*/,
	UE::Editor::DataStorage::IUiProvider* /*DataStorageUi*/,
	const UE::Editor::DataStorage::FMetaDataView& /*Arguments*/)
{
	// Header sorters take priority over cell sorters; return none so the cell's custom label sorter keeps driving sorting.
	return {};
}

#undef LOCTEXT_NAMESPACE
