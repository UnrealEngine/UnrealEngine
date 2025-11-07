// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/AssetDefinition_DataflowAsset.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "ContentBrowserModule.h"
#include "Dataflow/DataflowEditor.h"
#include "Dataflow/DataflowEditorModule.h"
#include "Dataflow/DataflowObject.h"
#include "Dataflow/DataflowInstance.h"
#include "Dialog/SMessageDialog.h"
#include "IContentBrowserSingleton.h"
#include "Math/Color.h"
#include "Misc/FileHelper.h"
#include "ThumbnailRendering/SceneThumbnailInfo.h"

#include "ContentBrowserMenuContexts.h"
#include "ToolMenu.h"
#include "ToolMenus.h"


#include UE_INLINE_GENERATED_CPP_BY_NAME(AssetDefinition_DataflowAsset)


#define LOCTEXT_NAMESPACE "AssetActions_DataflowAsset"


bool bCanEditDataflow = false;
FAutoConsoleVariableRef CVarDataflowIsEditable(TEXT("p.Dataflow.IsEditable"), bCanEditDataflow, TEXT("Whether to allow edits of the dataflow [def:true]"));

namespace UE::DataflowAssetDefinitionHelpers
{
	static UDataflow* CreateNewDataflowAssetInteractive(const UObject* BoundAsset, TFunction<UDataflow* (UPackage* const NewPackage, FName NewAssetName)> CreateAssetFunction)
	{
		const UClass* const DataflowClass = UDataflow::StaticClass();

		FSaveAssetDialogConfig NewDataflowAssetDialogConfig;
		{
			const FString PackageName = BoundAsset->GetOutermost()->GetName();
			NewDataflowAssetDialogConfig.DefaultPath = FPackageName::GetLongPackagePath(PackageName);
			const FString AssetName = BoundAsset->GetName();
			NewDataflowAssetDialogConfig.DefaultAssetName = "DF_" + AssetName;
			NewDataflowAssetDialogConfig.AssetClassNames.Add(DataflowClass->GetClassPathName());
			NewDataflowAssetDialogConfig.ExistingAssetPolicy = ESaveAssetDialogExistingAssetPolicy::Disallow;
			NewDataflowAssetDialogConfig.DialogTitleOverride = LOCTEXT("NewDataflowAssetDialogTitle", "Save Dataflow Asset As");
		}

		FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser");

		FString NewPackageName;
		FText OutError;
		for (bool bFilenameValid = false; !bFilenameValid; bFilenameValid = FFileHelper::IsFilenameValidForSaving(NewPackageName, OutError))
		{
			const FString AssetSavePath = ContentBrowserModule.Get().CreateModalSaveAssetDialog(NewDataflowAssetDialogConfig);
			if (AssetSavePath.IsEmpty())
			{
				return nullptr;
			}
			NewPackageName = FPackageName::ObjectPathToPackageName(AssetSavePath);
		}

		const FName NewAssetName(FPackageName::GetLongPackageAssetName(NewPackageName));
		UPackage* const NewPackage = CreatePackage(*NewPackageName);

		UDataflow* const NewDataflowAsset = CreateAssetFunction(NewPackage, NewAssetName);
		if (NewDataflowAsset)
		{
			NewDataflowAsset->MarkPackageDirty();

			// Notify the asset registry
			FAssetRegistryModule::AssetCreated(NewDataflowAsset);
		}
		return NewDataflowAsset;
	}

	// Return true if we should proceed, false if we should re-open the dialog
	bool CreateNewDataflowAsset(const UObject* BoundAsset, UObject*& OutDataflowAsset)
	{
		OutDataflowAsset = CreateNewDataflowAssetInteractive(
			BoundAsset,
			[](UPackage* const NewPackage, FName NewAssetName)
			{
				return NewObject<UDataflow>(NewPackage, UDataflow::StaticClass(), NewAssetName, RF_Public | RF_Standalone | RF_Transactional);
			});
		return (OutDataflowAsset != nullptr);
	}

