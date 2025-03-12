// Copyright Epic Games, Inc. All Rights Reserved.

#include "Graph/MovieGraphQuickRender.h"

#include "Camera/CameraActor.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "LevelSequence.h"
#include "LevelSequenceActor.h"
#include "LevelSequenceEditorBlueprintLibrary.h"
#include "Misc/MessageDialog.h"
#include "MoviePipelinePIEExecutor.h"
#include "MoviePipelinePostRenderFileDisplayProcessor.h"
#include "MoviePipelineQueueSubsystem.h"
#include "MoviePipelineUtils.h"
#include "MovieRenderPipelineCoreModule.h"
#include "MovieRenderPipelineSettings.h"
#include "MovieScene.h"
#include "ObjectEditorUtils.h"
#include "Sections/MovieSceneCameraCutSection.h"
#include "SequencerUtilities.h"
#include "Tracks/MovieSceneCameraCutTrack.h"
#include "Tracks/MovieSceneSubTrack.h"

#include "Graph/MovieGraphRenderLayerSubsystem.h"
#include "Graph/MovieRenderGraphEditorSettings.h"
#include "Graph/Nodes/MovieGraphApplyViewportLookNode.h"
#include "Graph/Nodes/MovieGraphCollectionNode.h"
#include "Graph/Nodes/MovieGraphDeferredPassNode.h"
#include "Graph/Nodes/MovieGraphGlobalOutputSettingNode.h"
#include "Graph/Nodes/MovieGraphModifierNode.h"
#include "Graph/Nodes/MovieGraphVideoOutputNode.h"

#if WITH_EDITOR
#include "EditorViewportClient.h"
#include "LevelEditorViewport.h"
#include "Selection.h"
#endif

#if WITH_OCIO
#include "IOpenColorIOModule.h"
#include "OpenColorIODisplayManager.h"
#endif

#define LOCTEXT_NAMESPACE "FMovieGraphQuickRender"

void FMovieGraphQuickRender::BeginQuickRender(const EMovieGraphQuickRenderMode QuickRenderMode, const UMovieGraphQuickRenderModeSettings& InQuickRenderSettings)
{
	UMoviePipelineQueueSubsystem* Subsystem = GEditor->GetEditorSubsystem<UMoviePipelineQueueSubsystem>();
	check(Subsystem);

	if (Subsystem->IsRendering())
	{
		UE_LOG(LogMovieRenderPipeline, Error, TEXT("Unable to Quick Render: Rendering already in progress."));
		return;
	}

	// Always use the PIE executor for quick render, rather than the executor specified in the project settings for normal MRG.
	const TSubclassOf<UMoviePipelineExecutorBase> ExecutorClass = UMoviePipelinePIEExecutor::StaticClass();

	// Get/create the level sequence that should be rendered from (varies depending on the Quick Render mode).
	SetUpRenderingLevelSequence(QuickRenderMode);
	if (!RenderingLevelSequence.IsValid())
	{
		return;
	}

	// Also set up the utility level sequence. This is not expected to be valid for most modes, so we don't need to check that this was successfully created.
	SetUpUtilityLevelSequence(QuickRenderMode);

	// Don't do additional work if the selected mode doesn't have what it needs to do a render. AreModePrerequisitesMet() will output the appropriate warnings.
	if (!AreModePrerequisitesMet(QuickRenderMode))
	{
		return;
	}

	// Find the editor world
	UWorld* EditorWorld = GetWorldOfType(EWorldType::Editor);
	if (!EditorWorld)
	{
		UE_LOG(LogMovieRenderPipeline, Error, TEXT("Unable to Quick Render: Could not find a currently active editor world."));
		return;
	}

	// Allocate a new queue that will be used temporarily
	TemporaryQueue = TStrongObjectPtr(NewObject<UMoviePipelineQueue>(GetTransientPackage()));

	// Add a temp job to the queue, and give it the editor's level and the current level sequence being edited in Sequencer
	UMoviePipelineExecutorJob* NewJob = TemporaryQueue->AllocateNewJob(UMoviePipelineExecutorJob::StaticClass());
	NewJob->SetSequence(FSoftObjectPath(RenderingLevelSequence.Get()));
	NewJob->Map = FSoftObjectPath(EditorWorld);
	NewJob->JobName = FString(TEXT("QuickRender"));

	// Make sure the level has been saved (unsaved levels won't be usable in PIE)
	if (!FPackageName::IsValidLongPackageName(NewJob->Map.GetLongPackageName()))
	{
		FMessageDialog::Open(
			EAppMsgType::Ok,
			LOCTEXT("UnsavedMapWarning", "Quick Render needs a saved level to function correctly. Please save your level, then try again."));
		
		return;
	}

	// Update the job to use the quick render graph (either the default, or the one specified in the settings)
	TMap<TObjectPtr<UMovieGraphConfig>, TObjectPtr<UMovieGraphConfig>> OriginalGraphToDupeMap;
	const UMovieGraphConfig* QuickRenderGraph = GetQuickRenderGraph(InQuickRenderSettings.GraphPreset.LoadSynchronous(), OriginalGraphToDupeMap);
	if (!QuickRenderGraph)
	{
		// GetQuickRenderGraph() will output an error to the log if a graph was not returned
		return;
	}
	NewJob->SetGraphPreset(QuickRenderGraph);

	// Apply any job-level variable overrides, if they were specified
	for (const TObjectPtr<UMovieJobVariableAssignmentContainer>& IncomingVariableAssignment : InQuickRenderSettings.GraphVariableAssignments)
	{
		// Map the setting's graph to the duplicate graph
		const UMovieGraphConfig* AssignmentGraph = IncomingVariableAssignment->GetGraphConfig().LoadSynchronous();
		const TObjectPtr<UMovieGraphConfig>* DuplicateGraph = OriginalGraphToDupeMap.Find(AssignmentGraph);
		if (!DuplicateGraph)
		{
			UE_LOG(LogMovieRenderPipeline, Warning, TEXT("Quick Render: Unable to properly set variable overrides for graph [%s]."), *AssignmentGraph->GetName());
			continue;
		}
		
		UMovieJobVariableAssignmentContainer* NewVariableAssignments = NewJob->GetOrCreateJobVariableAssignmentsForGraph(*DuplicateGraph);

		for (const UMovieGraphVariable* GraphVariable : (*DuplicateGraph)->GetVariables())
		{
			// Copying values by serialized string isn't ideal, but it's the easiest way to transfer values between the variable assignments
			NewVariableAssignments->SetValueSerializedString(GraphVariable, IncomingVariableAssignment->GetValueSerializedString(GraphVariable));
			NewVariableAssignments->SetVariableAssignmentEnableState(GraphVariable, true);
		}
	}

	// Update the graph as needed in order to properly apply the settings specified by the user. This will perform a graph evaluation, so the job
	// should be fully initialized at this point.
	ApplyQuickRenderUpdatesToDuplicateGraph(InQuickRenderSettings, EditorWorld, NewJob);

	// Cache out anything necessary before PIE starts
	CachePrePieData(EditorWorld);

	// Do the render
	UMoviePipelinePIEExecutor* Executor = Cast<UMoviePipelinePIEExecutor>(Subsystem->RenderQueueInstanceWithExecutor(TemporaryQueue.Get(), ExecutorClass));

	// Do any needed setup in the PIE world before rendering starts
	Executor->OnIndividualJobStarted().AddLambda([QuickRenderMode](UMoviePipelineExecutorJob* InJob)
	{
		PerformPreRenderSetup(QuickRenderMode);
	});

	// View the job's rendered frame(s)/video(s) if requested
	Executor->OnIndividualJobWorkFinished().AddLambda([&InQuickRenderSettings](FMoviePipelineOutputData OutputData)
	{
		if (InQuickRenderSettings.PostRenderBehavior == EMovieGraphQuickRenderPostRenderActionType::PlayRenderOutput)
		{
			FMoviePipelinePostRenderFileDisplayProcessor PostRenderFileDisplayProcessor(GetDefault<UMovieRenderGraphEditorSettings>()->PostRenderSettings);
			PostRenderFileDisplayProcessor.AddFiles(OutputData);
			PostRenderFileDisplayProcessor.OpenFiles();
		}
	});

	// Clean up
	Executor->OnExecutorFinished().AddLambda([QuickRenderMode](UMoviePipelineExecutorBase* InExecutor, bool bSuccess)
	{
		RestorePreRenderState(QuickRenderMode);

		// The temp objects are part of the transient package, so manually release them when the render is finished
		TemporaryQueue.Reset();
		TemporaryGraph.Reset();
		RenderingLevelSequence.Reset();
		UtilityLevelSequence.Reset();
	});
}

