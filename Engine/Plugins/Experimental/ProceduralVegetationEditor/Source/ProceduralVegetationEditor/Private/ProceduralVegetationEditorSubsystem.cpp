// Copyright Epic Games, Inc. All Rights Reserved.

#include "ProceduralVegetationEditorSubsystem.h"

#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Data/Registry/PCGDataTypeCommon.h"
#include "Editor.h"
#include "Editor/EditorEngineDelegates.h"
#include "Editor/IPCGEditorModule.h"
#include "IAssetTools.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Logging/LogVerbosity.h"
#include "Misc/PackageName.h"
#include "Nodes/PVBaseSettings.h"
#include "Nodes/PVExportSettings.h"
#include "PCGCommon.h"
#include "PCGDefaultExecutionSource.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "PCGPin.h"
#include "PCGSettings.h"
#include "ProceduralVegetation.h"
#include "ProceduralVegetationFactory.h"
#include "RHIShaderPlatform.h"
#include "RenderUtils.h"
#include "ScopedTransaction.h"
#include "Subsystems/IPCGBaseSubsystem.h"
#include "Subsystems/PCGEngineSubsystem.h"
#include "UObject/Class.h"
#include "UObject/PackageReload.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "Utils/PCGExtraCapture.h"

#define LOCTEXT_NAMESPACE "ProceduralVegetationEditorSubsystem"

namespace UE::ProceduralVegetationEditor::SubsystemPrivate
{
	// INVALID_OBJECTNAME_CHARACTERS without the space: generated node names such as "Manual Edit_0" contain spaces.
	static const TCHAR* const InvalidNodeNameCharacters = TEXT("\"',/.:|&!~\n\r\t@#(){}[]=;^%$`");

	// These asset classes are private to the ProceduralVegetation module, so they're found by path.
	static const TCHAR* const DataAssetClassPaths[] =
	{
		TEXT("/Script/ProceduralVegetation.ProceduralVegetationGrowerPreset"),
		TEXT("/Script/ProceduralVegetation.ProceduralVegetationGrowthDataAsset"),
		TEXT("/Script/ProceduralVegetation.ProceduralVegetationPlantProfileDataAsset"),
	};
	
