// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigMapperDefinitionService.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "CrossRig/RigMapperGraphPatchService.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Math/UnrealMathUtility.h"
#include "RigMapper.h"
#include "RigMapperEditorGraphUtils.h"
#include "RigMapperGraph/RigMapperDefinitionEditorGraph.h"
#include "RigMapperGraph/RigMapperDefinitionEditorGraphNode.h"
#include "UObject/Package.h"


namespace UE::RigMapper::DefinitionService::Private
{
	static bool MatchesNameFilter(const FString& InName, const FString& InFilter)
	{
		if (InFilter.IsEmpty())
		{
			return true;
		}
		if (InFilter.Contains(TEXT("*")) || InFilter.Contains(TEXT("?")))
		{
			return InName.MatchesWildcard(InFilter, ESearchCase::IgnoreCase);
		}
		return InName.Contains(InFilter, ESearchCase::IgnoreCase);
	}

	static void ApplyPage(TArray<FRigMapperScriptNodeInfo>& InOutNodes, int32 InOffset, int32 InLimit)
	{
		if (InOffset > 0)
		{
			const int32 Start = FMath::Min(InOffset, InOutNodes.Num());
			InOutNodes.RemoveAt(0, Start);
		}
		if (InLimit > 0 && InOutNodes.Num() > InLimit)
		{
			InOutNodes.SetNum(InLimit);
		}
	}

	static FRigMapperScriptNodeInfo MakeGraphNodeInfo(const URigMapperDefinitionEditorGraphNode& InNode)
	{
		FRigMapperScriptNodeInfo Info;
		Info.Name = InNode.NodeName;
		Info.NodeType = InNode.GetNodeType();
		Info.NodeGuid = InNode.NodeGuid;
		Info.PositionX = InNode.NodePosX;
		Info.PositionY = InNode.NodePosY;
		const TArray<UEdGraphPin*>& InputPins = InNode.GetInputPins();
		Info.InputNames.Reserve(InputPins.Num());
		Info.InputConstants.Reserve(InputPins.Num());
		for (int32 PinIndex = 0; PinIndex < InputPins.Num(); ++PinIndex)
		{
			const UEdGraphPin* Pin = InputPins[PinIndex];
			FString LinkedName;
			if (Pin && Pin->LinkedTo.Num() > 0)
			{
				if (const URigMapperDefinitionEditorGraphNode* LinkedNode =
					Cast<URigMapperDefinitionEditorGraphNode>(Pin->LinkedTo[0]->GetOwningNode()))
				{
					LinkedName = LinkedNode->NodeName;
				}
			}
			Info.InputNames.Add(LinkedName);
			double Constant = 0.0;
			if (LinkedName.IsEmpty())
			{
				if (const URigMapperDefinitionEditorGraphNode_MathOp* MathNode =
					Cast<URigMapperDefinitionEditorGraphNode_MathOp>(&InNode))
				{
					if (MathNode->Inputs.IsValidIndex(PinIndex))
					{
						Constant = MathNode->Inputs[PinIndex].ConstantValue;
					}
				}
			}
			Info.InputConstants.Add(Constant);
		}
		if (InNode.GetNodeType() == ERigMapperFeatureType::Output && Info.InputNames.Num() > 0)
		{
			Info.DrivenBy = Info.InputNames[0];
		}
		return Info;
	}

