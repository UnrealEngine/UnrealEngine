// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigMapperGraphService.h"

#include "Animation/AnimSequence.h"
#include "CrossRig/RigMapperPreviewViewModel.h"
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
			Out.Document = URigMapperDefinitionService::GetDocument(InDefinition);
		}
		if (!InResult.bSucceeded)
		{
			UKismetSystemLibrary::RaiseScriptError(InResult.Error);
		}
		return Out;
	}

	static FRigMapperDefinitionEditorToolkit* FindToolkit(URigMapperDefinition* InDefinition, FString& OutError)
	{
		if (!InDefinition)
		{
			OutError = TEXT("No RigMapper definition was given.");
			return nullptr;
		}
		FRigMapperDefinitionEditorToolkit* Toolkit = UE::RigMapper::EditorGraph::FindDefinitionToolkit(InDefinition);
		if (!Toolkit)
		{
			OutError = TEXT("No definition editor is open for this asset. Open this asset's definition editor first.");
		}
		return Toolkit;
	}

	static FRigMapperScriptPreviewInfo MakePreviewInfo(const FRigMapperPreviewViewModel& InPreview, const FString& InStatus)
	{
		FRigMapperScriptPreviewInfo Info;
		Info.bSucceeded = true;
		Info.Status = InStatus;
		Info.SourceMeshPath = InPreview.GetSourceMeshPath();
		Info.TargetMeshPath = InPreview.GetTargetMeshPath();
		if (const UAnimSequence* Animation = InPreview.GetSourceAnimation())
		{
			Info.AnimationPath = Animation->GetPathName();
		}
		Info.bPlaying = InPreview.IsPlaying();
		Info.Position = InPreview.GetPlaybackPosition();
		Info.Length = InPreview.GetPlaybackLength();
		Info.bIsolateEnabled = InPreview.IsInjectionEnabled();
		Info.IsolatedInputNames = InPreview.GetInjectedInputNames();
		Info.IsolateSummary = InPreview.GetInjectionSummary();
		Info.SetupWarning = InPreview.GetSetupWarning();
		// FRigMapperPreviewStats is not reflected, so it is mirrored field by field.
		const FRigMapperPreviewStats& Stats = InPreview.GetLastStats();
		Info.MatchedInputCount = Stats.MatchedInputCount;
		Info.DefinitionInputCount = Stats.DefinitionInputCount;
		Info.WrittenOutputCount = Stats.WrittenOutputCount;
		Info.bEvaluationFailed = Stats.bEvaluationFailed;
		Info.StatsSummary = Stats.ToString();
		return Info;
	}

	static FRigMapperScriptPreviewInfo FailPreview(const FRigMapperPreviewViewModel& InPreview, const FString& InError)
	{
		FRigMapperScriptPreviewInfo Info = MakePreviewInfo(InPreview, InError);
		Info.bSucceeded = false;
		UKismetSystemLibrary::RaiseScriptError(InError);
		return Info;
	}

	/** The open definition editor's preview model. On failure raises the script error and fills OutFailure. */
	static TSharedPtr<FRigMapperPreviewViewModel> FindPreview(URigMapperDefinition* InDefinition, FRigMapperScriptPreviewInfo& OutFailure)
	{
		FString Error;
		const FRigMapperDefinitionEditorToolkit* Toolkit = FindToolkit(InDefinition, Error);
		TSharedPtr<FRigMapperPreviewViewModel> Preview = Toolkit ? Toolkit->GetPreviewViewModel() : nullptr;
		if (Toolkit && !Preview)
		{
			Error = TEXT("The definition editor has no live preview.");
		}
		if (!Preview)
		{
			OutFailure = FRigMapperScriptPreviewInfo();
			OutFailure.Status = Error;
			UKismetSystemLibrary::RaiseScriptError(Error);
		}
		return Preview;
	}
}

FRigMapperScriptGraphEditResult URigMapperGraphService::AddNode(URigMapperDefinition* Definition, const FRigMapperScriptNodeSpec& Spec)
{
	return UE::RigMapper::GraphService::Private::ToScript(Definition, FRigMapperGraphEditService::AddNode(Definition, Spec));
}

FRigMapperScriptGraphEditResult URigMapperGraphService::RemoveNode(URigMapperDefinition* Definition, const FString& Name)
{
	return UE::RigMapper::GraphService::Private::ToScript(Definition, FRigMapperGraphEditService::RemoveNode(Definition, Name));
}

FRigMapperScriptGraphEditResult URigMapperGraphService::RenameNode(URigMapperDefinition* Definition, const FString& OldName, const FString& NewName)
{
	return UE::RigMapper::GraphService::Private::ToScript(Definition, FRigMapperGraphEditService::RenameNode(Definition, OldName, NewName));
}

FRigMapperScriptGraphEditResult URigMapperGraphService::Connect(URigMapperDefinition* Definition, const FRigMapperScriptLinkSpec& Link)
{
	return UE::RigMapper::GraphService::Private::ToScript(Definition, FRigMapperGraphEditService::Connect(Definition, Link));
}