UMovieGraphConfig* FMovieGraphQuickRender::GetQuickRenderGraph(UMovieGraphConfig* InUserSpecifiedGraph, TMap<TObjectPtr<UMovieGraphConfig>, TObjectPtr<UMovieGraphConfig>>& OutOriginalToDupeMap)
{
	UMovieGraphConfig* QuickRenderGraph = InUserSpecifiedGraph;
	if (!QuickRenderGraph)
	{
		if (const UMovieRenderPipelineProjectSettings* MoviePipelineProjectSettings = GetDefault<UMovieRenderPipelineProjectSettings>())
		{
			QuickRenderGraph = MoviePipelineProjectSettings->DefaultQuickRenderGraph.LoadSynchronous();
			if (!QuickRenderGraph)
			{
				UE_LOG(LogMovieRenderPipeline, Error, TEXT("Unable to Quick Render: The default graph specified in project settings could not be loaded."));
				return nullptr;
			}
		}
		else
		{
			UE_LOG(LogMovieRenderPipeline, Error, TEXT("Unable to Quick Render: Could not get the movie pipeline project settings."));
			return nullptr;
		}
	}

	if (!QuickRenderGraph)
	{
		UE_LOG(LogMovieRenderPipeline, Error, TEXT("Unable to Quick Render: No valid graph could be loaded."));
		return nullptr;
	}

	// Duplicate the graph so changes can be made to it without affecting the graph asset being used
	UMovieGraphConfig* DuplicateGraph = MoviePipeline::DuplicateConfigRecursive(QuickRenderGraph, OutOriginalToDupeMap);
	TemporaryGraph = TStrongObjectPtr(DuplicateGraph);

	return TemporaryGraph.Get();
}