	static void AppendDefinitionNodes(const URigMapperDefinition& InDefinition, TArray<FRigMapperScriptNodeInfo>& OutNodes)
	{
		for (const FString& Input : InDefinition.Inputs)
		{
			FRigMapperScriptNodeInfo Info;
			Info.Name = Input;
			Info.NodeType = ERigMapperFeatureType::Input;
			OutNodes.Add(Info);
		}
		for (const FRigMapperWsFeature& Feature : InDefinition.Features.WeightedSums)
		{
			FRigMapperScriptNodeInfo Info;
			Info.Name = Feature.Name;
			Info.NodeType = ERigMapperFeatureType::WeightedSum;
			for (const TPair<FString, double>& Pair : Feature.Inputs)
			{
				Info.InputNames.Add(Pair.Key);
				Info.InputConstants.Add(0.0);
			}
			OutNodes.Add(Info);
		}
		for (const FRigMapperSdkFeature& Feature : InDefinition.Features.SDKs)
		{
			FRigMapperScriptNodeInfo Info;
			Info.Name = Feature.Name;
			Info.NodeType = ERigMapperFeatureType::SDK;
			if (!Feature.Input.IsEmpty())
			{
				Info.InputNames.Add(Feature.Input);
				Info.InputConstants.Add(0.0);
			}
			OutNodes.Add(Info);
		}
		for (const FRigMapperMultiplyFeature& Feature : InDefinition.Features.Multiply)
		{
			FRigMapperScriptNodeInfo Info;
			Info.Name = Feature.Name;
			Info.NodeType = ERigMapperFeatureType::Multiply;
			for (const FString& Input : Feature.Inputs)
			{
				Info.InputNames.Add(Input);
				Info.InputConstants.Add(0.0);
			}
			OutNodes.Add(Info);
		}
		for (const FRigMapperMathFeature& Feature : InDefinition.Features.MathOps)
		{
			FRigMapperScriptNodeInfo Info;
			Info.Name = Feature.Name;
			Info.NodeType = ERigMapperFeatureType::MathOp;
			for (const FRigMapperMathInput& Input : Feature.Inputs)
			{
				Info.InputNames.Add(Input.NodeName);
				Info.InputConstants.Add(Input.ConstantValue);
			}
			OutNodes.Add(Info);
		}
		for (const TPair<FString, FString>& Pair : InDefinition.Outputs)
		{
			FRigMapperScriptNodeInfo Info;
			Info.Name = Pair.Key;
			Info.NodeType = ERigMapperFeatureType::Output;
			Info.DrivenBy = Pair.Value;
			if (!Pair.Value.IsEmpty())
			{
				Info.InputNames.Add(Pair.Value);
				Info.InputConstants.Add(0.0);
			}
			OutNodes.Add(Info);
		}
		for (const FString& NullOutput : InDefinition.NullOutputs)
		{
			FRigMapperScriptNodeInfo Info;
			Info.Name = NullOutput;
			Info.NodeType = ERigMapperFeatureType::NullOutput;
			OutNodes.Add(Info);
		}
	}
}

FString FRigMapperDefinitionService::DescribeDefinition(URigMapperDefinition* Definition)
{
	if (!Definition)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("No RigMapper definition was given."));
		return TEXT("{\"error\":\"No RigMapper definition was given.\"}");
	}
	return FRigMapperGraphPatchService::DescribeDefinition(Definition);
}

FRigMapperScriptDocumentInfo FRigMapperDefinitionService::GetDocument(URigMapperDefinition* Definition)
{
	FRigMapperScriptDocumentInfo Info;
	Info.Definition = Definition;
	if (!Definition)
	{
		Info.Status = TEXT("No RigMapper definition was given.");
		UKismetSystemLibrary::RaiseScriptError(Info.Status);
		return Info;
	}
	Info.bSucceeded = true;
	Info.bPackageDirty = Definition->GetOutermost()->IsDirty();
	Info.bEditorOpen = UE::RigMapper::EditorGraph::IsDefinitionEditorOpen(Definition);
	if (URigMapperDefinitionEditorGraph* Graph = UE::RigMapper::EditorGraph::FindInitializedGraph(Definition))
	{
		Info.bHasEditorGraph = true;
		Info.bHasUnappliedGraphChanges = Graph->IsDefinitionOutOfSync();
		Info.GraphGuid = Graph->GraphGuid;
		Info.bInSyncConflict = Graph->HasSyncConflictWithDefinition();
	}
	if (Info.bInSyncConflict)
	{
		Info.Status = TEXT("The editor graph holds unapplied changes AND the definition changed outside the graph. Saving will not persist the graph edits; resolve the conflict first.");
	}
	else
	{
		Info.Status = Info.bHasUnappliedGraphChanges
			? TEXT("The editor graph holds unapplied changes; they are compiled on save.")
			: TEXT("The document matches the last applied definition.");
	}
	return Info;
}

FRigMapperScriptNodeList FRigMapperDefinitionService::ListNodes(URigMapperDefinition* Definition, const FString& NameFilter,
	int32 Offset, int32 Limit)
{
	using namespace UE::RigMapper::DefinitionService::Private;
	FRigMapperScriptNodeList Result;
	if (!Definition)
	{
		Result.Status = TEXT("No RigMapper definition was given.");
		UKismetSystemLibrary::RaiseScriptError(Result.Status);
		return Result;
	}
	Result.bSucceeded = true;
	TArray<FRigMapperScriptNodeInfo> Nodes;
	if (URigMapperDefinitionEditorGraph* Graph = UE::RigMapper::EditorGraph::FindInitializedGraph(Definition))
	{
		Result.bFromEditorGraph = true;
		for (UEdGraphNode* Node : Graph->Nodes)
		{
			if (URigMapperDefinitionEditorGraphNode* RigMapperNode = Cast<URigMapperDefinitionEditorGraphNode>(Node))
			{
				if (MatchesNameFilter(RigMapperNode->NodeName, NameFilter))
				{
					Nodes.Add(MakeGraphNodeInfo(*RigMapperNode));
				}
			}
		}
		Result.Status = TEXT("Listed nodes from the unsaved editor graph.");
	}
	else
	{
		AppendDefinitionNodes(*Definition, Nodes);
		if (!NameFilter.IsEmpty())
		{
			Nodes.RemoveAll([NameFilter](const FRigMapperScriptNodeInfo& Node)
			{
				return !MatchesNameFilter(Node.Name, NameFilter);
			});
		}
		Result.Status = TEXT("Listed nodes from the saved definition; no editor graph is open.");
	}
	ApplyPage(Nodes, Offset, Limit);
	Result.Nodes = MoveTemp(Nodes);
	return Result;
}

FRigMapperScriptValidationReport FRigMapperDefinitionService::ValidateDefinition(URigMapperDefinition* Definition)
{
	FRigMapperScriptValidationReport Report;
	if (!Definition)
	{
		Report.Status = TEXT("No RigMapper definition was given.");
		UKismetSystemLibrary::RaiseScriptError(Report.Status);
		return Report;
	}
	Report.bSucceeded = true;
	URigMapperDefinition* Target = Definition;
	if (URigMapperDefinitionEditorGraph* Graph = UE::RigMapper::EditorGraph::FindInitializedGraph(Definition))
	{
		Target = NewObject<URigMapperDefinition>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
		Graph->ApplyToDefinition(Target);
		Report.bFromEditorGraph = true;
	}
	// IsDefinitionValid, not Validate: Validate writes bValidated through Modify(), which would dirty
	// the live asset from a Read verb. The scratch branch is transient either way.
	Report.bValid = Target->IsDefinitionValid(&Report.Context, false, true);
	Report.Status = Report.bValid
		? (Report.bFromEditorGraph
			? TEXT("The unsaved graph compiles to a valid definition.")
			: TEXT("The saved definition is valid."))
		: (Report.bFromEditorGraph
			? TEXT("The unsaved graph has validation errors.")
			: TEXT("The saved definition has validation errors."));
	return Report;
}

