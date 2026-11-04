// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigMapperAuthoringSubsystem.h"

#include "CrossRig/RigMapperAuthoringSetupResolver.h"
#include "CrossRig/RigMapperPoseAuthoringTypes.h"
#include "CrossRig/RigMapperPoseAuthoringViewModel.h"
#include "CrossRig/RigMapperSemanticMatcher.h"
#include "Editor.h"
#include "Kismet/KismetSystemLibrary.h"
#include "RigMapperDefinition.h"
#include "RigMapperEditorGraphUtils.h"
#include "RigMapperGraph/RigMapperDefinitionEditorGraph.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "ScopedTransaction.h"

namespace UE::RigMapper::Authoring::Private
{
	static ERigMapperAuthoringProvider ToInternal(ERigMapperScriptProvider InProvider)
	{
		switch (InProvider)
		{
		case ERigMapperScriptProvider::ControlCurves:
			return ERigMapperAuthoringProvider::ControlCurves;
		case ERigMapperScriptProvider::AnimationFrame:
			return ERigMapperAuthoringProvider::AnimationFrame;
		default:
			return ERigMapperAuthoringProvider::RawCurves;
		}
	}

	static ERigMapperAuthoringRule ToInternal(ERigMapperScriptRule InRule)
	{
		return InRule == ERigMapperScriptRule::CombinedExpression
			? ERigMapperAuthoringRule::CombinedExpression : ERigMapperAuthoringRule::Independent;
	}

	static ERigMapperScriptProvider ToScript(ERigMapperAuthoringProvider InProvider)
	{
		switch (InProvider)
		{
		case ERigMapperAuthoringProvider::ControlCurves:
			return ERigMapperScriptProvider::ControlCurves;
		case ERigMapperAuthoringProvider::AnimationFrame:
			return ERigMapperScriptProvider::AnimationFrame;
		default:
			return ERigMapperScriptProvider::RawCurves;
		}
	}

	static FRigMapperAuthoringRigSettings ToInternal(const FRigMapperScriptRigSettings& InSettings)
	{
		FRigMapperAuthoringRigSettings Settings;
		Settings.Mesh = InSettings.Mesh;
		Settings.Provider = ToInternal(InSettings.Provider);
		Settings.ControlRig = InSettings.ControlRig;
		Settings.PostProcessAnimBlueprint = InSettings.PostProcessAnimBlueprint;
		Settings.PoseAsset = InSettings.PoseAsset;
		Settings.Animation = InSettings.Animation;
		Settings.TimeSeconds = InSettings.TimeSeconds;
		return Settings;
	}

	static FRigMapperScriptRigSettings ToScript(const FRigMapperAuthoringRigSettings& InSettings)
	{
		FRigMapperScriptRigSettings Settings;
		Settings.Mesh = InSettings.Mesh;
		Settings.Provider = ToScript(InSettings.Provider);
		Settings.ControlRig = InSettings.ControlRig;
		Settings.PostProcessAnimBlueprint = InSettings.PostProcessAnimBlueprint;
		Settings.PoseAsset = InSettings.PoseAsset;
		Settings.Animation = InSettings.Animation;
		Settings.TimeSeconds = InSettings.TimeSeconds;
		return Settings;
	}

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

	static bool IsDefinitionEditorOpen(URigMapperDefinition* InDefinition)
	{
		return UE::RigMapper::EditorGraph::IsDefinitionEditorOpen(InDefinition);
	}
}

void URigMapperAuthoringSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	// Sessions hold their definition weakly but own preview worlds and drivers. A definition unloaded
	// or deleted outside DeleteDefinition would otherwise keep those alive until the next session opens.
	GarbageCollectCompleteHandle = FCoreUObjectDelegates::GarbageCollectComplete.AddUObject(this, &URigMapperAuthoringSubsystem::PruneSessions);
}

void URigMapperAuthoringSubsystem::Deinitialize()
{
	FCoreUObjectDelegates::GarbageCollectComplete.Remove(GarbageCollectCompleteHandle);
	GarbageCollectCompleteHandle.Reset();
	for (FSessionMap::ElementType& Pair : Sessions)
	{
		Pair.Value->Shutdown();
	}
	Sessions.Reset();
	Super::Deinitialize();
}