void FMovieGraphQuickRender::ApplyQuickRenderUpdatesToDuplicateGraph(const UMovieGraphQuickRenderModeSettings& InQuickRenderSettings, UWorld* InEditorWorld, UMoviePipelineExecutorJob* InJob)
{
	check(TemporaryGraph.IsValid());

	// Apply changes to Global Output Settings
	{
		UMovieGraphGlobalOutputSettingNode* GlobalOutputSettings = Cast<UMovieGraphGlobalOutputSettingNode>(InjectNodeIntoBranch(UMovieGraphGlobalOutputSettingNode::StaticClass(), UMovieGraphNode::GlobalsPinName));

		auto SetStartFrame = [&GlobalOutputSettings](const int32 StartFrame) -> void
		{
			GlobalOutputSettings->bOverride_CustomPlaybackRangeStart = true;
			GlobalOutputSettings->CustomPlaybackRangeStart.Type = EMovieGraphSequenceRangeType::Custom;
			GlobalOutputSettings->CustomPlaybackRangeStart.Value = StartFrame;
		};

		auto SetEndFrame = [&GlobalOutputSettings](const int32 EndFrame) -> void
		{
			GlobalOutputSettings->bOverride_CustomPlaybackRangeEnd = true;
			GlobalOutputSettings->CustomPlaybackRangeEnd.Type = EMovieGraphSequenceRangeType::Custom;
			GlobalOutputSettings->CustomPlaybackRangeEnd.Value = EndFrame;
		};

		const TRange<FFrameNumber> PlaybackRange = GetPlaybackRange(InQuickRenderSettings);
		if (!PlaybackRange.IsEmpty())
		{
			SetStartFrame(PlaybackRange.GetLowerBoundValue().Value);
			SetEndFrame(PlaybackRange.GetUpperBoundValue().Value);
		}
	}

	// Inject an Apply Viewport Look node if any viewport look flags were specified. Logic outside of Quick Render will for look this node in order to
	// determine how to apply some of its settings
	const EMovieGraphQuickRenderViewportLookFlags LookFlags = static_cast<EMovieGraphQuickRenderViewportLookFlags>(InQuickRenderSettings.ViewportLookFlags);
	if (LookFlags != EMovieGraphQuickRenderViewportLookFlags::None)
	{
		UMovieGraphApplyViewportLookNode* ApplyViewportLookNode = Cast<UMovieGraphApplyViewportLookNode>(InjectNodeIntoBranch(UMovieGraphApplyViewportLookNode::StaticClass(), UMovieGraphNode::GlobalsPinName));
		check(ApplyViewportLookNode);

#define APPLY_VIEWPORT_LOOK_FLAG(EnumName, FlagName) \
		if (EnumHasAnyFlags(LookFlags, EnumName)) \
		{ \
			ApplyViewportLookNode->bOverride_b##FlagName = true; \
			ApplyViewportLookNode->b##FlagName = true; \
		} \

		// Transfer the flags from the render settings to the Apply Viewport Look node
		APPLY_VIEWPORT_LOOK_FLAG(EMovieGraphQuickRenderViewportLookFlags::Ocio, Ocio);
		APPLY_VIEWPORT_LOOK_FLAG(EMovieGraphQuickRenderViewportLookFlags::ShowFlags, ShowFlags);
		APPLY_VIEWPORT_LOOK_FLAG(EMovieGraphQuickRenderViewportLookFlags::ViewMode, ViewMode);
		APPLY_VIEWPORT_LOOK_FLAG(EMovieGraphQuickRenderViewportLookFlags::Visibility, Visibility);
#undef APPLY_VIEWPORT_LOOK_FLAG
	}

	// Apply viewport/editor actor visibility
	if (EnumHasAnyFlags(LookFlags, EMovieGraphQuickRenderViewportLookFlags::Visibility))
	{
		ApplyQuickRenderUpdatesToDuplicateGraph_ApplyEditorVisibility(InEditorWorld);
	}

	// Apply OCIO if it is activated on the viewport and enabled in the viewport look flags
	if (InQuickRenderSettings.bOverride_ViewportLookFlags && EnumHasAnyFlags(LookFlags, EMovieGraphQuickRenderViewportLookFlags::Ocio))
	{
#if WITH_OCIO
		if (const FEditorViewportClient* ViewportClient = UMovieGraphApplyViewportLookNode::GetViewportClient())
		{
			if (const FOpenColorIODisplayConfiguration* OcioConfiguration = IOpenColorIOModule::Get().GetDisplayManager().GetDisplayConfiguration(ViewportClient))
			{
				if (OcioConfiguration->bIsEnabled)
				{
					ApplyQuickRenderUpdatesToDuplicateGraph_ApplyOcio(InJob, OcioConfiguration);
				}
			}
		}
#endif	// WITH_OCIO
	}
}