	// FName asserts on strings of NAME_SIZE characters or more, so caller text that becomes an FName is checked first.
	static bool CheckNameLengthOrRaise(const TCHAR* FunctionName, const TCHAR* ParamName, const FString& Value)
	{
		if (Value.Len() < NAME_SIZE)
		{
			return true;
		}

		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
		TEXT("%s: %s is %d characters long; the limit is %d."), FunctionName, ParamName, Value.Len(), NAME_SIZE - 1));
		return false;
	}
	
	// Asset registry folder paths have no trailing slash, so "/Game/PVE/" would otherwise match nothing.
	static bool AddFolderFilterOrRaise(const TCHAR* FunctionName, const FString& FolderPath, FARFilter& OutFilter)
	{
		FString NormalizedFolderPath = FolderPath;
		NormalizedFolderPath.RemoveFromEnd(TEXT("/"));
		if (NormalizedFolderPath.IsEmpty())
		{
			return true;
		}

		if (!CheckNameLengthOrRaise(FunctionName, TEXT("FolderPath"), NormalizedFolderPath))
		{
			return false;
		}

		if (!IAssetRegistry::GetChecked().PathExists(NormalizedFolderPath))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
					TEXT("%s: Folder '%s' doesn't exist."), FunctionName, *FolderPath));
			return false;
		}

		OutFilter.PackagePaths.Add(FName(*NormalizedFolderPath));
		OutFilter.bRecursivePaths = true;
		return true;
	}
	
	// Deprecated PVE nodes are marked with meta=(DeprecatedNode) rather than CLASS_Deprecated, so both are checked.
	// Nodes that don't derive from UPVBaseSettings (e.g. the subgraph node and Point Scatter) aren't listed yet.
	// Classes replaced by Live Coding stay alive until garbage collection, so those are skipped too.
	static bool IsAddableNodeClass(const UClass* Class)
	{
		if (!Class || !Class->IsChildOf(UPVBaseSettings::StaticClass()) ||
			Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
		{
			return false;
		}
#if WITH_EDITORONLY_DATA
		if (Class->HasMetaData(TEXT("DeprecatedNode")))
		{
			return false;
		}
#endif
		return true;
	}

	static UClass* FindNodeClass(const FString& NodeTypeName)
	{
		for (TObjectIterator<UClass> It; It; ++It)
		{
			UClass* Class = *It;
			if (!IsAddableNodeClass(Class))
			{
				continue;
			}

			const UPCGSettings* DefaultSettings = Cast<UPCGSettings>(Class->GetDefaultObject());
			// Case-sensitive, as documented: FString's == ignores case.
			if (DefaultSettings && DefaultSettings->GetDefaultNodeName().ToString().Equals(NodeTypeName, ESearchCase::CaseSensitive))
			{
				return Class;
			}
		}
		return nullptr;
	}

	static UClass* FindNodeClassOrRaise(const TCHAR* FunctionName, const FString& NodeTypeName)
	{
		UClass* SettingsClass = FindNodeClass(NodeTypeName);
		if (!SettingsClass)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("%s: Unknown PVE node type '%s'. Use ListNodeTypes for the valid names; they're case-sensitive."), FunctionName, *NodeTypeName));
		}
		return SettingsClass;
	}

	// Asset instances (UProceduralVegetationInstance) are refused: their graph belongs to the parent asset.
	static UProceduralVegetationGraph* ResolvePVEGraph(UObject* GraphOrAsset)
	{
		if (UProceduralVegetation* Asset = Cast<UProceduralVegetation>(GraphOrAsset))
		{
			return Cast<UProceduralVegetationGraph>(Asset->GetGraph());
		}
		return Cast<UProceduralVegetationGraph>(GraphOrAsset);
	}
	
	// The factory copies whole assets, so a graph resolves to the asset that owns it.
	static UProceduralVegetation* ResolveSourceAssetOrRaise(UObject* Source)
	{
		if (UProceduralVegetation* SourceAsset = Cast<UProceduralVegetation>(Source))
		{
			if (!Cast<UProceduralVegetationGraph>(SourceAsset->GetGraph()))
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(
					TEXT("CreateGraph: Source '%s' has no graph to copy."), *SourceAsset->GetPathName()));
				return nullptr;
			}
			return SourceAsset;
		}
		
		if (const UProceduralVegetationInstance* Instance = Cast<UProceduralVegetationInstance>(Source))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("CreateGraph: Source '%s' is the instance inside a Subgraph node, not a PVE asset. It points at '%s'; pass that asset instead."),
				*Source->GetPathName(), *GetPathNameSafe(Instance->GetProceduralVegetationAsset())));
			return nullptr;
		}
		
		if (const UProceduralVegetationGraph* SourceGraph = Cast<UProceduralVegetationGraph>(Source))
		{
			UProceduralVegetation* OwningAsset = Cast<UProceduralVegetation>(SourceGraph->GetOuter());
			if (OwningAsset && OwningAsset->GetGraph() == SourceGraph)
			{
				return OwningAsset;
			}
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("CreateGraph: Source '%s' isn't the main graph of a PVE asset (e.g. an embedded subgraph). Pass the PVE asset that contains it."),
				*Source->GetPathName()));
			return nullptr;
		}
		
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("CreateGraph: Source '%s' isn't a PVE asset or PVE graph."), *GetPathNameSafe(Source)));
		return nullptr;
	}

	// Single place for asset path rules, so editor-specific rules (e.g. for UEFN) can be added here later.
	static bool ResolveTargetPackagePath(const FString& FolderPath, const FString& AssetName, FString& OutPackagePath, FString& OutAssetName, FText& OutReason)
	{
		const FString RequestedPackageName = FolderPath / AssetName;
		if (!FPackageName::IsValidLongPackageName(RequestedPackageName, /*bIncludeReadOnlyRoots=*/false, &OutReason))
		{
			return false;
		}

		FString UniquePackageName;
		IAssetTools::Get().CreateUniqueAssetName(RequestedPackageName, FString(), UniquePackageName, OutAssetName);
		OutPackagePath = FPackageName::GetLongPackagePath(UniquePackageName);
		return true;
	}

	// Single place for asset write permissions, so editor-specific rules (e.g. for UEFN) can be added here later.
	static bool CanWriteAsset(const FString& PackagePath, const FString& AssetName, FText& OutReason)
	{
		return true;
	}

	static FPVEPinSchema MakePinSchema(const FPCGPinProperties& PinProperties)
	{
		FPVEPinSchema Pin;
		Pin.Label = PinProperties.Label.ToString();
		Pin.TypeIdentifier = PinProperties.AllowedTypes.ToString();
		Pin.bRequired = PinProperties.IsRequiredPin();
		Pin.bAllowMultipleConnections = PinProperties.AllowsMultipleConnections();
#if WITH_EDITORONLY_DATA
		Pin.Tooltip = PinProperties.Tooltip.ToString();
#endif
		return Pin;
	}

	// Embedded subgraphs only run inside their parent graph, so they can't be executed on their own.
	static UProceduralVegetationGraph* ResolveExecutableGraph(const TCHAR* FunctionName, UObject* GraphOrAsset, FString& OutError)
	{
		UProceduralVegetationGraph* Graph = ResolvePVEGraph(GraphOrAsset);
		if (!Graph)
		{
			OutError = FString::Printf(TEXT("%s: '%s' isn't a PVE graph or PVE asset."), FunctionName, *GetPathNameSafe(GraphOrAsset));
			return nullptr;
		}

		if (Graph->IsEmbeddedSubgraph())
		{
			OutError = FString::Printf(
				TEXT("%s: '%s' is an embedded subgraph, which only runs inside its parent graph. Pass the PVE asset that contains it."),
				FunctionName, *Graph->GetPathName());
			return nullptr;
		}

		return Graph;
	}

	// The same per-node warnings and errors PCG's ExecuteTransientGraphAsync reports.
	static TArray<FPVEExecutionMessage> GatherExecutionMessages(UPCGDefaultExecutionSource& ExecutionSource, bool& bOutHasErrors)
	{
		bOutHasErrors = false;
		TArray<FPVEExecutionMessage> Messages;
		for (const TPair<TWeakObjectPtr<const UPCGNode>, TArray<PCGUtils::FCapturedMessage>>& NodeMessages : ExecutionSource.GetExecutionState().GetExtraCapture().GetCapturedMessages())
		{
			const UPCGNode* Node = NodeMessages.Key.Get();
			for (const PCGUtils::FCapturedMessage& CapturedMessage : NodeMessages.Value)
			{
				FPVEExecutionMessage& Message = Messages.AddDefaulted_GetRef();
				Message.NodeName = Node ? Node->GetName() : FString();
				Message.Severity = ::ToString(CapturedMessage.Verbosity);
				Message.Message = CapturedMessage.Message;
				bOutHasErrors |= CapturedMessage.Verbosity == ELogVerbosity::Error;
			}
		}
		return Messages;
	}
}

