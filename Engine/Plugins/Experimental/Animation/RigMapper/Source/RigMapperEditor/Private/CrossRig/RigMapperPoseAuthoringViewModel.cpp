// Copyright Epic Games, Inc. All Rights Reserved.

#include "CrossRig/RigMapperPoseAuthoringViewModel.h"

#include "Animation/DebugSkelMeshComponent.h"
#include "CrossRig/RigMapperAuthoringSetupResolver.h"
#include "CrossRig/RigMapperPoseAuthoringDriver.h"
#include "CrossRig/RigMapperPoseAuthoringSessionIO.h"
#include "CrossRig/RigMapperPoseMappingService.h"
#include "Engine/World.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/WorldSettings.h"
#include "RigMapperGraph/RigMapperDefinitionEditorGraph.h"
#include "RigMapperGraph/RigMapperDefinitionEditorGraphNode.h"

namespace UE::RigMapper::PoseAuthoring::View
{
	static TArray<FString> CollectGraphFeatureNames(URigMapperDefinitionEditorGraph* InGraph)
	{
		TArray<FString> Names;
		if (InGraph == nullptr)
		{
			return Names;
		}
		for (UEdGraphNode* GraphNode : InGraph->Nodes)
		{
			if (const URigMapperDefinitionEditorGraphNode* Node = Cast<URigMapperDefinitionEditorGraphNode>(GraphNode))
			{
				if (!Node->NodeName.IsEmpty())
				{
					Names.Add(Node->NodeName);
				}
			}
		}
		return Names;
	}

	static FBox GetLocalFramingBounds(const UDebugSkelMeshComponent& InComponent)
	{
		if (const USkeletalMesh* Mesh = InComponent.GetSkeletalMeshAsset())
		{
			// Component bounds can cover an entire physics skeleton even when the displayed mesh is only one part.
			return Mesh->GetImportedBounds().GetBox();
		}
		return FBox(ForceInit);
	}

	static FBox GetWorldFramingBounds(const UDebugSkelMeshComponent& InComponent)
	{
		const FBox LocalBounds = GetLocalFramingBounds(InComponent);
		return LocalBounds.IsValid ? LocalBounds.TransformBy(InComponent.GetComponentTransform()) : FBox(ForceInit);
	}
}

namespace UE::RigMapper::PoseAuthoring::Guidance
{
	/** Compares values the way the runtime sees them: processor inputs are floats. */
	static bool IsAtValue(double InValue, double InReference)
	{
		return static_cast<float>(InValue) == static_cast<float>(InReference);
	}

	static double GetNeutral(const FRigMapperAuthoringSide& InSide, const FRigMapperAuthoringChannel& InChannel)
	{
		const FRigMapperPoseValue* Neutral = InSide.Neutral.FindValue(InChannel.Name);
		return Neutral ? Neutral->Value : InChannel.NeutralValue;
	}

	static bool IsPosed(const FRigMapperAuthoringSide& InSide)
	{
		return InSide.Channels.ContainsByPredicate([&InSide](const FRigMapperAuthoringChannel& InChannel)
		{
			return InChannel.bIncluded && !IsAtValue(InChannel.Value, GetNeutral(InSide, InChannel));
		});
	}

	static FString JoinNames(const TArray<FString>& InNames)
	{
		constexpr int32 MaxShown = 3;
		TArray<FString> Shown;
		for (int32 Index = 0; Index < InNames.Num() && Index < MaxShown; ++Index)
		{
			Shown.Add(TEXT("'") + InNames[Index] + TEXT("'"));
		}
		FString Result = FString::Join(Shown, TEXT(", "));
		if (InNames.Num() > MaxShown)
		{
			Result += FString::Printf(TEXT(" and %d more"), InNames.Num() - MaxShown);
		}
		return Result;
	}

	static bool DiffersFromRest(const FRigMapperAuthoringSide& InSide, const FRigMapperPoseSnapshot& InRest)
	{
		for (const FRigMapperPoseValue& Value : InSide.Neutral.Values)
		{
			const FRigMapperPoseValue* Rest = InRest.FindValue(Value.Name);
			if (!Rest || !IsAtValue(Value.Value, Rest->Value))
			{
				return true;
			}
		}
		return false;
	}
}

FRigMapperPoseAuthoringScene::FRigMapperPoseAuthoringScene()
	: FAdvancedPreviewScene(FPreviewScene::ConstructionValues()
		.AllowAudioPlayback(false)
		.ShouldSimulatePhysics(false)
		.SetTransactional(false))
{
	GetWorld()->GetWorldSettings()->bEnableWorldBoundsChecks = false;
}

void FRigMapperPoseAuthoringScene::Tick(float InDeltaTime)
{
	if (bActive)
	{
		FAdvancedPreviewScene::Tick(InDeltaTime);
		GetWorld()->Tick(LEVELTICK_All, InDeltaTime);
	}
}

void FRigMapperPoseAuthoringScene::SetActive(bool bInActive)
{
	bActive = bInActive;
}

FRigMapperPoseAuthoringViewModel::FRigMapperPoseAuthoringViewModel(URigMapperDefinitionEditorGraph* InGraph)
	: Graph(InGraph)
	, Scene(MakeShared<FRigMapperPoseAuthoringScene>())
{
	if (InGraph && InGraph->GetDefinition())
	{
		Session.DefinitionPath = InGraph->GetDefinition()->GetPathName();
	}
	Status = TEXT("Choose source and target rigs. This wizard owns its poses; Preview and Sequencer are not used.");
}

FRigMapperPoseAuthoringViewModel::~FRigMapperPoseAuthoringViewModel()
{
	Shutdown();
}

const FRigMapperPoseAuthoringSession& FRigMapperPoseAuthoringViewModel::GetSession() const
{
	return Session;
}

const FRigMapperAuthoringSide& FRigMapperPoseAuthoringViewModel::GetSide(bool bSource) const
{
	return bSource ? Session.Source : Session.Target;
}

void FRigMapperPoseAuthoringViewModel::RebuildChannelIndex() const
{
	SourceChannelIndex.Reset();
	TargetChannelIndex.Reset();
	SourceChannelIndex.Reserve(Session.Source.Channels.Num());
	TargetChannelIndex.Reserve(Session.Target.Channels.Num());
	for (int32 Index = 0; Index < Session.Source.Channels.Num(); ++Index)
	{
		SourceChannelIndex.Add(Session.Source.Channels[Index].Name, Index);
	}
	for (int32 Index = 0; Index < Session.Target.Channels.Num(); ++Index)
	{
		TargetChannelIndex.Add(Session.Target.Channels[Index].Name, Index);
	}
	bChannelIndexValid = true;
}

void FRigMapperPoseAuthoringViewModel::InvalidateChannelIndex()
{
	bChannelIndexValid = false;
	++ChannelRevision;
}