void FMovieGraphQuickRender::ApplyQuickRenderUpdatesToDuplicateGraph_ApplyEditorVisibility(const UWorld* InEditorWorld)
{
	TArray<FMovieGraphActorQueryEntry> VisibleActors;
	TArray<FMovieGraphActorQueryEntry> HiddenActors;
	
	for (FActorIterator It(InEditorWorld); It; ++It)
	{
		AActor* Actor = *It;

		if (!Actor)
		{
			continue;
		}

		if (Actor->IsHiddenEd())
		{
			FMovieGraphActorQueryEntry& HiddenActorEntry = HiddenActors.AddDefaulted_GetRef();
			HiddenActorEntry.ActorToMatch = Actor;
		}
		else
		{
			FMovieGraphActorQueryEntry& VisibleActorEntry = VisibleActors.AddDefaulted_GetRef();
			VisibleActorEntry.ActorToMatch = Actor;
		}
	}

	const UMovieGraphCollectionNode* VisibleActorsCollectionNode = Cast<UMovieGraphCollectionNode>(InjectNodeIntoBranch(UMovieGraphCollectionNode::StaticClass(), UMovieGraphNode::GlobalsPinName));
	const UMovieGraphCollectionNode* HiddenActorsCollectionNode = Cast<UMovieGraphCollectionNode>(InjectNodeIntoBranch(UMovieGraphCollectionNode::StaticClass(), UMovieGraphNode::GlobalsPinName));

	const FName VisibleActorsCollectionName(TEXT("__AUTOGEN_COLLECTION_VISIBLE_ACTORS"));
	const FName HiddenActorsCollectionName(TEXT("__AUTOGEN_COLLECTION_HIDDEN_ACTORS"));
	VisibleActorsCollectionNode->Collection->SetCollectionName(VisibleActorsCollectionName.ToString());
	HiddenActorsCollectionNode->Collection->SetCollectionName(HiddenActorsCollectionName.ToString());

	UMovieGraphConditionGroupQuery_Actor* VisibleActorsQuery =
		Cast<UMovieGraphConditionGroupQuery_Actor>(VisibleActorsCollectionNode->Collection->AddConditionGroup()->AddQuery(UMovieGraphConditionGroupQuery_Actor::StaticClass()));
	VisibleActorsQuery->ActorsAndComponentsToMatch = VisibleActors;

	UMovieGraphConditionGroupQuery_Actor* HiddenActorsQuery =
		Cast<UMovieGraphConditionGroupQuery_Actor>(HiddenActorsCollectionNode->Collection->AddConditionGroup()->AddQuery(UMovieGraphConditionGroupQuery_Actor::StaticClass()));
	HiddenActorsQuery->ActorsAndComponentsToMatch = HiddenActors;

	UMovieGraphModifierNode* VisibleActorsModifierNode = Cast<UMovieGraphModifierNode>(InjectNodeIntoBranch(UMovieGraphModifierNode::StaticClass(), UMovieGraphNode::GlobalsPinName));
	UMovieGraphModifierNode* HiddenActorsModifierNode = Cast<UMovieGraphModifierNode>(InjectNodeIntoBranch(UMovieGraphModifierNode::StaticClass(), UMovieGraphNode::GlobalsPinName));
	VisibleActorsModifierNode->ModifierName = TEXT("__AUTOGEN_MODIFIER_VISIBLE_ACTORS");
	HiddenActorsModifierNode->ModifierName = TEXT("__AUTOGEN_MODIFIER_HIDDEN_ACTORS");
	VisibleActorsModifierNode->AddCollection(VisibleActorsCollectionName);
	HiddenActorsModifierNode->AddCollection(HiddenActorsCollectionName);

	UMovieGraphRenderPropertyModifier* VisibleActorsModifier = Cast<UMovieGraphRenderPropertyModifier>(VisibleActorsModifierNode->GetModifier(UMovieGraphRenderPropertyModifier::StaticClass()));
	UMovieGraphRenderPropertyModifier* HiddenActorsModifier = Cast<UMovieGraphRenderPropertyModifier>(HiddenActorsModifierNode->GetModifier(UMovieGraphRenderPropertyModifier::StaticClass()));

	VisibleActorsModifier->bOverride_bIsHidden = true;
	VisibleActorsModifier->bIsHidden = false;
	HiddenActorsModifier->bOverride_bIsHidden = true;
	HiddenActorsModifier->bIsHidden = true;
}

void FMovieGraphQuickRender::ApplyQuickRenderUpdatesToDuplicateGraph_ApplyOcio(UMoviePipelineExecutorJob* InJob, const FOpenColorIODisplayConfiguration* InOcioConfiguration)
{
	FMovieGraphTraversalContext Context;
	Context.Job = InJob;
	Context.RootGraph = TemporaryGraph.Get();
	FString OutError;

	// Evaluate the graph. This is done so we can tell which branch(es) have nodes we need to update in order to properly apply
	// OCIO. For example, if the evaluated graph shows a deferred renderer and JPEG node on "Branch1", then update Branch1
	// accordingly. But if "Branch2" has no deferred renderer, then there's nothing to do there.
	//
	// Ideally we would not have to evaluate the graph here, and we could get the evaluated graph from elsewhere within the pipeline.
	// However, that would require exposing the inner workings of the pipeline to an outside API, which was deemed a bigger negative
	// than taking the (very small) performance hit of doing a graph evaluation here.
	UMovieGraphEvaluatedConfig* FlattenedConfig = TemporaryGraph->CreateFlattenedGraph(Context, OutError);

	const TArray<FName> BranchNames = FlattenedConfig->GetBranchNames();

	// For each branch, apply OCIO configuration.
	for (const FName& BranchName : BranchNames)
	{
		constexpr bool bIncludeCDOs = false;
		constexpr bool bExactMatch = false;
		const TArray<UMovieGraphFileOutputNode*> FileOutputNodes =
			FlattenedConfig->GetSettingsForBranch<UMovieGraphFileOutputNode>(BranchName, bIncludeCDOs, bExactMatch);
		const TArray<UMovieGraphImagePassBaseNode*> ImagePassNodes =
			FlattenedConfig->GetSettingsForBranch<UMovieGraphImagePassBaseNode>(BranchName, bIncludeCDOs, bExactMatch);

		// Update all file output nodes to have the viewport's OCIO configuration
		for (UMovieGraphFileOutputNode* FileOutputNode : FileOutputNodes)
		{
			static const FName OcioOverrideName(TEXT("bOverride_OCIOConfiguration"));
			static const FName OcioConfigName(TEXT("OCIOConfiguration"));

			// The evaluated graph contains a node of this type, so insert a new node into the non-evaluated graph downstream to
			// override the OCIO settings.
			if (UMovieGraphNode* NewFileOutputNode = InjectNodeIntoBranch(FileOutputNode->GetClass(), BranchName))
			{
				// This is hacky, but OCIO properties are not uniformly inherited across image/video nodes. The properties are, however,
				// named the same.
				const FBoolProperty* OverrideProp = FindFProperty<FBoolProperty>(NewFileOutputNode->GetClass(), OcioOverrideName);
				const FStructProperty* OcioProp = FindFProperty<FStructProperty>(NewFileOutputNode->GetClass(), OcioConfigName);
				
				if (OverrideProp && OcioProp)
				{
					OverrideProp->SetPropertyValue_InContainer(NewFileOutputNode, true);
					OcioProp->SetValue_InContainer(NewFileOutputNode, InOcioConfiguration);
				}
			}
		}

		// Also enable OCIO on the renderer nodes
		for (UMovieGraphImagePassBaseNode* ImagePassNode : ImagePassNodes)
		{
			static const FName AllowOcioName(TEXT("bAllowOCIO"));
			static const FName DisableToneCurveOverrideName(TEXT("bOverride_bDisableToneCurve"));
			static const FName DisableToneCurveName(TEXT("bDisableToneCurve"));

			const FBoolProperty* AllowOcioProp = FindFProperty<FBoolProperty>(ImagePassNode->GetClass(), AllowOcioName);
			if (!AllowOcioProp)
			{
				// This node doesn't support OCIO
				continue;
			}

			// Skip nodes that have "Allow OCIO" explicitly turned off
			bool AllowOcioValue;
			AllowOcioProp->GetValue_InContainer(ImagePassNode, &AllowOcioValue);
			if (!AllowOcioValue)
			{
				UE_LOG(LogMovieRenderPipeline, Warning, TEXT("Quick Render was set to apply viewport OCIO, but the renderer node [%s] has Allow OCIO turned off. OCIO will not be applied in this node's render."), *ImagePassNode->GetName());
				continue;
			}

			// Insert a new node of this type into the non-evaluated graph downstream to override the OCIO settings.
			if (UMovieGraphNode* NewNode = InjectNodeIntoBranch(ImagePassNode->GetClass(), BranchName))
			{
				// Like the file output nodes, OCIO properties are not uniformly inherited across renderer nodes. The properties are, however,
				// named the same.
				UMovieGraphImagePassBaseNode* NewRendererNode = Cast<UMovieGraphImagePassBaseNode>(NewNode);

				const FBoolProperty* DisableToneCurveOverrideProp = FindFProperty<FBoolProperty>(NewRendererNode->GetClass(), DisableToneCurveOverrideName);
				const FBoolProperty* DisableToneCurveProp = FindFProperty<FBoolProperty>(NewRendererNode->GetClass(), DisableToneCurveName);

				// At this point "Allow OCIO" is turned on, so we just need to make sure the tone curve is disabled.
				if (DisableToneCurveOverrideProp && DisableToneCurveProp)
				{
					DisableToneCurveOverrideProp->SetPropertyValue_InContainer(NewRendererNode, true);
					DisableToneCurveProp->SetPropertyValue_InContainer(NewRendererNode, true);
				}
			}
		}
	}
}