UObject* UProceduralVegetationEditorSubsystem::ResolveToolDispatchTarget() const
{
	return GEditor ? GEditor->GetEditorSubsystem<UProceduralVegetationEditorSubsystem>() : nullptr;
}

void UProceduralVegetationEditorSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	// Executions run without a world, so PCG reports them done through its engine subsystem.
	if (UPCGEngineSubsystem* PCGEngineSubsystem = UPCGEngineSubsystem::Get())
	{
		PCGEngineSubsystem->GetOnPCGSourceGenerationDone().AddUObject(this, &UProceduralVegetationEditorSubsystem::OnPCGSourceGenerationDone);
	}
	UE::Editor::Assets::OnAssetsPreDelete.AddUObject(this, &UProceduralVegetationEditorSubsystem::OnAssetsPreDelete);
	FCoreUObjectDelegates::OnPackageReloaded.AddUObject(this, &UProceduralVegetationEditorSubsystem::OnPackageReloaded);
}

void UProceduralVegetationEditorSubsystem::Deinitialize()
{
	TArray<TObjectPtr<UProceduralVegetationGraph>> ExecutedGraphs;
	GraphExecutions.GetKeys(ExecutedGraphs);
	for (UProceduralVegetationGraph* Graph : ExecutedGraphs)
	{
		ReleaseExecution(Graph);
	}

	if (CancellationTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(CancellationTicker);
		CancellationTicker.Reset();
	}

	FCoreUObjectDelegates::OnPackageReloaded.RemoveAll(this);
	UE::Editor::Assets::OnAssetsPreDelete.RemoveAll(this);
	if (UPCGEngineSubsystem* PCGEngineSubsystem = UPCGEngineSubsystem::Get())
	{
		PCGEngineSubsystem->GetOnPCGSourceGenerationDone().RemoveAll(this);
	}

	Super::Deinitialize();
}

UProceduralVegetationGraph* UProceduralVegetationEditorSubsystem::CreateGraph(const FString& Name, const FString& Path, UObject* Source)
{
	using namespace UE::ProceduralVegetationEditor::SubsystemPrivate;

	if (Name.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("CreateGraph: Name must be provided."));
		return nullptr;
	}

	if (!CheckNameLengthOrRaise(TEXT("CreateGraph"), TEXT("The asset path"), Path / Name))
	{
		return nullptr;
	}

	UProceduralVegetation* SourceAsset = nullptr;
	if (Source)
	{
		SourceAsset = ResolveSourceAssetOrRaise(Source);
		if (!SourceAsset)
		{
			return nullptr;
		}
	}

	FString PackagePath;
	FString AssetName;
	FText Reason;
	if (!ResolveTargetPackagePath(Path, Name, PackagePath, AssetName, Reason))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("CreateGraph: '%s/%s' isn't a valid asset path: %s"), *Path, *Name, *Reason.ToString()));
		return nullptr;
	}

	if (!CanWriteAsset(PackagePath, AssetName, Reason))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("CreateGraph: Can't create an asset in '%s': %s"), *PackagePath, *Reason.ToString()));
		return nullptr;
	}

	UProceduralVegetationFactory* Factory = NewObject<UProceduralVegetationFactory>();
	Factory->SetSourceAsset(SourceAsset);
	UProceduralVegetation* Asset = Cast<UProceduralVegetation>(
		IAssetTools::Get().CreateAsset(AssetName, PackagePath, UProceduralVegetation::StaticClass(), Factory));
	if (!Asset)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("CreateGraph: Failed to create '%s' in '%s'."), *AssetName, *PackagePath));
		return nullptr;
	}

	return Cast<UProceduralVegetationGraph>(Asset->GetGraph());
}

TArray<FString> UProceduralVegetationEditorSubsystem::ListNodeTypes() const
{
	using namespace UE::ProceduralVegetationEditor::SubsystemPrivate;

	TArray<FString> NodeTypeNames;
	for (TObjectIterator<UClass> It; It; ++It)
	{
		if (!IsAddableNodeClass(*It))
		{
			continue;
		}

		if (const UPCGSettings* DefaultSettings = Cast<UPCGSettings>(It->GetDefaultObject()))
		{
			NodeTypeNames.Add(DefaultSettings->GetDefaultNodeName().ToString());
		}
	}
	NodeTypeNames.Sort();
	return NodeTypeNames;
}