uint32 FRigMapperPoseAuthoringViewModel::GetChannelRevision() const
{
	return ChannelRevision;
}

const FRigMapperAuthoringChannel* FRigMapperPoseAuthoringViewModel::FindChannel(bool bSource, const FString& InName) const
{
	if (!bChannelIndexValid)
	{
		RebuildChannelIndex();
	}
	const TArray<FRigMapperAuthoringChannel>& Channels = GetSide(bSource).Channels;
	const FChannelIndexMap* Index = bSource ? &SourceChannelIndex : &TargetChannelIndex;
	const int32* ChannelIndex = Index->Find(InName);
	// Positions are only as fresh as the last InvalidateChannelIndex. A side replaced without it must
	// cost a rebuild, never an out-of-range read or a write to the wrong channel.
	// A miss also rebuilds: a same-length replacement list can hold a name the stale index lacks.
	// Capped at once per frame so rows still naming a removed channel cannot rebuild on every poll.
	const bool bStaleHit = ChannelIndex && (!Channels.IsValidIndex(*ChannelIndex)
		|| !Channels[*ChannelIndex].Name.Equals(InName, ESearchCase::CaseSensitive));
	const bool bRetryMiss = !ChannelIndex && LastMissRebuildFrame != GFrameCounter;
	if (bStaleHit || bRetryMiss)
	{
		LastMissRebuildFrame = GFrameCounter;
		RebuildChannelIndex();
		ChannelIndex = Index->Find(InName);
	}
	return ChannelIndex && Channels.IsValidIndex(*ChannelIndex) ? &Channels[*ChannelIndex] : nullptr;
}

FRigMapperAuthoringChannel* FRigMapperPoseAuthoringViewModel::FindChannelMutable(bool bSource, const FString& InName)
{
	return const_cast<FRigMapperAuthoringChannel*>(FindChannel(bSource, InName));
}

TSharedRef<FRigMapperPoseAuthoringScene> FRigMapperPoseAuthoringViewModel::GetScene() const
{
	return Scene.ToSharedRef();
}

FBox FRigMapperPoseAuthoringViewModel::GetPreviewBounds() const
{
	FBox Bounds(ForceInit);
	if (SourceDriver && SourceDriver->GetComponent())
	{
		Bounds += UE::RigMapper::PoseAuthoring::View::GetWorldFramingBounds(*SourceDriver->GetComponent());
	}
	if (TargetDriver && TargetDriver->GetComponent())
	{
		Bounds += UE::RigMapper::PoseAuthoring::View::GetWorldFramingBounds(*TargetDriver->GetComponent());
	}
	if (bShowingMapped && MappedDriver && MappedDriver->GetComponent())
	{
		Bounds += UE::RigMapper::PoseAuthoring::View::GetWorldFramingBounds(*MappedDriver->GetComponent());
	}
	return Bounds;
}

bool FRigMapperPoseAuthoringViewModel::IsConfigured() const
{
	return !bClosed && SourceDriver.IsValid() && TargetDriver.IsValid();
}

bool FRigMapperPoseAuthoringViewModel::IsDirty() const
{
	return bDirty;
}

bool FRigMapperPoseAuthoringViewModel::HasProposal() const
{
	return bHasProposal && !bClosed;
}

bool FRigMapperPoseAuthoringViewModel::CanCommitProposal() const
{
	return HasProposal() && bComparisonValid;
}

bool FRigMapperPoseAuthoringViewModel::IsShowingMapped() const
{
	return bShowingMapped;
}

const FString& FRigMapperPoseAuthoringViewModel::GetStatus() const
{
	return Status;
}

const FString& FRigMapperPoseAuthoringViewModel::GetSessionFilename() const
{
	return SessionFilename;
}

const FString& FRigMapperPoseAuthoringViewModel::GetProposalSummary() const
{
	return Proposal.Summary;
}

bool FRigMapperPoseAuthoringViewModel::SetError(const FString& InError)
{
	Status = InError;
	return false;
}

void FRigMapperPoseAuthoringViewModel::MarkEdited(bool bInvalidateProposal)
{
	bDirty = true;
	bReadinessValid = false;
	bCustomNeutralValid = false;
	++ChannelRevision;
	if (bInvalidateProposal)
	{
		InvalidateProposal();
	}
}

void FRigMapperPoseAuthoringViewModel::MarkPoseValueEdited()
{
	bDirty = true;
	// Readiness only reads live values while no examples exist (IsPosed). Once examples exist it
	// depends on inclusion/examples/neutral/rule, so slider ticks keep the cached proposal path.
	if (Session.Examples.IsEmpty())
	{
		bReadinessValid = false;
	}
}

void FRigMapperPoseAuthoringViewModel::InvalidateProposal()
{
	bReadinessValid = false;
	const bool bHadMappedRig = MappedDriver.IsValid();
	bHasProposal = false;
	bShowingMapped = false;
	bComparisonValid = false;
	Proposal = FRigMapperPoseMappingProposal();
	MappedDriver.Reset();
	ProposalEvaluator.SetDefinition(nullptr);
	if (ProposalDefinition.IsValid())
	{
		ProposalDefinition->InvalidateCache();
	}
	ProposalDefinition.Reset();
	if (bHadMappedRig)
	{
		UpdatePlacement();
	}
}

bool FRigMapperPoseAuthoringViewModel::Configure(
	const FRigMapperAuthoringRigSettings& InSource, const FRigMapperAuthoringRigSettings& InTarget)
{
	if (bClosed)
	{
		return SetError(TEXT("This editor has closed."));
	}

	TUniquePtr<FRigMapperPoseAuthoringDriver> NewSource = MakeUnique<FRigMapperPoseAuthoringDriver>();
	TUniquePtr<FRigMapperPoseAuthoringDriver> NewTarget = MakeUnique<FRigMapperPoseAuthoringDriver>();
	FRigMapperAuthoringSide SourceSide;
	FRigMapperAuthoringSide TargetSide;
	FString Error;
	if (!NewSource->Initialize(*Scene, InSource, SourceSide, Error))
	{
		return SetError(TEXT("Source: ") + Error);
	}
	if (!NewTarget->Initialize(*Scene, InTarget, TargetSide, Error))
	{
		return SetError(TEXT("Target: ") + Error);
	}

	InvalidateProposal();
	SourceDriver = MoveTemp(NewSource);
	TargetDriver = MoveTemp(NewTarget);
	SourceRestNeutral = SourceSide.Neutral;
	TargetRestNeutral = TargetSide.Neutral;
	Session.Source = MoveTemp(SourceSide);
	Session.Target = MoveTemp(TargetSide);
	Session.Examples.Reset();
	Session.ExampleReplays.Reset();
	Session.GroupId = FGuid::NewGuid();
	InvalidateChannelIndex();
	MarkEdited(false);
	UpdatePlacement();
	Status = TEXT("Source is on the left; desired target is on the right. Include channels, pose each side, then Add Example.");
	const FString SourceWarning = SourceDriver->GetSetupWarning();
	const FString TargetWarning = TargetDriver->GetSetupWarning();
	if (!SourceWarning.IsEmpty())
	{
		Status += TEXT("\nSource: ") + SourceWarning;
	}
	if (!TargetWarning.IsEmpty())
	{
		Status += TEXT("\nTarget: ") + TargetWarning;
	}
	return true;
}