TSharedPtr<FRigMapperPoseAuthoringViewModel> URigMapperAuthoringSubsystem::GetOrCreateSession(URigMapperDefinition* InDefinition)
{
	using namespace UE::RigMapper::Authoring::Private;
	if (!InDefinition)
	{
		return nullptr;
	}
	PruneSessions();
	if (TSharedPtr<FRigMapperPoseAuthoringViewModel> Existing = FindSession(InDefinition))
	{
		return Existing;
	}
	URigMapperDefinitionEditorGraph* Graph = UE::RigMapper::EditorGraph::GetOrCreateInitializedGraph(InDefinition);
	TSharedPtr<FRigMapperPoseAuthoringViewModel> Session =
		MakeShared<FRigMapperPoseAuthoringViewModel>(Graph);
	// Nobody is looking at a new session's preview world yet; the Pose Pairs tab activates it when shown.
	Session->SetActive(false);
	// Headless graph edits must invalidate the session too: with no editor open nothing else calls
	// NotifyGraphEdited, so proposals and the revision check would otherwise pass against a changed graph.
	if (Graph)
	{
		Graph->OnGraphStructureUpdated.AddSP(Session.Get(), &FRigMapperPoseAuthoringViewModel::NotifyGraphEdited);
	}
	Sessions.Add(InDefinition, Session);
	return Session;
}

void URigMapperAuthoringSubsystem::ShutdownSession(const URigMapperDefinition* InDefinition)
{
	TSharedPtr<FRigMapperPoseAuthoringViewModel> Session;
	if (InDefinition && Sessions.RemoveAndCopyValue(InDefinition, Session))
	{
		if (URigMapperDefinitionEditorGraph* Graph =
			Cast<URigMapperDefinitionEditorGraph>(InDefinition->EditorGraph))
		{
			Graph->OnGraphStructureUpdated.RemoveAll(Session.Get());
		}
		Session->Shutdown();
	}
}

TSharedPtr<FRigMapperPoseAuthoringViewModel> URigMapperAuthoringSubsystem::FindSession(const URigMapperDefinition* InDefinition) const
{
	const TSharedPtr<FRigMapperPoseAuthoringViewModel>* Session = InDefinition ? Sessions.Find(InDefinition) : nullptr;
	return Session ? *Session : nullptr;
}

void URigMapperAuthoringSubsystem::PruneSessions()
{
	for (FSessionMap::TIterator It = Sessions.CreateIterator(); It; ++It)
	{
		if (!It.Key().ResolveObjectPtr())
		{
			It.Value()->Shutdown();
			It.RemoveCurrent();
		}
	}
}

FRigMapperScriptSessionInfo URigMapperAuthoringSubsystem::MakeSessionInfo(
	URigMapperDefinition* InDefinition, const FRigMapperPoseAuthoringViewModel& InSession) const
{
	using namespace UE::RigMapper::Authoring::Private;
	FRigMapperScriptSessionInfo Info;
	Info.Definition = InDefinition;
	Info.bExists = true;
	Info.bSucceeded = true;
	Info.Revision = static_cast<int64>(InSession.GetRevision());
	Info.bConfigured = InSession.IsConfigured();
	Info.bDirty = InSession.IsDirty();
	Info.Status = InSession.GetStatus();
	const FRigMapperPoseAuthoringViewModel::FReadiness& Readiness = InSession.GetReadiness();
	Info.ReadinessStep = Readiness.Step;
	Info.bReadyToReview = Readiness.bReady;
	Info.ReadinessMessage = Readiness.Message;
	const FRigMapperPoseAuthoringSession& Session = InSession.GetSession();
	for (const FRigMapperPosePair& Example : Session.Examples)
	{
		Info.ExampleLabels.Add(Example.Label);
	}
	Info.bHasProposal = InSession.HasProposal();
	Info.ProposalSummary = InSession.GetProposalSummary();
	Info.Source = ToScript(Session.Source.Settings);
	Info.Target = ToScript(Session.Target.Settings);
	Info.DraftSource = ToScript(InSession.GetDraft(true));
	Info.DraftTarget = ToScript(InSession.GetDraft(false));
	Info.DraftSetupError = InSession.GetDraftSetupError();
	return Info;
}