FPVENodeDescription UProceduralVegetationEditorSubsystem::DescribeNode(const FString& NodeTypeName) const
{
	using namespace UE::ProceduralVegetationEditor::SubsystemPrivate;

	const UClass* SettingsClass = FindNodeClassOrRaise(TEXT("DescribeNode"), NodeTypeName);
	if (!SettingsClass)
	{
		return FPVENodeDescription();
	}

	const UPCGSettings* DefaultSettings = CastChecked<UPCGSettings>(SettingsClass->GetDefaultObject());

	FPVENodeDescription Description;
	Description.TypeName = NodeTypeName;
	Description.DefaultTitle = DefaultSettings->GetDefaultNodeTitle().ToString();
	Description.Tooltip = DefaultSettings->GetNodeTooltipText().ToString();
	return Description;
}

UProceduralVegetationGraph* UProceduralVegetationEditorSubsystem::GetGraph(UObject* Asset) const
{
	if (const UProceduralVegetationInstance* Instance = Cast<UProceduralVegetationInstance>(Asset))
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("GetGraph: '%s' is the instance inside a Subgraph node, not a PVE asset. It points at '%s'; call GetGraph on that asset instead."),
			*Asset->GetPathName(), *GetPathNameSafe(Instance->GetProceduralVegetationAsset())));
		return nullptr;
	}

	UProceduralVegetation* PVEAsset = Cast<UProceduralVegetation>(Asset);
	if (!PVEAsset)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("GetGraph: '%s' isn't a PVE asset."), *GetPathNameSafe(Asset)));
		return nullptr;
	}

	UProceduralVegetationGraph* Graph = Cast<UProceduralVegetationGraph>(PVEAsset->GetGraph());
	if (!Graph)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("GetGraph: PVE asset '%s' has no graph."), *PVEAsset->GetPathName()));
	}
	return Graph;
}

TArray<FPVEDataAssetSummary> UProceduralVegetationEditorSubsystem::ListDataAssets(const FString& ClassName, const FString& FolderPath, const FString& NameContains) const
{
	using namespace UE::ProceduralVegetationEditor::SubsystemPrivate;

	FARFilter Filter;
	Filter.bRecursiveClasses = true;

	TArray<FString> KnownClassNames;
	for (const TCHAR* ClassPath : DataAssetClassPaths)
	{
		const UClass* Class = UClass::TryFindTypeSlow<UClass>(ClassPath, EFindFirstObjectOptions::ExactClass);
		if (!ensureMsgf(Class, TEXT("ListDataAssets: PVE data asset class '%s' was not found; it may have been renamed."), ClassPath))
		{
			continue;
		}

		KnownClassNames.Add(Class->GetName());
		if (ClassName.IsEmpty() || Class->GetName() == ClassName)
		{
			Filter.ClassPaths.Add(Class->GetClassPathName());
		}
	}

	if (!ClassName.IsEmpty() && Filter.ClassPaths.IsEmpty())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
		TEXT("ListDataAssets: Unknown ClassName '%s'. Use one of: %s."), *ClassName, *FString::Join(KnownClassNames, TEXT(", "))));
		return {};
	}

	if (Filter.ClassPaths.IsEmpty())
	{
		return {};
	}

	if (!AddFolderFilterOrRaise(TEXT("ListDataAssets"), FolderPath, Filter))
	{
		return {};
	}

	TArray<FAssetData> Assets;
	IAssetRegistry::GetChecked().GetAssets(Filter, Assets);

	TArray<FPVEDataAssetSummary> Summaries;
	for (const FAssetData& Asset : Assets)
	{
		const FString AssetName = Asset.AssetName.ToString();
		if (!NameContains.IsEmpty() && !AssetName.Contains(NameContains))
		{
			continue;
		}

		FPVEDataAssetSummary& Summary = Summaries.AddDefaulted_GetRef();
		Summary.Path = Asset.GetSoftObjectPath().ToString();
		Summary.ClassName = Asset.AssetClassPath.GetAssetName().ToString();
		Summary.DisplayName = AssetName;
	}
	return Summaries;
}

TArray<FString> UProceduralVegetationEditorSubsystem::ListAssets(const FString& FolderPath, const FString& NameContains) const
{
	using namespace UE::ProceduralVegetationEditor::SubsystemPrivate;

	FARFilter Filter;
	Filter.ClassPaths.Add(UProceduralVegetation::StaticClass()->GetClassPathName());
	Filter.bRecursiveClasses = true;
	if (!AddFolderFilterOrRaise(TEXT("ListAssets"), FolderPath, Filter))
	{
		return {};
	}

	TArray<FAssetData> Assets;
	IAssetRegistry::GetChecked().GetAssets(Filter, Assets);

	TArray<FString> AssetPaths;
	for (const FAssetData& Asset : Assets)
	{
		if (NameContains.IsEmpty() || Asset.AssetName.ToString().Contains(NameContains))
		{
			AssetPaths.Add(Asset.GetSoftObjectPath().ToString());
		}
	}
	AssetPaths.Sort();
	return AssetPaths;
}