bool FRigMapperPoseAuthoringViewModel::SetChannelValue(bool bSource, const FString& InName, double InValue)
{
	if (!IsConfigured() || !FMath::IsFinite(InValue))
	{
		return SetError(TEXT("A configured rig and a finite channel value are required."));
	}
	FRigMapperAuthoringSide& Side = bSource ? Session.Source : Session.Target;
	FRigMapperAuthoringChannel* Channel = FindChannelMutable(bSource, InName);
	if (!Channel || !Channel->bEditable)
	{
		return SetError(TEXT("This channel is read-only. Freeze an animation frame before editing its curves."));
	}
	if (FMath::Abs(InValue) > static_cast<double>(MAX_flt))
	{
		return SetError(TEXT("This value cannot be represented by the rig's float channel."));
	}
	// ApplyPose can rewrite channel values while clamping before it fails, so snapshot values
	// (cheap doubles, no string copies) and restore them all on failure.
	TArray<double> PreviousValues;
	PreviousValues.Reserve(Side.Channels.Num());
	for (const FRigMapperAuthoringChannel& Existing : Side.Channels)
	{
		PreviousValues.Add(Existing.Value);
	}
	const float RuntimeValue = static_cast<float>(InValue);
	Channel->Value = static_cast<double>(RuntimeValue);
	FString Error;
	FRigMapperPoseAuthoringDriver* Driver = bSource ? SourceDriver.Get() : TargetDriver.Get();
	if (!Driver->ApplyPose(Side, Error))
	{
		for (int32 Index = 0; Index < Side.Channels.Num(); ++Index)
		{
			Side.Channels[Index].Value = PreviousValues[Index];
		}
		return SetError(Error);
	}
	MarkPoseValueEdited();
	if (bShowingMapped)
	{
		// The live edit already committed; comparison rebuild is best-effort (same as ResetPose).
		RefreshMappedPose();
	}
	else
	{
		Status = TEXT("Live pose updated. Add Example to use these values when creating the mapping.");
	}
	return true;
}

void FRigMapperPoseAuthoringViewModel::SetChannelIncluded(bool bSource, const FString& InName, bool bIncluded)
{
	if (FRigMapperAuthoringChannel* Channel = FindChannelMutable(bSource, InName))
	{
		if (Channel->bIncluded != bIncluded)
		{
			Channel->bIncluded = bIncluded;
			MarkEdited(true);
		}
	}
}

bool FRigMapperPoseAuthoringViewModel::SetMixerWeight(const FString& InName, double InWeight)
{
	if (!FMath::IsFinite(InWeight))
	{
		return SetError(TEXT("Mixer weights must be finite."));
	}
	if (FRigMapperAuthoringChannel* Channel = FindChannelMutable(true, InName))
	{
		Channel->MixerWeight = InWeight;
		MarkEdited(true);
		return true;
	}
	return SetError(TEXT("The source channel no longer exists."));
}

void FRigMapperPoseAuthoringViewModel::SetLabel(const FString& InLabel)
{
	// The session codec rejects empty names at save time; rejecting here keeps the failure next
	// to the field that caused it instead of surfacing later as an unexplained save error.
	const FString Trimmed = InLabel.TrimStartAndEnd();
	if (Trimmed.IsEmpty())
	{
		SetError(TEXT("Mapping name must not be empty."));
		return;
	}
	if (!Session.Label.Equals(Trimmed, ESearchCase::CaseSensitive))
	{
		Session.Label = Trimmed;
		MarkEdited(true);
	}
}

void FRigMapperPoseAuthoringViewModel::SetRule(ERigMapperAuthoringRule InRule)
{
	if (Session.Rule != InRule)
	{
		Session.Rule = InRule;
		MarkEdited(true);
	}
}

bool FRigMapperPoseAuthoringViewModel::ResetPose(bool bSource, bool bIncludedOnly)
{
	if (!IsConfigured())
	{
		return false;
	}
	FRigMapperAuthoringSide& Side = bSource ? Session.Source : Session.Target;
	if (Side.Settings.Provider == ERigMapperAuthoringProvider::AnimationFrame && !Side.Settings.bFrozenFrame)
	{
		return SetError(TEXT("Freeze the animation frame before resetting individual curves."));
	}
	TArray<double> PreviousValues;
	PreviousValues.Reserve(Side.Channels.Num());
	for (FRigMapperAuthoringChannel& Channel : Side.Channels)
	{
		PreviousValues.Add(Channel.Value);
		if (!bIncludedOnly || Channel.bIncluded)
		{
			Channel.Value = Channel.NeutralValue;
		}
	}
	FString Error;
	if (!(bSource ? SourceDriver : TargetDriver)->ApplyPose(Side, Error))
	{
		for (int32 Index = 0; Index < Side.Channels.Num(); ++Index)
		{
			Side.Channels[Index].Value = PreviousValues[Index];
		}
		return SetError(Error);
	}
	MarkPoseValueEdited();
	if (bShowingMapped)
	{
		RefreshMappedPose();
	}
	return true;
}

FRigMapperPoseSnapshot FRigMapperPoseAuthoringViewModel::MakeSnapshot(const FRigMapperAuthoringSide& InSide, bool bIncludedOnly)
{
	FRigMapperPoseSnapshot Snapshot;
	Snapshot.Provider = InSide.Settings.Provider == ERigMapperAuthoringProvider::ControlCurves
		? ERigMapperPoseCaptureProvider::ControlRigControls : ERigMapperPoseCaptureProvider::Curves;
	if (InSide.Settings.Provider == ERigMapperAuthoringProvider::AnimationFrame)
	{
		Snapshot.Provider = ERigMapperPoseCaptureProvider::AnimFrame;
	}
	Snapshot.CapturedAtUtc = FDateTime::UtcNow();
	for (const FRigMapperAuthoringChannel& Channel : InSide.Channels)
	{
		if (!bIncludedOnly || Channel.bIncluded)
		{
			Snapshot.SetValue(Channel.Name, Channel.Value);
		}
	}
	return Snapshot;
}