TSharedPtr<FRigMapperPoseAuthoringViewModel> URigMapperAuthoringSubsystem::AcquireSession(
	URigMapperDefinition* InDefinition, int64 InExpectedRevision, FRigMapperScriptSessionInfo& OutFailure)
{
	if (!InDefinition)
	{
		OutFailure = FRigMapperScriptSessionInfo();
		OutFailure.Status = TEXT("No RigMapper definition was given.");
		UKismetSystemLibrary::RaiseScriptError(OutFailure.Status);
		return nullptr;
	}
	TSharedPtr<FRigMapperPoseAuthoringViewModel> Session = FindSession(InDefinition);
	if (!Session)
	{
		OutFailure = FRigMapperScriptSessionInfo();
		OutFailure.Definition = InDefinition;
		OutFailure.Status = TEXT("No authoring session is open for this definition. Call OpenSession first.");
		UKismetSystemLibrary::RaiseScriptError(OutFailure.Status);
		return nullptr;
	}
	// Only the documented -1 skips the check; any other negative value is a caller bug, not a skip.
	if (InExpectedRevision < -1)
	{
		OutFailure = MakeSessionInfo(InDefinition, *Session);
		OutFailure.bSucceeded = false;
		OutFailure.Status = FString::Printf(TEXT("ExpectedRevision %lld is invalid. Pass a revision read from the session, or -1 to skip the check."),
			InExpectedRevision);
		UKismetSystemLibrary::RaiseScriptError(OutFailure.Status);
		return nullptr;
	}
	if (InExpectedRevision >= 0 && static_cast<uint64>(InExpectedRevision) != Session->GetRevision())
	{
		OutFailure = MakeSessionInfo(InDefinition, *Session);
		OutFailure.bSucceeded = false;
		OutFailure.Status = FString::Printf(TEXT("The session changed since revision %lld (it is now %lld). Read it again before editing."),
			InExpectedRevision, OutFailure.Revision);
		UKismetSystemLibrary::RaiseScriptError(OutFailure.Status);
		return nullptr;
	}
	return Session;
}

bool URigMapperAuthoringSubsystem::CheckDiscard(URigMapperDefinition* InDefinition,
	const FRigMapperPoseAuthoringViewModel& InSession, bool bWouldDiscard, bool bDiscardExisting,
	FRigMapperScriptSessionInfo& OutFailure) const
{
	if (bWouldDiscard && !bDiscardExisting)
	{
		OutFailure = MakeSessionInfo(InDefinition, InSession);
		OutFailure.bSucceeded = false;
		OutFailure.Status = TEXT("This operation discards existing authoring state. SaveSession first to retain it, "
			"then pass bDiscardExisting=true to explicitly allow discarding it.");
		UKismetSystemLibrary::RaiseScriptError(OutFailure.Status);
		return false;
	}
	return true;
}

FRigMapperScriptSessionInfo URigMapperAuthoringSubsystem::FinishWrite(
	URigMapperDefinition* InDefinition, const FRigMapperPoseAuthoringViewModel& InSession, bool bSucceeded) const
{
	FRigMapperScriptSessionInfo Info = MakeSessionInfo(InDefinition, InSession);
	Info.bSucceeded = bSucceeded;
	if (!bSucceeded)
	{
		UKismetSystemLibrary::RaiseScriptError(Info.Status);
	}
	return Info;
}

FRigMapperScriptSessionInfo URigMapperAuthoringSubsystem::GetSession(URigMapperDefinition* Definition)
{
	const TSharedPtr<FRigMapperPoseAuthoringViewModel> Session = FindSession(Definition);
	if (Session)
	{
		return MakeSessionInfo(Definition, *Session);
	}
	FRigMapperScriptSessionInfo Info;
	Info.Definition = Definition;
	Info.bSucceeded = Definition != nullptr;
	Info.Status = Definition ? TEXT("No authoring session is open. Call OpenSession to create one.")
		: TEXT("No RigMapper definition was given.");
	if (!Info.bSucceeded)
	{
		UKismetSystemLibrary::RaiseScriptError(Info.Status);
	}
	return Info;
}

FRigMapperScriptSessionInfo URigMapperAuthoringSubsystem::OpenSession(URigMapperDefinition* Definition)
{
	const TSharedPtr<FRigMapperPoseAuthoringViewModel> Session = GetOrCreateSession(Definition);
	if (!Session)
	{
		FRigMapperScriptSessionInfo Info;
		Info.Status = TEXT("No RigMapper definition was given.");
		UKismetSystemLibrary::RaiseScriptError(Info.Status);
		return Info;
	}
	return MakeSessionInfo(Definition, *Session);
}

TArray<FRigMapperScriptSessionInfo> URigMapperAuthoringSubsystem::ListSessions()
{
	PruneSessions();
	TArray<FRigMapperScriptSessionInfo> Infos;
	for (const FSessionMap::ElementType& Pair : Sessions)
	{
		if (URigMapperDefinition* Definition = Pair.Key.ResolveObjectPtr())
		{
			Infos.Add(MakeSessionInfo(Definition, *Pair.Value));
		}
	}
	return Infos;
}