FPVEAddNodeResult UProceduralVegetationEditorSubsystem::AddNode(
	UObject* GraphOrAsset,
	const FString& NodeTypeName,
	const FString& NodeName,
	const FString& NodeTitle,
	const FString& NodeComment,
	int32 PositionX,
	int32 PositionY)
{
	using namespace UE::ProceduralVegetationEditor::SubsystemPrivate;

	UProceduralVegetationGraph* Graph = ResolvePVEGraph(GraphOrAsset);
	if (!Graph)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("AddNode: '%s' isn't a PVE graph or PVE asset. PVE nodes can only be added to PVE graphs."), *GetPathNameSafe(GraphOrAsset)));
		return FPVEAddNodeResult();
	}

	UClass* SettingsClass = FindNodeClassOrRaise(TEXT("AddNode"), NodeTypeName);
	if (!SettingsClass)
	{
		return FPVEAddNodeResult();
	}
	
	// Checked before anything is created, so a rejected call leaves the graph untouched.
	if (!CheckNameLengthOrRaise(TEXT("AddNode"), TEXT("NodeName"), NodeName)
	|| !CheckNameLengthOrRaise(TEXT("AddNode"), TEXT("NodeTitle"), NodeTitle))
	{
		  return FPVEAddNodeResult();
	}

	const bool bNameRequested = !NodeName.IsEmpty();
	if (bNameRequested)
	{
		FText Reason;
		if (!FName::IsValidXName(*NodeName, InvalidNodeNameCharacters, &Reason))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("AddNode: '%s' isn't a valid node name: %s"), *NodeName, *Reason.ToString()));
			return FPVEAddNodeResult();
		}

		if (const UObject* ExistingObject = StaticFindObjectFast(UObject::StaticClass(), Graph, FName(*NodeName)))
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(
				TEXT("AddNode: Node name '%s' is already used in this graph (by '%s'). Choose another name, or leave it empty to have one generated."),
				*NodeName, *ExistingObject->GetName()));
			return FPVEAddNodeResult();
		}
	}

	FScopedTransaction Transaction(LOCTEXT("AddNodeTransaction", "Add PVE Node"));
	Graph->Modify();

	UPCGSettings* DefaultNodeSettings = nullptr;
	UPCGNode* CreatedNode = Graph->AddNodeOfType(SettingsClass, DefaultNodeSettings);
	if (!CreatedNode)
	{
		Transaction.Cancel();
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("AddNode: Failed to add a '%s' node."), *NodeTypeName));
		return FPVEAddNodeResult();
	}

	if (bNameRequested)
	{
		CreatedNode->Rename(*NodeName, /*NewOuter=*/nullptr, REN_DontCreateRedirectors);
	}

	if (!NodeTitle.IsEmpty())
	{
		CreatedNode->SetNodeTitle(FName(*NodeTitle));
	}
	CreatedNode->NodeComment = NodeComment;
	CreatedNode->bCommentBubblePinned = false;
	CreatedNode->bCommentBubbleVisible = !NodeComment.IsEmpty();
	CreatedNode->SetNodePosition(PositionX, PositionY);

	Graph->MarkPackageDirty();
	Graph->ForceNotificationForEditor(EPCGChangeType::ExternalModification);

	FPVEAddNodeResult Result;
	Result.Node = CreatedNode;
	Result.Name = CreatedNode->GetName();
	Result.bNameGenerated = !bNameRequested;
	Result.TypeName = NodeTypeName;
	Result.Title = CreatedNode->GetNodeTitle(EPCGNodeTitleType::ListView).ToString();
	return Result;
}

FPVENodeSchema UProceduralVegetationEditorSubsystem::GetNodeSchema(const FString& NodeTypeName) const
{
	using namespace UE::ProceduralVegetationEditor::SubsystemPrivate;

	const UClass* SettingsClass = FindNodeClassOrRaise(TEXT("GetNodeSchema"), NodeTypeName);
	if (!SettingsClass)
	{
		return FPVENodeSchema();
	}

	const UPCGSettings* DefaultSettings = CastChecked<UPCGSettings>(SettingsClass->GetDefaultObject());

	FPVENodeSchema Schema;
	Schema.TypeName = NodeTypeName;

	// InputPinProperties() rather than AllInputPinProperties(): the automatic params pin isn't something to connect by hand.
	for (const FPCGPinProperties& PinProperties : DefaultSettings->InputPinProperties())
	{
		Schema.InputPins.Add(MakePinSchema(PinProperties));
	}
	for (const FPCGPinProperties& PinProperties : DefaultSettings->OutputPinProperties())
	{
		Schema.OutputPins.Add(MakePinSchema(PinProperties));
	}
	return Schema;
}