bool FRigMapperPoseAuthoringViewModel::SetCurrentPoseAsNeutral()
{
	if (!IsConfigured() || !Session.Examples.IsEmpty())
	{
		return SetError(TEXT("Set neutral before adding examples, or start a new mapping group first."));
	}
	for (FRigMapperAuthoringSide* Side : { &Session.Source, &Session.Target })
	{
		Side->Neutral = MakeSnapshot(*Side, false);
		for (FRigMapperAuthoringChannel& Channel : Side->Channels)
		{
			Channel.NeutralValue = Channel.Value;
		}
	}
	MarkEdited(true);
	Status = TEXT("Neutral updated: the current source and target poses are now the starting pose that examples are measured from.");
	return true;
}

bool FRigMapperPoseAuthoringViewModel::RevertNeutralToRest()
{
	if (!IsConfigured() || !Session.Examples.IsEmpty())
	{
		return SetError(TEXT("The neutral is locked while examples exist. Remove them or start a New Group first."));
	}
	const FRigMapperPoseSnapshot* Rests[] = { &SourceRestNeutral, &TargetRestNeutral };
	FRigMapperAuthoringSide* Sides[] = { &Session.Source, &Session.Target };
	for (int32 SideIndex = 0; SideIndex < 2; ++SideIndex)
	{
		Sides[SideIndex]->Neutral = *Rests[SideIndex];
		for (FRigMapperAuthoringChannel& Channel : Sides[SideIndex]->Channels)
		{
			if (const FRigMapperPoseValue* Rest = Rests[SideIndex]->FindValue(Channel.Name))
			{
				Channel.NeutralValue = Rest->Value;
			}
		}
	}
	MarkEdited(true);
	Status = TEXT("Neutral reverted to the rigs' rest poses.");
	return true;
}

bool FRigMapperPoseAuthoringViewModel::HasCustomNeutral() const
{
	using namespace UE::RigMapper::PoseAuthoring::Guidance;
	if (bCustomNeutralValid)
	{
		return bCachedCustomNeutral;
	}
	bCustomNeutralValid = true;
	bCachedCustomNeutral = IsConfigured()
		&& (DiffersFromRest(Session.Source, SourceRestNeutral) || DiffersFromRest(Session.Target, TargetRestNeutral));
	return bCachedCustomNeutral;
}

void FRigMapperPoseAuthoringViewModel::ExcludeChannels(bool bSource, const TArray<FString>& InNames)
{
	FRigMapperAuthoringSide& Side = bSource ? Session.Source : Session.Target;
	int32 ExcludedCount = 0;
	for (FRigMapperAuthoringChannel& Channel : Side.Channels)
	{
		if (Channel.bIncluded && InNames.Contains(Channel.Name))
		{
			Channel.bIncluded = false;
			++ExcludedCount;
		}
	}
	if (ExcludedCount > 0)
	{
		MarkEdited(true);
		Status = FString::Printf(TEXT("Excluded %d %s channel(s). Existing examples keep their recorded values."),
			ExcludedCount, bSource ? TEXT("source") : TEXT("target"));
	}
}

const FRigMapperPoseAuthoringViewModel::FReadiness& FRigMapperPoseAuthoringViewModel::GetReadiness() const
{
	using namespace UE::RigMapper::PoseAuthoring::Guidance;
	if (bReadinessValid)
	{
		return CachedReadiness;
	}
	bReadinessValid = true;
	FReadiness& Result = CachedReadiness;
	Result = FReadiness();
	if (!IsConfigured())
	{
		Result.Message = TEXT("Choose the source and target rigs first.");
		return Result;
	}

	TArray<const FRigMapperAuthoringChannel*> Sources;
	int32 TargetCount = 0;
	for (const FRigMapperAuthoringChannel& Channel : Session.Source.Channels)
	{
		if (Channel.bIncluded)
		{
			Sources.Add(&Channel);
		}
	}
	for (const FRigMapperAuthoringChannel& Channel : Session.Target.Channels)
	{
		TargetCount += Channel.bIncluded ? 1 : 0;
	}
	if (Sources.IsEmpty() || TargetCount == 0)
	{
		Result.Step = 1;
		Result.Message = FString::Printf(TEXT("Check Include on at least one %s channel."),
			Sources.IsEmpty() && TargetCount == 0 ? TEXT("source and one target") : Sources.IsEmpty() ? TEXT("source") : TEXT("target"));
		return Result;
	}

	const TArray<FRigMapperPosePair>& Examples = Session.Examples;
	if (Examples.IsEmpty())
	{
		const bool bSourcePosed = IsPosed(Session.Source);
		const bool bTargetPosed = IsPosed(Session.Target);
		Result.Step = bSourcePosed && bTargetPosed ? 3 : 2;
		Result.Message = Result.Step == 2
			? FString::Printf(TEXT("Pose %s into the same expression using the included channels, then add it as an example."),
				!bSourcePosed && !bTargetPosed ? TEXT("both rigs") : !bSourcePosed ? TEXT("the source rig") : TEXT("the target rig"))
			: FString(TEXT("Name this expression and click Add Example."));
		return Result;
	}

	TArray<FString> MissingSources;
	for (const FRigMapperAuthoringChannel* Channel : Sources)
	{
		const double Neutral = GetNeutral(Session.Source, *Channel);
		bool bMoved = false;
		bool bMissing = false;
		for (const FRigMapperPosePair& Example : Examples)
		{
			const FRigMapperPoseValue* Value = Example.Source.FindValue(Channel->Name);
			bMissing |= Value == nullptr;
			bMoved |= Value && !IsAtValue(Value->Value, Neutral);
		}
		if (bMissing)
		{
			MissingSources.Add(Channel->Name);
		}
		else if (!bMoved)
		{
			Result.UnusedSources.Add(Channel->Name);
		}
	}
	Result.Step = 3;
	if (!MissingSources.IsEmpty())
	{
		Result.Message = FString::Printf(TEXT("%s was included after some examples were recorded, so those examples have no value for it. "
			"Exclude it, or remove and re-add those examples."), *JoinNames(MissingSources));
		return Result;
	}
	if (!Result.UnusedSources.IsEmpty())
	{
		Result.Message = FString::Printf(TEXT("Source %s never moves away from neutral in any example, so its effect cannot be learned. "
			"Exclude it, or pose it in an example."), *JoinNames(Result.UnusedSources));
		return Result;
	}
	const bool bLearnWeights = Session.Rule == ERigMapperAuthoringRule::Independent && Sources.Num() > 1;
	if (bLearnWeights && Examples.Num() < Sources.Num())
	{
		Result.Message = FString::Printf(TEXT("%d source channels need at least %d examples in which they move independently "
			"(you have %d). Add examples, include fewer source channels, or choose 'Set blend weights manually'."),
			Sources.Num(), Sources.Num(), Examples.Num());
		return Result;
	}

	FRigMapperPoseMappingProposal Candidate;
	FString Error;
	if (!FRigMapperPoseMappingService::BuildProposal(Session, Candidate, Error,
		UE::RigMapper::PoseAuthoring::View::CollectGraphFeatureNames(Graph.Get())))
	{
		Result.Message = TEXT("The mapping cannot be built yet: ") + Error;
		return Result;
	}
	Result.bReady = true;
	Result.Step = 4;
	Result.Message = FString::Printf(TEXT("Ready: %d source -> %d target channel(s) from %d example(s), %s. Click Review Mapping."),
		Sources.Num(), TargetCount, Examples.Num(),
		bLearnWeights ? TEXT("with learned weights")
		: Sources.Num() == 1 ? TEXT("as one curve per target") : TEXT("using your blend weights"));
	return Result;
}

