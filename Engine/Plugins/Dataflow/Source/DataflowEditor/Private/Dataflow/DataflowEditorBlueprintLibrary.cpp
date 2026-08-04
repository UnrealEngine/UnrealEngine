// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dataflow/DataflowEditorBlueprintLibrary.h"

#include "Dataflow/AssetDefinition_DataflowAsset.h"
#include "Dataflow/DataflowObjectInterface.h"
#include "Dataflow/DataflowAssetEditUtils.h"
#include "Dataflow/DataflowEdNode.h"
#include "Dataflow/DataflowEditor.h"
#include "Dataflow/DataflowInstance.h"

#include "HAL/PlatformApplicationMisc.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Misc/PackageName.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DataflowEditorBlueprintLibrary)

FName UDataflowEditorBlueprintLibrary::AddDataflowNode(UDataflow* Dataflow, FName NodeTypeName, FName BaseName, FVector2D Location)
{
	FName NewNodeName;
	if (Dataflow)
	{
		UDataflowEdNode* NewNode = UE::Dataflow::FEditAssetUtils::AddNewNode(Dataflow, Location, BaseName, NodeTypeName, /*FromPin*/ nullptr);
		if (NewNode)
		{
			NewNodeName = NewNode->GetFName();
		}
	}
	return NewNodeName;
}

bool UDataflowEditorBlueprintLibrary::ConnectDataflowNodes(UDataflow* Dataflow, FName FromNodeName, FName OutputName, FName ToNodeName, FName InputName)
{
	bool bSuccess = false;
	if (Dataflow)
	{
		if (TSharedPtr<UE::Dataflow::FGraph> Graph = Dataflow->GetDataflow())
		{
			TSharedPtr<FDataflowNode> FromNode = Graph->FindBaseNode(FromNodeName);
			TSharedPtr<FDataflowNode> ToNode = Graph->FindBaseNode(ToNodeName);
			if (FromNode && ToNode)
			{
				FDataflowOutput* Output = FromNode->FindOutput(OutputName);
				FDataflowInput* Input = ToNode->FindInput(InputName);
				if (Output && Input)
				{
					Dataflow->Modify();
					if (Graph->Connect(*Output, *Input))
					{
						Dataflow->RefreshEdNodeByGuid(FromNode->GetGuid());
						Dataflow->RefreshEdNodeByGuid(ToNode->GetGuid());
						bSuccess = true;
					}
				}
			}
		}
	}
	return bSuccess;
}

bool UDataflowEditorBlueprintLibrary::AddDataflowFromClipboardContent(UDataflow* Dataflow, const FString& ClipboardContent, FVector2D Location)
{
	bool bSuccess = false;
	if (Dataflow)
	{
		FPlatformApplicationMisc::ClipboardCopy(*ClipboardContent);
		TArray<UEdGraphNode*> PastedNodes;
		UE::Dataflow::FEditAssetUtils::PasteNodesFromClipboard(Dataflow, Location, PastedNodes);
		bSuccess = (PastedNodes.Num() > 0);
	}
	return bSuccess;
}

bool UDataflowEditorBlueprintLibrary::SetDataflowNodeProperty(UDataflow* Dataflow, FName NodeName, FName PropertyName, FString Propertyvalue)
{
	bool bSuccess = false;
	if (Dataflow)
	{
		if (TSharedPtr<UE::Dataflow::FGraph> Graph = Dataflow->GetDataflow())
		{
			if (TSharedPtr<FDataflowNode> Node = Graph->FindBaseNode(NodeName))
			{
				if (const FProperty* Property = Node->TypedScriptStruct()->FindPropertyByName(PropertyName))
				{
					TUniquePtr<FStructOnScope> StructOnScope(Node->NewStructOnScope());
					bSuccess = FBlueprintEditorUtils::PropertyValueFromString(Property, Propertyvalue, StructOnScope->GetStructMemory());
				}
			}
		}
	}
	return bSuccess;
}

