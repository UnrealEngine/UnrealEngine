// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	const UClass* GetPrefabSuperclass(const TWeakObjectPtr<const UClass>& Prefab)
	{
		const UClass* PrefabClass = Prefab.Get();
		return PrefabClass ? PrefabClass->GetSuperClass() : nullptr;
	}

	// Root rows link to the superclass, since the prefab itself is already open
	const UClass* GetPrefabClassToOpen(const TWeakObjectPtr<const UClass>& Prefab, bool bIsRootRow)
	{
		return bIsRootRow ? GetPrefabSuperclass(Prefab) : Prefab.Get();
	}

	// Similar to FTypeInfoWidgetSorter but sorts on the same Verse-cased strings shown in the row widget.
	class FTypedElementPrefabWidgetSorter final 
		: public TCachingColumnSorterInterface<FColumnSorterInterface::ESortType::HybridSort, FPrefabScratch, FPrefabColumn, 
		FTypedElementTypeInfoDisplayOverrideColumn, FTypedElementClassTypeInfoColumn>
	{
	public: 
		virtual FText GetShortName() const override
		{
			return LOCTEXT("FTypedElementPrefabWidgetSorter", "PrefabSorter");
		}

		virtual FName GetIdentifier() const override
		{
			return "EntityEditor.Prefab";
		}
		
	protected:
		virtual int32 OnCompare(const ICoreProvider& Storage, RowHandle Left, const FPrefabScratch& LeftScratch, 
			RowHandle Right, const FPrefabScratch& RightScratch) const override
		{
			return LeftScratch.SortKey.Compare(RightScratch.SortKey, ESearchCase::IgnoreCase);
		}

		virtual FPrefixInfo OnCalculatePrefix(const ICoreProvider& Storage, RowHandle Row, const FPrefabScratch& Scratch, uint32 ByteIndex) const override
		{
			return CreateSortPrefix(ByteIndex, TSortStringView(FSortCaseInsensitive{}, Scratch.SortKey));
		}
		
		virtual void OnCacheScratch(const ICoreProvider& Storage, RowHandle Row, const FPrefabColumn* PrefabColumn, 
			const FTypedElementTypeInfoDisplayOverrideColumn* DisplayOverride, const FTypedElementClassTypeInfoColumn* TypeInfoColumn,
			FPrefabScratch& OutScratch) const override
		{
			OutScratch.SortKey = GetLabel(Storage, Row, PrefabColumn, DisplayOverride, TypeInfoColumn);
		}
		
	private:
		// Return same string as the visible text in FTypedElementPrefabWidgetConstructor::CreateWidget
		FString GetLabel(const ICoreProvider& DataStorage, RowHandle TargetRow, const FPrefabColumn* PrefabColumn, 
			const FTypedElementTypeInfoDisplayOverrideColumn* DisplayOverride, const FTypedElementClassTypeInfoColumn* TypeInfoColumn) const
		{
			// We don't need to consider the root superclass case here since it won't be sorted against other rows
			if (const UClass* PrefabClass = PrefabColumn ? PrefabColumn->Prefab.Get() : nullptr)
			{
				return UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(PrefabClass).ToString();
			}
			if (DisplayOverride)
			{
				return DisplayOverride->TypeDisplayName.ToString();
			}
			if (TypeInfoColumn)
			{
				if (TObjectPtr<const UClass> TypeInfoPtr = TypeInfoColumn->TypeInfo.Get())
				{
					return UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(TypeInfoPtr).ToString();
				}
			}

			return FString();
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
						const FPrefabColumn* PrefabColumn = DataStorage->GetColumn<FPrefabColumn>(TargetRow);
						return PrefabColumn
							&& UE::SceneGraphEditorUtil::CanOpenPrefabClassEditor(TypedElementPrefabWidgetHelpers::GetPrefabClassToOpen(PrefabColumn->Prefab, IsRootRow()));
					}))
				.Text(Binder.BindData(&FPrefabColumn::Prefab, [IsRootRow](const TWeakObjectPtr<const UClass>& Prefab) -> FText
					{
						const UClass* PrefabClass = Prefab.Get();
						if (!PrefabClass)
						{
							return LOCTEXT("PrefabTypeText", "Prefab");
						}
						if (IsRootRow())
						{
							// Root: show the superclass type since the prefab itself is already open
							if (const UClass* SuperClass = PrefabClass->GetSuperClass())
							{
								return UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(SuperClass);
							}
							return LOCTEXT("PrefabTypeText", "Prefab");
						}
						return UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(PrefabClass);
					}))
				.ToolTipText(Binder.BindData(&FPrefabColumn::Prefab, [IsRootRow](const TWeakObjectPtr<const UClass>& Prefab) -> FText
					{
						const bool bIsRootRow = IsRootRow();
						const UClass* PrefabToOpen = TypedElementPrefabWidgetHelpers::GetPrefabClassToOpen(Prefab, bIsRootRow);
						if (!UE::SceneGraphEditorUtil::CanOpenPrefabClassEditor(PrefabToOpen))
						{
							return bIsRootRow
								? LOCTEXT("Prefab_Tooltip_AlreadyOpenFallback", "This prefab is already open in the Prefab Editor.")
								: LOCTEXT("PrefabInvalid_Tooltip", "Prefab can't be located");
						}

						const FText PrefabName = UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(PrefabToOpen);
						return bIsRootRow
							? FText::Format(LOCTEXT("Prefab_Tooltip_OpenSuperclass", "Click to open superclass prefab '{0}'"), PrefabName)
							: FText::Format(LOCTEXT("Prefab_Tooltip", "Click to open prefab '{0}'"), PrefabName);
					}))
				.Style(FAppStyle::Get(), "Common.GotoBlueprintHyperlink")
				.OnNavigate_Lambda([DataStorage, TargetRow, IsRootRow]()
				{
					if (const FPrefabColumn* NavPrefabColumn = DataStorage->GetColumn<FPrefabColumn>(TargetRow))
					{
						UE::SceneGraphEditorUtil::OpenPrefabClassEditor(TypedElementPrefabWidgetHelpers::GetPrefabClassToOpen(NavPrefabColumn->Prefab, IsRootRow()));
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