bool FRigMapperPoseAuthoringViewModel::SampleAnimation(bool bSource, double InTimeSeconds)
{
	if (!IsConfigured() || !FMath::IsFinite(InTimeSeconds))
	{
		return SetError(TEXT("Choose an animation and a finite frame time first."));
	}
	FRigMapperAuthoringSide NewSide = GetSide(bSource);
	NewSide.Settings.bFrozenFrame = false;
	FString Error;
	if (!(bSource ? SourceDriver : TargetDriver)->SampleAnimation(InTimeSeconds, NewSide, Error))
	{
		return SetError(Error);
	}
	(bSource ? Session.Source : Session.Target) = MoveTemp(NewSide);
	InvalidateChannelIndex();
	MarkEdited(false);
	if (bShowingMapped)
	{
		if (!bSource)
		{
			MappedDriver.Reset();
			CompareProposal(true);
		}
		else
		{
			RefreshMappedPose();
		}
	}
	return true;
}

bool FRigMapperPoseAuthoringViewModel::FreezeAnimation(bool bSource)
{
	FRigMapperAuthoringSide& Side = bSource ? Session.Source : Session.Target;
	if (!IsConfigured() || Side.Settings.Provider != ERigMapperAuthoringProvider::AnimationFrame)
	{
		return SetError(TEXT("Only an animation-frame provider can be frozen."));
	}
	Side.Settings.bFrozenFrame = true;
	for (FRigMapperAuthoringChannel& Channel : Side.Channels)
	{
		Channel.bEditable = true;
	}
	MarkEdited(false);
	Status = TEXT("Frame frozen. Curve edits are layered over this frame; Sample Frame explicitly replaces those edits.");
	return true;
}

bool FRigMapperPoseAuthoringViewModel::AddExample(const FString& InLabel)
{
	const FString Label = InLabel.TrimStartAndEnd();
	if (!IsConfigured() || Label.IsEmpty())
	{
		return SetError(TEXT("Pose both rigs and enter an example label."));
	}
	if (Session.Examples.ContainsByPredicate([&Label](const FRigMapperPosePair& InPair)
	{
		return InPair.Label.Equals(Label, ESearchCase::CaseSensitive);
	}))
	{
		return SetError(TEXT("An example already has that label. Rename it or remove the previous example."));
	}
	FRigMapperPosePair Pair;
	Pair.Label = Label;
	Pair.Source = MakeSnapshot(Session.Source, true);
	Pair.TargetReference = MakeSnapshot(Session.Target, true);
	Pair.CapturedAtUtc = FDateTime::UtcNow();
	if (!Pair.IsValid())
	{
		return SetError(TEXT("Include at least one source and one target channel before adding an example."));
	}
	FRigMapperAuthoringExampleReplay Replay;
	Replay.Label = Pair.Label;
	Replay.SourceSettings = Session.Source.Settings;
	Replay.TargetSettings = Session.Target.Settings;
	Replay.SourcePose = MakeSnapshot(Session.Source, false);
	Replay.TargetPose = MakeSnapshot(Session.Target, false);
	using namespace UE::RigMapper::PoseAuthoring::Guidance;
	TArray<FString> AtNeutral;
	for (const FRigMapperAuthoringChannel& Channel : Session.Source.Channels)
	{
		if (Channel.bIncluded && IsAtValue(Channel.Value, GetNeutral(Session.Source, Channel)))
		{
			AtNeutral.Add(Channel.Name);
		}
	}
	Session.Examples.Add(MoveTemp(Pair));
	Session.ExampleReplays.Add(MoveTemp(Replay));
	MarkEdited(true);
	Status = FString::Printf(TEXT("Example '%s' added."), *Label);
	if (!AtNeutral.IsEmpty())
	{
		Status += FString::Printf(TEXT(" Note: source %s %s at neutral in this example, so this example teaches nothing about %s."),
			*JoinNames(AtNeutral), AtNeutral.Num() == 1 ? TEXT("is") : TEXT("are"),
			AtNeutral.Num() == 1 ? TEXT("that channel") : TEXT("those channels"));
	}
	return true;
}