UMovieGraphNode* FMovieGraphQuickRender::InjectNodeIntoBranch(const TSubclassOf<UMovieGraphNode> NodeType, const FName& InBranchName)
{
	check(TemporaryGraph.IsValid());

	UMovieGraphNode* NewNode = TemporaryGraph->CreateNodeByClass(NodeType);
	UMovieGraphNode* OutputNode = TemporaryGraph->GetOutputNode();

	const UMovieGraphPin* BranchPin = OutputNode->GetInputPin(InBranchName);
	if (!BranchPin)
	{
		UE_LOG(LogMovieRenderPipeline, Warning, TEXT("Quick Render: Could not find branch [%s] to inject a node override into. The render may look different than expected."), *InBranchName.ToString());
		return nullptr;
	}

	// Get the node on the branch that is most downstream (if any)
	UMovieGraphNode* MostDownstreamNode = nullptr;
	if (const UMovieGraphPin* ConnectedPin = BranchPin->GetFirstConnectedPin())
	{
		MostDownstreamNode = ConnectedPin->Node;
	}

	// Add in the new node to the branch, downstream from the existing node that was previously furthest downstream
	TemporaryGraph->AddLabeledEdge(NewNode, FName(), OutputNode, InBranchName);

	// Re-connect the previously connected node upstream of the new node, if there was one
	if (MostDownstreamNode)
	{
		TemporaryGraph->AddLabeledEdge(MostDownstreamNode, FName(), NewNode, FName());
	}

	return NewNode;
}

bool FMovieGraphQuickRender::AreModePrerequisitesMet(const EMovieGraphQuickRenderMode QuickRenderMode)
{
	if (QuickRenderMode == EMovieGraphQuickRenderMode::SelectedCameras)
	{
		TArray<ACameraActor*> SelectedCameras;
		GEditor->GetSelectedActors()->GetSelectedObjects<ACameraActor>(SelectedCameras);

		if (SelectedCameras.IsEmpty())
		{
			FMessageDialog::Open(
				EAppMsgType::Ok,
				LOCTEXT("NoCamerasSelectedWarning", "The 'Selected Camera(s)' mode needs at least one camera selected. Select some cameras in the Outliner, then try again."));
			
			return false;
		}
	}

	return true;
}

void FMovieGraphQuickRender::CachePrePieData(UWorld* InEditorWorld)
{
	// Prevent all existing level sequences in the world from auto-playing. We need the level sequence from Quick Render to be in control. 
	for (auto It = TActorIterator<ALevelSequenceActor>(InEditorWorld); It; ++It)
	{
		const ALevelSequenceActor* LevelSequenceActor = *It;
		if (LevelSequenceActor->PlaybackSettings.bAutoPlay)
		{
			(*It)->PlaybackSettings.bAutoPlay = false;
			CachedPrePieData.ModifiedLevelSequenceActors.Add(MakeWeakObjectPtr(*It));
		}
	}

	// Cache out the selected camera actors before PIE starts. They'll be deselected once the PIE window shows up.
	TArray<ACameraActor*> CameraActors;
	GEditor->GetSelectedActors()->GetSelectedObjects<ACameraActor>(CameraActors);
	CopyToWeakArray(CachedPrePieData.SelectedCameras, CameraActors);
}