	bool MakeShareableDataflowAsset(UObject* BoundAsset, UDataflow*& OutDataflowAsset)
	{
		const UDataflow* DataflowObject = UE::Dataflow::InstanceUtils::GetDataflowAssetFromObject(BoundAsset);
		if (!DataflowObject)
		{
			// fallback to simply create a new one
			UObject* OutObject = nullptr;
			if (CreateNewDataflowAsset(BoundAsset, OutObject))
			{
				OutDataflowAsset = Cast<UDataflow>(OutObject);
				return true;
			}
			return false;
		}

		// Is the asset is already a standalone shared asset then do nothing 
		if (DataflowObject->IsAsset())
		{
			return false;
		}

		IDataflowInstanceInterface* Interface = Cast<IDataflowInstanceInterface>(BoundAsset);
		if (!Interface)
		{
			// the bound asset do not support embedding
			return false;
		}

		OutDataflowAsset = CreateNewDataflowAssetInteractive(
			BoundAsset,
			[&DataflowObject](UPackage* const NewPackage, FName NewAssetName)
			{
				return DuplicateObject<UDataflow>(DataflowObject, NewPackage, NewAssetName);
			});

		if (OutDataflowAsset)
		{
			Interface->GetDataflowInstance().SetDataflowAsset(OutDataflowAsset);
		}

		return (OutDataflowAsset != nullptr);
	}

	bool EmbedDataflowAsset(UObject* BoundAsset, UDataflow*& OutDataflowAsset)
	{
		const UDataflow* ExistingDataflowAsset = UE::Dataflow::InstanceUtils::GetDataflowAssetFromObject(BoundAsset);
		if (ExistingDataflowAsset && !ExistingDataflowAsset->IsAsset())
		{
			// already embedded, nothing to do
			return false;
		}

		IDataflowInstanceInterface* Interface = Cast<IDataflowInstanceInterface>(BoundAsset);
		if (!Interface)
		{
			// the bound asset do not support embedding
			return false;
		}

		OutDataflowAsset =
			ExistingDataflowAsset
			? DuplicateObject<UDataflow>(ExistingDataflowAsset, BoundAsset, TEXT("EmbeddedDataflow"))
			: NewObject<UDataflow>(BoundAsset, UDataflow::StaticClass(), TEXT("EmbeddedDataflow"), RF_Public | RF_Standalone | RF_Transactional)
			;

		if (OutDataflowAsset)
		{
			Interface->GetDataflowInstance().SetDataflowAsset(OutDataflowAsset);
		}
		return (OutDataflowAsset != nullptr);
	}

	// Return true if we should proceed, false if we should re-open the dialog
	bool OpenDataflowAsset(const UObject* Asset, UObject*& OutDataflowAsset)
	{
		const UClass* const DataflowClass = UDataflow::StaticClass();

		FOpenAssetDialogConfig NewDataflowAssetDialogConfig;
		{
			const FString PackageName = Asset->GetOutermost()->GetName();
			NewDataflowAssetDialogConfig.DefaultPath = FPackageName::GetLongPackagePath(PackageName);
			NewDataflowAssetDialogConfig.AssetClassNames.Add(DataflowClass->GetClassPathName());
			NewDataflowAssetDialogConfig.bAllowMultipleSelection = false;
			NewDataflowAssetDialogConfig.DialogTitleOverride = LOCTEXT("OpenDataflowAssetDialogTitle", "Open Dataflow Asset");
		}

		FContentBrowserModule& ContentBrowserModule = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser");
		TArray<FAssetData> AssetData = ContentBrowserModule.Get().CreateModalOpenAssetDialog(NewDataflowAssetDialogConfig);

		if (AssetData.Num() == 1)
		{
			OutDataflowAsset = AssetData[0].GetAsset();
			return true;
		}

		return false;
	}

	// Return true if we should proceed, false if we should re-open the dialog
	bool NewOrOpenDialog(const UObject* Asset, UObject*& OutDataflowAsset)
	{
		TSharedRef<SMessageDialog> ConfirmDialog = SNew(SMessageDialog)
			.Title(FText(LOCTEXT("Dataflow_WindowTitle", "Create or Open Dataflow graph?")))
			.Message(LOCTEXT("Dataflow_WindowText", "This Asset currently has no Dataflow graph"))
			.Buttons({
				SMessageDialog::FButton(LOCTEXT("Dataflow_NewText", "Create new Dataflow")),
				SMessageDialog::FButton(LOCTEXT("Dataflow_OpenText", "Open existing Dataflow")),
				SMessageDialog::FButton(LOCTEXT("Dataflow_ContinueText", "Continue without Dataflow")),
				});

		const int32 ResultButtonIdx = ConfirmDialog->ShowModal();
		switch (ResultButtonIdx)
		{
		case 0:
			return CreateNewDataflowAsset(Asset, OutDataflowAsset);
		case 1:
			return OpenDataflowAsset(Asset, OutDataflowAsset);
		default:
			break;
		}

		return true;
	}

