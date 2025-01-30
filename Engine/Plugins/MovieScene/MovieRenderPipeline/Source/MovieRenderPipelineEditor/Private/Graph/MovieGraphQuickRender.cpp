// Copyright Epic Games, Inc. All Rights Reserved.

#include "Graph/MovieGraphQuickRender.h"

#include "Editor.h"
#include "EngineUtils.h"
#include "LevelSequence.h"
#include "LevelSequenceEditorBlueprintLibrary.h"
#include "Misc/MessageDialog.h"
#include "MoviePipelinePIEExecutor.h"
#include "MoviePipelinePostRenderFileDisplayProcessor.h"
#include "MoviePipelineQueueSubsystem.h"
#include "MoviePipelineUtils.h"
#include "MovieRenderPipelineCoreModule.h"
#include "MovieRenderPipelineSettings.h"
#include "ObjectEditorUtils.h"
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
#endif

#if WITH_OCIO
#include "IOpenColorIOModule.h"
#include "OpenColorIODisplayManager.h"
#endif

#define LOCTEXT_NAMESPACE "FMovieGraphQuickRender"

// Quick Render should be hidden in the UI while under development.
static TAutoConsoleVariable<bool> CVarMoviePipelineEnableQuickRender(
	TEXT("MoviePipeline.EnableQuickRender"),
	false,
	TEXT("Enables or disables whether the Quick Render feature is exposed in the UI (defaults to off)."));

void FMovieGraphQuickRender::BeginQuickRender(const UMovieGraphQuickRenderSettings& InQuickRenderSettings)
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

	// Get the level sequence that Sequencer is currently displaying
	const ULevelSequence* CurrentLevelSequence = ULevelSequenceEditorBlueprintLibrary::GetCurrentLevelSequence();
	if (!CurrentLevelSequence)
	{
		UE_LOG(LogMovieRenderPipeline, Error, TEXT("Unable to Quick Render: No level sequence currently active to render from."));
		return;
	}

	// Find the editor world
	UWorld* EditorWorld = nullptr;
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		if (Context.WorldType == EWorldType::Editor)
		{
			EditorWorld = Context.World();
			break;
		}
	}
	
	if (!EditorWorld)
	{
		UE_LOG(LogMovieRenderPipeline, Error, TEXT("Unable to Quick Render: Could not find a currently active editor world."));
		return;
	}

	// Allocate a new queue that will be used temporarily
	TemporaryQueue = TStrongObjectPtr(NewObject<UMoviePipelineQueue>(GetTransientPackage()));

	// Add a temp job to the queue, and give it the editor's level and the current level sequence being edited in Sequencer
	UMoviePipelineExecutorJob* NewJob = TemporaryQueue->AllocateNewJob(UMoviePipelineExecutorJob::StaticClass());
	NewJob->SetSequence(FSoftObjectPath(CurrentLevelSequence));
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

	// Do the render
	UMoviePipelinePIEExecutor* Executor = Cast<UMoviePipelinePIEExecutor>(Subsystem->RenderQueueInstanceWithExecutor(TemporaryQueue.Get(), ExecutorClass));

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
	Executor->OnExecutorFinished().AddLambda([](UMoviePipelineExecutorBase* InExecutor, bool bSuccess)
	{
		// The temp queue and graph are part of the transient package, so manually release them when the render is finished
		TemporaryQueue.Reset();
		TemporaryGraph.Reset();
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

void FMovieGraphQuickRender::ApplyQuickRenderUpdatesToDuplicateGraph(const UMovieGraphQuickRenderSettings& InQuickRenderSettings, UWorld* InEditorWorld, UMoviePipelineExecutorJob* InJob)
{
	check(TemporaryGraph.IsValid());

	// Global Output Settings
	{
		UMovieGraphGlobalOutputSettingNode* GlobalOutputSettings = Cast<UMovieGraphGlobalOutputSettingNode>(InjectNodeIntoBranch(UMovieGraphGlobalOutputSettingNode::StaticClass(), UMovieGraphNode::GlobalsPinName));

		// If the frame range type is StartEnd, the frame range doesn't need to be modified
		if ((InQuickRenderSettings.FrameRangeType == EMovieGraphQuickRenderFrameRangeType::SelectionRange) || (InQuickRenderSettings.FrameRangeType == EMovieGraphQuickRenderFrameRangeType::Custom))
		{
			const int32 StartFrame = (InQuickRenderSettings.FrameRangeType == EMovieGraphQuickRenderFrameRangeType::SelectionRange)
				? ULevelSequenceEditorBlueprintLibrary::GetSelectionRangeStart()
				: InQuickRenderSettings.CustomStartFrame;
			const int32 EndFrame = (InQuickRenderSettings.FrameRangeType == EMovieGraphQuickRenderFrameRangeType::SelectionRange)
				? ULevelSequenceEditorBlueprintLibrary::GetSelectionRangeEnd()
				: InQuickRenderSettings.CustomEndFrame;
PRAGMA_DISABLE_DEPRECATION_WARNINGS
			GlobalOutputSettings->bOverride_CustomPlaybackRangeStartFrame = true;
			GlobalOutputSettings->CustomPlaybackRangeStartFrame = StartFrame;

			GlobalOutputSettings->bOverride_CustomPlaybackRangeEndFrame = true;
			GlobalOutputSettings->CustomPlaybackRangeEndFrame = EndFrame;
PRAGMA_ENABLE_DEPRECATION_WARNINGS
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
#undef APPLY_VIEWPORT_LOOK_FLAG
	}

	// Apply viewport/editor actor visibility
	ApplyQuickRenderUpdatesToDuplicateGraph_ApplyEditorVisibility(InEditorWorld);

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

#undef LOCTEXT_NAMESPACE