bool FRigMapperPoseAuthoringViewModel::RestoreExample(int32 InIndex)
{
	if (!IsConfigured() || !Session.Examples.IsValidIndex(InIndex))
	{
		return false;
	}
	const FString Label = Session.Examples[InIndex].Label;
	const FRigMapperAuthoringExampleReplay* Replay = Session.ExampleReplays.FindByPredicate(
		[&Label](const FRigMapperAuthoringExampleReplay& InReplay)
		{
			return InReplay.Label.Equals(Label, ESearchCase::CaseSensitive);
		});
	if (!Replay)
	{
		return SetError(TEXT("This example contains fitting values but no complete replay pose. It cannot be recalled exactly."));
	}

	// Reinitialize both rigs at the recorded settings first: the inventory to check the replay against
	// is the one the rig exposes at the recorded frame, not whatever the current frame exposes.
	FRigMapperAuthoringRigSettings Settings[] = { Replay->SourceSettings, Replay->TargetSettings };
	const FRigMapperPoseSnapshot* Snapshots[] = { &Replay->SourcePose, &Replay->TargetPose };
	const FRigMapperAuthoringSide* Current[] = { &Session.Source, &Session.Target };
	TUniquePtr<FRigMapperPoseAuthoringDriver> Drivers[] = {
		MakeUnique<FRigMapperPoseAuthoringDriver>(), MakeUnique<FRigMapperPoseAuthoringDriver>()
	};
	FRigMapperAuthoringSide Sides[2];
	FRigMapperPoseSnapshot Rests[2];
	TArray<FString> DroppedIncluded;
	FString Error;
	for (int32 SideIndex = 0; SideIndex < 2; ++SideIndex)
	{
		if (Settings[SideIndex].Provider == ERigMapperAuthoringProvider::AnimationFrame)
		{
			Settings[SideIndex].bFrozenFrame = true;
		}
		if (!Drivers[SideIndex]->Initialize(*Scene, Settings[SideIndex], Sides[SideIndex], Error))
		{
			return SetError(Error);
		}
		Rests[SideIndex] = Sides[SideIndex].Neutral;
		FRigMapperAuthoringSide& Side = Sides[SideIndex];
		// Hashed, case-sensitive lookups: rigs carry thousands of channels and recall runs on the game thread.
		FChannelIndexMap CurrentIndex;
		FChannelIndexMap NewIndex;
		FChannelIndexMap RecordedIndex;
		CurrentIndex.Reserve(Current[SideIndex]->Channels.Num());
		NewIndex.Reserve(Side.Channels.Num());
		RecordedIndex.Reserve(Snapshots[SideIndex]->Values.Num());
		for (int32 Index = 0; Index < Current[SideIndex]->Channels.Num(); ++Index)
		{
			CurrentIndex.Add(Current[SideIndex]->Channels[Index].Name, Index);
		}
		for (int32 Index = 0; Index < Side.Channels.Num(); ++Index)
		{
			NewIndex.Add(Side.Channels[Index].Name, Index);
		}
		for (int32 Index = 0; Index < Snapshots[SideIndex]->Values.Num(); ++Index)
		{
			RecordedIndex.Add(Snapshots[SideIndex]->Values[Index].Name, Index);
		}
		// Mapping settings (inclusion, neutral, mix weight) come from the current session; only the
		// pose values come from the replay. Channels the recorded frame does not expose keep defaults.
		for (FRigMapperAuthoringChannel& Channel : Side.Channels)
		{
			if (const int32* ExistingIndex = CurrentIndex.Find(Channel.Name))
			{
				const FRigMapperAuthoringChannel& Existing = Current[SideIndex]->Channels[*ExistingIndex];
				Channel.NeutralValue = Existing.NeutralValue;
				Channel.bIncluded = Existing.bIncluded;
				Channel.MixerWeight = Existing.MixerWeight;
			}
			if (const int32* RecordedValueIndex = RecordedIndex.Find(Channel.Name))
			{
				const double Recorded = Snapshots[SideIndex]->Values[*RecordedValueIndex].Value;
				if (!FMath::IsFinite(Recorded) || FMath::Abs(Recorded) > static_cast<double>(MAX_flt))
				{
					return SetError(FString::Printf(
						TEXT("The recorded value of '%s' cannot be represented by the rig's float channel."), *Channel.Name));
				}
				Channel.Value = static_cast<double>(static_cast<float>(Recorded));
			}
		}
		for (const FRigMapperPoseValue& Value : Snapshots[SideIndex]->Values)
		{
			if (!NewIndex.Contains(Value.Name))
			{
				return SetError(FString::Printf(
					TEXT("The recorded channel '%s' is no longer exposed by this rig at the recorded frame. Recall was cancelled."),
					*Value.Name));
			}
		}
		for (const FRigMapperAuthoringChannel& Existing : Current[SideIndex]->Channels)
		{
			if (Existing.bIncluded && !NewIndex.Contains(Existing.Name))
			{
				DroppedIncluded.Add(Existing.Name);
			}
		}
		// Neutral covers exactly the recorded frame's inventory: the rig's rest values, overridden by
		// the session's neutral where that channel still exists. Copying the old snapshot whole would
		// keep entries for dropped channels, which HasCustomNeutral reads as a custom neutral.
		Side.Neutral = Rests[SideIndex];
		FChannelIndexMap NeutralIndex;
		NeutralIndex.Reserve(Side.Neutral.Values.Num());
		for (int32 Index = 0; Index < Side.Neutral.Values.Num(); ++Index)
		{
			NeutralIndex.Add(Side.Neutral.Values[Index].Name, Index);
		}
		for (const FRigMapperPoseValue& SessionNeutral : Current[SideIndex]->Neutral.Values)
		{
			if (const int32* NeutralValueIndex = NeutralIndex.Find(SessionNeutral.Name))
			{
				Side.Neutral.Values[*NeutralValueIndex].Value = SessionNeutral.Value;
			}
		}
		if (!Drivers[SideIndex]->ApplyPose(Side, Error))
		{
			return SetError(Error);
		}
	}

	InvalidateProposal();
	SourceDriver = MoveTemp(Drivers[0]);
	TargetDriver = MoveTemp(Drivers[1]);
	SourceRestNeutral = MoveTemp(Rests[0]);
	TargetRestNeutral = MoveTemp(Rests[1]);
	Session.Source = MoveTemp(Sides[0]);
	Session.Target = MoveTemp(Sides[1]);
	InvalidateChannelIndex();
	MarkEdited(false);
	UpdatePlacement();
	Status = TEXT("Example recalled with its original frame and full pose. Mapping inclusion is unchanged.");
	if (!DroppedIncluded.IsEmpty())
	{
		using namespace UE::RigMapper::PoseAuthoring::Guidance;
		Status = FString::Printf(TEXT("Example recalled. Included %s %s not exposed at the recorded frame and %s dropped."),
			*JoinNames(DroppedIncluded), DroppedIncluded.Num() == 1 ? TEXT("is") : TEXT("are"),
			DroppedIncluded.Num() == 1 ? TEXT("was") : TEXT("were"));
	}
	return true;
}

bool FRigMapperPoseAuthoringViewModel::RemoveExample(int32 InIndex)
{
	if (!Session.Examples.IsValidIndex(InIndex))
	{
		return false;
	}
	const FString Label = Session.Examples[InIndex].Label;
	Session.ExampleReplays.RemoveAll([&Label](const FRigMapperAuthoringExampleReplay& Replay)
	{
		return Replay.Label.Equals(Label, ESearchCase::CaseSensitive);
	});
	Session.Examples.RemoveAt(InIndex);
	MarkEdited(true);
	return true;
}

void FRigMapperPoseAuthoringViewModel::StartNewMappingGroup()
{
	Session.GroupId = FGuid::NewGuid();
	Session.Examples.Reset();
	Session.ExampleReplays.Reset();
	Session.Label = TEXT("Pose mapping");
	MarkEdited(true);
	Status = TEXT("New mapping group. Previous graph commits are unchanged; selected channels and neutral poses are retained.");
}

uint32 FRigMapperPoseAuthoringViewModel::ComputeGraphHash() const
{
	if (URigMapperDefinitionEditorGraph* CurrentGraph = Graph.Get())
	{
		TStrongObjectPtr<URigMapperDefinition> Scratch(
			NewObject<URigMapperDefinition>((UObject*)GetTransientPackage(), NAME_None, RF_Transient));
		CurrentGraph->ApplyToDefinition(Scratch.Get());
		return Scratch->ComputeContentHash();
	}
	return 0;
}

