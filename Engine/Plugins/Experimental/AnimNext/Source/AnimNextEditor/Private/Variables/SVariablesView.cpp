// Copyright Epic Games, Inc. All Rights Reserved.

#include "SVariablesView.h"

#include "AnimNextAssetWorkspaceAssetUserData.h"
#include "AnimNextRigVMAsset.h"
#include "ContentBrowserModule.h"
#include "IContentBrowserSingleton.h"
#include "SAssetDropTarget.h"
#include "SceneOutlinerPublicTypes.h"
#include "SceneOutlinerSourceControlColumn.h"
#include "ScopedTransaction.h"
#include "SPositiveActionButton.h"
#include "SSceneOutliner.h"
#include "Outliner/VariablesOutlinerColumns.h"
#include "Outliner/VariablesOutlinerMode.h"
#include "Outliner/VariablesOutlinerEntryItem.h"
#include "Variables/SAddVariablesDialog.h"
#include "IWorkspaceEditor.h"
#include "IWorkspaceEditorModule.h"
#include "WorkspaceAssetRegistryInfo.h"
#include "Outliner/VariablesOutlinerAssetItem.h"
#include "Entries/AnimNextSharedVariablesEntry.h"

#define LOCTEXT_NAMESPACE "SVariablesView"

namespace UE::AnimNext::Editor
{

const FLazyName VariablesTabName("VariablesTab");

void SVariablesOutliner::Construct(const FArguments& InArgs, const FSceneOutlinerInitializationOptions& InitOptions)
{
	AddVariablesButton = SNew(SPositiveActionButton)
			.OnClicked(this, &SVariablesOutliner::HandleAddVariablesClicked)
			.Icon(FAppStyle::Get().GetBrush("Icons.Plus"))
			.Text(LOCTEXT("AddVariablesButton", "Add"))
			.ToolTipText(LOCTEXT("AddVariablesButtonTooltip", "Adds variables to assets.\nIf multiple assets are selected, then variables will be added to each.\nIf no assets are selected and there are multiple assets, variables will be added to all assets."));

	SSceneOutliner::Construct(InArgs, InitOptions);
}

void SVariablesOutliner::CustomAddToToolbar(TSharedPtr<class SHorizontalBox> Toolbar)
{
	Toolbar->AddSlot()
	.VAlign(VAlign_Center)
	.AutoWidth()
	.Padding(4.f, 0.f, 0.f, 0.f)
	[
		AddVariablesButton.ToSharedRef()
	];
}

FReply SVariablesOutliner::HandleAddVariablesClicked()
{
	TArray<UAnimNextRigVMAssetEditorData*> AssetsToAddTo;
	if(Assets.Num() == 1)
	{
		UAnimNextRigVMAsset* Asset = Assets[0].Get();
		if(Asset == nullptr)
		{
			FReply::Unhandled();
		}

		UAnimNextRigVMAssetEditorData* EditorData = UncookedOnly::FUtils::GetEditorData<UAnimNextRigVMAssetEditorData>(Asset);
		if(EditorData == nullptr)
		{
			FReply::Unhandled();
		}

		AssetsToAddTo.Add(EditorData);
	}
	else
	{
		// Add to multiple selected
		TArray<FSceneOutlinerTreeItemPtr> SelectedItems = GetSelectedItems();
		for(const FSceneOutlinerTreeItemPtr& Item : SelectedItems)
		{
			const FVariablesOutlinerAssetItem* AssetItem = Item->CastTo<FVariablesOutlinerAssetItem>();
			if (AssetItem == nullptr)
			{
				continue;
			}

			UAnimNextRigVMAsset* Asset = AssetItem->SoftAsset.Get();
			if(Asset == nullptr)
			{
				continue;
			}

			UAnimNextRigVMAssetEditorData* EditorData = UncookedOnly::FUtils::GetEditorData<UAnimNextRigVMAssetEditorData>(Asset);
			if(EditorData == nullptr)
			{
				continue;
			}
			
			AssetsToAddTo.Add(EditorData);
		}

		// No selected asset items, so add to all asset items
		if(AssetsToAddTo.Num() == 0)
		{
			for(const TSoftObjectPtr<UAnimNextRigVMAsset>& SoftAsset : Assets)
			{
				UAnimNextRigVMAsset* Asset = SoftAsset.Get();
				if(Asset == nullptr)
				{
					continue;
				}

				UAnimNextRigVMAssetEditorData* EditorData = UncookedOnly::FUtils::GetEditorData<UAnimNextRigVMAssetEditorData>(Asset);
				if(EditorData == nullptr)
				{
					continue;
				}

				AssetsToAddTo.Add(EditorData);
			}
		}
	}

	if(AssetsToAddTo.Num() == 0)
	{
		return FReply::Unhandled();
	}

	TSharedRef<SAddVariablesDialog> AddVariablesDialog =
		SNew(SAddVariablesDialog, AssetsToAddTo);

	TArray<FVariableToAdd> VariablesToAdd;
	TArray<FSharedVariablesToAdd> AllSharedVariablesToAdd;
	if(AddVariablesDialog->ShowModal(VariablesToAdd, AllSharedVariablesToAdd))
	{
		FScopedTransaction Transaction(FText::Format(LOCTEXT("AddVariablesFormat", "Add {0}|plural(one=variable, other=variables)"), (AllSharedVariablesToAdd.Num() + VariablesToAdd.Num()) * AssetsToAddTo.Num()));
		for(UAnimNextRigVMAssetEditorData* EditorData : AssetsToAddTo)
		{
			for (const FVariableToAdd& VariableToAdd : VariablesToAdd)
			{
				EditorData->AddVariable(VariableToAdd.Name, VariableToAdd.Type);
			}

			for (const FSharedVariablesToAdd& SharedVariablesToAdd : AllSharedVariablesToAdd)
			{
				if (SharedVariablesToAdd.SharedVariables.IsType<UAnimNextSharedVariables*>())
				{
					EditorData->AddSharedVariables(SharedVariablesToAdd.SharedVariables.Get<UAnimNextSharedVariables*>());
				}
				else
				{
					EditorData->AddSharedVariablesStruct(SharedVariablesToAdd.SharedVariables.Get<const UScriptStruct*>());
				}
			}
		}
	}

	return FReply::Handled();
}

void SVariablesOutliner::RegisterAssetDelegates(const UAnimNextRigVMAsset* InAsset)
{	
	// Bind for any modification callbacks
	UAnimNextRigVMAssetEditorData* EditorData = UncookedOnly::FUtils::GetEditorData<UAnimNextRigVMAssetEditorData>(InAsset);
	if(EditorData != nullptr)
	{
		EditorData->ModifiedDelegate.AddSP(this, &SVariablesOutliner::OnEditorDataModified);

		for (const TObjectPtr<UAnimNextRigVMAssetEntry>& Entry : EditorData->Entries)
		{
			if (UAnimNextSharedVariablesEntry* SharedVariablesEntry = Cast<UAnimNextSharedVariablesEntry>(Entry.Get()))
			{
				if (TObjectPtr<const UAnimNextSharedVariables> SharedVariablesAsset = SharedVariablesEntry->GetAsset())
				{
					RegisterAssetDelegates(SharedVariablesAsset);
					Assets.AddUnique(Cast<UAnimNextRigVMAsset>(const_cast<UAnimNextSharedVariables*>(SharedVariablesAsset.Get())));					
				}
			}
		}
	}
}

void SVariablesOutliner::UnregisterAssetDelegates(const UAnimNextRigVMAsset* InAsset)
{
	UAnimNextRigVMAssetEditorData* EditorData = UncookedOnly::FUtils::GetEditorData<UAnimNextRigVMAssetEditorData>(InAsset);
	if(EditorData != nullptr)
	{
		EditorData->ModifiedDelegate.RemoveAll(this);

		for (const TObjectPtr<UAnimNextRigVMAssetEntry>& Entry : EditorData->Entries)
		{
			if (UAnimNextSharedVariablesEntry* SharedVariablesEntry = Cast<UAnimNextSharedVariablesEntry>(Entry.Get()))
			{
				if (TObjectPtr<const UAnimNextSharedVariables> SharedVariablesAsset = SharedVariablesEntry->GetAsset())
				{
					UnregisterAssetDelegates(SharedVariablesAsset);					
				}
			}
		}
	}
}

void SVariablesOutliner::SetAssets(TConstArrayView<TSoftObjectPtr<UAnimNextRigVMAsset>> InAssets)
{
	for(const TSoftObjectPtr<UAnimNextRigVMAsset>& CurrentSoftAsset : Assets)
	{
		if(UAnimNextRigVMAsset* CurrentAsset = CurrentSoftAsset.Get())
		{
			UnregisterAssetDelegates(CurrentAsset);
		}
	}

	Assets = InAssets;

	for(const TSoftObjectPtr<UAnimNextRigVMAsset>& NewSoftAsset : InAssets)
	{
		if(UAnimNextRigVMAsset* NewAsset = NewSoftAsset.Get())
		{
			RegisterAssetDelegates(NewAsset);
		}
	}

	FullRefresh();
}

void SVariablesOutliner::SetExport(const FWorkspaceOutlinerItemExport& InExport)
{
	Export = InExport;

	TArray<FSoftObjectPath> AssetsToAsyncLoad;
	TArray<TSoftObjectPtr<UAnimNextRigVMAsset>> ExportAssets;
	if (FWorkspaceOutlinerAssetReferenceItemData::IsAssetReference(Export))
	{
		// Reference item
		TArray<FSoftObjectPath> AssetPaths;
		Export.GetAssetPaths(AssetPaths);

		for (const FSoftObjectPath& Path : AssetPaths)
		{
			ExportAssets.Add(TSoftObjectPtr<UAnimNextRigVMAsset>(Path));
			
			if(Path.ResolveObject() == nullptr)
			{
				AssetsToAsyncLoad.Add(Path);
			}
		}
	}
	else
	{
		const FSoftObjectPath FirstAssetPath = Export.GetFirstAssetPath();
		if(FirstAssetPath.IsAsset())
		{
			ExportAssets.Add(TSoftObjectPtr<UAnimNextRigVMAsset>(FirstAssetPath));

			UObject* ResolvedObject = FirstAssetPath.ResolveObject();
			if(ResolvedObject == nullptr)
			{
				AssetsToAsyncLoad.Add(FirstAssetPath);
			}
		}
		else if(Export.HasData() && Export.GetData().GetScriptStruct()->IsChildOf(FAnimNextAssetEntryOutlinerData::StaticStruct()))
		{
			const FAnimNextAssetEntryOutlinerData& EntryData = Export.GetData().Get<FAnimNextAssetEntryOutlinerData>();
			if(EntryData.SoftEntryPtr.IsValid())
			{
				if(UAnimNextRigVMAsset* Asset = EntryData.GetEntry()->GetTypedOuter<UAnimNextRigVMAsset>())
				{
					ExportAssets.Add(TSoftObjectPtr<UAnimNextRigVMAsset>(Asset));
				}
			}
		}
		else if(Export.HasData() && Export.GetData().GetScriptStruct()->IsChildOf(FAnimNextGraphFunctionOutlinerData::StaticStruct()))
		{
			const FAnimNextGraphFunctionOutlinerData& EntryData = Export.GetData().Get<FAnimNextGraphFunctionOutlinerData>();
			if(EntryData.SoftEditorObject.IsValid())
			{
				if(URigVMEdGraph* EdGraph = EntryData.SoftEditorObject.Get())
				{
					if(UAnimNextRigVMAsset* Asset = EdGraph->GetTypedOuter<UAnimNextRigVMAsset>())
					{
						ExportAssets.Add(TSoftObjectPtr<UAnimNextRigVMAsset>(Asset));
					}
				}
			}
		}
	}

	SetAssets(ExportAssets);

	// Try async load any missing assets
	for(const FSoftObjectPath& AssetPath : AssetsToAsyncLoad)
	{
		TWeakPtr<SVariablesOutliner> WeakOutliner = StaticCastSharedRef<SVariablesOutliner>(AsShared());
		
		AssetPath.LoadAsync(FLoadSoftObjectPathAsyncDelegate::CreateLambda([WeakOutliner](const FSoftObjectPath& InSoftObjectPath, UObject* InObject)
		{
			UAnimNextRigVMAsset* Asset = Cast<UAnimNextRigVMAsset>(InObject);
			if(Asset == nullptr)
			{
				return;
			}

			TSharedPtr<SVariablesOutliner> PinnedVariablesOutliner = WeakOutliner.Pin();
			if(!PinnedVariablesOutliner.IsValid())
			{
				return;
			}

			PinnedVariablesOutliner->HandleAssetLoaded(InSoftObjectPath, Asset);
		}));
	}
}

void SVariablesOutliner::HandleAssetLoaded(const FSoftObjectPath& InSoftObjectPath, UAnimNextRigVMAsset* InAsset)
{	
	if(InAsset && Assets.Contains(TSoftObjectPtr<UAnimNextRigVMAsset>(InAsset)))
	{
		RegisterAssetDelegates(InAsset);

		FullRefresh();
	}
}

void SVariablesOutliner::OnEditorDataModified(UAnimNextRigVMAssetEditorData* InEditorData, EAnimNextEditorDataNotifType InType, UObject* InSubject)
{	
	ensure(Assets.Contains(TSoftObjectPtr<UAnimNextRigVMAsset>(UncookedOnly::FUtils::GetAsset<UAnimNextRigVMAsset>(InEditorData))));

	switch(InType)
	{
	case EAnimNextEditorDataNotifType::UndoRedo:
	case EAnimNextEditorDataNotifType::EntryAdded:
	case EAnimNextEditorDataNotifType::EntryRemoved:		
	case EAnimNextEditorDataNotifType::VariableCategoryChanged:
	case EAnimNextEditorDataNotifType::CategoryAdded:
	case EAnimNextEditorDataNotifType::CategoryChanged:
		FullRefresh();
		break;
	default:
		break;
	}
}

void SVariablesOutliner::SetHighlightedItem(FSceneOutlinerTreeItemPtr Item) const
{
	GetTreeView()->Private_SetItemHighlighted(Item, true);
}

void SVariablesOutliner::ClearHighlightedItem(FSceneOutlinerTreeItemPtr Item) const
{
	GetTreeView()->Private_SetItemHighlighted(Item, false);
}

bool SVariablesOutliner::HasAssets() const
{
	return Assets.Num() > 0;
}

void SVariablesView::Construct(const FArguments& InArgs, TSharedRef<UE::Workspace::IWorkspaceEditor> InWorkspaceEditor)
{
	FSceneOutlinerInitializationOptions InitOptions;
	InitOptions.OutlinerIdentifier = TEXT("AnimNextVariablesOutliner");
	InitOptions.bShowHeaderRow = true;
	InitOptions.ColumnMap.Add(FSceneOutlinerBuiltInColumnTypes::Label(), FSceneOutlinerColumnInfo(ESceneOutlinerColumnVisibility::Visible, 0, FCreateSceneOutlinerColumn(), false, 0.5f));
	InitOptions.ColumnMap.Add(FVariablesOutlinerTypeColumn::GetID(), FSceneOutlinerColumnInfo(ESceneOutlinerColumnVisibility::Visible, 10, FCreateSceneOutlinerColumn::CreateLambda([](ISceneOutliner& InSceneOutliner) { return MakeShared<FVariablesOutlinerTypeColumn>(InSceneOutliner); }), false));
	InitOptions.ColumnMap.Add(FVariablesOutlinerValueColumn::GetID(), FSceneOutlinerColumnInfo(ESceneOutlinerColumnVisibility::Visible, 20, FCreateSceneOutlinerColumn::CreateLambda([](ISceneOutliner& InSceneOutliner) { return MakeShared<FVariablesOutlinerValueColumn>(InSceneOutliner); }), true, 0.5f));
	InitOptions.ColumnMap.Add(FSceneOutlinerSourceControlColumn::GetID(), FSceneOutlinerColumnInfo(ESceneOutlinerColumnVisibility::Visible, 30, FCreateSceneOutlinerColumn::CreateLambda([](ISceneOutliner& InSceneOutliner) { return MakeShared<FSceneOutlinerSourceControlColumn>(InSceneOutliner); }), true));
	InitOptions.ColumnMap.Add(FVariablesOutlinerAccessSpecifierColumn::GetID(), FSceneOutlinerColumnInfo(ESceneOutlinerColumnVisibility::Visible, 40, FCreateSceneOutlinerColumn::CreateLambda([](ISceneOutliner& InSceneOutliner) { return MakeShared<FVariablesOutlinerAccessSpecifierColumn>(InSceneOutliner); }), false));
	InitOptions.ModeFactory = FCreateSceneOutlinerMode::CreateLambda([this, WeakWorkspaceEditor=InWorkspaceEditor.ToWeakPtr()](SSceneOutliner* InOutliner) { return new FVariablesOutlinerMode(static_cast<SVariablesOutliner*>(InOutliner), WeakWorkspaceEditor.Pin().ToSharedRef()); });

	VariablesOutliner = SNew(SVariablesOutliner, InitOptions);
	VariablesOutliner->SetEnabled(MakeAttributeSP(VariablesOutliner.Get(), &SVariablesOutliner::HasAssets));

	InWorkspaceEditor->OnFocusedDocumentChanged().AddSP(this, &SVariablesView::HandleFocusedDocumentChanged);
	const Workspace::FWorkspaceDocument& Document = InWorkspaceEditor->GetFocusedWorkspaceDocument();
	HandleFocusedDocumentChanged(Document);

	ChildSlot
	[
		VariablesOutliner.ToSharedRef()
	];
}

void SVariablesView::SetExportDirectly(const FWorkspaceOutlinerItemExport& InExport) const
{
	if (VariablesOutliner.IsValid())
	{
		VariablesOutliner->SetExport(InExport);
	}
}

void SVariablesView::HandleFocusedDocumentChanged(const UE::Workspace::FWorkspaceDocument& InDocument) const
{
	const FWorkspaceOutlinerItemExport& Export = InDocument.Export;
	VariablesOutliner->SetExport(Export);
}

FAnimNextVariablesTabSummoner::FAnimNextVariablesTabSummoner(TSharedPtr<UE::Workspace::IWorkspaceEditor> InHostingApp)
	: FWorkflowTabFactory(VariablesTabName, StaticCastSharedPtr<FAssetEditorToolkit>(InHostingApp))
{
	TabLabel = LOCTEXT("AnimNextVariablesTabLabel", "Variables");
	TabIcon = FSlateIcon("EditorStyle", "LevelEditor.Tabs.Outliner");
	ViewMenuDescription = LOCTEXT("AnimNextVariablesTabMenuDescription", "Variables");
	ViewMenuTooltip = LOCTEXT("AnimNextVariablesTabToolTip", "Shows the Variables tab.");
	bIsSingleton = true;

	VariablesView = SNew(SVariablesView, InHostingApp.ToSharedRef());

	const Workspace::FWorkspaceDocument& Document = InHostingApp->GetFocusedWorkspaceDocument();
	VariablesView->VariablesOutliner->SetExport(Document.Export);
}

TSharedRef<SWidget> FAnimNextVariablesTabSummoner::CreateTabBody(const FWorkflowTabSpawnInfo& Info) const
{
	return VariablesView.ToSharedRef();
}

FText FAnimNextVariablesTabSummoner::GetTabToolTipText(const FWorkflowTabSpawnInfo& Info) const
{
	return ViewMenuTooltip;
}

}

#undef LOCTEXT_NAMESPACE