void FMovieGraphQuickRender::RestorePreRenderState(const EMovieGraphQuickRenderMode QuickRenderMode)
{
	// Restore the modified level sequences to the way they were before the render.
	for (const TWeakObjectPtr<ALevelSequenceActor>& LevelSequenceActor : CachedPrePieData.ModifiedLevelSequenceActors)
	{
		if (LevelSequenceActor.IsValid())
		{
			LevelSequenceActor->PlaybackSettings.bAutoPlay = true;
		}
	}
	
	CachedPrePieData.SelectedCameras.Empty();

	// If we're rendering with the Viewport Camera in Current Sequence mode, remove the subsequence track that was added
	if (QuickRenderMode == EMovieGraphQuickRenderMode::UseViewportCameraInSequence)
	{
		const ULevelSequence* CurrentLevelSequence = ULevelSequenceEditorBlueprintLibrary::GetCurrentLevelSequence();
		check(CurrentLevelSequence);

		UMovieSceneTrack* TrackToRemove = nullptr;
		for (UMovieSceneSection* Section : CurrentLevelSequence->GetMovieScene()->GetAllSections())
		{
			if (const UMovieSceneSubSection* SubsequenceSection = Cast<UMovieSceneSubSection>(Section))
			{
				if (SubsequenceSection->GetSequence() == UtilityLevelSequence.Get())
				{
					TrackToRemove = Section->GetTypedOuter<UMovieSceneTrack>();
					break;
				}
			}
		}

		if (TrackToRemove)
		{
			CurrentLevelSequence->GetMovieScene()->RemoveTrack(*TrackToRemove);
		}
	}
}

void FMovieGraphQuickRender::SetUpRenderingLevelSequence(const EMovieGraphQuickRenderMode QuickRenderMode)
{
	auto GetCurrentLevelSequenceOrWarn = [](EMovieGraphQuickRenderMode ActiveQuickRenderMode) -> ULevelSequence*
	{
		ULevelSequence* CurrentLevelSequence = ULevelSequenceEditorBlueprintLibrary::GetCurrentLevelSequence();
		if (!CurrentLevelSequence)
		{
			const FText ModeName = StaticEnum<EMovieGraphQuickRenderMode>()->GetDisplayNameTextByValue(static_cast<int64>(ActiveQuickRenderMode));
			const FText MessageText = LOCTEXT("NoActiveSequenceWarning", "Quick Render needs a level sequence opened in Sequencer in order to function in the current mode [{0}]. Open a level sequence, then try again.");
		
			FMessageDialog::Open(EAppMsgType::Ok, FText::Format(MessageText, ModeName));

			return nullptr;
		}

		return CurrentLevelSequence;
	};
	
	// For the CurrentViewport and SelectedCameras modes, a temporary level sequence will be used to drive the render.
	if ((QuickRenderMode == EMovieGraphQuickRenderMode::CurrentViewport) || (QuickRenderMode == EMovieGraphQuickRenderMode::SelectedCameras))
	{
		// Create the new, temporary level sequence
		ULevelSequence* QuickRenderSequence = NewObject<ULevelSequence>(GetTransientPackage(), TEXT("QuickRenderSequence"), RF_Transient);
		QuickRenderSequence->Initialize();

		RenderingLevelSequence.Reset(QuickRenderSequence);
		
		return;
	}

	// Otherwise, the active mode should use the level sequence that's currently active in Sequencer.
	ULevelSequence* CurrentLevelSequence = GetCurrentLevelSequenceOrWarn(QuickRenderMode);
	if (!CurrentLevelSequence)
	{
		return;
	}
	
	RenderingLevelSequence.Reset(CurrentLevelSequence);
}

void FMovieGraphQuickRender::SetUpUtilityLevelSequence(const EMovieGraphQuickRenderMode QuickRenderMode)
{
	// This mode needs a utility sequence that contains a camera cut with a high hierarchical bias, which will allow it to override all cameras in
	// the level sequence being rendered.
	if (QuickRenderMode == EMovieGraphQuickRenderMode::UseViewportCameraInSequence)
	{
		ULevelSequence* UtilitySequence = NewObject<ULevelSequence>(GetTransientPackage(), TEXT("QuickRenderUtilitySequence"), RF_Transient);
		UtilitySequence->Initialize();

		UtilityLevelSequence.Reset(UtilitySequence);
	}
}

UWorld* FMovieGraphQuickRender::GetWorldOfType(EWorldType::Type WorldType)
{
	UWorld* World = nullptr;
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		if (Context.WorldType == WorldType)
		{
			World = Context.World();
			break;
		}
	}

	return World;
}

TRange<FFrameNumber> FMovieGraphQuickRender::GetPlaybackRange(const UMovieGraphQuickRenderModeSettings& InQuickRenderSettings)
{
	FFrameNumber StartFrame;
	FFrameNumber EndFrame;

	if (InQuickRenderSettings.FrameRangeType == EMovieGraphQuickRenderFrameRangeType::SelectionRange)
	{
		const int32 SelectionStartFrame = ULevelSequenceEditorBlueprintLibrary::GetSelectionRangeStart();
		const int32 SelectionEndFrame = ULevelSequenceEditorBlueprintLibrary::GetSelectionRangeEnd();

		if (SelectionStartFrame != 0)
		{
			StartFrame = FFrameNumber(SelectionStartFrame);
		}

		if (SelectionEndFrame != 0)
		{
			EndFrame = FFrameNumber(SelectionEndFrame);
		}
	}
	else if (InQuickRenderSettings.FrameRangeType == EMovieGraphQuickRenderFrameRangeType::Custom)
	{
		StartFrame = FFrameNumber(InQuickRenderSettings.CustomStartFrame);
		EndFrame = FFrameNumber(InQuickRenderSettings.CustomEndFrame);
	}
	else
	{
		// The frame range has not been overridden, so provide an empty range to indicate that the level sequence's normal
		// playback range should be used.
		return TRange<FFrameNumber>::Empty();
	}

	return TRange<FFrameNumber>::Inclusive(StartFrame, EndFrame);
}

