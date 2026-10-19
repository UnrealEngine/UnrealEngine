// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigMapperGraphService.h"

#include "Kismet/KismetSystemLibrary.h"
#include "RigMapperDefinitionEditorToolkit.h"
#include "RigMapperDefinitionService.h"
#include "RigMapperEditorGraphUtils.h"
#include "RigMapperGraph/RigMapperGraphEditService.h"


namespace UE::RigMapper::GraphService::Private
{
	static FRigMapperScriptGraphEditResult ToScript(URigMapperDefinition* InDefinition, const FRigMapperGraphEditService::FResult& InResult)
	{
		FRigMapperScriptGraphEditResult Out;
		Out.bSucceeded = InResult.bSucceeded;
		Out.Status = InResult.Error;
		Out.AffectedNodeName = InResult.NodeName;
		Out.AffectedNodeGuid = InResult.NodeGuid;
		if (InDefinition)
		{
			Out.Document = FRigMapperDefinitionService::GetDocument(InDefinition);
		}
		if (!InResult.bSucceeded)
		{
			UKismetSystemLibrary::RaiseScriptError(InResult.Error);
		}
		return Out;
	}
}

FRigMapperScriptGraphEditResult FRigMapperGraphService::AddNode(URigMapperDefinition* Definition, const FRigMapperScriptNodeSpec& Spec)
{
	return UE::RigMapper::GraphService::Private::ToScript(Definition, FRigMapperGraphEditService::AddNode(Definition, Spec));
}

FRigMapperScriptGraphEditResult FRigMapperGraphService::RemoveNode(URigMapperDefinition* Definition, const FString& Name)
{
	return UE::RigMapper::GraphService::Private::ToScript(Definition, FRigMapperGraphEditService::RemoveNode(Definition, Name));
}

FRigMapperScriptGraphEditResult FRigMapperGraphService::RenameNode(URigMapperDefinition* Definition, const FString& OldName, const FString& NewName)
{
	return UE::RigMapper::GraphService::Private::ToScript(Definition, FRigMapperGraphEditService::RenameNode(Definition, OldName, NewName));
}

FRigMapperScriptGraphEditResult FRigMapperGraphService::Connect(URigMapperDefinition* Definition, const FRigMapperScriptLinkSpec& Link)
{
	return UE::RigMapper::GraphService::Private::ToScript(Definition, FRigMapperGraphEditService::Connect(Definition, Link));
}

FRigMapperScriptGraphEditResult FRigMapperGraphService::Disconnect(URigMapperDefinition* Definition, const FString& Name, int32 InputIndex)
{
	return UE::RigMapper::GraphService::Private::ToScript(Definition, FRigMapperGraphEditService::Disconnect(Definition, Name, InputIndex));
}

FRigMapperScriptGraphEditResult FRigMapperGraphService::SetNodePosition(URigMapperDefinition* Definition, const FString& Name, double X, double Y)
{
	return UE::RigMapper::GraphService::Private::ToScript(Definition, FRigMapperGraphEditService::SetNodePosition(Definition, Name, X, Y));
}

FRigMapperScriptGraphEditResult FRigMapperGraphService::SetWeightedSum(URigMapperDefinition* Definition, const FString& Name,
	const TArray<FRigMapperScriptWeightedInput>& Inputs, bool bSetRange, const FRigMapperFeatureRange& Range)
{
	return UE::RigMapper::GraphService::Private::ToScript(Definition,
		FRigMapperGraphEditService::SetWeightedSum(Definition, Name, Inputs, bSetRange, Range));
}

FRigMapperScriptGraphEditResult FRigMapperGraphService::SetSdkKeys(URigMapperDefinition* Definition, const FString& Name,
	const TArray<FRigMapperSdkKey>& Keys)
{
	return UE::RigMapper::GraphService::Private::ToScript(Definition, FRigMapperGraphEditService::SetSdkKeys(Definition, Name, Keys));
}

FRigMapperScriptGraphEditResult FRigMapperGraphService::SetMathOp(URigMapperDefinition* Definition, const FString& Name,
	ERigMapperMathOperation Operation, const TArray<FRigMapperScriptMathOperand>& Operands)
{
	return UE::RigMapper::GraphService::Private::ToScript(Definition,
		FRigMapperGraphEditService::SetMathOp(Definition, Name, Operation, Operands));
}

FRigMapperScriptSelectionResult FRigMapperGraphService::SelectNodes(URigMapperDefinition* Definition, const TArray<FString>& Names)
{
	FRigMapperScriptSelectionResult Result;
	if (!Definition)
	{
		Result.Status = TEXT("No RigMapper definition was given.");
		UKismetSystemLibrary::RaiseScriptError(Result.Status);
		return Result;
	}
	FRigMapperDefinitionEditorToolkit* Toolkit = UE::RigMapper::EditorGraph::FindDefinitionToolkit(Definition);
	if (!Toolkit)
	{
		Result.Status = TEXT("No definition editor is open for this asset. Open this asset's definition editor first.");
		UKismetSystemLibrary::RaiseScriptError(Result.Status);
		return Result;
	}

	FString Error;
	if (!Toolkit->SelectNodesByName(Names, Error))
	{
		Result.Status = Error;
		UKismetSystemLibrary::RaiseScriptError(Error);
		return Result;
	}

	Result.bSucceeded = true;
	Result.SelectedNames = Toolkit->GetSelectedNodeNames();
	Result.Status = TEXT("Selected the requested nodes.");
	Result.Document = FRigMapperDefinitionService::GetDocument(Definition);
	return Result;
}

FRigMapperScriptSelectionResult FRigMapperGraphService::FocusNode(URigMapperDefinition* Definition, const FString& Name)
{
	FRigMapperScriptSelectionResult Result;
	if (!Definition)
	{
		Result.Status = TEXT("No RigMapper definition was given.");
		UKismetSystemLibrary::RaiseScriptError(Result.Status);
		return Result;
	}
	FRigMapperDefinitionEditorToolkit* Toolkit = UE::RigMapper::EditorGraph::FindDefinitionToolkit(Definition);
	if (!Toolkit)
	{
		Result.Status = TEXT("No definition editor is open for this asset. Open this asset's definition editor first.");
		UKismetSystemLibrary::RaiseScriptError(Result.Status);
		return Result;
	}

	FString Error;
	if (!Toolkit->FocusNodeByName(Name, Error))
	{
		Result.Status = Error;
		UKismetSystemLibrary::RaiseScriptError(Error);
		return Result;
	}

	Result.bSucceeded = true;
	Result.SelectedNames = Toolkit->GetSelectedNodeNames();
	Result.Status = TEXT("Focused the node and its connected chain.");
	Result.Document = FRigMapperDefinitionService::GetDocument(Definition);
	return Result;
}