bool UDataflowEditorBlueprintLibrary::SetDataflowFromTemplate(UDataflow* DataflowTemplate, UObject* Asset)
{
	if (!Asset)
	{
		UE_LOGF(LogDataflowEditor, Warning, "UDataflowEditorBlueprintLibrary::AddDataflowFromTemplate : Asset is null");
		return false;
	}
	if (!DataflowTemplate)
	{
		UE_LOGF(LogDataflowEditor, Warning, "UDataflowEditorBlueprintLibrary::AddDataflowFromTemplate : DataflowTemplate is null");
		return false;
	}

	FScopedTransaction Transaction(INVTEXT("SetDataflowFromTemplate"));
	Asset->Modify();

	// Generate a unique name
	const FName DesiredName = TEXT("EmbeddedDataflow");
	const FName EmbedName = StaticFindObjectFast(UDataflow::StaticClass(), Asset, DesiredName) != nullptr
		? MakeUniqueObjectName(Asset, UDataflow::StaticClass(), DesiredName)
		: DesiredName;

	// Duplicate the template 
	UDataflow* const EmbeddedDataflow = DuplicateObject<UDataflow>(DataflowTemplate, Asset, EmbedName);
	if (!EmbeddedDataflow)
	{
		UE_LOGF(LogDataflowEditor, Warning, "UDataflowEditorBlueprintLibrary::AddDataflowFromTemplate : Failed to create a Eembedded Dataflow from the template [%ls]", *DataflowTemplate->GetFName().ToString());
		Transaction.Cancel();
		return false;
	}

	// Clear corresponding flags if duplication happened
	if (DataflowTemplate)
	{
		EmbeddedDataflow->ClearFlags(RF_Public | RF_Standalone);
		EmbeddedDataflow->SetFlags(RF_Transactional);
	}

	if (!UE::Dataflow::InstanceUtils::SetDataflowAssetOnObject(EmbeddedDataflow, Asset))
	{
		UE_LOGF(LogDataflowEditor, Warning, "UDataflowEditorBlueprintLibrary::AddDataflowFromTemplate : Failed to add Dataflow from temnplate [%ls] to asset [%ls]", *DataflowTemplate->GetFName().ToString(), *Asset->GetFName().ToString());
		Transaction.Cancel();
		return false;
	}

	Asset->MarkPackageDirty();
	return true;
}

UObject* UDataflowEditorBlueprintLibrary::CreateDataflowDerivedAsset(UObject* SourceAsset, const FString& DestinationPackagePath)
{
	if (!SourceAsset)
	{
		UE_LOG(LogDataflowEditor, Error, TEXT("CreateDataflowDerivedAsset: SourceAsset is null."));
		return nullptr;
	}

	// Accept either "/Game/Foo/Asset" or "/Game/Foo/Asset.Asset" and normalize to a package name.
	const FString NewPackageName = FPackageName::ObjectPathToPackageName(DestinationPackagePath);
	FText ValidationError;
	if (!FPackageName::IsValidLongPackageName(NewPackageName, /*bIncludeReadOnlyRoots*/ false, &ValidationError))
	{
		UE_LOG(LogDataflowEditor, Error, TEXT("CreateDataflowDerivedAsset: '%s' is not a valid destination package path: %s"),
			*DestinationPackagePath, *ValidationError.ToString());
		return nullptr;
	}

	// Refuse to clobber an existing asset (matches the interactive Save-As dialog's Disallow policy).
	if (FindPackage(nullptr, *NewPackageName) || FPackageName::DoesPackageExist(NewPackageName))
	{
		UE_LOG(LogDataflowEditor, Error, TEXT("CreateDataflowDerivedAsset: package '%s' already exists."), *NewPackageName);
		return nullptr;
	}

	UPackage* const NewPackage = CreatePackage(*NewPackageName);
	if (!NewPackage)
	{
		UE_LOG(LogDataflowEditor, Error, TEXT("CreateDataflowDerivedAsset: failed to create package '%s'."), *NewPackageName);
		return nullptr;
	}

	const FName NewAssetName(FPackageName::GetLongPackageAssetName(NewPackageName));
	UObject* const NewAsset = UE::DataflowAssetDefinitionHelpers::CreateDerivedAsset(SourceAsset, NewPackage, NewAssetName);
	if (!NewAsset)
	{
		UE_LOG(LogDataflowEditor, Error, TEXT("CreateDataflowDerivedAsset: %s is not the reference asset of its attached Dataflow, or duplication failed."),
			*SourceAsset->GetPathName());
	}
	return NewAsset;
}

bool UDataflowEditorBlueprintLibrary::SetAsDataflowReferenceAsset(UObject* Asset)
{
	if (!Asset)
	{
		UE_LOG(LogDataflowEditor, Error, TEXT("SetAsDataflowReferenceAsset: Asset is null."));
		return false;
	}

	if (!UE::DataflowAssetDefinitionHelpers::SetAsDataflowReferenceAsset(Asset))
	{
		UE_LOG(LogDataflowEditor, Error, TEXT("SetAsDataflowReferenceAsset: %s has no Dataflow assigned."), *Asset->GetPathName());
		return false;
	}
	return true;
}