FRigMapperScriptRigSetup URigMapperAuthoringSubsystem::ResolveRigSetup(const FRigMapperScriptRigSettings& Settings)
{
	using namespace UE::RigMapper::Authoring::Private;
	FRigMapperAuthoringRigSettings Resolved = ToInternal(Settings);
	// No previous mesh: nothing to drop, only empty fields are filled.
	UE::RigMapper::PoseAuthoring::RefreshInheritedAssets(Resolved, FSoftObjectPath());
	FRigMapperScriptRigSetup Setup;
	Setup.Settings = ToScript(Resolved);
	UE::RigMapper::PoseAuthoring::PreflightProvider(Resolved, Setup.PreflightError);
	Setup.Summary = UE::RigMapper::PoseAuthoring::DescribeDeformationSetup(Resolved);
	return Setup;
}

TArray<FRigMapperScriptChannelInfo> URigMapperAuthoringSubsystem::ListChannels(
	URigMapperDefinition* Definition, bool bSource, const FString& NameFilter, bool bIncludedOnly)
{
	using namespace UE::RigMapper::Authoring::Private;
	TArray<FRigMapperScriptChannelInfo> Channels;
	const TSharedPtr<FRigMapperPoseAuthoringViewModel> Session = FindSession(Definition);
	if (!Session)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("No authoring session is open. Call OpenSession first."));
		return Channels;
	}
	if (!Session->IsConfigured())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Configure both rigs (ConfigureRigs) before listing channels."));
		return Channels;
	}
	for (const FRigMapperAuthoringChannel& Channel : Session->GetSide(bSource).Channels)
	{
		if ((bIncludedOnly && !Channel.bIncluded) || !MatchesNameFilter(Channel.Name, NameFilter))
		{
			continue;
		}
		FRigMapperScriptChannelInfo& Info = Channels.AddDefaulted_GetRef();
		Info.Name = Channel.Name;
		Info.Origin = Channel.Origin;
		Info.Value = Channel.Value;
		Info.NeutralValue = Channel.NeutralValue;
		Info.SliderMin = Channel.SliderMin;
		Info.SliderMax = Channel.SliderMax;
		Info.bIncluded = Channel.bIncluded;
		Info.bEditable = Channel.bEditable;
	}
	return Channels;
}

FRigMapperScriptSessionInfo URigMapperAuthoringSubsystem::ConfigureRigs(URigMapperDefinition* Definition,
	const FRigMapperScriptRigSettings& Source, const FRigMapperScriptRigSettings& Target, int64 ExpectedRevision, bool bDiscardExisting)
{
	using namespace UE::RigMapper::Authoring::Private;
	FRigMapperScriptSessionInfo Failure;
	const TSharedPtr<FRigMapperPoseAuthoringViewModel> Session = AcquireSession(Definition, ExpectedRevision, Failure);
	if (!Session)
	{
		return Failure;
	}
	if (!CheckDiscard(Definition, *Session, Session->IsConfigured() || Session->IsDirty()
		|| !Session->GetSession().Examples.IsEmpty(), bDiscardExisting, Failure))
	{
		return Failure;
	}
	return FinishWrite(Definition, *Session, Session->Configure(ToInternal(Source), ToInternal(Target)));
}

FRigMapperScriptSessionInfo URigMapperAuthoringSubsystem::SetRigDraft(URigMapperDefinition* Definition, bool bSource,
	const FRigMapperScriptRigSettings& Settings, bool bSetProvider, int64 ExpectedRevision)
{
	using namespace UE::RigMapper::Authoring::Private;
	FRigMapperScriptSessionInfo Failure;
	const TSharedPtr<FRigMapperPoseAuthoringViewModel> Session = AcquireSession(Definition, ExpectedRevision, Failure);
	if (!Session)
	{
		return Failure;
	}
	// Same order as a user working the Rig Setup pages: mesh (inherits attached assets), then provider
	// (drops fields it cannot use), then explicit picks on top.
	if (!Settings.Mesh.IsNull())
	{
		Session->SetDraftMesh(bSource, Settings.Mesh);
	}
	// Settings.Provider always has a value, so only an explicit request may replace the draft's provider.
	if (bSetProvider)
	{
		Session->SetDraftProvider(bSource, ToInternal(Settings.Provider));
	}
	if (!Settings.ControlRig.IsNull())
	{
		Session->SetDraftControlRig(bSource, Settings.ControlRig);
	}
	if (!Settings.PostProcessAnimBlueprint.IsNull())
	{
		Session->SetDraftPostProcessAnimBlueprint(bSource, Settings.PostProcessAnimBlueprint);
	}
	if (!Settings.PoseAsset.IsNull())
	{
		Session->SetDraftPoseAsset(bSource, Settings.PoseAsset);
	}
	if (!Settings.Animation.IsNull())
	{
		Session->SetDraftAnimation(bSource, Settings.Animation, Settings.TimeSeconds);
	}
	return FinishWrite(Definition, *Session, true);
}