void FMovieGraphQuickRender::PerformPreRenderSetup(const EMovieGraphQuickRenderMode QuickRenderMode)
{
	// Adds the specified camera to the Camera Cut track in the given level sequence.
	// If there's already a camera cut section within the Camera Cut track, a new one will be added immediately after.
	// Each section is only one frame long.
	auto AddCameraToLevelSequence = [](ACameraActor* InCameraToAdd, const ULevelSequence* InDestLevelSequence, const TRange<FFrameNumber> OptionalFrameRangeOverride = TRange<FFrameNumber>::Empty())
	{
		UMovieScene* MovieScene = InDestLevelSequence->GetMovieScene();

		// Add a Camera Cut track if one hasn't already been added
		UMovieSceneCameraCutTrack* CameraCutTrack = Cast<UMovieSceneCameraCutTrack>(MovieScene->GetCameraCutTrack());
		if (!CameraCutTrack)
		{
			CameraCutTrack = CastChecked<UMovieSceneCameraCutTrack>(MovieScene->AddCameraCutTrack(UMovieSceneCameraCutTrack::StaticClass()));
		}

		const int32 NumCameraCutSections = CameraCutTrack->GetAllSections().Num();

		// Determine the playback range for the new camera cut. Each camera cut section has a playback range of one frame.
		const FFrameNumber StartFrame = MovieScene->GetPlaybackRange().GetLowerBound().GetValue();
		const FFrameNumber EndFrame = FFrameRate::TransformTime(FFrameTime(NumCameraCutSections + 1), MovieScene->GetDisplayRate(), MovieScene->GetTickResolution()).GetFrame();

		// The entire playback range for the movie scene always starts a 0 and ends at the last camera cut section's end frame, unless there's an override.
		const bool bHasFrameRangeOverride = !OptionalFrameRangeOverride.IsEmpty();
		const TRange<FFrameNumber> PlaybackRange = bHasFrameRangeOverride
			? OptionalFrameRangeOverride
			: TRange<FFrameNumber>::Inclusive(FFrameNumber(0), EndFrame);
		MovieScene->SetPlaybackRange(PlaybackRange);
		
		UE::Sequencer::FCreateBindingParams CreateBindingParams;
		CreateBindingParams.bSpawnable = true;
		CreateBindingParams.bAllowCustomBinding = true;
		CreateBindingParams.BindingNameOverride = InCameraToAdd->GetActorLabel();

		// Create the binding for the camera. This is wrapped in a dummy transaction so we can cancel it later on to prevent the binding creation from
		// making an entry on the undo stack.
#if WITH_EDITOR
		const int32 TransactionId = GEditor->BeginTransaction(FText::GetEmpty());
#endif
		const FGuid CameraBinding = FSequencerUtilities::CreateOrReplaceBinding(nullptr, MovieScene->GetTypedOuter<UMovieSceneSequence>(), InCameraToAdd, CreateBindingParams);
#if WITH_EDITOR
		GEditor->CancelTransaction(TransactionId);
#endif

		const TRange<FFrameNumber> SectionRange = bHasFrameRangeOverride
			? OptionalFrameRangeOverride
			: TRange<FFrameNumber>::Inclusive(StartFrame, EndFrame);

		// Add the new camera to the camera cut track.
		UMovieSceneCameraCutSection* CameraCutSection = CameraCutTrack->AddNewCameraCut(UE::MovieScene::FRelativeObjectBindingID(CameraBinding), StartFrame);
		CameraCutSection->SetRange(SectionRange);
	};
	
	// Spawn a new camera which mimics the viewport's camera 
	auto DuplicateViewportCamera = []() -> ACameraActor*
	{
		// Get the PIE world, this is where we need to target the changes (not the editor world). Otherwise we'll have to deal with deleting actors
		// after the render finishes, which isn't ideal (and this will also create entries in the undo stack, also not ideal).
		UWorld* PieWorld = GetWorldOfType(EWorldType::PIE);
		
		// Add a new camera that mimics the viewport's camera to the level sequence. Use a regular camera actor here rather than a cine camera. Using
		// a cine camera massively complicates things and creates a situation where it's difficult to match what the viewport looks like (eg, exposure).
		FActorSpawnParameters CameraSpawnParams;
		CameraSpawnParams.OverridePackage = GetTransientPackage();
		CameraSpawnParams.bCreateActorPackage = false;
		CameraSpawnParams.OverrideLevel = PieWorld->GetCurrentLevel();
		ACameraActor* NewCamera = Cast<ACameraActor>(PieWorld->SpawnActor<ACameraActor>(CameraSpawnParams));

		// Update the camera to look like the viewport's camera
		if (const FLevelEditorViewportClient* ViewportClient = UMovieGraphApplyViewportLookNode::GetViewportClient())
		{
			// Initialize the camera properties to reflect the (non-pilot) view shown in the viewport 
			FVector CameraPosition = ViewportClient->GetViewLocation();
			FRotator CameraRotation = ViewportClient->GetViewRotation();
			bool bIsPerspective = ViewportClient->IsPerspective();
			float CameraFov = ViewportClient->ViewFOV;
			float CameraAspectRatio = ViewportClient->AspectRatio;
			float CameraOrthoWidth = ViewportClient->Viewport->GetSizeXY().X * ViewportClient->GetOrthoUnitsPerPixel(ViewportClient->Viewport);
			
			// If the viewport is being piloted by a camera, then we should use the properties of that to render from instead of the viewport's
			// non-piloted camera properties.
			const FLevelViewportActorLock& ActorLock = ViewportClient->GetActorLock();
			if (ActorLock.HasValidLockedActor())
			{
				// Support basic position/rotation for non-camera actors
				const TStrongObjectPtr<AActor> LockedActorPin = ActorLock.LockedActor.Pin();
				CameraPosition = LockedActorPin->GetActorLocation();
				CameraRotation = LockedActorPin->GetActorRotation();

				// If the piloted actor is a camera, get all of its camera properties. Note that this supports "cinematic locks" (like cameras piloted
				// via Sequencer) and normal piloted cameras.
				if (const UCameraComponent* PilotCameraComponent = ViewportClient->GetCameraComponentForView())
				{
					CameraPosition = PilotCameraComponent->GetTypedOuter<AActor>()->GetActorLocation();
					CameraRotation = PilotCameraComponent->GetTypedOuter<AActor>()->GetActorRotation();
					bIsPerspective = PilotCameraComponent->ProjectionMode == ECameraProjectionMode::Perspective;
					CameraFov = PilotCameraComponent->FieldOfView;
					CameraAspectRatio = PilotCameraComponent->AspectRatio;
					CameraOrthoWidth = PilotCameraComponent->OrthoWidth;
				}
			}
			else
			{
				// The camera properties were initialized from the viewport camera properties, so all we need to do here is take into account the
				// special case of the viewport showing an axis-aligned ortho cam. Getting the actor rotation from the viewport client for these
				// ortho cams does not work properly, so their rotation is manually specified here. Sharing this logic with the viewport would involve
				// some fairly significant changes, so for now MRG calculates this separately.
				if (!bIsPerspective)
				{
					switch (ViewportClient->ViewportType)
					{
					case LVT_OrthoTop:
						CameraRotation = FRotator(-90.0f, -180.0f, 0.0f);
						break;
					case LVT_OrthoBottom:
						CameraRotation = FRotator(90.0f, 0.0f, 0.0f);
						break;
					case LVT_OrthoLeft:
						CameraRotation = FRotator(0.0f, -90.0f, 0.0f);
						break;
					case LVT_OrthoRight:
						CameraRotation = FRotator(0.0f, 90.0f, 0.0f);
						break;
					case LVT_OrthoBack:
						CameraRotation = FRotator(0.0f, 0.0f, 0.0f);
						break;
					case LVT_OrthoFront:
						CameraRotation = FRotator(0.0f, 180.0f, 0.0f);
						break;
					default:
						CameraRotation = FRotator(0.0f, 0.0f, 0.0f);
					}
				}
			}

			NewCamera->SetActorLocation(CameraPosition);
			NewCamera->SetActorRotation(CameraRotation);

			// Note: At extreme zoom levels, the ortho clipping planes don't match up exactly with the viewport. This is something to improve in the future.
			UCameraComponent* CameraComponent = NewCamera->GetCameraComponent();
			CameraComponent->SetProjectionMode(bIsPerspective ? ECameraProjectionMode::Perspective : ECameraProjectionMode::Orthographic);
			CameraComponent->SetAspectRatio(CameraAspectRatio);
			CameraComponent->SetFieldOfView(CameraFov);
			CameraComponent->SetOrthoWidth(CameraOrthoWidth);
			CameraComponent->SetAutoCalculateOrthoPlanes(true);
		}
		else
		{
			// This case should be exceedingly rare, but log about it anyway
			UE_LOG(LogMovieRenderPipeline, Error, TEXT("Quick Render: Could not determine the active viewport to render from, so the camera used will be incorrect."));
		}

		return NewCamera;
	};
	
	if (QuickRenderMode == EMovieGraphQuickRenderMode::CurrentViewport)
	{
		ACameraActor* NewCamera = DuplicateViewportCamera();
		AddCameraToLevelSequence(NewCamera, RenderingLevelSequence.Get());
	}
	else if (QuickRenderMode == EMovieGraphQuickRenderMode::UseViewportCameraInSequence)
	{
		UMovieScene* CurrentMovieScene = RenderingLevelSequence.Get()->GetMovieScene();
		const TRange<FFrameNumber> CurrentPlaybackRange = CurrentMovieScene->GetPlaybackRange();

		// Add a subsequence to the currently-active level sequence
		const FFrameNumber StartFrame = CurrentPlaybackRange.GetLowerBoundValue();
		const FFrameNumber EndFrame = CurrentPlaybackRange.GetUpperBoundValue();
		UMovieSceneSubTrack* NewSubsequenceTrack = CastChecked<UMovieSceneSubTrack>(CurrentMovieScene->AddTrack(UMovieSceneSubTrack::StaticClass()));
		UMovieSceneSubSection* SequenceSubsection = NewSubsequenceTrack->AddSequence(UtilityLevelSequence.Get(), StartFrame, (EndFrame - StartFrame).Value);

		// Set the hierarchical bias of the new subsequence section so its camera takes precedence over all other cameras (eg, those from shots).
		// Use a very high number; the value used here is arbitrary, but should be high enough to do the job.
		SequenceSubsection->Parameters.HierarchicalBias = 1000000;

		// Add the viewport camera to the subsequence. This is done through the level sequence that was added to it.
		ACameraActor* NewCamera = DuplicateViewportCamera();
		AddCameraToLevelSequence(NewCamera, UtilityLevelSequence.Get(), CurrentPlaybackRange);
	}
	else if (QuickRenderMode == EMovieGraphQuickRenderMode::SelectedCameras)
	{
		for (const TWeakObjectPtr<ACameraActor>& SelectedCamera : CachedPrePieData.SelectedCameras)
		{
			if (SelectedCamera.IsValid())
			{
				AddCameraToLevelSequence(SelectedCamera.Get(), RenderingLevelSequence.Get());
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE
