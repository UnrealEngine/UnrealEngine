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

void FMovieGraphQuickRender::BeginQuickRender(const FMovieGraphQuickRenderSettings& InQuickRenderSettings)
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

	ApplyQuickRenderUpdatesToDuplicateGraph(InQuickRenderSettings, EditorWorld);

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

	// Do the render
	UMoviePipelinePIEExecutor* Executor = Cast<UMoviePipelinePIEExecutor>(Subsystem->RenderQueueInstanceWithExecutor(TemporaryQueue.Get(), ExecutorClass));

	// View the job's rendered frame(s)/video(s) if requested
	Executor->OnIndividualJobWorkFinished().AddLambda([InQuickRenderSettings](FMoviePipelineOutputData OutputData)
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

void FMovieGraphQuickRender::ApplyQuickRenderUpdatesToDuplicateGraph(const FMovieGraphQuickRenderSettings& InQuickRenderSettings, UWorld* InEditorWorld)
{
	check(TemporaryGraph.IsValid());

	// Global Output Settings
	{
		UMovieGraphGlobalOutputSettingNode* GlobalOutputSettings = Cast<UMovieGraphGlobalOutputSettingNode>(InjectNodeIntoGlobals(UMovieGraphGlobalOutputSettingNode::StaticClass()));
		
		if (!InQuickRenderSettings.OutputDirectory.Path.IsEmpty())
		{
			GlobalOutputSettings->bOverride_OutputDirectory = true;
			GlobalOutputSettings->OutputDirectory = InQuickRenderSettings.OutputDirectory;
		}

		// If the frame range type is StartEnd, the frame range doesn't need to be modified
		if ((InQuickRenderSettings.FrameRangeType == EMovieGraphQuickRenderFrameRangeType::SelectionRange) || (InQuickRenderSettings.FrameRangeType == EMovieGraphQuickRenderFrameRangeType::Custom))
		{
			const int32 StartFrame = (InQuickRenderSettings.FrameRangeType == EMovieGraphQuickRenderFrameRangeType::SelectionRange)
				? ULevelSequenceEditorBlueprintLibrary::GetSelectionRangeStart()
				: InQuickRenderSettings.CustomStartFrame;
			const int32 EndFrame = (InQuickRenderSettings.FrameRangeType == EMovieGraphQuickRenderFrameRangeType::SelectionRange)
				? ULevelSequenceEditorBlueprintLibrary::GetSelectionRangeEnd()
				: InQuickRenderSettings.CustomEndFrame;
		
			GlobalOutputSettings->bOverride_CustomPlaybackRangeStartFrame = true;
			GlobalOutputSettings->CustomPlaybackRangeStartFrame = StartFrame;

			GlobalOutputSettings->bOverride_CustomPlaybackRangeEndFrame = true;
			GlobalOutputSettings->CustomPlaybackRangeEndFrame = EndFrame;
		}

		if (InQuickRenderSettings.Resolution.IsValid())
		{
			GlobalOutputSettings->bOverride_OutputResolution = true;
			GlobalOutputSettings->OutputResolution = InQuickRenderSettings.Resolution;
		}
	}

	// Some updates are only done if there's an Apply Viewport Look node present
	const TObjectPtr<UMovieGraphNode>* ViewportNode = TemporaryGraph->GetNodes().FindByPredicate([](const TObjectPtr<UMovieGraphNode>& InNode)
	{
		return InNode && InNode->IsA<UMovieGraphApplyViewportLookNode>();
	});

	if (ViewportNode)
	{
		// Apply viewport actor visibility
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

			const UMovieGraphCollectionNode* VisibleActorsCollectionNode = Cast<UMovieGraphCollectionNode>(InjectNodeIntoGlobals(UMovieGraphCollectionNode::StaticClass()));
			const UMovieGraphCollectionNode* HiddenActorsCollectionNode = Cast<UMovieGraphCollectionNode>(InjectNodeIntoGlobals(UMovieGraphCollectionNode::StaticClass()));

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

			UMovieGraphModifierNode* VisibleActorsModifierNode = Cast<UMovieGraphModifierNode>(InjectNodeIntoGlobals(UMovieGraphModifierNode::StaticClass()));
			UMovieGraphModifierNode* HiddenActorsModifierNode = Cast<UMovieGraphModifierNode>(InjectNodeIntoGlobals(UMovieGraphModifierNode::StaticClass()));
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
		
		// Apply OCIO if it is activated on the viewport
#if WITH_OCIO
		if (const FEditorViewportClient* ViewportClient = UMovieGraphApplyViewportLookNode::GetViewportClient())
		{
			if (const FOpenColorIODisplayConfiguration* OCIOConfiguration = IOpenColorIOModule::Get().GetDisplayManager().GetDisplayConfiguration(ViewportClient))
			{
				if (OCIOConfiguration->bIsEnabled)
				{
					TArray<TObjectPtr<UMovieGraphNode>> FileOutputNodes = TemporaryGraph->GetNodes().FilterByPredicate([](const TObjectPtr<UMovieGraphNode>& InNode)
					{
						return InNode && InNode->IsA<UMovieGraphFileOutputNode>();
					});

					TArray<TObjectPtr<UMovieGraphNode>> RendererNodes = TemporaryGraph->GetNodes().FilterByPredicate([](const TObjectPtr<UMovieGraphNode>& InNode)
					{
						return InNode && InNode->IsA<UMovieGraphDeferredRenderPassNode>();
					});

					// Specify the OCIO configuration on all nodes that support it
					for (const TObjectPtr<UMovieGraphNode>& OutputNode : FileOutputNodes)
					{
						static const FName OCIOOverrideName(TEXT("bOverride_OCIOConfiguration"));
						static const FName OCIOConfigName(TEXT("OCIOConfiguration"));
						
						// This is hacky, but OCIO properties are not uniformly inherited across image/video nodes. The properties are, however,
						// named the same.
						const FBoolProperty* OverrideProp = FindFProperty<FBoolProperty>(OutputNode->GetClass(), FName(OCIOOverrideName));
						const FStructProperty* OCIOProp = FindFProperty<FStructProperty>(OutputNode->GetClass(), FName(OCIOConfigName));
						
						if (OverrideProp && OCIOProp)
						{
							OverrideProp->SetPropertyValue_InContainer(OutputNode.Get(), true);
							OCIOProp->SetValue_InContainer(OutputNode.Get(), OCIOConfiguration);
						}
					}
					
					// Also enable OCIO on the renderer nodes
					for (const TObjectPtr<UMovieGraphNode>& RendererNode : RendererNodes)
					{
						UMovieGraphDeferredRenderPassNode* DeferredRenderNode = Cast<UMovieGraphDeferredRenderPassNode>(RendererNode.Get());
						if (!DeferredRenderNode)
						{
							continue;
						}

						if (!DeferredRenderNode->bAllowOCIO)
						{
							UE_LOG(LogMovieRenderPipeline, Warning, TEXT("Quick Render was set to apply Viewport OCIO, but the renderer node [%s] has Allow OCIO turned off. OCIO will not be applied in this node's render."), *DeferredRenderNode->GetName());
							continue;
						}
						
						DeferredRenderNode->bOverride_bAllowOCIO = true;
						DeferredRenderNode->bOverride_bDisableToneCurve = true;
						DeferredRenderNode->bAllowOCIO = true;
						DeferredRenderNode->bDisableToneCurve = true;
					}
				}
			}
		}
#endif	// WITH_OCIO
	}
}

UMovieGraphNode* FMovieGraphQuickRender::InjectNodeIntoGlobals(const TSubclassOf<UMovieGraphNode> NodeType)
{
	check(TemporaryGraph.IsValid());

	UMovieGraphNode* NewNode = TemporaryGraph->CreateNodeByClass(NodeType);

	UMovieGraphNode* OutputNode = TemporaryGraph->GetOutputNode();
	const UMovieGraphPin* GlobalsOutputPin = OutputNode->GetInputPin(UMovieGraphNode::GlobalsPinName);

	// Get the node on the Globals branch that is most downstream (if any)
	UMovieGraphNode* MostDownstreamGlobalsNode = nullptr;
	if (const UMovieGraphPin* ConnectedPin = GlobalsOutputPin->GetFirstConnectedPin())
	{
		MostDownstreamGlobalsNode = ConnectedPin->Node;
	}

	// Add in the new node to Globals, downstream from the existing node that was previously furthest downstream
	TemporaryGraph->AddLabeledEdge(NewNode, FName(), OutputNode, UMovieGraphNode::GlobalsPinName);

	// Re-connect the previously connected node upstream of the new node, if there was one
	if (MostDownstreamGlobalsNode)
	{
		TemporaryGraph->AddLabeledEdge(MostDownstreamGlobalsNode, FName(), NewNode, FName());
	}

	return NewNode;
}

#undef LOCTEXT_NAMESPACE