FRigMapperScriptSessionInfo URigMapperAuthoringSubsystem::ConfigureRigsFromDrafts(URigMapperDefinition* Definition,
	int64 ExpectedRevision, bool bDiscardExisting)
{
	FRigMapperScriptSessionInfo Failure;
	const TSharedPtr<FRigMapperPoseAuthoringViewModel> Session = AcquireSession(Definition, ExpectedRevision, Failure);
	if (!Session)
	{
		return Failure;
	}
	if (!CheckDiscard(Definition, *Session, Session->IsConfigured() || Session->IsDirty()
		|| !Session->GetSession().Examples.IsEmpty(), bDiscardExisting, Failure))
	{
		return Failure;
	}
	return FinishWrite(Definition, *Session, Session->ConfigureFromDrafts());
}

TArray<FRigMapperScriptChannelMatch> URigMapperAuthoringSubsystem::SuggestChannelMatches(URigMapperDefinition* Definition,
	const TArray<FString>& SourceNames, double MinConfidence)
{
	TArray<FRigMapperScriptChannelMatch> Matches;
	const TSharedPtr<FRigMapperPoseAuthoringViewModel> Session = FindSession(Definition);
	if (!Session)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("No authoring session is open. Call OpenSession first."));
		return Matches;
	}
	if (!Session->IsConfigured())
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("Configure both rigs (ConfigureRigs) before matching channels."));
		return Matches;
	}
	if (!FMath::IsFinite(MinConfidence) || MinConfidence < 0.0 || MinConfidence > 1.0)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("MinConfidence must be in [0,1]."));
		return Matches;
	}

	FRigMapperSemanticMatcherConfig Config;
	if (MinConfidence > 0.0)
	{
		Config.MinConfidence = MinConfidence;
	}
	const FRigMapperSemanticMatcher Matcher(Config);
	const TArray<FRigMapperAuthoringChannel>& TargetChannels = Session->GetSide(false).Channels;
	TArray<FRigMapperCurveTokens> TargetTokens;
	TargetTokens.Reserve(TargetChannels.Num());
	for (const FRigMapperAuthoringChannel& Channel : TargetChannels)
	{
		TargetTokens.Add(Matcher.Tokenize(Channel.Name));
	}

	Matches.Reserve(SourceNames.Num());
	for (const FString& SourceName : SourceNames)
	{
		FRigMapperScriptChannelMatch& Match = Matches.AddDefaulted_GetRef();
		Match.SourceName = SourceName;
		if (!Session->FindChannel(true, SourceName))
		{
			Match.Evidence = TEXT("No source channel with this name.");
			continue;
		}
		const FRigMapperCurveTokens Source = Matcher.Tokenize(SourceName);
		struct FScored
		{
			int32 Index = INDEX_NONE;
			double Score = 0.0;
			FString Evidence;
		};
		TArray<FScored> Scored;
		for (int32 Index = 0; Index < TargetTokens.Num(); ++Index)
		{
			FString Evidence;
			FString Rejection;
			const double Score = Matcher.ScorePair(Source, TargetTokens[Index], Evidence, Rejection);
			if (Rejection.IsEmpty() && Score >= Config.MinConfidence)
			{
				Scored.Add({ Index, Score, Evidence });
			}
		}
		Scored.Sort([](const FScored& Left, const FScored& Right)
		{
			return Left.Score > Right.Score;
		});
		if (Scored.IsEmpty())
		{
			Match.Evidence = TEXT("No target channel name is similar enough.");
			continue;
		}
		Match.TargetName = TargetChannels[Scored[0].Index].Name;
		Match.Confidence = Scored[0].Score;
		Match.Evidence = Scored[0].Evidence;
		for (int32 Index = 1; Index < Scored.Num() && Index <= Config.MaxAlternativesPerTarget; ++Index)
		{
			Match.Alternatives.Add(TargetChannels[Scored[Index].Index].Name);
		}
	}
	return Matches;
}