FRigMapperScriptGraphEditResult URigMapperGraphService::Disconnect(URigMapperDefinition* Definition, const FString& Name, int32 InputIndex)
{
	return UE::RigMapper::GraphService::Private::ToScript(Definition, FRigMapperGraphEditService::Disconnect(Definition, Name, InputIndex));
}

FRigMapperScriptGraphEditResult URigMapperGraphService::SetNodePosition(URigMapperDefinition* Definition, const FString& Name, double X, double Y)
{
	return UE::RigMapper::GraphService::Private::ToScript(Definition, FRigMapperGraphEditService::SetNodePosition(Definition, Name, X, Y));
}

FRigMapperScriptGraphEditResult URigMapperGraphService::SetWeightedSum(URigMapperDefinition* Definition, const FString& Name,
	const TArray<FRigMapperScriptWeightedInput>& Inputs, bool bSetRange, const FRigMapperFeatureRange& Range)
{
	return UE::RigMapper::GraphService::Private::ToScript(Definition,
		FRigMapperGraphEditService::SetWeightedSum(Definition, Name, Inputs, bSetRange, Range));
}

FRigMapperScriptGraphEditResult URigMapperGraphService::SetSdkKeys(URigMapperDefinition* Definition, const FString& Name,
	const TArray<FRigMapperSdkKey>& Keys)
{
	return UE::RigMapper::GraphService::Private::ToScript(Definition, FRigMapperGraphEditService::SetSdkKeys(Definition, Name, Keys));
}

FRigMapperScriptGraphEditResult URigMapperGraphService::SetMathOp(URigMapperDefinition* Definition, const FString& Name,
	ERigMapperMathOperation Operation, const TArray<FRigMapperScriptMathOperand>& Operands)
{
	return UE::RigMapper::GraphService::Private::ToScript(Definition,
		FRigMapperGraphEditService::SetMathOp(Definition, Name, Operation, Operands));
}

FRigMapperScriptSelectionResult URigMapperGraphService::SelectNodes(URigMapperDefinition* Definition, const TArray<FString>& Names)
{
	FRigMapperScriptSelectionResult Result;
	FString Error;
	FRigMapperDefinitionEditorToolkit* Toolkit = UE::RigMapper::GraphService::Private::FindToolkit(Definition, Error);
	if (!Toolkit)
	{
		Result.Status = Error;
		UKismetSystemLibrary::RaiseScriptError(Error);
		return Result;
	}

	if (!Toolkit->SelectNodesByName(Names, Error))
	{
		Result.Status = Error;
		UKismetSystemLibrary::RaiseScriptError(Error);
		return Result;
	}

	Result.bSucceeded = true;
	Result.SelectedNames = Toolkit->GetSelectedNodeNames();
	Result.Status = TEXT("Selected the requested nodes.");
	Result.Document = URigMapperDefinitionService::GetDocument(Definition);
	return Result;
}

FRigMapperScriptSelectionResult URigMapperGraphService::FocusNode(URigMapperDefinition* Definition, const FString& Name)
{
	FRigMapperScriptSelectionResult Result;
	FString Error;
	FRigMapperDefinitionEditorToolkit* Toolkit = UE::RigMapper::GraphService::Private::FindToolkit(Definition, Error);
	if (!Toolkit)
	{
		Result.Status = Error;
		UKismetSystemLibrary::RaiseScriptError(Error);
		return Result;
	}

	if (!Toolkit->FocusNodeByName(Name, Error))
	{
		Result.Status = Error;
		UKismetSystemLibrary::RaiseScriptError(Error);
		return Result;
	}

	Result.bSucceeded = true;
	Result.SelectedNames = Toolkit->GetSelectedNodeNames();
	Result.Status = TEXT("Focused the node and its connected chain.");
	Result.Document = URigMapperDefinitionService::GetDocument(Definition);
	return Result;
}

FRigMapperScriptSelectionResult URigMapperGraphService::GetSelectedNodes(URigMapperDefinition* Definition)
{
	using namespace UE::RigMapper::GraphService::Private;
	FRigMapperScriptSelectionResult Result;
	FString Error;
	FRigMapperDefinitionEditorToolkit* Toolkit = FindToolkit(Definition, Error);
	if (!Toolkit)
	{
		Result.Status = Error;
		UKismetSystemLibrary::RaiseScriptError(Error);
		return Result;
	}
	Result.bSucceeded = true;
	Result.SelectedNames = Toolkit->GetSelectedNodeNames();
	Result.Status = Result.SelectedNames.IsEmpty() ? TEXT("No RigMapper nodes are selected.")
		: FString::Printf(TEXT("%d RigMapper node(s) selected."), Result.SelectedNames.Num());
	Result.Document = URigMapperDefinitionService::GetDocument(Definition);
	return Result;
}

FRigMapperScriptGraphEditResult URigMapperGraphService::LayoutNodes(URigMapperDefinition* Definition)
{
	return UE::RigMapper::GraphService::Private::ToScript(Definition, FRigMapperGraphEditService::LayoutNodes(Definition));
}

FRigMapperScriptGraphEditResult URigMapperGraphService::AddComment(URigMapperDefinition* Definition, const FString& Text,
	const TArray<FString>& EncloseNames, double X, double Y)
{
	return UE::RigMapper::GraphService::Private::ToScript(Definition,
		FRigMapperGraphEditService::AddComment(Definition, Text, EncloseNames, X, Y));
}

FRigMapperScriptPreviewInfo URigMapperGraphService::GetPreviewState(URigMapperDefinition* Definition)
{
	using namespace UE::RigMapper::GraphService::Private;
	FRigMapperScriptPreviewInfo Failure;
	const TSharedPtr<FRigMapperPreviewViewModel> Preview = FindPreview(Definition, Failure);
	return Preview ? MakePreviewInfo(*Preview, TEXT("Read the preview state.")) : Failure;
}

FRigMapperScriptPreviewInfo URigMapperGraphService::SetPreviewAnimation(URigMapperDefinition* Definition, const FSoftObjectPath& Animation)
{
	using namespace UE::RigMapper::GraphService::Private;
	FRigMapperScriptPreviewInfo Failure;
	const TSharedPtr<FRigMapperPreviewViewModel> Preview = FindPreview(Definition, Failure);
	if (!Preview)
	{
		return Failure;
	}
	UAnimSequence* Sequence = nullptr;
	if (!Animation.IsNull())
	{
		Sequence = Cast<UAnimSequence>(Animation.TryLoad());
		if (!Sequence)
		{
			return FailPreview(*Preview, FString::Printf(TEXT("'%s' is not an Animation Sequence."), *Animation.ToString()));
		}
	}
	Preview->SetSourceAnimation(Sequence);
	return MakePreviewInfo(*Preview, Sequence ? TEXT("Set the preview animation.") : TEXT("Cleared the preview animation."));
}

FRigMapperScriptPreviewInfo URigMapperGraphService::SetPreviewPlaying(URigMapperDefinition* Definition, bool bPlaying)
{
	using namespace UE::RigMapper::GraphService::Private;
	FRigMapperScriptPreviewInfo Failure;
	const TSharedPtr<FRigMapperPreviewViewModel> Preview = FindPreview(Definition, Failure);
	if (!Preview)
	{
		return Failure;
	}
	if (bPlaying && Preview->GetPlaybackLength() <= 0.0f)
	{
		return FailPreview(*Preview, TEXT("The preview has no animation to play. Call SetPreviewAnimation first."));
	}
	Preview->SetPlaying(bPlaying);
	return MakePreviewInfo(*Preview, bPlaying ? TEXT("Preview playing.") : TEXT("Preview paused."));
}

FRigMapperScriptPreviewInfo URigMapperGraphService::SetPreviewPosition(URigMapperDefinition* Definition, double TimeSeconds)
{
	using namespace UE::RigMapper::GraphService::Private;
	FRigMapperScriptPreviewInfo Failure;
	const TSharedPtr<FRigMapperPreviewViewModel> Preview = FindPreview(Definition, Failure);
	if (!Preview)
	{
		return Failure;
	}
	if (!FMath::IsFinite(TimeSeconds))
	{
		return FailPreview(*Preview, TEXT("TimeSeconds must be finite."));
	}
	const float Length = Preview->GetPlaybackLength();
	if (Length <= 0.0f)
	{
		return FailPreview(*Preview, TEXT("The preview has no animation to scrub. Call SetPreviewAnimation first."));
	}
	// Same as scrubbing in the Preview tab: a scrubbed pose is one the caller wants to inspect, not play past.
	Preview->SetPlaying(false);
	Preview->SetPlaybackPosition(FMath::Clamp(static_cast<float>(TimeSeconds), 0.0f, Length));
	return MakePreviewInfo(*Preview, TEXT("Scrubbed the preview."));
}

FRigMapperScriptPreviewInfo URigMapperGraphService::SetPreviewIsolate(URigMapperDefinition* Definition, bool bEnabled)
{
	using namespace UE::RigMapper::GraphService::Private;
	FRigMapperScriptPreviewInfo Failure;
	const TSharedPtr<FRigMapperPreviewViewModel> Preview = FindPreview(Definition, Failure);
	if (!Preview)
	{
		return Failure;
	}
	Preview->SetInjectionEnabled(bEnabled);
	if (bEnabled && Preview->GetInjectedInputNames().IsEmpty())
	{
		return MakePreviewInfo(*Preview, TEXT("Isolate is on, but the graph selection drives no inputs. Select nodes (SelectNodes) to isolate them."));
	}
	return MakePreviewInfo(*Preview, bEnabled ? TEXT("Isolate on.") : TEXT("Isolate off."));
}
