// Copyright Epic Games, Inc. All Rights Reserved.

#include "TypedElementPrefabWidget.h"

#include "Columns/EntityIdentificationColumns.h"
#include "DataStorage/Features.h"
#include "Editor.h"
#include "Elements/Columns/TypedElementPackageColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementOverrideColumns.h"
#include "Elements/Columns/TypedElementSlateWidgetColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Engine/Blueprint.h"
#include "Entity.h"
#include "SceneGraphEditorUIUtil.h"
#include "SceneGraphEditorUtil.h"
#include "TedsTableViewerUtils.h"
#include "TedsTableViewerWidgetColumns.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Compatibility/SceneOutlinerTedsBridge.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Framework/TypedElementAttributeBinding.h"
#include "Elements/Framework/TypedElementDataStorageWidget.h"
#include "Widgets/Images/SLayeredImage.h"
#include "Widgets/Input/SHyperlink.h"
#include "Widgets/SBoxPanel.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(TypedElementPrefabWidget)

#define LOCTEXT_NAMESPACE "TypedElementPrefabWidget"


namespace TypedElementPrefabWidgetHelpers
{
	using namespace UE::Editor::DataStorage;

	UBlueprint* GetPrefabSuperclassBlueprint(TObjectPtr<const UClass> Prefab)
	{
		if (IsValid(Prefab))
		{
			if (const UClass* SuperClass = Prefab->GetSuperClass())
			{
				return UBlueprint::GetBlueprintFromClass(SuperClass);
			}
		}
		return nullptr;
	}

	// Similar to FTypeInfoWidgetSorter but handles "Prefab" and "component" text as shown in the row widget. 
	// Without this it would sort on "mesh_component", "transform_component", etc. while only "component" is shown in the widget.
	class FTypedElementPrefabWidgetSorter final : public FColumnSorterInterface
	{
	private:

		// Return same string as the visible text in FTypedElementPrefabWidgetConstructor::CreateWidget
		FString GetLabel(const ICoreProvider& DataStorage, RowHandle TargetRow) const
		{
			// We don't need to consider the root superclass case here since it won't be sorted against other rows
			if (const FPrefabColumn* PrefabColumn = DataStorage.GetColumn<FPrefabColumn>(TargetRow))
			{
				if (const UBlueprint* PrefabBlueprint = UBlueprint::GetBlueprintFromClass(PrefabColumn->Prefab))
				{
					return PrefabBlueprint->GetName();
				}
			}
			if (const FTypedElementTypeInfoDisplayOverrideColumn* DisplayOverride = DataStorage.GetColumn<FTypedElementTypeInfoDisplayOverrideColumn>(TargetRow))
			{
				return DisplayOverride->TypeDisplayName.ToString();
			}
 
			const FTypedElementClassTypeInfoColumn* const Column = DataStorage.GetColumn<FTypedElementClassTypeInfoColumn>(TargetRow);
			if (Column)
			{
				if (TObjectPtr<const UClass> TypeInfoPtr = Column->TypeInfo.Get())
				{
					return TypeInfoPtr->GetDisplayNameText().ToString();
				}
			}

			return FString("");
		}

		virtual ESortType GetSortType() const override
		{
			return FColumnSorterInterface::ESortType::HybridSort;
		}

		virtual FText GetShortName() const override
		{
			return LOCTEXT("FTypedElementPrefabWidgetSorter", "PrefabSorter");
		}

		virtual FName GetIdentifier() const override
		{
			return "EntityEditor.Prefab";
		}

		virtual int32 Compare(const ICoreProvider& Storage, RowHandle Left, RowHandle Right) const override
		{
			const FString LeftString = GetLabel(Storage, Left);
			const FString RightString = GetLabel(Storage, Right);
			return FCString::Strcmp(*LeftString, *RightString);
		}

		virtual FPrefixInfo CalculatePrefix(const ICoreProvider& Storage, RowHandle Row, uint32 ByteIndex) const override
		{
			const FString LabelString = GetLabel(Storage, Row);
			return CreateSortPrefix(ByteIndex, TSortStringView(FSortCaseInsensitive{}, LabelString));
		}

		virtual int32 CachedCompare(const ICoreProvider& Storage, RowHandle Left, FScratchEntry LeftScratch, RowHandle Right,
			FScratchEntry RightScratch) const override
		{
			checkf(false, TEXT("A sorter without a scratch type is only ever compared through the version that takes no scratch."));
			return 0;
		}

		virtual FPrefixInfo CachedCalculatePrefix(const ICoreProvider& Storage, RowHandle Row, FScratchEntry Scratch,
			uint32 ByteIndex) const override
		{
			checkf(false, TEXT("A sorter without a scratch type only ever calculates prefixes through the version that takes no scratch."));
			return FPrefixInfo{};
		}

		virtual const UScriptStruct* GetScratchType() const override
		{
			return nullptr;
		}

		virtual void CacheRows(const ICoreProvider& Storage, TConstArrayView<RowHandle> Rows, FStructArrayView Scratch) const override
		{
		}
	};
}


//
// UTypedElementPrefabWidgetFactory
//

void UTypedElementPrefabWidgetFactory::RegisterWidgetConstructors(UE::Editor::DataStorage::ICoreProvider& DataStorage,
	UE::Editor::DataStorage::IUiProvider& DataStorageUi) const
{
	using namespace UE::Editor::DataStorage::Queries;

	// The prefab widget is registered just for the Outliner currently, and shows the prefab info if available otherwise simply shows the type
	DataStorageUi.RegisterWidgetFactory<FTypedElementPrefabWidgetConstructor>(
		DataStorageUi.FindPurpose(IUiProvider::FPurposeInfo("SceneOutliner", "Cell", NAME_None).GeneratePurposeID()),
		TColumn<FTypedElementClassTypeInfoColumn>() || TColumn<FTypedElementTypeInfoDisplayOverrideColumn>() || TColumn<FPrefabColumn>());
}

void UTypedElementPrefabWidgetFactory::RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage::Queries;

	QueryHandle UpdatePrefabWidget = DataStorage.RegisterQuery(
		Select()
			.ReadOnly<FPrefabColumn>()
		.Where()
			.Any<FTypedElementSyncFromWorldTag, FTypedElementSyncBackToWorldTag>()
		.Compile());

	struct FAddPrefabWidgetCommand
	{
		void operator()() const
		{
			FTypedElementPrefabWidgetConstructor::OnPrefabColumnAddedToRow(DataStorage, TedsWidget, DataRow, WidgetRow);
			
		}
		ICoreProvider* DataStorage = nullptr;
		TWeakPtr<ITedsWidget> TedsWidget;
		RowHandle DataRow = InvalidRowHandle;
		RowHandle WidgetRow = InvalidRowHandle;
	};

	DataStorage.RegisterQuery(
		Select(
			TEXT("Sync prefab status to widget"),
			FProcessor(EQueryTickPhase::FrameEnd, DataStorage.GetQueryTickGroupName(EQueryTickGroups::SyncWidgets))
				.SetExecutionMode(EExecutionMode::GameThread),
			[&DataStorage](
				IQueryContext& Context,
				RowHandle WidgetRow,
				const FTedsWidgetDataColumn& TedsWidgetDataColumn,
				const FTypedElementRowReferenceColumn& Target)
				{
					RowHandle RowHandle = Target.Row;
				
					Context.RunSubquery(0, RowHandle, CreateSubqueryCallbackBinding(
					[&TedsWidgetDataColumn, RowHandle, &Context, &DataStorage, WidgetRow](const FPrefabColumn& PrefabStatus)
					{
						Context.PushCommand(FAddPrefabWidgetCommand{
							.DataStorage = &DataStorage,
							.TedsWidget = TedsWidgetDataColumn.TedsWidget,
							.DataRow = RowHandle,
							.WidgetRow = WidgetRow
						});
					}));
				})
		.Where()
			.All<FTypedElementPrefabWidgetTag>()
		.DependsOn()
			.SubQuery(UpdatePrefabWidget)
		.Compile());
}

//
// FTypedElementPrefabWidgetConstructor
//