bool FRigMapperPoseAuthoringViewModel::BuildProposal()
{
	InvalidateProposal();
	FString Error;
	if (!IsConfigured() || !Graph.IsValid())
	{
		return SetError(TEXT("Configure both rigs in an open definition editor first."));
	}
	if (!FRigMapperPoseMappingService::BuildProposal(Session, Proposal, Error,
		UE::RigMapper::PoseAuthoring::View::CollectGraphFeatureNames(Graph.Get())))
	{
		return SetError(Error);
	}
	ProposalGraphHash = ComputeGraphHash();
	ProposalDefinition.Reset(NewObject<URigMapperDefinition>((UObject*)GetTransientPackage(), NAME_None, RF_Transient));
	ProposalDefinition->Inputs = Proposal.Inputs;
	ProposalDefinition->Features = Proposal.Features;
	ProposalDefinition->Outputs = Proposal.Outputs;
	if (!ProposalDefinition->Validate())
	{
		InvalidateProposal();
		return SetError(TEXT("The proposed runtime mapping did not validate. The graph was not changed."));
	}
	ProposalEvaluator.SetDefinition(ProposalDefinition.Get());
	bHasProposal = true;
	Status = TEXT("Proposal ready. Compare its behavior, then Commit Mapping. Nothing has changed in the graph yet.");
	return true;
}

bool FRigMapperPoseAuthoringViewModel::CompareProposal(bool bShowMapped)
{
	bComparisonValid = false;
	if (!bShowMapped)
	{
		MappedDriver.Reset();
		bShowingMapped = false;
		UpdatePlacement();
		return true;
	}
	if (!bHasProposal)
	{
		return SetError(TEXT("Review a mapping proposal before showing its result."));
	}
	if (!MappedDriver)
	{
		TUniquePtr<FRigMapperPoseAuthoringDriver> NewMapped = MakeUnique<FRigMapperPoseAuthoringDriver>();
		FRigMapperAuthoringSide MappedSide;
		FString Error;
		if (!NewMapped->Initialize(*Scene, Session.Target.Settings, MappedSide, Error))
		{
			bShowingMapped = false;
			// The caller may have just destroyed the old mapped rig (SampleAnimation); recenter the pair.
			UpdatePlacement();
			return SetError(TEXT("Mapped target: ") + Error);
		}
		MappedDriver = MoveTemp(NewMapped);
	}
	bShowingMapped = true;
	if (!RefreshMappedPose())
	{
		MappedDriver.Reset();
		bShowingMapped = false;
		UpdatePlacement();
		return false;
	}
	UpdatePlacement();
	return true;
}

bool FRigMapperPoseAuthoringViewModel::RefreshMappedPose()
{
	bComparisonValid = false;
	if (!MappedDriver || !bHasProposal)
	{
		return false;
	}
	TMap<FName, float> SourceValues;
	for (const FString& Name : Proposal.Inputs)
	{
		const FRigMapperAuthoringChannel* Channel = FindChannel(true, Name);
		if (Channel)
		{
			SourceValues.Add(FName(*Name), static_cast<float>(Channel->Value));
		}
	}
	TMap<FName, float> Outputs;
	if (!ProposalEvaluator.EvaluatePose(SourceValues, Outputs))
	{
		MappedDriver.Reset();
		bShowingMapped = false;
		UpdatePlacement();
		return SetError(TEXT("The proposed mapping could not evaluate the current source pose."));
	}
	FRigMapperAuthoringSide MappedSide = Session.Target;
	MappedSide.Settings.bFrozenFrame = true;
	double LargestError = 0.0;
	int32 ComparedCount = 0;
	for (FRigMapperAuthoringChannel& Channel : MappedSide.Channels)
	{
		const float* MappedValue = Outputs.Find(FName(*Channel.Name));
		Channel.Value = MappedValue ? *MappedValue : Channel.NeutralValue;
		if (MappedValue && Channel.bIncluded)
		{
			const FRigMapperAuthoringChannel* Reference = FindChannel(false, Channel.Name);
			LargestError = FMath::Max(LargestError, FMath::Abs(Channel.Value - Reference->Value));
			++ComparedCount;
		}
	}
	FString Error;
	if (!MappedDriver->ApplyPose(MappedSide, Error))
	{
		MappedDriver.Reset();
		bShowingMapped = false;
		UpdatePlacement();
		return SetError(TEXT("Mapped target: ") + Error);
	}
	bComparisonValid = true;
	Status = FString::Printf(TEXT("Left: source. Center: desired target. Right: proposed mapping. %d targets compared; largest difference %.6g."),
		ComparedCount, LargestError);
	return true;
}

bool FRigMapperPoseAuthoringViewModel::CommitProposal(bool bReplaceExistingOutputs)
{
	if (!CanCommitProposal() || !Graph.IsValid())
	{
		return SetError(TEXT("Review and successfully compare the proposed mapping before committing it."));
	}
	if (ProposalGraphHash != ComputeGraphHash())
	{
		InvalidateProposal();
		return SetError(TEXT("The graph changed after review. Review the mapping again before committing."));
	}
	// Graph notifications may invalidate our stored proposal during the commit.
	const FRigMapperPoseMappingProposal ReviewedProposal = Proposal;
	FString Error;
	if (!FRigMapperPoseMappingService::ApplyProposal(Graph.Get(), ReviewedProposal, bReplaceExistingOutputs, Error))
	{
		return SetError(Error);
	}
	InvalidateProposal();
	Status = TEXT("Mapping committed to the graph as one undo step. Save the definition normally. Start New Group for another mapping.");
	return true;
}

void FRigMapperPoseAuthoringViewModel::NotifyGraphEdited()
{
	bReadinessValid = false;
	if (bHasProposal)
	{
		InvalidateProposal();
		Status = TEXT("Graph changed. Review the mapping again before committing.");
	}
}

void FRigMapperPoseAuthoringViewModel::UpdatePlacement()
{
	if (!IsConfigured())
	{
		return;
	}
	using namespace UE::RigMapper::PoseAuthoring::View;
	TArray<UDebugSkelMeshComponent*, TInlineAllocator<3>> Components = {
		SourceDriver->GetComponent(), TargetDriver->GetComponent()
	};
	if (bShowingMapped && MappedDriver && MappedDriver->GetComponent())
	{
		Components.Add(MappedDriver->GetComponent());
	}
	TArray<FBox, TInlineAllocator<3>> LocalBounds;
	double TotalWidth = 0.0;
	double WidestMesh = 0.0;
	for (const UDebugSkelMeshComponent* Component : Components)
	{
		const FBox Bounds = GetLocalFramingBounds(*Component);
		if (!Bounds.IsValid)
		{
			return;
		}
		LocalBounds.Add(Bounds);
		TotalWidth += Bounds.GetSize().X;
		WidestMesh = FMath::Max(WidestMesh, Bounds.GetSize().X);
	}
	const double Gap = FMath::Max(WidestMesh * 0.15, 0.1);
	TotalWidth += Gap * (Components.Num() - 1);
	double LeftEdge = -TotalWidth * 0.5;
	for (int32 Index = 0; Index < Components.Num(); ++Index)
	{
		const FBox& Bounds = LocalBounds[Index];
		const FVector Center = Bounds.GetCenter();
		const double HalfWidth = Bounds.GetExtent().X;
		// Align visible mesh bottoms, not skeleton origins; center two or three rigs around the camera's target.
		Components[Index]->SetWorldLocation(FVector(LeftEdge + HalfWidth - Center.X, -Center.Y, -Bounds.Min.Z));
		Components[Index]->UpdateBounds();
		LeftEdge += HalfWidth * 2.0 + Gap;
	}
	OnPlacementChanged.Broadcast();
}