FRigMapperScriptSessionInfo URigMapperAuthoringSubsystem::SetChannelValues(URigMapperDefinition* Definition, bool bSource,
	const TArray<FRigMapperScriptChannelValue>& Values, int64 ExpectedRevision)
{
	FRigMapperScriptSessionInfo Failure;
	const TSharedPtr<FRigMapperPoseAuthoringViewModel> Session = AcquireSession(Definition, ExpectedRevision, Failure);
	if (!Session)
	{
		return Failure;
	}
	TArray<TPair<FString, double>> Edits;
	Edits.Reserve(Values.Num());
	for (const FRigMapperScriptChannelValue& Value : Values)
	{
		Edits.Emplace(Value.Name, Value.Value);
	}
	return FinishWrite(Definition, *Session, Session->SetChannelValues(bSource, Edits));
}

FRigMapperScriptSessionInfo URigMapperAuthoringSubsystem::SetChannelsIncluded(URigMapperDefinition* Definition, bool bSource,
	const TArray<FString>& Names, bool bIncluded, int64 ExpectedRevision)
{
	FRigMapperScriptSessionInfo Failure;
	const TSharedPtr<FRigMapperPoseAuthoringViewModel> Session = AcquireSession(Definition, ExpectedRevision, Failure);
	if (!Session)
	{
		return Failure;
	}
	// Check every name first so an unknown one leaves inclusion untouched.
	FString Error;
	if (!Session->IsConfigured())
	{
		Error = TEXT("Configure both rigs (ConfigureRigs) before choosing channels.");
	}
	for (int32 Index = 0; Error.IsEmpty() && Index < Names.Num(); ++Index)
	{
		if (!Session->FindChannel(bSource, Names[Index]))
		{
			Error = FString::Printf(TEXT("Channel '%s' does not exist on the %s rig."), *Names[Index], bSource ? TEXT("source") : TEXT("target"));
		}
	}
	if (!Error.IsEmpty())
	{
		FRigMapperScriptSessionInfo Info = MakeSessionInfo(Definition, *Session);
		Info.bSucceeded = false;
		Info.Status = Error;
		UKismetSystemLibrary::RaiseScriptError(Error);
		return Info;
	}
	for (const FString& Name : Names)
	{
		Session->SetChannelIncluded(bSource, Name, bIncluded);
	}
	return FinishWrite(Definition, *Session, true);
}

FRigMapperScriptSessionInfo URigMapperAuthoringSubsystem::SetRule(URigMapperDefinition* Definition, ERigMapperScriptRule Rule,
	int64 ExpectedRevision)
{
	using namespace UE::RigMapper::Authoring::Private;
	FRigMapperScriptSessionInfo Failure;
	const TSharedPtr<FRigMapperPoseAuthoringViewModel> Session = AcquireSession(Definition, ExpectedRevision, Failure);
	if (!Session)
	{
		return Failure;
	}
	const ERigMapperAuthoringRule InternalRule = ToInternal(Rule);
	Session->SetRule(InternalRule);
	const bool bAccepted = InternalRule == ERigMapperAuthoringRule::Independent
		|| (Session->CanUseManualBlendWeights() && Session->GetSession().Rule == InternalRule);
	return FinishWrite(Definition, *Session, bAccepted);
}

FRigMapperScriptSessionInfo URigMapperAuthoringSubsystem::ResetPose(URigMapperDefinition* Definition, bool bSource, bool bIncludedOnly,
	int64 ExpectedRevision)
{
	FRigMapperScriptSessionInfo Failure;
	const TSharedPtr<FRigMapperPoseAuthoringViewModel> Session = AcquireSession(Definition, ExpectedRevision, Failure);
	if (!Session)
	{
		return Failure;
	}
	if (!Session->IsConfigured())
	{
		FRigMapperScriptSessionInfo Info = MakeSessionInfo(Definition, *Session);
		Info.bSucceeded = false;
		Info.Status = TEXT("Configure both rigs (ConfigureRigs) before resetting a pose.");
		UKismetSystemLibrary::RaiseScriptError(Info.Status);
		return Info;
	}
	return FinishWrite(Definition, *Session, Session->ResetPose(bSource, bIncludedOnly));
}