FTypedElementPrefabWidgetConstructor::FTypedElementPrefabWidgetConstructor()
	: Super(FTypedElementPrefabWidgetConstructor::StaticStruct())
{
}

void FTypedElementPrefabWidgetConstructor::OnPrefabColumnAddedToRow(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	TWeakPtr<UE::Editor::DataStorage::ITedsWidget> TedsWidget, UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow)
{
	if (TSharedPtr<UE::Editor::DataStorage::ITedsWidget> TedsWidgetPinned = TedsWidget.Pin())
	{
		TedsWidgetPinned->SetContent(CreatePrefabHyperlinkWidget(DataStorage, TargetRow, WidgetRow));
	}
}

TSharedRef<SWidget> FTypedElementPrefabWidgetConstructor::CreatePrefabHyperlinkWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow)
{
	using namespace UE::Editor::DataStorage;
	
	FAttributeBinder Binder(TargetRow, DataStorage);

	const RowHandle ParentWidgetRow = TableViewerUtils::GetTableViewerUiRow(DataStorage, WidgetRow);

	auto IsRootRow = [DataStorage, TargetRow, ParentWidgetRow]() -> bool
	{
		const FHierarchyViewerRootColumn* RootColumn = DataStorage->GetColumn<FHierarchyViewerRootColumn>(ParentWidgetRow);
		return RootColumn && TargetRow == RootColumn->Root;
	};

	return SNew(SHorizontalBox)
		+SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(8, 0, 0, 0)
			[
				SNew(SHyperlink)
				.IsEnabled(TAttribute<bool>::CreateLambda([DataStorage, TargetRow, IsRootRow]() -> bool
					{
						// Enabled for all non-root rows, and for root rows that have a superclass to navigate up to
						if (!IsRootRow())
						{
							return true;
						}
						const FPrefabColumn* PrefabColumn = DataStorage->GetColumn<FPrefabColumn>(TargetRow);
						return PrefabColumn && TypedElementPrefabWidgetHelpers::GetPrefabSuperclassBlueprint(PrefabColumn->Prefab) != nullptr;
					}))
				.Text(Binder.BindData(&FPrefabColumn::Prefab, [IsRootRow](TObjectPtr<const UClass> Prefab) -> FText
					{
						if (IsRootRow())
						{
							// Root: show the superclass name, or "Prefab" if there is none
							if (const UBlueprint* SuperBlueprint = TypedElementPrefabWidgetHelpers::GetPrefabSuperclassBlueprint(Prefab))
							{
								return FText::FromString(SuperBlueprint->GetName());
							}
							return LOCTEXT("PrefabTypeText", "Prefab");
						}
						// Non-root: show the prefab's own class name
						if (const UBlueprint* PrefabBlueprint = UBlueprint::GetBlueprintFromClass(Prefab))
						{
							return FText::FromString(PrefabBlueprint->GetName());
						}
						return LOCTEXT("PrefabTypeText", "Prefab");
					}))
				.ToolTipText(Binder.BindData(&FPrefabColumn::Prefab, [IsRootRow](TObjectPtr<const UClass> Prefab) -> FText
					{
						if (IsRootRow())
						{
							if (const UBlueprint* SuperclassBlueprint = TypedElementPrefabWidgetHelpers::GetPrefabSuperclassBlueprint(Prefab))
							{
								return FText::Format(LOCTEXT("Prefab_Tooltip_OpenSuperclass", "Click to open superclass prefab '{0}'"),
									FText::FromString(SuperclassBlueprint->GetName()));
							}
							return LOCTEXT("Prefab_Tooltip_AlreadyOpenFallback", "This prefab is already open in the Prefab Editor.");
						}
						if (const UBlueprint* PrefabBlueprint = UBlueprint::GetBlueprintFromClass(Prefab))
						{
							return FText::Format(LOCTEXT("Prefab_Tooltip", "Click to open prefab '{0}'"), FText::FromString(PrefabBlueprint->GetName()));
						}
						return LOCTEXT("PrefabInvalid_Tooltip", "Prefab can't be located");
					}))
				.Style(FAppStyle::Get(), "Common.GotoBlueprintHyperlink")
				.OnNavigate_Lambda([DataStorage, TargetRow, IsRootRow]()
				{
					if (const FPrefabColumn* NavPrefabColumn = DataStorage->GetColumn<FPrefabColumn>(TargetRow))
					{
						if (IsRootRow())
						{
							// Root navigates up to the superclass prefab, since the instance is already open.
							if (UBlueprint* SuperclassBlueprint = TypedElementPrefabWidgetHelpers::GetPrefabSuperclassBlueprint(NavPrefabColumn->Prefab))
							{
								GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(SuperclassBlueprint);
							}
						}
						else
						{
							if (UBlueprint* PrefabBlueprint = UBlueprint::GetBlueprintFromClass(NavPrefabColumn->Prefab))
							{
								GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(PrefabBlueprint);
							}
						}
					}
				})
			];
}