FRigMapperScriptEvaluateResult FRigMapperDefinitionService::EvaluateDefinition(URigMapperDefinition* Definition,
	const TArray<FRigMapperScriptSample>& Inputs)
{
	FRigMapperScriptEvaluateResult Result;
	if (!Definition)
	{
		Result.Status = TEXT("No RigMapper definition was given.");
		UKismetSystemLibrary::RaiseScriptError(Result.Status);
		return Result;
	}

	for (const FRigMapperScriptSample& Sample : Inputs)
	{
		if (!FMath::IsFinite(Sample.Value))
		{
			Result.Status = FString::Printf(TEXT("Sample '%s' is not a finite number."), *Sample.Name);
			UKismetSystemLibrary::RaiseScriptError(Result.Status);
			return Result;
		}
	}

	URigMapperDefinition* Target = Definition;
	if (URigMapperDefinitionEditorGraph* Graph = UE::RigMapper::EditorGraph::FindInitializedGraph(Definition))
	{
		Target = NewObject<URigMapperDefinition>((UObject*)GetTransientPackage(), NAME_None, RF_Transient);
		Graph->ApplyToDefinition(Target);
		Result.bFromEditorGraph = true;
	}

	// IsDefinitionValid, not Validate: Validate writes bValidated through Modify(), which would dirty
	// the live asset from a Read verb.
	FRigMapperValidationContext Context;
	Result.bValid = Target->IsDefinitionValid(&Context, false, true);

	FacialRigMapping::FRigMapper Mapper;
	if (!Mapper.LoadDefinition(Target))
	{
		Result.Status = Result.bFromEditorGraph
			? TEXT("The unsaved graph could not be compiled for evaluation.")
			: TEXT("The saved definition could not be compiled for evaluation.");
		UKismetSystemLibrary::RaiseScriptError(Result.Status);
		return Result;
	}

	TArray<FString> UnknownNames;
	for (const FRigMapperScriptSample& Sample : Inputs)
	{
		const FName InputName(*Sample.Name);
		if (!Mapper.SetDirectValue(InputName, Sample.Value))
		{
			UnknownNames.Add(Sample.Name);
		}
	}

	const TMap<FName, double> OutputValues = Mapper.GetOutputValues(true);
	Result.Outputs.Reserve(OutputValues.Num());
	for (const TPair<FName, double>& Pair : OutputValues)
	{
		FRigMapperScriptSample Output;
		Output.Name = Pair.Key.ToString();
		Output.Value = Pair.Value;
		Result.Outputs.Add(Output);
	}

	Result.bSucceeded = true;
	if (UnknownNames.Num() > 0)
	{
		Result.Status = FString::Printf(TEXT("Evaluated with unknown input names: %s."), *FString::Join(UnknownNames, TEXT(", ")));
	}
	else
	{
		Result.Status = Result.bFromEditorGraph
			? TEXT("Evaluated the unsaved editor graph.")
			: TEXT("Evaluated the saved definition.");
	}
	return Result;
}

FRigMapperScriptAssetList FRigMapperDefinitionService::ListDefinitions(const FString& PathFilter)
{
	FRigMapperScriptAssetList Result;
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	FARFilter Filter;
	Filter.ClassPaths.Add(URigMapperDefinition::StaticClass()->GetClassPathName());
	Filter.bRecursiveClasses = true;
	Filter.bRecursivePaths = true;
	if (!PathFilter.IsEmpty())
	{
		FString Normalized = PathFilter;
		Normalized.ReplaceInline(TEXT("\\"), TEXT("/"));
		if (Normalized.EndsWith(TEXT("/")))
		{
			Normalized.LeftChopInline(1);
		}
		Filter.PackagePaths.Add(*Normalized);
	}

	TArray<FAssetData> Assets;
	Registry.GetAssets(Filter, Assets);
	Result.Assets.Reserve(Assets.Num());
	for (const FAssetData& Asset : Assets)
	{
		FRigMapperScriptAssetInfo Info;
		Info.bSucceeded = true;
		Info.AssetPath = Asset.GetObjectPathString();
		Info.Status = Asset.AssetName.ToString();
		Info.Definition = Cast<URigMapperDefinition>(Asset.FastGetAsset(false));
		Result.Assets.Add(Info);
	}
	Result.bSucceeded = true;
	Result.Status = FString::Printf(TEXT("Found %d RigMapper definition(s)."), Result.Assets.Num());
	return Result;
}