FRigMapperScriptSessionInfo URigMapperAuthoringSubsystem::AddExample(URigMapperDefinition* Definition, const FString& Label,
	int64 ExpectedRevision)
{
	FRigMapperScriptSessionInfo Failure;
	const TSharedPtr<FRigMapperPoseAuthoringViewModel> Session = AcquireSession(Definition, ExpectedRevision, Failure);
	if (!Session)
	{
		return Failure;
	}
	return FinishWrite(Definition, *Session, Session->AddExample(Label));
}

FRigMapperScriptSessionInfo URigMapperAuthoringSubsystem::UpdateExample(URigMapperDefinition* Definition, const FString& Label,
	int64 ExpectedRevision)
{
	FRigMapperScriptSessionInfo Failure;
	const TSharedPtr<FRigMapperPoseAuthoringViewModel> Session = AcquireSession(Definition, ExpectedRevision, Failure);
	if (!Session)
	{
		return Failure;
	}
	const int32 ExampleIndex = Session->GetSession().Examples.IndexOfByPredicate([&Label](const FRigMapperPosePair& Example)
	{
		return Example.Label.Equals(Label, ESearchCase::CaseSensitive);
	});
	if (ExampleIndex == INDEX_NONE)
	{
		return FinishWrite(Definition, *Session, Session->UpdateExample(INDEX_NONE));
	}
	return FinishWrite(Definition, *Session, Session->UpdateExample(ExampleIndex));
}

FRigMapperScriptSessionInfo URigMapperAuthoringSubsystem::RenameExample(URigMapperDefinition* Definition, const FString& Label,
	const FString& NewLabel, int64 ExpectedRevision)
{
	FRigMapperScriptSessionInfo Failure;
	const TSharedPtr<FRigMapperPoseAuthoringViewModel> Session = AcquireSession(Definition, ExpectedRevision, Failure);
	if (!Session)
	{
		return Failure;
	}
	const int32 ExampleIndex = Session->GetSession().Examples.IndexOfByPredicate([&Label](const FRigMapperPosePair& Example)
	{
		return Example.Label.Equals(Label, ESearchCase::CaseSensitive);
	});
	if (ExampleIndex == INDEX_NONE)
	{
		return FinishWrite(Definition, *Session, Session->RenameExample(INDEX_NONE, NewLabel));
	}
	return FinishWrite(Definition, *Session, Session->RenameExample(ExampleIndex, NewLabel));
}

FRigMapperScriptSessionInfo URigMapperAuthoringSubsystem::StartNewExample(URigMapperDefinition* Definition, int64 ExpectedRevision)
{
	FRigMapperScriptSessionInfo Failure;
	const TSharedPtr<FRigMapperPoseAuthoringViewModel> Session = AcquireSession(Definition, ExpectedRevision, Failure);
	if (!Session)
	{
		return Failure;
	}
	return FinishWrite(Definition, *Session, Session->StartNewExample());
}

FRigMapperScriptSessionInfo URigMapperAuthoringSubsystem::RecallExample(URigMapperDefinition* Definition, const FString& Label,
	int64 ExpectedRevision)
{
	FRigMapperScriptSessionInfo Failure;
	const TSharedPtr<FRigMapperPoseAuthoringViewModel> Session = AcquireSession(Definition, ExpectedRevision, Failure);
	if (!Session)
	{
		return Failure;
	}
	const int32 Index = Session->GetSession().Examples.IndexOfByPredicate([&Label](const FRigMapperPosePair& Example)
	{
		return Example.Label.Equals(Label, ESearchCase::CaseSensitive);
	});
	if (Index == INDEX_NONE)
	{
		FRigMapperScriptSessionInfo Info = MakeSessionInfo(Definition, *Session);
		Info.bSucceeded = false;
		Info.Status = FString::Printf(TEXT("No example has the exact name '%s'. Read GetSession.ExampleLabels first."), *Label);
		UKismetSystemLibrary::RaiseScriptError(Info.Status);
		return Info;
	}
	return FinishWrite(Definition, *Session, Session->RestoreExample(Index));
}

FRigMapperScriptSessionInfo URigMapperAuthoringSubsystem::StartNewMappingGroup(URigMapperDefinition* Definition,
	int64 ExpectedRevision, bool bDiscardExisting)
{
	FRigMapperScriptSessionInfo Failure;
	const TSharedPtr<FRigMapperPoseAuthoringViewModel> Session = AcquireSession(Definition, ExpectedRevision, Failure);
	if (!Session)
	{
		return Failure;
	}
	if (!CheckDiscard(Definition, *Session, Session->IsDirty() || !Session->GetSession().Examples.IsEmpty(),
		bDiscardExisting, Failure))
	{
		return Failure;
	}
	return FinishWrite(Definition, *Session, Session->StartNewMappingGroup());
}