TSharedPtr<SWidget> FTypedElementPrefabWidgetConstructor::CreateWidget(UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi, UE::Editor::DataStorage::RowHandle TargetRow, UE::Editor::DataStorage::RowHandle WidgetRow,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;
	
	bool bUseIcon = false;
	
	// Check if the caller provided metadata to use an icon widget
	FMetaDataEntryView MetaDataEntryView = Arguments.FindGeneric("TypeInfoWidget_bUseIcon");
	if(MetaDataEntryView.IsSet())
	{
		check(MetaDataEntryView.IsType<bool>());

		bUseIcon = *MetaDataEntryView.TryGetExact<bool>();
	}
	
	if (!bUseIcon && DataStorage->GetColumn<FPrefabColumn>(TargetRow))
	{
		// For prefab, create a hyperlink
		return CreatePrefabHyperlinkWidget(DataStorage, TargetRow, WidgetRow);
	}
	else if (!bUseIcon && DataStorage->HasColumns<FEntityComponentTag>(TargetRow))
	{
		FAttributeBinder Binder(TargetRow, DataStorage);
		
		// For component, simply show "component"
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(8, 0, 0, 0)
			[
				SNew(STextBlock)
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Text(Binder.BindData(&FTypedElementTypeInfoDisplayOverrideColumn::TypeDisplayName))
			];
	}

	// Icon or other cases, revert to FTypeInfoWidgetConstructor
	return FTypeInfoWidgetConstructor::CreateWidget(DataStorage, DataStorageUi, TargetRow, WidgetRow, Arguments);
}

TConstArrayView<const UScriptStruct*> FTypedElementPrefabWidgetConstructor::GetAdditionalColumnsList() const
{
	using namespace UE::Editor::DataStorage;
	static TTypedElementColumnTypeList<FTypedElementPrefabWidgetTag> Columns;
	return Columns;
}

FText FTypedElementPrefabWidgetConstructor::CreateWidgetDisplayNameText(UE::Editor::DataStorage::ICoreProvider* DataStorage, UE::Editor::DataStorage::RowHandle Row) const
{
	return LOCTEXT("PrefabColumnWidgetText", "Type");
}

TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> FTypedElementPrefabWidgetConstructor::ConstructColumnSorters(
	UE::Editor::DataStorage::ICoreProvider* DataStorage,
	UE::Editor::DataStorage::IUiProvider* DataStorageUi,
	const UE::Editor::DataStorage::FMetaDataView& Arguments)
{
	using namespace UE::Editor::DataStorage;
	bool bUseIcon = false;

	// Check if the caller provided metadata to use an icon widget
	const FMetaDataEntryView MetaDataEntryView = Arguments.FindGeneric("TypeInfoWidget_bUseIcon");
	if (MetaDataEntryView.IsSet())
	{
		check(MetaDataEntryView.IsType<bool>());
		bUseIcon = *MetaDataEntryView.TryGetExact<bool>();
	}

	if (bUseIcon)
	{
		return Super::ConstructColumnSorters(DataStorage, DataStorageUi, Arguments);
	}
	else
	{
		return TArray<TSharedPtr<const FColumnSorterInterface>>(
		{
			MakeShared<TypedElementPrefabWidgetHelpers::FTypedElementPrefabWidgetSorter>()
		});
	}
}

#undef LOCTEXT_NAMESPACE