TArray<FPVEPinConnectionHint> UProceduralVegetationEditorSubsystem::SuggestPinConnections(const UPCGNode* FromNode, const UPCGNode* ToNode) const
{
	if (!FromNode || !ToNode)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("SuggestPinConnections: Both FromNode and ToNode must be existing nodes."));
		return {};
	}

	TArray<FPVEPinConnectionHint> Hints;
	for (const UPCGPin* OutputPin : FromNode->GetOutputPins())
	{
		if (!OutputPin)
		{
			continue;
		}

		for (const UPCGPin* InputPin : ToNode->GetInputPins())
		{
			if (!InputPin)
			{
				continue;
			}

			// The same check PCG applies when connecting, so a suggestion here is one a connect call accepts.
			const EPCGDataTypeCompatibilityResult Compatibility = OutputPin->GetCompatibilityWithOtherPin(InputPin);
			if (!PCGDataTypeCompatibilityResult::IsValid(Compatibility))
			{
				continue;
			}

			FPVEPinConnectionHint& Hint = Hints.AddDefaulted_GetRef();
			Hint.FromPinLabel = OutputPin->Properties.Label.ToString();
			Hint.ToPinLabel = InputPin->Properties.Label.ToString();
			Hint.bDirectMatch = Compatibility == EPCGDataTypeCompatibilityResult::Compatible;
			if (Compatibility == EPCGDataTypeCompatibilityResult::RequireConversion)
			{
				Hint.Note = TEXT("Requires an implicit conversion node");
			}
			else if (Compatibility == EPCGDataTypeCompatibilityResult::RequireFilter)
			{
				Hint.Note = TEXT("Requires a filter node");
			}
		}
	}
	return Hints;
}

UPVEExecutionAsyncResult* UProceduralVegetationEditorSubsystem::ExecuteGraph(UObject* GraphOrAsset)
{
	using namespace UE::ProceduralVegetationEditor::SubsystemPrivate;

	UPVEExecutionAsyncResult* Result = NewObject<UPVEExecutionAsyncResult>();

	FString Error;
	UProceduralVegetationGraph* Graph = ResolveExecutableGraph(TEXT("ExecuteGraph"), GraphOrAsset, Error);
	if (!Graph)
	{
		Result->SetError(Error);
		return Result;
	}

	if (const FPVEGraphExecution* Existing = GraphExecutions.Find(Graph))
	{
		if (Existing->PendingResult)
		{
			Result->SetError(FString::Printf(
				TEXT("ExecuteGraph: '%s' is already executing. Wait for it to finish, or call CancelExecution."), *Graph->GetPathName()));
			return Result;
		}
	}

	ReleaseExecution(Graph);

	UPCGDefaultExecutionSource* ExecutionSource = IPCGBaseSubsystem::CreateExecutionSource<UPCGDefaultExecutionSource>({ .GraphInterface = Graph });
	if (!ExecutionSource)
	{
		Result->SetError(FString::Printf(TEXT("ExecuteGraph: Couldn't start executing '%s'."), *Graph->GetPathName()));
		return Result;
	}

	// PCG re-executes a default execution source on every graph change. Here results change only on
	// ExecuteGraph, and graph changes mark the kept execution out of date instead.
	Graph->OnGraphChangedDelegate.RemoveAll(ExecutionSource);
	Graph->OnGraphChangedDelegate.AddUObject(this, &UProceduralVegetationEditorSubsystem::OnExecutedGraphChanged);
	ExecutionSource->GetExecutionState().GetInspection().EnableInspection();

	// Added before Generate(), which can report a failure to start straight away.
	FPVEGraphExecution& Execution = GraphExecutions.Add(Graph);
	Execution.ExecutionSource = ExecutionSource;
	Execution.PendingResult = Result;

	// Callers such as MCP clients can cancel the result. Its cancellation token has no callback, so it's polled.
	if (!CancellationTicker.IsValid())
	{
		CancellationTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this](float)
		{
			return ReleaseCancelledExecutions();
		}));
	}

	ExecutionSource->Generate();
	return Result;
}

void UProceduralVegetationEditorSubsystem::ReleaseExecution(UProceduralVegetationGraph* Graph)
{
	// Forgotten before cancelling: PCG reports a cancellation during Cancel(), and whoever awaits the result may start
	// a new execution of the same graph from there. With the entry already gone, the report is ignored and nothing
	// below can remove that new execution.
	FPVEGraphExecution Execution;
	if (!GraphExecutions.RemoveAndCopyValue(Graph, Execution))
	{
		return;
	}

	if (Graph)
	{
		Graph->OnGraphChangedDelegate.RemoveAll(this);
	}

	if (UPCGDefaultExecutionSource* ExecutionSource = Execution.ExecutionSource)
	{
		if (Execution.PendingResult)
		{
			ExecutionSource->GetExecutionState().Cancel();
		}

		// The same clean-up PCG does when it drops an execution source, so its per-source editor records don't build
		// up. The graph is unhooked as the PVE editor does when it closes, so the graph's asset can be deleted.
		if (IPCGEditorModule* PCGEditorModule = IPCGEditorModule::Get())
		{
			PCGEditorModule->ClearExecutionMetadata(ExecutionSource);
		}
		ExecutionSource->SetGraphInterface(nullptr);
		ExecutionSource->MarkAsGarbage();
	}

	if (Execution.PendingResult && !Execution.PendingResult->bIsComplete)
	{
		Execution.PendingResult->SetError(FString::Printf(TEXT("ExecuteGraph: The execution of '%s' was cancelled."), *GetPathNameSafe(Graph)));
	}
}