bool FRigMapperPoseAuthoringViewModel::SaveSession(const FString& InFilename)
{
	if (!IsConfigured())
	{
		return SetError(TEXT("Configure a rig pair before saving the session."));
	}
	FString Error;
	if (!FRigMapperPoseAuthoringSessionIO::Save(InFilename, Session, Error))
	{
		return SetError(Error);
	}
	SessionFilename = InFilename;
	bDirty = false;
	Status = TEXT("Authoring session saved: ") + InFilename;
	return true;
}

bool FRigMapperPoseAuthoringViewModel::RestoreSide(
	const FRigMapperAuthoringSide& InSaved, FRigMapperAuthoringSide& InOutCurrent, FString& OutError)
{
	for (const FRigMapperAuthoringChannel& SavedChannel : InSaved.Channels)
	{
		FRigMapperAuthoringChannel* Current = InOutCurrent.Channels.FindByPredicate(
			[&SavedChannel](const FRigMapperAuthoringChannel& InChannel)
			{
				return InChannel.Name.Equals(SavedChannel.Name, ESearchCase::CaseSensitive);
			});
		if (!Current)
		{
			OutError = FString::Printf(TEXT("The saved channel '%s' is no longer exposed by this rig. Session was not replaced."),
				*SavedChannel.Name);
			return false;
		}
		if (!FMath::IsFinite(SavedChannel.Value) || FMath::Abs(SavedChannel.Value) > static_cast<double>(MAX_flt))
		{
			OutError = FString::Printf(TEXT("The saved channel '%s' has a value that cannot be represented by the rig's float channel."),
				*SavedChannel.Name);
			return false;
		}
		Current->Value = static_cast<double>(static_cast<float>(SavedChannel.Value));
		Current->NeutralValue = SavedChannel.NeutralValue;
		Current->bIncluded = SavedChannel.bIncluded;
		Current->MixerWeight = SavedChannel.MixerWeight;
	}
	InOutCurrent.Neutral = InSaved.Neutral;
	return true;
}

bool FRigMapperPoseAuthoringViewModel::RestoreSession(FRigMapperPoseAuthoringSession&& InSession)
{
	TUniquePtr<FRigMapperPoseAuthoringDriver> NewSource = MakeUnique<FRigMapperPoseAuthoringDriver>();
	TUniquePtr<FRigMapperPoseAuthoringDriver> NewTarget = MakeUnique<FRigMapperPoseAuthoringDriver>();
	FRigMapperAuthoringSide SourceSide;
	FRigMapperAuthoringSide TargetSide;
	FString Error;
	if (!NewSource->Initialize(*Scene, InSession.Source.Settings, SourceSide, Error)
		|| !NewTarget->Initialize(*Scene, InSession.Target.Settings, TargetSide, Error))
	{
		return SetError(Error);
	}
	// The freshly initialized sides carry each rig's rest pose, before a saved custom neutral is restored.
	FRigMapperPoseSnapshot NewSourceRest = SourceSide.Neutral;
	FRigMapperPoseSnapshot NewTargetRest = TargetSide.Neutral;
	if (!RestoreSide(InSession.Source, SourceSide, Error)
		|| !RestoreSide(InSession.Target, TargetSide, Error)
		|| !NewSource->ApplyPose(SourceSide, Error)
		|| !NewTarget->ApplyPose(TargetSide, Error))
	{
		return SetError(Error);
	}
	InSession.Source = MoveTemp(SourceSide);
	InSession.Target = MoveTemp(TargetSide);
	InvalidateProposal();
	SourceDriver = MoveTemp(NewSource);
	TargetDriver = MoveTemp(NewTarget);
	SourceRestNeutral = MoveTemp(NewSourceRest);
	TargetRestNeutral = MoveTemp(NewTargetRest);
	Session = MoveTemp(InSession);
	InvalidateChannelIndex();
	bReadinessValid = false;
	bCustomNeutralValid = false;
	UpdatePlacement();
	return true;
}

bool FRigMapperPoseAuthoringViewModel::LoadSession(const FString& InFilename)
{
	if (bClosed)
	{
		return false;
	}
	FRigMapperPoseAuthoringSession Loaded;
	FString Error;
	if (!FRigMapperPoseAuthoringSessionIO::Load(InFilename, Loaded, Error))
	{
		return SetError(Error);
	}
	if (!Loaded.DefinitionPath.Equals(Session.DefinitionPath, ESearchCase::CaseSensitive))
	{
		return SetError(TEXT("This session belongs to a different RigMapper definition. Open that definition before loading it."));
	}
	const UE::RigMapper::PoseAuthoring::FRigMapperSessionMigration Migration =
		UE::RigMapper::PoseAuthoring::MigrateSessionToCurrentSchema(Loaded);
	if (!Migration.UninspectableMeshes.IsEmpty())
	{
		// Editing an unmigrated session would save the user's empty post-process choices under the old
		// meaning; refuse instead, leaving the file and the current session untouched.
		return SetError(FString::Printf(TEXT("This session uses an older format and must be upgraded, but these paths could not "
			"be loaded as skeletal meshes: %s. Restore them and load the session again."),
			*FString::Join(Migration.UninspectableMeshes, TEXT(", "))));
	}
	if (!RestoreSession(MoveTemp(Loaded)))
	{
		return false;
	}
	SessionFilename = InFilename;
	// Filled fields differ from the file; keep the session dirty so the upgrade is saved rather than
	// re-derived from whatever post-process the mesh has on the next load.
	bDirty = Migration.FilledCount > 0;
	Status = TEXT("Session restored. Review the mapping against the current graph before committing.");
	if (Migration.FilledCount > 0)
	{
		Status += FString::Printf(TEXT(" It used an older format: %d empty post-process field(s) were set to the mesh's own "
			"AnimBlueprint. Save Session to keep this."), Migration.FilledCount);
	}
	return true;
}

void FRigMapperPoseAuthoringViewModel::SetActive(bool bInActive)
{
	Scene->SetActive(bInActive && !bClosed);
}

void FRigMapperPoseAuthoringViewModel::Shutdown()
{
	if (!bClosed)
	{
		bClosed = true;
		Scene->SetActive(false);
		InvalidateProposal();
		SourceDriver.Reset();
		TargetDriver.Reset();
		Graph.Reset();
		bReadinessValid = false;
		bCustomNeutralValid = false;
	}
}