	// Create a new UDataflow if one doesn't already exist for the Asset
	UObject* NewOrOpenDataflowAsset(const UObject* Asset)
	{
		UObject* DataflowAsset = nullptr;
		bool bDialogDone = false;
		while (!bDialogDone)
		{
			bDialogDone = NewOrOpenDialog(Asset, DataflowAsset);
		}

		return DataflowAsset;
	}

	bool CanOpenDataflowAssetInEditor(const UObject* Asset)
	{
		const UDataflow* const DataflowAsset = Cast<UDataflow>(Asset);
		return DataflowAsset && (bCanEditDataflow || DataflowAsset->Type == EDataflowType::Simulation);
	}

	//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

	static void ExecuteEmbedDataflow(const FToolMenuContext& InContext)
	{
		if (const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InContext))
		{
			TArray<UObject*> SelectedAssets = Context->LoadSelectedObjects<UObject>();
			if (!SelectedAssets.IsEmpty())
			{
				for (UObject* SelectedAsset : SelectedAssets)
				{
					if (SelectedAsset)
					{
						UDataflow* NewDataflow = nullptr;
						if (UE::DataflowAssetDefinitionHelpers::EmbedDataflowAsset(SelectedAsset, NewDataflow))
						{
							SelectedAsset->Modify();
						}
					}
				}
			}
		}
	}

	static bool CanExecuteEmbedDataflow(const FToolMenuContext& InContext)
	{
		if (const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InContext))
		{
			TArray<UObject*> SelectedAssets = Context->LoadSelectedObjects<UObject>();
			if (!SelectedAssets.IsEmpty())
			{
				for (UObject* SelectedAsset : SelectedAssets)
				{
					if (IDataflowInstanceInterface* Interface = Cast<IDataflowInstanceInterface>(SelectedAsset))
					{
						if (UDataflow* DataflowObject = Interface->GetDataflowInstance().GetDataflowAsset())
						{
							if (DataflowObject->IsAsset())
							{
								return true;
							}
						}
					}
				}
			}
		}
		return false;
	}

	void RegisterEmbedDataflowAssetMenu(UClass* AssetClass)
	{
		UToolMenus::RegisterStartupCallback(
			FSimpleMulticastDelegate::FDelegate::CreateLambda([AssetClass]()
				{
					FToolMenuOwnerScoped OwnerScoped(UE_MODULE_NAME);
					UToolMenu* Menu = UE::ContentBrowser::ExtendToolMenu_AssetContextMenu(AssetClass);
					FToolMenuSection& Section = Menu->FindOrAddSection("GetAssetActions");
					{
						const TAttribute<FText> Label = LOCTEXT("EmbedDataflow_Label", "Embed Dataflow");
						const TAttribute<FText> ToolTip = LOCTEXT("EmbedDataflow_Tooltip", "Embed the external Dataflow graph in the current asset, the external asset will remain but will be disconnected");
						const TAttribute<FSlateIcon> Icon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "GraphEditor.EventGraph_16x");

						FToolUIAction UIAction;
						UIAction.ExecuteAction = FToolMenuExecuteAction::CreateStatic(&ExecuteEmbedDataflow);
						UIAction.CanExecuteAction = FToolMenuCanExecuteAction::CreateStatic(&CanExecuteEmbedDataflow);
						Section.AddMenuEntry("Dataflow_EmbedDataflow", Label, ToolTip, Icon, UIAction);
					}
				}));
	}

	//////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

	static void ExecuteReEvaluateDataflow(const FToolMenuContext& InContext)
	{
		if (const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InContext))
		{
			TArray<UObject*> SelectedAssets = Context->LoadSelectedObjects<UObject>();
			if (!SelectedAssets.IsEmpty())
			{
				for (UObject* SelectedAsset : SelectedAssets)
				{
					if (IDataflowInstanceInterface* Interface = Cast<IDataflowInstanceInterface>(SelectedAsset))
					{
						if (Interface->GetDataflowInstance().UpdateOwnerAsset(/*bUpdateDependentAsset*/true))
						{
							SelectedAsset->Modify();
						}
					}
				}
			}
		}
	}

	static bool CanReEvaluateDataflow(const FToolMenuContext& InContext)
	{
		if (const UContentBrowserAssetContextMenuContext* Context = UContentBrowserAssetContextMenuContext::FindContextWithAssets(InContext))
		{
			TArray<UObject*> SelectedAssets = Context->LoadSelectedObjects<UObject>();
			if (!SelectedAssets.IsEmpty())
			{
				for (UObject* SelectedAsset : SelectedAssets)
				{
					if (IDataflowInstanceInterface* Interface = Cast<IDataflowInstanceInterface>(SelectedAsset))
					{
						if (UDataflow* DataflowObject = Interface->GetDataflowInstance().GetDataflowAsset())
						{
							return true;
						}
					}
				}
			}
		}
		return false;
	}

	void RegisterReEvaluateDataflowAssetMenu(UClass* AssetClass)
	{
		UToolMenus::RegisterStartupCallback(
			FSimpleMulticastDelegate::FDelegate::CreateLambda([AssetClass]()
				{
					FToolMenuOwnerScoped OwnerScoped(UE_MODULE_NAME);
					UToolMenu* Menu = UE::ContentBrowser::ExtendToolMenu_AssetContextMenu(AssetClass);
					FToolMenuSection& Section = Menu->FindOrAddSection("GetAssetActions");
					{
						const TAttribute<FText> Label = LOCTEXT("ReEvaluateDataflow_Label", "Re-Evaluate Dataflow");
						const TAttribute<FText> ToolTip = LOCTEXT("ReEvaluateDataflow_Tooltip", "Re-evaluate the associated Dataflow to regenerate the selected asset(s)");
						const TAttribute<FSlateIcon> Icon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "GraphEditor.EventGraph_16x");

						FToolUIAction UIAction;
						UIAction.ExecuteAction = FToolMenuExecuteAction::CreateStatic(&ExecuteReEvaluateDataflow);
						UIAction.CanExecuteAction = FToolMenuCanExecuteAction::CreateStatic(&CanReEvaluateDataflow);
						Section.AddMenuEntry("Dataflow_ReEvaluateDataflow", Label, ToolTip, Icon, UIAction);
					}
				}));
	}

}