bool UProceduralVegetationEditorSubsystem::CancelExecution(UObject* GraphOrAsset)
{
	using namespace UE::ProceduralVegetationEditor::SubsystemPrivate;

	FString Error;
	UProceduralVegetationGraph* Graph = ResolveExecutableGraph(TEXT("CancelExecution"), GraphOrAsset, Error);
	if (!Graph)
	{
		UKismetSystemLibrary::RaiseScriptError(Error);
		return false;
	}

	const FPVEGraphExecution* Execution = GraphExecutions.Find(Graph);
	if (!Execution || !Execution->PendingResult)
	{
		return false;
	}

	// A cancelled execution's outputs are incomplete, so it isn't kept.
	ReleaseExecution(Graph);
	return true;
}

FPVEExecutionState UProceduralVegetationEditorSubsystem::GetExecutionState(UObject* GraphOrAsset) const
{
	using namespace UE::ProceduralVegetationEditor::SubsystemPrivate;

	FPVEExecutionState State;
	FString Error;
	UProceduralVegetationGraph* Graph = ResolveExecutableGraph(TEXT("GetExecutionState"), GraphOrAsset, Error);
	if (!Graph)
	{
		UKismetSystemLibrary::RaiseScriptError(Error);
		return State;
	}

	// Only finished or in-progress executions are kept; cancelled and stopped ones are released.
	if (const FPVEGraphExecution* Execution = GraphExecutions.Find(Graph))
	{
		State.bIsRunning = Execution->PendingResult != nullptr;
		State.bHasResult = !State.bIsRunning;
		State.bIsOutOfDate = Execution->bIsOutOfDate;
	}
	return State;
}

TArray<FPVEExportNodeSettings> UProceduralVegetationEditorSubsystem::GetExportSettings(UObject* GraphOrAsset, const FString& ExportNode) const
{
	using namespace UE::ProceduralVegetationEditor::SubsystemPrivate;

	TArray<FPVEExportNodeSettings> ExportNodes;
	FString Error;
	const UProceduralVegetationGraph* Graph = ResolveExecutableGraph(TEXT("GetExportSettings"), GraphOrAsset, Error);
	if (!Graph)
	{
		UKismetSystemLibrary::RaiseScriptError(Error);
		return ExportNodes;
	}

	// Like the editor's Export: only the main graph's nodes, with the settings set on the node.
	TArray<FString> ExportNodeNames;
	for (const UPCGNode* Node : Graph->GetNodes())
	{
		const UPVExportSettings* Settings = Node ? Cast<UPVExportSettings>(Node->GetSettings()) : nullptr;
		if (!Settings)
		{
			continue;
		}

		FString NodeName = Node->GetName();
		// Node names are object names, which don't depend on case.
		if (ExportNode.IsEmpty() || NodeName.Equals(ExportNode, ESearchCase::IgnoreCase))
		{
			FPVEExportNodeSettings& Entry = ExportNodes.AddDefaulted_GetRef();
			Entry.NodeName = NodeName;
			Entry.Settings = Settings->ExportSettings;
		}
		ExportNodeNames.Add(MoveTemp(NodeName));
	}

	if (!ExportNode.IsEmpty() && ExportNodes.IsEmpty())
	{
		const FString ExportNodeList = ExportNodeNames.IsEmpty()
			? FString(TEXT("It has no Export nodes."))
			: FString::Printf(TEXT("Its Export nodes: %s."), *FString::Join(ExportNodeNames, TEXT(", ")));
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(
			TEXT("GetExportSettings: '%s' has no Export node named '%s'. %s"), *Graph->GetPathName(), *ExportNode, *ExportNodeList));
	}
	return ExportNodes;
}

FPVEExportSupport UProceduralVegetationEditorSubsystem::GetExportSupport() const
{
	// The same checks ExportVegetationAsMesh uses to decide whether Nanite and Nanite foliage are kept.
	FPVEExportSupport Support;
	Support.bNaniteSupported = DoesPlatformSupportNanite(GMaxRHIShaderPlatform);
	Support.bNaniteFoliageSupported = Support.bNaniteSupported && NaniteAssembliesSupported();
	return Support;
}