FRigMapperScriptSessionInfo URigMapperAuthoringSubsystem::ReviewProposal(URigMapperDefinition* Definition, int64 ExpectedRevision)
{
	FRigMapperScriptSessionInfo Failure;
	const TSharedPtr<FRigMapperPoseAuthoringViewModel> Session = AcquireSession(Definition, ExpectedRevision, Failure);
	if (!Session)
	{
		return Failure;
	}
	// Commit requires a successful comparison, so review always builds and compares.
	const bool bReviewed = Session->BuildProposal() && Session->CompareProposal(true);
	return FinishWrite(Definition, *Session, bReviewed);
}

FRigMapperScriptSessionInfo URigMapperAuthoringSubsystem::CommitProposal(URigMapperDefinition* Definition, bool bReplaceExistingOutputs,
	int64 ExpectedRevision)
{
	using namespace UE::RigMapper::Authoring::Private;
	FRigMapperScriptSessionInfo Failure;
	const TSharedPtr<FRigMapperPoseAuthoringViewModel> Session = AcquireSession(Definition, ExpectedRevision, Failure);
	if (!Session)
	{
		return Failure;
	}
	// Session->CommitProposal refuses a graph/definition sync conflict, whether or not the editor is open.
	// The mapping service's graph transaction nests inside this scope. Headless application must
	// record the runtime definition in the same undo step as its graph, not after that step has ended.
	FScopedTransaction Transaction(NSLOCTEXT("RigMapperAuthoringSubsystem", "CommitPoseMapping", "Apply Pose Mapping"));
	const bool bCommitted = Session->CommitProposal(bReplaceExistingOutputs);
	if (!bCommitted)
	{
		Transaction.Cancel();
	}
	if (bCommitted && !IsDefinitionEditorOpen(Definition))
	{
		// Only the definition editor copies its graph into the definition (on save and close). Without
		// one, do it here, or the next editor open would resync the graph from the stale definition and
		// drop this commit.
		if (URigMapperDefinitionEditorGraph* Graph = Cast<URigMapperDefinitionEditorGraph>(Definition->EditorGraph))
		{
			Definition->Modify();
			Graph->ApplyToDefinition();
			Definition->InvalidateCache();
		}
	}
	return FinishWrite(Definition, *Session, bCommitted);
}

FRigMapperScriptSessionInfo URigMapperAuthoringSubsystem::SaveSession(URigMapperDefinition* Definition, const FString& Filename)
{
	FRigMapperScriptSessionInfo Failure;
	const TSharedPtr<FRigMapperPoseAuthoringViewModel> Session = AcquireSession(Definition, -1, Failure);
	if (!Session)
	{
		return Failure;
	}
	return FinishWrite(Definition, *Session, Session->SaveSession(Filename));
}

FRigMapperScriptSessionInfo URigMapperAuthoringSubsystem::LoadSession(URigMapperDefinition* Definition, const FString& Filename,
	int64 ExpectedRevision, bool bDiscardExisting)
{
	FRigMapperScriptSessionInfo Failure;
	const TSharedPtr<FRigMapperPoseAuthoringViewModel> Session = AcquireSession(Definition, ExpectedRevision, Failure);
	if (!Session)
	{
		return Failure;
	}
	if (!CheckDiscard(Definition, *Session, Session->IsDirty(), bDiscardExisting, Failure))
	{
		return Failure;
	}
	return FinishWrite(Definition, *Session, Session->LoadSession(Filename));
}

bool URigMapperAuthoringSubsystem::CloseSession(URigMapperDefinition* Definition, bool bDiscardExisting)
{
	using namespace UE::RigMapper::Authoring::Private;
	if (!Definition)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("No RigMapper definition was given."));
		return false;
	}
	if (IsDefinitionEditorOpen(Definition))
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("The definition editor is showing this session; close the editor to end it."));
		return false;
	}
	FRigMapperScriptSessionInfo Failure;
	const TSharedPtr<FRigMapperPoseAuthoringViewModel> Session = FindSession(Definition);
	if (Session && !CheckDiscard(Definition, *Session, Session->IsDirty(), bDiscardExisting, Failure))
	{
		return false;
	}
	ShutdownSession(Definition);
	return true;
}