namespace UE::Dataflow::DataflowAsset
{
	struct FColorScheme
	{
		static inline const FLinearColor Asset = FColor(180, 120, 110);
		static inline const FLinearColor NodeHeader = FColor(180, 120, 110);
		static inline const FLinearColor NodeBody = FColor(18, 12, 11, 127);
	};
}

FText UAssetDefinition_DataflowAsset::GetAssetDisplayName() const
{
	return NSLOCTEXT("AssetTypeActions", "AssetTypeActions_DataflowAsset", "DataflowAsset");
}

TSoftClassPtr<UObject> UAssetDefinition_DataflowAsset::GetAssetClass() const
{
	return UDataflow::StaticClass();
}

FLinearColor UAssetDefinition_DataflowAsset::GetAssetColor() const
{
	return UE::Dataflow::DataflowAsset::FColorScheme::Asset;
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_DataflowAsset::GetAssetCategories() const
{
	static const auto Categories = { EAssetCategoryPaths::Physics };
	return Categories;
}

UThumbnailInfo* UAssetDefinition_DataflowAsset::LoadThumbnailInfo(const FAssetData& InAsset) const
{
	return UE::Editor::FindOrCreateThumbnailInfo(InAsset.GetAsset(), USceneThumbnailInfo::StaticClass());
}

FAssetOpenSupport UAssetDefinition_DataflowAsset::GetAssetOpenSupport(const FAssetOpenSupportArgs& OpenSupportArgs) const
{
	return Super::GetAssetOpenSupport(OpenSupportArgs);
}


EAssetCommandResult UAssetDefinition_DataflowAsset::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	TArray<UDataflow*> DataflowObjects = OpenArgs.LoadObjects<UDataflow>();

	// For now the dataflow editor only works on one asset at a time
	ensure(DataflowObjects.Num() == 0 || DataflowObjects.Num() == 1);

	if (DataflowObjects.Num() == 1)
	{
		if (UE::DataflowAssetDefinitionHelpers::CanOpenDataflowAssetInEditor(DataflowObjects[0]))
		{
			UAssetEditorSubsystem* const AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
			UDataflowEditor* const AssetEditor = NewObject<UDataflowEditor>(AssetEditorSubsystem, NAME_None, RF_Transient);
			AssetEditor->RegisterToolCategories({"General"});

			// Validate the asset
			if (UDataflow* const DataflowAsset = CastChecked<UDataflow>(DataflowObjects[0]))
			{
				AssetEditor->Initialize({ DataflowAsset });
				return EAssetCommandResult::Handled;
			}
		}
		else
		{
			TSharedRef<SMessageDialog> MessageDialog = SNew(SMessageDialog)
				.Title(FText(LOCTEXT("Dataflow_OpenAssetDialog_Title", "Dataflow Asset")))
				.Message(LOCTEXT("Dataflow_OpenAssetDialog_Text", "Dataflow assets can only be changed while editing assets using them (Cloth, Flesh, Geometry Collection, ...)"))
				.Buttons({
					SMessageDialog::FButton(LOCTEXT("Ok", "Ok"))
					.SetPrimary(true)
				});
			MessageDialog->ShowModal();
			return EAssetCommandResult::Handled;
		}
	}
	return EAssetCommandResult::Unhandled;
}