void UProceduralVegetationEditorSubsystem::OnPCGSourceGenerationDone(IPCGBaseSubsystem* PCGSubsystem, IPCGGraphExecutionSource* ExecutionSource, EPCGGenerationStatus Status)
{
	using namespace UE::ProceduralVegetationEditor::SubsystemPrivate;

	// PCG reports every execution in the editor here; only the ones ExecuteGraph started are handled.
	UPCGDefaultExecutionSource* DefaultExecutionSource = Cast<UPCGDefaultExecutionSource>(ExecutionSource);
	if (!DefaultExecutionSource)
	{
		return;
	}

	UProceduralVegetationGraph* Graph = nullptr;
	FPVEGraphExecution* Execution = nullptr;
	for (TPair<TObjectPtr<UProceduralVegetationGraph>, FPVEGraphExecution>& GraphExecution : GraphExecutions)
	{
		if (GraphExecution.Value.ExecutionSource == DefaultExecutionSource)
		{
			Graph = GraphExecution.Key;
			Execution = &GraphExecution.Value;
			break;
		}
	}

	if (!Execution || !Execution->PendingResult)
	{
		return;
	}

	UPVEExecutionAsyncResult* Result = Execution->PendingResult;
	Execution->PendingResult = nullptr;

	if (Status == EPCGGenerationStatus::Completed)
	{
		bool bHasErrors = false;
		FPVEExecutionResult Value;
		Value.Messages = GatherExecutionMessages(*DefaultExecutionSource, bHasErrors);
		Value.bIsOutOfDate = Execution->bIsOutOfDate;
		if (Value.bIsOutOfDate)
		{
			FPVEExecutionMessage& Message = Value.Messages.AddDefaulted_GetRef();
			Message.Severity = ::ToString(ELogVerbosity::Warning);
			Message.Message = TEXT("The graph changed while it was executing, so this result is out of date. Execute it again.");
		}
		Value.bSucceeded = !bHasErrors && !Value.bIsOutOfDate;
		Result->SetValue(MoveTemp(Value));
		return;
	}

	// Cancellations never get here: ReleaseExecution forgets an execution before cancelling it.
	bool bHasErrors = false;
	FString Details;
	for (const FPVEExecutionMessage& Message : GatherExecutionMessages(*DefaultExecutionSource, bHasErrors))
	{
		Details += FString::Printf(TEXT("\n%s %s: %s"), *Message.Severity, *Message.NodeName, *Message.Message);
	}
	const FString Error = FString::Printf(TEXT("ExecuteGraph: The execution of '%s' stopped before finishing.%s"), *GetPathNameSafe(Graph), *Details);

	// A stopped execution's outputs are incomplete, so it isn't kept. Released before completing the result,
	// in case whoever awaits it starts a new execution of the same graph straight away.
	ReleaseExecution(Graph);
	Result->SetError(Error);
}

void UProceduralVegetationEditorSubsystem::OnExecutedGraphChanged(UPCGGraphInterface* Graph, EPCGChangeType ChangeType)
{
	// The same changes UPCGDefaultExecutionSource::OnGraphChanged ignores before re-executing.
	if (ChangeType == EPCGChangeType::None || ChangeType == EPCGChangeType::Cosmetic || ChangeType == EPCGChangeType::GraphCustomization)
	{
		return;
	}

	if (FPVEGraphExecution* Execution = GraphExecutions.Find(Cast<UProceduralVegetationGraph>(Graph)))
	{
		Execution->bIsOutOfDate = true;
	}
}

void UProceduralVegetationEditorSubsystem::OnAssetsPreDelete(const TArray<UObject*>& Assets)
{
	// A kept execution references its graph, which would make the delete dialog report the asset as in use. This
	// runs before the delete is confirmed, so a cancelled delete also loses the kept result. It has to: the delete
	// dialog checks for references right after this event.
	TArray<UProceduralVegetationGraph*> GraphsToRelease;
	for (const TPair<TObjectPtr<UProceduralVegetationGraph>, FPVEGraphExecution>& GraphExecution : GraphExecutions)
	{
		if (GraphExecution.Key && Assets.Contains(GraphExecution.Key->GetOuter()))
		{
			GraphsToRelease.Add(GraphExecution.Key);
		}
	}

	for (UProceduralVegetationGraph* Graph : GraphsToRelease)
	{
		ReleaseExecution(Graph);
	}
}

void UProceduralVegetationEditorSubsystem::OnPackageReloaded(EPackageReloadPhase Phase, FPackageReloadedEvent* Event)
{
	// Released before fix-up, while the map keys still point at the old graphs: fix-up repoints them in place without
	// rehashing the map, and the change listeners would stay on the old graphs.
	if (Phase != EPackageReloadPhase::PrePackageFixup || !Event)
	{
		return;
	}

	TArray<UProceduralVegetationGraph*> GraphsToRelease;
	for (const TPair<TObjectPtr<UProceduralVegetationGraph>, FPVEGraphExecution>& GraphExecution : GraphExecutions)
	{
		if (GraphExecution.Key && GraphExecution.Key->GetPackage() == Event->GetOldPackage())
		{
			GraphsToRelease.Add(GraphExecution.Key);
		}
	}

	for (UProceduralVegetationGraph* Graph : GraphsToRelease)
	{
		ReleaseExecution(Graph);
	}
}

bool UProceduralVegetationEditorSubsystem::ReleaseCancelledExecutions()
{
	TArray<UProceduralVegetationGraph*> CancelledGraphs;
	for (const TPair<TObjectPtr<UProceduralVegetationGraph>, FPVEGraphExecution>& GraphExecution : GraphExecutions)
	{
		if (GraphExecution.Value.PendingResult && GraphExecution.Value.PendingResult->IsCanceled())
		{
			CancelledGraphs.Add(GraphExecution.Key);
		}
	}

	for (UProceduralVegetationGraph* Graph : CancelledGraphs)
	{
		ReleaseExecution(Graph);
	}

	// Checked after releasing, since whoever awaits a cancelled result may have started a new execution meanwhile.
	for (const TPair<TObjectPtr<UProceduralVegetationGraph>, FPVEGraphExecution>& GraphExecution : GraphExecutions)
	{
		if (GraphExecution.Value.PendingResult)
		{
			return true;
		}
	}

	CancellationTicker.Reset();
	return false;
}

#undef LOCTEXT_NAMESPACE