void FDataflowConnectionData::Set(const FDataflowOutput& Output, const FDataflowInput& Input)
{
	static constexpr TCHAR Format[] = TEXT("/{0}:{1}|{2}");

	const FDataflowNode* OutputNode = Output.GetOwningNode();
	const FDataflowNode* InputNode = Input.GetOwningNode();

	Out = FString::Format(Format, { OutputNode ? OutputNode->GetName().ToString() : FString(), Output.GetName().ToString(), Output.GetType().ToString() });
	In = FString::Format(Format, { InputNode ? InputNode->GetName().ToString() : FString(), Input.GetName().ToString(), Input.GetType().ToString() });
}

FString FDataflowConnectionData::GetNode(const FString InConnection)
{
	FString Left, Right;

	if (InConnection.Split(TEXT(":"), &Left, nullptr, ESearchCase::IgnoreCase, ESearchDir::FromEnd))
	{
		if (Left.Split(TEXT("/"), nullptr, &Right, ESearchCase::IgnoreCase, ESearchDir::FromEnd))
		{
			return Right;
		}
	}

	return {};
}

FString FDataflowConnectionData::GetProperty(const FString InConnection)
{
	FString Left, Right;

	if (InConnection.Split(TEXT(":"), nullptr, &Right, ESearchCase::IgnoreCase, ESearchDir::FromEnd))
	{
		if (Right.Split(TEXT("|"), &Left, nullptr, ESearchCase::IgnoreCase, ESearchDir::FromEnd))
		{
			return Left;
		}
		else
		{
			return Right; // no types
		}
	}

	return {};
}

void FDataflowConnectionData::GetNodePropertyAndType(const FString InConnection, FString& OutNode, FString& OutProperty, FString& OutType)
{
	FString Left, Right;

	// String should look like "/NodeName:Property|Type"
	if (InConnection.Split(TEXT(":"), &Left, &Right, ESearchCase::IgnoreCase, ESearchDir::FromEnd))
	{
		// get the node name from "/NodeName"
		bool bTrimmed = false;
		OutNode = Left.TrimChar('/', &bTrimmed);

		checkf(bTrimmed, TEXT("Invalid node name received in GetNodePropertyAndType, Attempted to get node name from: %s"), *Left)

		// get the property and type from "Property|Type"
		const bool bHasType = Right.Split(TEXT("|"), &OutProperty, &OutType, ESearchCase::IgnoreCase, ESearchDir::FromEnd);
		if (!bHasType)
		{
			OutProperty = Right;
			OutType = {};
		}
	}
}


#undef LOCTEXT_NAMESPACE
