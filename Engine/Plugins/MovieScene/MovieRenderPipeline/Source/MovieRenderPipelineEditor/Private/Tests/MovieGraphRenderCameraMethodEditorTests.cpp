// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "MovieGraphEditorTestUtilities.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Customizations/Graph/MovieGraphCameraSettingNodeCustomization.h"
#include "Customizations/Graph/MovieGraphNodeCustomization.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Graph/MovieGraphConfig.h"
#include "Graph/MovieGraphEditorDataSource.h"
#include "Graph/MovieGraphPin.h"
#include "Graph/MovieGraphPipeline.h"
#include "Graph/MovieGraphRenderDataIdentifier.h"
#include "Graph/MovieGraphRenderLayerSubsystem.h"
#include "Graph/MovieGraphTraversalContext.h"
#include "Graph/Nodes/MovieGraphCameraNode.h"
#include "Graph/Nodes/MovieGraphCollectionNode.h"
#include "Graph/Nodes/MovieGraphDeferredPassNode.h"
#include "Graph/Nodes/MovieGraphGlobalOutputSettingNode.h"
#include "Graph/Nodes/MovieGraphOutputNode.h"
#include "Graph/Nodes/MovieGraphRenderLayerNode.h"
#include "Graph/Nodes/MovieGraphVariableNode.h"
#include "Graph/Nodes/MovieGraphWarmUpSettingNode.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "IDetailsView.h"
#include "LevelSequence.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "MovieGraphImageSequenceOutputNode.h"
#include "MovieJobVariableAssignmentContainer.h"
#include "MoviePipelineBlueprintLibrary.h"
#include "MoviePipelineQueue.h"
#include "MovieScene.h"
#include "MovieScenePossessable.h"
#include "PropertyEditorModule.h"
#include "Sections/MovieSceneCinematicShotSection.h"
#include "SequencerUtilities.h"
#include "Tracks/MovieSceneCameraCutTrack.h"
#include "Tracks/MovieSceneCinematicShotTrack.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace UE::MovieGraph::Private::Tests::RenderCameraMethodEditor
{
	constexpr EAutomationTestFlags GraphTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
	constexpr EAutomationTestFlags RenderTestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter;

	FName GetRenderCameraMethodName()
	{
		return GET_MEMBER_NAME_CHECKED(UMovieGraphCameraSettingNode, RenderCameraMethod);
	}

	/**
	 * Adds a render layer (Deferred Renderer + PNG output) so that the graph produces images. If provided, InLayerUpstreamNode (and the nodes
	 * upstream of it) are added to the layer's branch.
	 */
	void AddRenderLayer(UMovieGraphConfig* InGraph, UMovieGraphNode* InLayerUpstreamNode = nullptr)
	{
		UMovieGraphOutput* Branch = InGraph->AddOutput();
		UMovieGraphRenderLayerNode* Layer = InGraph->ConstructRuntimeNode<UMovieGraphRenderLayerNode>();
		UMovieGraphDeferredRenderPassNode* Renderer = InGraph->ConstructRuntimeNode<UMovieGraphDeferredRenderPassNode>();
		UMovieGraphImageSequenceOutputNode_PNG* Images = InGraph->ConstructRuntimeNode<UMovieGraphImageSequenceOutputNode_PNG>();
		if (InLayerUpstreamNode)
		{
			InGraph->AddLabeledEdge(InLayerUpstreamNode, NAME_None, Renderer, NAME_None);
		}

		InGraph->AddLabeledEdge(Renderer, NAME_None, Images, NAME_None);
		InGraph->AddLabeledEdge(Images, NAME_None, Layer, NAME_None);
		InGraph->AddLabeledEdge(Layer, NAME_None, InGraph->GetOutputNode(), FName(Branch->GetMemberName()));
	}

	/** Exposes InPropertyName on InNode as a pin and connects a new variable node for InVariable to it. */
	void WireVariableToProperty(UMovieGraphConfig* InGraph, UMovieGraphVariable* InVariable, UMovieGraphNode* InNode, const FName InPropertyName)
	{
		InNode->PromotePropertyToPin(InPropertyName);
		UMovieGraphVariableNode* VariableNode = InGraph->ConstructRuntimeNode<UMovieGraphVariableNode>();
		VariableNode->SetVariable(InVariable);
		InGraph->AddLabeledEdge(VariableNode, FName(InVariable->GetMemberName()), InNode, InPropertyName);
	}

	/**
	 * Exposes the deprecated Render All Cameras property on InNode as a pin, as a graph saved before the deprecation has it, and connects a
	 * new bool variable (with the given value) to it. The property can no longer be promoted to a pin.
	 */
	UMovieGraphVariable* WireVariableToDeprecatedRenderAllCamerasPin(UMovieGraphConfig* InGraph, UMovieGraphCameraSettingNode* InNode, const bool bInValue)
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		const FName DeprecatedPropertyName = GET_MEMBER_NAME_CHECKED(UMovieGraphCameraSettingNode, bRenderAllCameras);
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

		const FArrayProperty* ExposedProperty = FindFProperty<FArrayProperty>(UMovieGraphNode::StaticClass(), TEXT("ExposedPropertyInfo"));
		UMovieGraphVariable* Variable = InGraph->AddVariable(TEXT("RenderAllCameras"));
		if (!ExposedProperty || !Variable)
		{
			return nullptr;
		}

		FMovieGraphPropertyInfo PropertyInfo;
		PropertyInfo.Name = DeprecatedPropertyName;
		PropertyInfo.ValueType = EMovieGraphValueType::Bool;
		ExposedProperty->ContainerPtrToValuePtr<TArray<FMovieGraphPropertyInfo>>(InNode)->Add(MoveTemp(PropertyInfo));
		InNode->UpdatePins();

		Variable->SetValueType(EMovieGraphValueType::Bool);
		Variable->SetValueBool(bInValue);
		UMovieGraphVariableNode* VariableNode = InGraph->ConstructRuntimeNode<UMovieGraphVariableNode>();
		VariableNode->SetVariable(Variable);
		InGraph->AddLabeledEdge(VariableNode, FName(Variable->GetMemberName()), InNode, DeprecatedPropertyName);
		return Variable;
	}

	/** Adds a Render Camera Method variable with the given default value. */
	UMovieGraphVariable* AddRenderCameraMethodVariable(UMovieGraphConfig* InGraph, const EMovieGraphRenderCameraMethod InDefaultValue)
	{
		UMovieGraphVariable* Variable = InGraph->AddVariable(TEXT("RenderCameraMethod"));
		if (Variable)
		{
			Variable->SetValueType(EMovieGraphValueType::Enum, StaticEnum<EMovieGraphRenderCameraMethod>());
			Variable->SetValueEnum(InDefaultValue);
		}

		return Variable;
	}

	/** Flattens the graph (for InJob and InShot, if provided), or returns null on failure. */
	const UMovieGraphEvaluatedConfig* FlattenGraph(UMovieGraphConfig* InGraph, UMoviePipelineExecutorJob* InJob = nullptr, UMoviePipelineExecutorShot* InShot = nullptr)
	{
		FMovieGraphTraversalContext Context;
		Context.RootGraph = InGraph;
		Context.Job = InJob;
		Context.Shot = InShot;
		Context.ShotCount = 1;
		FString Error;
		return InGraph->CreateFlattenedGraph(Context, Error);
	}

	/** Flattens the graph and returns the Globals Camera Settings node, or null on failure. */
	const UMovieGraphCameraSettingNode* EvaluateCameraNode(UMovieGraphConfig* InGraph, UMoviePipelineExecutorJob* InJob = nullptr, UMoviePipelineExecutorShot* InShot = nullptr)
	{
		const UMovieGraphEvaluatedConfig* Config = FlattenGraph(InGraph, InJob, InShot);
		return Config ? Config->GetSettingForBranch<UMovieGraphCameraSettingNode>(UMovieGraphNode::GlobalsPinName) : nullptr;
	}

	/**
	 * Adds a Collection node named InName that matches the actors labeled InNames, or (if bInMatchComponents) only the components named InNames
	 * (and not their actors).
	 */
	UMovieGraphCollectionNode* AddCollectionNode(UMovieGraphConfig* InGraph, const FString& InName, const TArray<FString>& InNames, const bool bInMatchComponents = false)
	{
		UMovieGraphCollectionNode* CollectionNode = InGraph->ConstructRuntimeNode<UMovieGraphCollectionNode>();
		CollectionNode->Collection->SetCollectionName(InName);
		UMovieGraphConditionGroup* ConditionGroup = CollectionNode->Collection->AddConditionGroup();
		if (bInMatchComponents)
		{
			UMovieGraphConditionGroupQuery_ComponentName* ComponentQuery =
				CastChecked<UMovieGraphConditionGroupQuery_ComponentName>(ConditionGroup->AddQuery(UMovieGraphConditionGroupQuery_ComponentName::StaticClass()));
			ComponentQuery->ComponentNames = FString::Join(InNames, TEXT("\n"));
			ComponentQuery->bOnlyMatchComponents = true;
		}
		else
		{
			UMovieGraphConditionGroupQuery_ActorName* ActorNameQuery =
				CastChecked<UMovieGraphConditionGroupQuery_ActorName>(ConditionGroup->AddQuery(UMovieGraphConditionGroupQuery_ActorName::StaticClass()));
			ActorNameQuery->WildcardSearch = FString::Join(InNames, TEXT("\n"));
		}

		return CollectionNode;
	}

	/** Collects the widgets of the given type in the hierarchy. */
	void CollectWidgets(const TSharedRef<SWidget>& InWidget, const FName InType, TArray<TSharedRef<SWidget>>& OutWidgets)
	{
		if (InWidget->GetType() == InType)
		{
			OutWidgets.Add(InWidget);
		}

		FChildren* Children = InWidget->GetChildren();
		for (int32 ChildIndex = 0; Children && (ChildIndex < Children->Num()); ++ChildIndex)
		{
			CollectWidgets(Children->GetChildAt(ChildIndex), InType, OutWidgets);
		}
	}

	/** Returns the position of the first text block showing InText among the hierarchy's text blocks (in display order), or INDEX_NONE. */
	int32 GetTextBlockIndex(const TSharedRef<SWidget>& InWidget, const FString& InText)
	{
		TArray<TSharedRef<SWidget>> TextBlocks;
		CollectWidgets(InWidget, FName(TEXT("STextBlock")), TextBlocks);
		return TextBlocks.IndexOfByPredicate([&InText](const TSharedRef<SWidget>& InTextBlock)
		{
			return StaticCastSharedRef<STextBlock>(InTextBlock)->GetText().ToString() == InText;
		});
	}

	/** Returns true if a text block in the hierarchy shows InText. */
	bool HasTextBlock(const TSharedRef<SWidget>& InWidget, const FString& InText)
	{
		return GetTextBlockIndex(InWidget, InText) != INDEX_NONE;
	}

	/** Returns true if a text block showing InText is enabled, ie, neither it nor any of its parents is disabled. */
	bool IsTextBlockEnabled(const TSharedRef<SWidget>& InWidget, const FString& InText)
	{
		TArray<TSharedRef<SWidget>> TextBlocks;
		CollectWidgets(InWidget, FName(TEXT("STextBlock")), TextBlocks);
		return TextBlocks.ContainsByPredicate([&InText](const TSharedRef<SWidget>& InTextBlock)
		{
			if (StaticCastSharedRef<STextBlock>(InTextBlock)->GetText().ToString() != InText)
			{
				return false;
			}

			for (TSharedPtr<SWidget> Widget = InTextBlock; Widget; Widget = Widget->GetParentWidget())
			{
				if (!Widget->IsEnabled())
				{
					return false;
				}
			}

			return true;
		});
	}

	/** Returns the enable/disable checkbox of the collections list row that shows InCollectionName, or null if there isn't one. */
	TSharedPtr<SCheckBox> FindCollectionCheckBox(const TSharedRef<SWidget>& InWidget, const FString& InCollectionName)
	{
		// Each row of the list is a horizontal box holding the checkbox, an icon, and the collection name.
		TArray<TSharedRef<SWidget>> Rows;
		CollectWidgets(InWidget, FName(TEXT("SHorizontalBox")), Rows);
		for (const TSharedRef<SWidget>& Row : Rows)
		{
			TSharedPtr<SCheckBox> CheckBox;
			bool bShowsCollectionName = false;
			FChildren* Children = Row->GetChildren();
			for (int32 ChildIndex = 0; Children && (ChildIndex < Children->Num()); ++ChildIndex)
			{
				const TSharedRef<SWidget> Child = Children->GetChildAt(ChildIndex);
				if (Child->GetType() == FName(TEXT("SCheckBox")))
				{
					CheckBox = StaticCastSharedRef<SCheckBox>(Child);
				}
				else if (Child->GetType() == FName(TEXT("STextBlock")))
				{
					bShowsCollectionName |= (StaticCastSharedRef<STextBlock>(Child)->GetText().ToString() == InCollectionName);
				}
			}

			if (CheckBox && bShowsCollectionName)
			{
				return CheckBox;
			}
		}

		return nullptr;
	}

	void TickSlate()
	{
		for (int32 TickIndex = 0; TickIndex < 5; ++TickIndex)
		{
			FSlateApplication::Get().Tick();
		}
	}

	/** The cameras that a render test places in the level, and the cameras that each shot's sequence binds. */
	struct FTestSceneDesc
	{
		/**
		 * For each shot, the names of the level cameras that its sequence binds (as a camera actor binding with a camera component child binding).
		 * The first one is the shot's Camera Cut camera.
		 */
		TArray<TArray<FString>> Shots;

		/** Camera actors that are placed in the level, but aren't bound by any shot. */
		TArray<FString> LevelOnlyCameras;

		/** Actors (not camera actors) that are placed in the level with a camera component named GetComponentName(), and aren't bound by any shot. */
		TArray<FString> ComponentCameras;

		/** Camera actors that each shot's sequence spawns (as Spawnables, named GetLabel()). They aren't the shots' Camera Cut cameras. */
		TArray<FString> SpawnableCameras;
	};

	/** The editor-world actors and the sequence used by the render tests. */
	struct FTestScene
	{
		TArray<TWeakObjectPtr<AActor>> SpawnedActors;
		TStrongObjectPtr<ULevelSequence> RootSequence;
		bool bWasWorldDirty = false;

		/** Camera actors (and camera components) are named with this prefix and their camera name, so collections only match the test's cameras. */
		FString LabelPrefix;

		FString GetLabel(const FString& InCameraName) const
		{
			return LabelPrefix + InCameraName;
		}

		FString GetComponentName(const FString& InCameraName) const
		{
			return LabelPrefix + InCameraName + TEXT("Component");
		}

		/** Returns the camera name for a rendered camera name, which is the camera's actor label with a Render Camera Method of Collection. */
		FString GetCameraName(const FString& InRenderedCameraName) const
		{
			FString CameraName = InRenderedCameraName;
			CameraName.RemoveFromStart(LabelPrefix);
			return CameraName;
		}

		void Cleanup(UWorld* InWorld)
		{
			for (const TWeakObjectPtr<AActor>& Actor : SpawnedActors)
			{
				if (Actor.IsValid())
				{
					InWorld->DestroyActor(Actor.Get());
				}
			}

			SpawnedActors.Reset();
			InWorld->GetPackage()->SetDirtyFlag(bWasWorldDirty);
		}
	};

	constexpr int32 TicksPerFrame = 1000;
	constexpr int32 FramesPerShot = 2;

	ULevelSequence* MakeTestSequence(const FString& InBaseName, const int32 InNumFrames)
	{
		ULevelSequence* Sequence = NewObject<ULevelSequence>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), ULevelSequence::StaticClass(), FName(InBaseName)), RF_Transient);
		Sequence->Initialize();
		UMovieScene* MovieScene = Sequence->GetMovieScene();
		MovieScene->SetDisplayRate(FFrameRate(24, 1));
		MovieScene->SetTickResolutionDirectly(FFrameRate(24 * TicksPerFrame, 1));
		MovieScene->SetPlaybackRange(0, InNumFrames * TicksPerFrame);
		return Sequence;
	}

	/** Places the described cameras in the level, and builds a root sequence with one shot (cinematic shot section) per shot, each FramesPerShot long. */
	bool BuildTestScene(UWorld* InWorld, const FTestSceneDesc& InDesc, FTestScene& OutScene)
	{
		OutScene.bWasWorldDirty = InWorld->GetPackage()->IsDirty();
		OutScene.LabelPrefix = FString::Printf(TEXT("RenderCameraMethodTest_%s_"), *FGuid::NewGuid().ToString(EGuidFormats::Digits));
		ULevelSequence* Root = MakeTestSequence(TEXT("RenderCameraMethodRoot"), InDesc.Shots.Num() * FramesPerShot);
		OutScene.RootSequence.Reset(Root);
		UMovieSceneCinematicShotTrack* ShotTrack = Root->GetMovieScene()->AddTrack<UMovieSceneCinematicShotTrack>();

		FActorSpawnParameters SpawnParameters;
		SpawnParameters.ObjectFlags = RF_Transient;
		auto PlaceActor = [&OutScene](AActor* InActor, const FString& InCameraName)
		{
			InActor->SetActorLocation(FVector(100.0 * OutScene.SpawnedActors.Num(), 0.0, 200.0));
			InActor->SetActorLabel(OutScene.GetLabel(InCameraName));
			OutScene.SpawnedActors.Add(InActor);
		};

		// Each camera is placed in the level once, however many shots bind it.
		TMap<FString, ACameraActor*> CameraActors;
		auto PlaceCameraActor = [InWorld, &SpawnParameters, &PlaceActor, &CameraActors](const FString& InCameraName)
		{
			if (ACameraActor** ExistingCameraActor = CameraActors.Find(InCameraName))
			{
				return *ExistingCameraActor;
			}

			ACameraActor* CameraActor = InWorld->SpawnActor<ACameraActor>(SpawnParameters);
			PlaceActor(CameraActor, InCameraName);
			CameraActors.Add(InCameraName, CameraActor);
			return CameraActor;
		};

		for (const FString& CameraName : InDesc.LevelOnlyCameras)
		{
			PlaceCameraActor(CameraName);
		}

		for (const FString& CameraName : InDesc.ComponentCameras)
		{
			AActor* Actor = InWorld->SpawnActor<AActor>(SpawnParameters);
			UCameraComponent* Camera = NewObject<UCameraComponent>(Actor, FName(OutScene.GetComponentName(CameraName)), RF_Transient);
			Actor->SetRootComponent(Camera);
			Actor->AddInstanceComponent(Camera);
			Camera->RegisterComponent();
			PlaceActor(Actor, CameraName);
		}

		for (int32 ShotIndex = 0; ShotIndex < InDesc.Shots.Num(); ++ShotIndex)
		{
			ULevelSequence* ShotSequence = MakeTestSequence(FString::Printf(TEXT("RenderCameraMethodShot%d"), ShotIndex + 1), FramesPerShot);
			UMovieScene* MovieScene = ShotSequence->GetMovieScene();
			FGuid CutCameraGuid;
			for (const FString& CameraName : InDesc.Shots[ShotIndex])
			{
				const FGuid ActorGuid = MovieScene->AddPossessable(CameraName, ACameraActor::StaticClass());
				const FGuid ComponentGuid = MovieScene->AddPossessable(TEXT("CameraComponent"), UCameraComponent::StaticClass());
				MovieScene->FindPossessable(ComponentGuid)->SetParent(ActorGuid, MovieScene);
				if (!CutCameraGuid.IsValid())
				{
					CutCameraGuid = ActorGuid;
				}

				ACameraActor* CameraActor = PlaceCameraActor(CameraName);
				ShotSequence->BindPossessableObject(ActorGuid, *CameraActor, InWorld);
				ShotSequence->BindPossessableObject(ComponentGuid, *CameraActor->GetCameraComponent(), CameraActor);
			}

			for (const FString& CameraName : InDesc.SpawnableCameras)
			{
				// The binding copies the actor as its template (and adds a spawn track for the whole shot), so the actor itself isn't needed.
				ACameraActor* TemplateActor = InWorld->SpawnActor<ACameraActor>(SpawnParameters);
				TemplateActor->SetActorLabel(OutScene.GetLabel(CameraName));
				UE::Sequencer::FCreateBindingParams BindingParams;
				BindingParams.bSpawnable = true;
				BindingParams.BindingNameOverride = OutScene.GetLabel(CameraName);
				const FGuid SpawnableGuid = FSequencerUtilities::CreateOrReplaceBinding(nullptr, ShotSequence, TemplateActor, BindingParams);
				InWorld->DestroyActor(TemplateActor);
				if (!SpawnableGuid.IsValid())
				{
					return false;
				}
			}

			if (CutCameraGuid.IsValid())
			{
				UMovieSceneCameraCutTrack::CreateCameraCutSectionForCamera(MovieScene, CutCameraGuid, 0);
			}

			// The capture duplicates the sequences under new names, so the shots are named by their sections. The queue matches shots by name.
			UMovieSceneCinematicShotSection* ShotSection = Cast<UMovieSceneCinematicShotSection>(ShotTrack->AddSequence(ShotSequence, ShotIndex * FramesPerShot * TicksPerFrame, FramesPerShot * TicksPerFrame));
			if (!ShotSection)
			{
				return false;
			}

			ShotSection->SetShotDisplayName(FString::Printf(TEXT("Shot%d"), ShotIndex + 1));
		}

		return true;
	}

	/** A Collection node added to a render test's graph. */
	struct FTestCollection
	{
		FString Name;

		/** The cameras (by name) whose actors the collection matches. */
		TArray<FString> CameraNames;

		/** If true, the collection matches the cameras' camera components (see FTestSceneDesc::ComponentCameras) instead, and not their actors. */
		bool bMatchCameraComponents = false;
	};

	/** How a render test configures its graph and Camera Settings node. */
	struct FRenderCase
	{
		FString Description;
		EMovieGraphRenderCameraMethod RenderCameraMethod = EMovieGraphRenderCameraMethod::Collection;

		/** If set, Render Camera Method is driven by a variable (whose default is RenderCameraMethod) with this job override. */
		TOptional<EMovieGraphRenderCameraMethod> RenderCameraMethodJobOverride;

		/** The Collection nodes in the graph. */
		TArray<FTestCollection> GraphCollections;

		/** If true, the Collection nodes are on the render layer's branch rather than the Globals branch. */
		bool bCollectionsOnLayerBranch = false;

		/** The collections chosen on the Camera Settings node. */
		TArray<FName> ChosenCollections;

		/** The chosen collections that are disabled on the Camera Settings node. */
		TArray<FName> DisabledCollections;

		/** Indices of shots to disable in the queue. */
		TArray<int32> DisabledShots;

		/** Expected results. ExpectedFileCount and ExpectedCameraNames are only checked if bCheckFiles is set. */
		bool bExpectSuccess = true;
		bool bCheckFiles = true;
		int32 ExpectedFileCount = 0;
		TArray<FString> ExpectedCameraNames;

		/** Cameras that must not have any output. */
		TArray<FString> UnexpectedCameraNames;

		/** Cameras that must have output, even if bCheckFiles isn't set. */
		TArray<FString> RequiredCameraNames;
	};

	struct FRenderOutcome
	{
		bool bFinished = false;
		bool bSuccess = false;

		/** Camera name (from the render data identifier) of each written file. */
		TArray<TPair<FString, FString>> CameraNameAndFile;

		/** The shots (by name) that wrote files. */
		TSet<FString> ShotsWithOutput;
	};

	/** Starts an editor-world render of the scene's root sequence with the configured graph, and checks the results when it finishes. */
	class FRunRenderCaseCommand final : public IAutomationLatentCommand
	{
	public:
		FRunRenderCaseCommand(FAutomationTestBase* InTest, TSharedRef<FTestScene> InScene, FRenderCase InCase)
			: Test(InTest), Scene(InScene), Case(MoveTemp(InCase)), Outcome(MakeShared<FRenderOutcome>())
		{
		}

		virtual bool Update() override
		{
			if (!Pipeline)
			{
				StartRender();
				StartTime = FPlatformTime::Seconds();
			}

			if (!Outcome->bFinished)
			{
				if (FPlatformTime::Seconds() - StartTime < 120.0)
				{
					return false;
				}

				Test->AddError(FString::Printf(TEXT("%s: the render did not finish within 120 seconds."), *Case.Description));
				Pipeline->Shutdown(true);
			}

			CheckOutcome();
			IFileManager::Get().DeleteDirectory(*OutputDirectory, false, true);
			return true;
		}

	private:
		/** Adds the case's Collection nodes in a chain, and returns the most downstream one (or null if there are none). */
		UMovieGraphNode* AddCollectionNodes(UMovieGraphConfig* InGraph) const
		{
			UMovieGraphNode* Downstream = nullptr;
			for (const FTestCollection& Collection : Case.GraphCollections)
			{
				TArray<FString> Names;
				for (const FString& CameraName : Collection.CameraNames)
				{
					Names.Add(Collection.bMatchCameraComponents ? Scene->GetComponentName(CameraName) : Scene->GetLabel(CameraName));
				}

				UMovieGraphCollectionNode* CollectionNode = AddCollectionNode(InGraph, Collection.Name, Names, Collection.bMatchCameraComponents);
				if (Downstream)
				{
					InGraph->AddLabeledEdge(Downstream, NAME_None, CollectionNode, NAME_None);
				}

				Downstream = CollectionNode;
			}

			return Downstream;
		}

		void StartRender()
		{
			UWorld* World = GEditor->GetEditorWorldContext().World();
			ULevelSequence* RootSequence = Scene->RootSequence.Get();
			OutputDirectory = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation/RenderCameraMethod"), FGuid::NewGuid().ToString());

			UMovieGraphConfig* Graph = CreateNewMovieGraphConfig(MakeUniqueObjectName(GetTransientPackage(), UMovieGraphConfig::StaticClass(), FName(TEXT("RenderCameraMethodRenderGraph"))));
			UMovieGraphNode* LastCollectionNode = AddCollectionNodes(Graph);
			AddRenderLayer(Graph, Case.bCollectionsOnLayerBranch ? LastCollectionNode : nullptr);

			UMovieGraphCameraSettingNode* CameraNode = Graph->ConstructRuntimeNode<UMovieGraphCameraSettingNode>();
			CameraNode->bOverride_RenderCameraMethod = true;
			CameraNode->RenderCameraMethod = Case.RenderCameraMethod;
			for (const FName& CollectionName : Case.ChosenCollections)
			{
				CameraNode->AddRenderCameraCollection(CollectionName);
			}

			for (const FName& CollectionName : Case.DisabledCollections)
			{
				CameraNode->SetRenderCameraCollectionEnabled(CollectionName, false);
			}

			UMovieGraphWarmUpSettingNode* WarmUp = Graph->ConstructRuntimeNode<UMovieGraphWarmUpSettingNode>();
			WarmUp->bOverride_NumWarmUpFrames = true;
			WarmUp->NumWarmUpFrames = 0;
			WarmUp->bOverride_bEmulateMotionBlur = true;
			WarmUp->bEmulateMotionBlur = false;
			UMovieGraphGlobalOutputSettingNode* Output = Graph->ConstructRuntimeNode<UMovieGraphGlobalOutputSettingNode>();
			Output->bOverride_OutputResolution = true;
			Output->OutputResolution = FMovieGraphNamedResolution(FMovieGraphNamedResolution::CustomEntryName, FIntPoint(32, 32), FString());
			Output->bOverride_OutputDirectory = true;
			Output->OutputDirectory.Path = OutputDirectory;
			if (LastCollectionNode && !Case.bCollectionsOnLayerBranch)
			{
				Graph->AddLabeledEdge(LastCollectionNode, NAME_None, CameraNode, NAME_None);
			}

			Graph->AddLabeledEdge(CameraNode, NAME_None, WarmUp, NAME_None);
			Graph->AddLabeledEdge(WarmUp, NAME_None, Output, NAME_None);
			Graph->AddLabeledEdge(Output, NAME_None, Graph->GetOutputNode(), UMovieGraphNode::GlobalsPinName);

			UMoviePipelineQueue* Queue = NewObject<UMoviePipelineQueue>();
			UMoviePipelineExecutorJob* Job = Queue->AllocateNewJob(UMoviePipelineExecutorJob::StaticClass());
			Job->JobName = TEXT("RenderCameraMethodJob");
			Job->SetGraphPreset(Graph);
			Job->Sequence = FSoftObjectPath(RootSequence);

			if (Case.RenderCameraMethodJobOverride.IsSet())
			{
				UMovieGraphVariable* MethodVariable = AddRenderCameraMethodVariable(Graph, Case.RenderCameraMethod);
				WireVariableToProperty(Graph, MethodVariable, CameraNode, GetRenderCameraMethodName());
				UMovieJobVariableAssignmentContainer* Assignments = Job->GetOrCreateJobVariableAssignmentsForGraph(Graph);
				Assignments->SetValueEnum(MethodVariable, Case.RenderCameraMethodJobOverride.GetValue());
				Assignments->SetVariableAssignmentEnableState(MethodVariable, true);
			}

			if (!Case.DisabledShots.IsEmpty())
			{
				bool bShotsChanged = false;
				UMoviePipelineBlueprintLibrary::UpdateJobShotListFromSequence(RootSequence, Job, bShotsChanged);
				for (const int32 ShotIndex : Case.DisabledShots)
				{
					if (Test->TestTrue(FString::Printf(TEXT("%s: shot %d exists"), *Case.Description, ShotIndex), Job->ShotInfo.IsValidIndex(ShotIndex)))
					{
						Job->ShotInfo[ShotIndex]->bEnabled = false;
						DisabledShotNames.Add(Job->ShotInfo[ShotIndex]->OuterName);
					}
				}
			}

			UMovieGraphPipeline* NewPipeline = NewObject<UMovieGraphPipeline>(World);
			Pipeline.Reset(NewPipeline);
			UMovieGraphEditorDataSource* DataSource = NewObject<UMovieGraphEditorDataSource>(NewPipeline);
			FMovieGraphEditorRenderSettings Settings;
			Settings.SourceSequence = RootSequence;
			Settings.bEvaluateSequence = true;
			Settings.bUseFixedCamera = false;
			Settings.bStill = false;
			DataSource->Configure(Settings);

			TSharedRef<FRenderOutcome> OutcomeRef = Outcome;
			NewPipeline->OnMoviePipelineWorkFinished().AddLambda([OutcomeRef](FMoviePipelineOutputData Data)
			{
				OutcomeRef->bFinished = true;
				OutcomeRef->bSuccess = Data.bSuccess;
				for (const FMovieGraphRenderOutputData& Shot : Data.GraphData)
				{
					for (const TPair<FMovieGraphRenderDataIdentifier, FMovieGraphRenderLayerOutputData>& Layer : Shot.RenderLayerData)
					{
						for (const FString& File : Layer.Value.FilePaths)
						{
							OutcomeRef->CameraNameAndFile.Emplace(Layer.Key.CameraName, File);
							OutcomeRef->ShotsWithOutput.Add(Shot.Shot.IsValid() ? Shot.Shot->OuterName : FString());
						}
					}
				}
			});

			FMovieGraphInitConfig Init;
			Init.bRenderEditorWorld = true;
			Init.DataSourceInstance = DataSource;
			NewPipeline->Initialize(Job, Init);
		}

		void CheckOutcome()
		{
			const TCHAR* What = *Case.Description;
			Test->TestEqual(FString::Printf(TEXT("%s: render success"), What), Outcome->bSuccess, Case.bExpectSuccess);
			Test->AddInfo(FString::Printf(TEXT("%s: %d file(s) written"), What, Outcome->CameraNameAndFile.Num()));
			if (Case.bCheckFiles)
			{
				Test->TestEqual(FString::Printf(TEXT("%s: number of files written"), What), Outcome->CameraNameAndFile.Num(), Case.ExpectedFileCount);
			}

			TArray<FString> CameraNames;
			for (const TPair<FString, FString>& CameraAndFile : Outcome->CameraNameAndFile)
			{
				const FString CameraName = Scene->GetCameraName(CameraAndFile.Key);
				CameraNames.AddUnique(CameraName);
				Test->TestFalse(FString::Printf(TEXT("%s: no output for '%s'"), What, *CameraName), Case.UnexpectedCameraNames.Contains(CameraName));
				Test->TestTrue(FString::Printf(TEXT("%s: '%s' contains data"), What, *CameraAndFile.Value), IFileManager::Get().FileSize(*CameraAndFile.Value) > 0);
			}

			for (const FString& RequiredCameraName : Case.RequiredCameraNames)
			{
				Test->TestTrue(FString::Printf(TEXT("%s: '%s' has output"), What, *RequiredCameraName), CameraNames.Contains(RequiredCameraName));
			}

			for (const FString& DisabledShotName : DisabledShotNames)
			{
				Test->TestFalse(FString::Printf(TEXT("%s: disabled shot '%s' has no output"), What, *DisabledShotName), Outcome->ShotsWithOutput.Contains(DisabledShotName));
			}

			if (Case.bCheckFiles)
			{
				CameraNames.Sort();
				TArray<FString> ExpectedCameraNames = Case.ExpectedCameraNames;
				ExpectedCameraNames.Sort();
				Test->TestEqual(FString::Printf(TEXT("%s: cameras rendered"), What), FString::Join(CameraNames, TEXT(", ")), FString::Join(ExpectedCameraNames, TEXT(", ")));
			}
			Test->TestNull(FString::Printf(TEXT("%s: no PIE world"), What), GEditor->PlayWorld);
		}

		FAutomationTestBase* Test;
		TSharedRef<FTestScene> Scene;
		FRenderCase Case;
		TSharedRef<FRenderOutcome> Outcome;
		TStrongObjectPtr<UMovieGraphPipeline> Pipeline;
		FString OutputDirectory;
		double StartTime = 0.0;

		/** The names of the shots that Case.DisabledShots disables. */
		TArray<FString> DisabledShotNames;
	};

	/** Builds the scene, enqueues one render per case, then removes the scene. Returns false if the test can't run. */
	bool RunRenderCases(FAutomationTestBase* InTest, const FTestSceneDesc& InSceneDesc, TArray<FRenderCase> InCases)
	{
		UWorld* World = GEditor->GetEditorWorldContext().World();
		if (!World || GEditor->PlayWorld)
		{
			InTest->AddError(TEXT("This test requires an idle editor world."));
			return false;
		}

		if (!FApp::CanEverRender())
		{
			InTest->AddInfo(TEXT("Skipped: this test renders frames and requires a renderer."));
			return true;
		}

		TSharedRef<FTestScene> Scene = MakeShared<FTestScene>();
		if (!InTest->TestTrue(TEXT("The test sequence is built"), BuildTestScene(World, InSceneDesc, *Scene)))
		{
			Scene->Cleanup(World);
			return false;
		}

		for (FRenderCase& Case : InCases)
		{
			FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FRunRenderCaseCommand>(InTest, Scene, MoveTemp(Case)));
		}

		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FFunctionLatentCommand>([Scene]()
		{
			if (UWorld* CleanupWorld = GEditor->GetEditorWorldContext().World())
			{
				Scene->Cleanup(CleanupWorld);
			}

			return true;
		}));

		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphRenderCameraMethodGraphEvaluationTest, "VirtualProduction.MovieGraph.RenderCameraMethod.GraphEvaluation",
	UE::MovieGraph::Private::Tests::RenderCameraMethodEditor::GraphTestFlags);

bool FMovieGraphRenderCameraMethodGraphEvaluationTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieGraph::Private::Tests;
	using namespace UE::MovieGraph::Private::Tests::RenderCameraMethodEditor;

	UMovieGraphConfig* Graph = CreateNewMovieGraphConfig("RenderCameraMethodEvaluationGraph");
	AddRenderLayer(Graph);
	UMovieGraphCameraSettingNode* Upstream = Graph->ConstructRuntimeNode<UMovieGraphCameraSettingNode>();
	UMovieGraphCameraSettingNode* Downstream = Graph->ConstructRuntimeNode<UMovieGraphCameraSettingNode>();
	Graph->AddLabeledEdge(Upstream, NAME_None, Downstream, NAME_None);
	Graph->AddLabeledEdge(Downstream, NAME_None, Graph->GetOutputNode(), UMovieGraphNode::GlobalsPinName);

	const UMovieGraphCameraSettingNode* Evaluated = EvaluateCameraNode(Graph);
	if (TestNotNull(TEXT("Defaults evaluate"), Evaluated))
	{
		TestEqual(TEXT("Render Camera Method is Default by default"), Evaluated->RenderCameraMethod, EMovieGraphRenderCameraMethod::Default);
		TestTrue(TEXT("No collections by default"), Evaluated->GetRenderCameraCollections().IsEmpty());
	}

	// An upstream node chooses Collection and its collections; a downstream node without collections doesn't replace them.
	Upstream->bOverride_RenderCameraMethod = true;
	Upstream->RenderCameraMethod = EMovieGraphRenderCameraMethod::Collection;
	Upstream->AddRenderCameraCollection(TEXT("Heroes"));
	Upstream->AddRenderCameraCollection(TEXT("Wides"));
	Upstream->SetRenderCameraCollectionEnabled(TEXT("Wides"), false);
	Evaluated = EvaluateCameraNode(Graph);
	if (TestNotNull(TEXT("Upstream settings evaluate"), Evaluated))
	{
		TestEqual(TEXT("Render Camera Method comes from the upstream node"), Evaluated->RenderCameraMethod, EMovieGraphRenderCameraMethod::Collection);
		TestEqual(TEXT("Collections come from the upstream node"), Evaluated->GetRenderCameraCollections(), TArray<FName>({ TEXT("Heroes"), TEXT("Wides") }));
		TestEqual(TEXT("Disabled collections come from the upstream node"), Evaluated->GetEnabledRenderCameraCollections(), TArray<FName>({ TEXT("Heroes") }));
	}

	// Collections on a downstream node that doesn't choose Collection aren't used (the details panel disables them), so they don't replace
	// the upstream ones.
	Downstream->AddRenderCameraCollection(TEXT("Wides"));
	Downstream->AddRenderCameraCollection(TEXT("Closeups"));
	Evaluated = EvaluateCameraNode(Graph);
	if (TestNotNull(TEXT("Unused downstream collections evaluate"), Evaluated))
	{
		TestEqual(TEXT("Unused downstream collections don't replace upstream collections"), Evaluated->GetRenderCameraCollections(), TArray<FName>({ TEXT("Heroes"), TEXT("Wides") }));
		TestEqual(TEXT("Upstream disabled collections still apply"), Evaluated->GetEnabledRenderCameraCollections(), TArray<FName>({ TEXT("Heroes") }));
		TestEqual(TEXT("Render Camera Method still comes from upstream"), Evaluated->RenderCameraMethod, EMovieGraphRenderCameraMethod::Collection);
	}

	// Once the downstream node chooses Collection, its collections (and its disabled collections) replace the upstream ones.
	Downstream->bOverride_RenderCameraMethod = true;
	Downstream->RenderCameraMethod = EMovieGraphRenderCameraMethod::Collection;
	Evaluated = EvaluateCameraNode(Graph);
	if (TestNotNull(TEXT("Downstream collections evaluate"), Evaluated))
	{
		TestEqual(TEXT("Downstream collections win"), Evaluated->GetRenderCameraCollections(), TArray<FName>({ TEXT("Wides"), TEXT("Closeups") }));
		TestEqual(TEXT("Upstream disabled collections don't apply to downstream collections"), Evaluated->GetEnabledRenderCameraCollections(), TArray<FName>({ TEXT("Wides"), TEXT("Closeups") }));
	}

	Downstream->SetRenderCameraCollectionEnabled(TEXT("Closeups"), false);
	Evaluated = EvaluateCameraNode(Graph);
	TestTrue(TEXT("Downstream disabled collections apply"), Evaluated && (Evaluated->GetEnabledRenderCameraCollections() == TArray<FName>({ TEXT("Wides") })));

	// A downstream override to another method wins, and that node's collections are no longer used.
	Downstream->RenderCameraMethod = EMovieGraphRenderCameraMethod::AllCameras;
	Evaluated = EvaluateCameraNode(Graph);
	if (TestNotNull(TEXT("Downstream All Cameras evaluates"), Evaluated))
	{
		TestEqual(TEXT("Downstream All Cameras overrides upstream Collection"), Evaluated->RenderCameraMethod, EMovieGraphRenderCameraMethod::AllCameras);
		TestEqual(TEXT("A downstream node that chooses All Cameras doesn't replace upstream collections"), Evaluated->GetRenderCameraCollections(), TArray<FName>({ TEXT("Heroes"), TEXT("Wides") }));
	}

	// Clearing the downstream override gives back the upstream method and collections, even though the downstream node keeps its collections.
	Downstream->bOverride_RenderCameraMethod = false;
	Downstream->RenderCameraMethod = EMovieGraphRenderCameraMethod::Collection;
	Evaluated = EvaluateCameraNode(Graph);
	if (TestNotNull(TEXT("Cleared downstream override evaluates"), Evaluated))
	{
		TestEqual(TEXT("Upstream collections are used again"), Evaluated->GetRenderCameraCollections(), TArray<FName>({ TEXT("Heroes"), TEXT("Wides") }));
		TestEqual(TEXT("Upstream disabled collections are used again"), Evaluated->GetEnabledRenderCameraCollections(), TArray<FName>({ TEXT("Heroes") }));
		TestEqual(TEXT("Non-overridden downstream method is ignored"), Evaluated->RenderCameraMethod, EMovieGraphRenderCameraMethod::Collection);
	}

	// A downstream node that chooses Collection without any collections doesn't replace the upstream ones.
	Downstream->bOverride_RenderCameraMethod = true;
	Downstream->RemoveRenderCameraCollection(TEXT("Wides"));
	Downstream->RemoveRenderCameraCollection(TEXT("Closeups"));
	Evaluated = EvaluateCameraNode(Graph);
	TestTrue(TEXT("Empty downstream collections don't replace upstream collections"), Evaluated && (Evaluated->GetRenderCameraCollections() == TArray<FName>({ TEXT("Heroes"), TEXT("Wides") })));

	// A deprecated Render All Cameras never replaces a Render Camera Method of Collection, so it's tested on a node that doesn't choose one.
	Downstream->bOverride_RenderCameraMethod = false;
	Downstream->RenderCameraMethod = EMovieGraphRenderCameraMethod::Default;

	// A deprecated Render All Cameras set by a script on the authored node is ignored.
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	Downstream->bOverride_bRenderAllCameras = true;
	Downstream->bRenderAllCameras = true;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	Evaluated = EvaluateCameraNode(Graph);
	TestTrue(TEXT("A deprecated Render All Cameras set by a script doesn't replace an upstream Collection"), Evaluated && (Evaluated->RenderCameraMethod == EMovieGraphRenderCameraMethod::Collection));

	Upstream->RenderCameraMethod = EMovieGraphRenderCameraMethod::Default;
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	Downstream->bOverride_bRenderAllCameras = true;
	Downstream->bRenderAllCameras = true;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	Evaluated = EvaluateCameraNode(Graph);
	TestTrue(TEXT("A deprecated Render All Cameras set by a script doesn't replace an upstream Default"), Evaluated && (Evaluated->RenderCameraMethod == EMovieGraphRenderCameraMethod::Default));

	// A connected deprecated Render All Cameras pin keeps its node's priority.
	for (const bool bPinOnDownstreamNode : { false, true })
	{
		UMovieGraphConfig* PinGraph = CreateNewMovieGraphConfig(bPinOnDownstreamNode ? "RenderCameraMethodDownstreamPinGraph" : "RenderCameraMethodUpstreamPinGraph");
		AddRenderLayer(PinGraph);
		UMovieGraphCameraSettingNode* UpstreamNode = PinGraph->ConstructRuntimeNode<UMovieGraphCameraSettingNode>();
		UMovieGraphCameraSettingNode* DownstreamNode = PinGraph->ConstructRuntimeNode<UMovieGraphCameraSettingNode>();
		PinGraph->AddLabeledEdge(UpstreamNode, NAME_None, DownstreamNode, NAME_None);
		PinGraph->AddLabeledEdge(DownstreamNode, NAME_None, PinGraph->GetOutputNode(), UMovieGraphNode::GlobalsPinName);

		UMovieGraphCameraSettingNode* PinNode = bPinOnDownstreamNode ? DownstreamNode : UpstreamNode;
		UMovieGraphCameraSettingNode* OtherNode = bPinOnDownstreamNode ? UpstreamNode : DownstreamNode;
		UMovieGraphVariable* PinVariable = WireVariableToDeprecatedRenderAllCamerasPin(PinGraph, PinNode, true);
		if (!TestNotNull(TEXT("The deprecated pin is connected"), PinVariable))
		{
			continue;
		}

		Evaluated = EvaluateCameraNode(PinGraph);
		TestTrue(TEXT("A deprecated pin value of true gives All Cameras"), Evaluated && (Evaluated->RenderCameraMethod == EMovieGraphRenderCameraMethod::AllCameras));

		// The other node overrides the method (as a saved Render All Cameras override of false does once it's loaded).
		OtherNode->bOverride_RenderCameraMethod = true;
		OtherNode->RenderCameraMethod = EMovieGraphRenderCameraMethod::Default;
		Evaluated = EvaluateCameraNode(PinGraph);
		if (bPinOnDownstreamNode)
		{
			TestTrue(TEXT("A downstream deprecated pin replaces an upstream method"), Evaluated && (Evaluated->RenderCameraMethod == EMovieGraphRenderCameraMethod::AllCameras));
		}
		else
		{
			TestTrue(TEXT("An upstream deprecated pin doesn't replace a downstream method"), Evaluated && (Evaluated->RenderCameraMethod == EMovieGraphRenderCameraMethod::Default));
		}

		OtherNode->RenderCameraMethod = EMovieGraphRenderCameraMethod::AllCameras;
		PinVariable->SetValueBool(false);
		Evaluated = EvaluateCameraNode(PinGraph);
		if (bPinOnDownstreamNode)
		{
			TestTrue(TEXT("A downstream deprecated pin value of false replaces an upstream All Cameras"), Evaluated && (Evaluated->RenderCameraMethod == EMovieGraphRenderCameraMethod::Default));
		}
		else
		{
			TestTrue(TEXT("An upstream deprecated pin value of false doesn't replace a downstream All Cameras"), Evaluated && (Evaluated->RenderCameraMethod == EMovieGraphRenderCameraMethod::AllCameras));
		}

		// The pin never replaces Collection, wherever it is.
		OtherNode->RenderCameraMethod = EMovieGraphRenderCameraMethod::Collection;
		PinVariable->SetValueBool(true);
		Evaluated = EvaluateCameraNode(PinGraph);
		TestTrue(TEXT("A deprecated pin doesn't replace Collection"), Evaluated && (Evaluated->RenderCameraMethod == EMovieGraphRenderCameraMethod::Collection));

		// As before the deprecation, a connected pin is used instead of its own node's value.
		OtherNode->bOverride_RenderCameraMethod = false;
		PinNode->bOverride_RenderCameraMethod = true;
		PinNode->RenderCameraMethod = EMovieGraphRenderCameraMethod::Default;
		Evaluated = EvaluateCameraNode(PinGraph);
		TestTrue(TEXT("A deprecated pin is used instead of its node's own method"), Evaluated && (Evaluated->RenderCameraMethod == EMovieGraphRenderCameraMethod::AllCameras));

		// A Render Camera Method pin that provides no value (it's connected to a disabled node) doesn't hide the deprecated pin, wherever it is.
		PinNode->bOverride_RenderCameraMethod = false;
		UMovieGraphVariable* MethodVariable = AddRenderCameraMethodVariable(PinGraph, EMovieGraphRenderCameraMethod::Default);
		if (TestNotNull(TEXT("Enum variable"), MethodVariable))
		{
			OtherNode->PromotePropertyToPin(GetRenderCameraMethodName());
			UMovieGraphVariableNode* MethodVariableNode = PinGraph->ConstructRuntimeNode<UMovieGraphVariableNode>();
			MethodVariableNode->SetVariable(MethodVariable);
			PinGraph->AddLabeledEdge(MethodVariableNode, FName(MethodVariable->GetMemberName()), OtherNode, GetRenderCameraMethodName());
			Evaluated = EvaluateCameraNode(PinGraph);
			if (bPinOnDownstreamNode)
			{
				TestTrue(TEXT("A downstream deprecated pin replaces an upstream method pin"), Evaluated && (Evaluated->RenderCameraMethod == EMovieGraphRenderCameraMethod::AllCameras));
			}
			else
			{
				TestTrue(TEXT("An upstream deprecated pin doesn't replace a downstream method pin"), Evaluated && (Evaluated->RenderCameraMethod == EMovieGraphRenderCameraMethod::Default));
			}

			OtherNode->AddRenderCameraCollection(TEXT("Wides"));
			TestTrue(TEXT("A method pin with a value uses its node's collections"), OtherNode->UsesOwnRenderCameraCollections());

			MethodVariableNode->SetDisabled(true);
			TestFalse(TEXT("A method pin without a value doesn't use its node's collections"), OtherNode->UsesOwnRenderCameraCollections());
			Evaluated = EvaluateCameraNode(PinGraph);
			TestTrue(TEXT("A method pin without a value doesn't hide a deprecated pin"), Evaluated && (Evaluated->RenderCameraMethod == EMovieGraphRenderCameraMethod::AllCameras));
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphRenderCameraMethodVariablesTest, "VirtualProduction.MovieGraph.RenderCameraMethod.VariablesDriveMethod",
	UE::MovieGraph::Private::Tests::RenderCameraMethodEditor::GraphTestFlags);

bool FMovieGraphRenderCameraMethodVariablesTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieGraph::Private::Tests;
	using namespace UE::MovieGraph::Private::Tests::RenderCameraMethodEditor;

	UMovieGraphConfig* Graph = CreateNewMovieGraphConfig("RenderCameraMethodVariablesGraph");
	AddRenderLayer(Graph);
	UMovieGraphCameraSettingNode* CameraNode = Graph->ConstructRuntimeNode<UMovieGraphCameraSettingNode>();
	Graph->AddLabeledEdge(CameraNode, NAME_None, Graph->GetOutputNode(), UMovieGraphNode::GlobalsPinName);

	UMovieGraphVariable* MethodVariable = AddRenderCameraMethodVariable(Graph, EMovieGraphRenderCameraMethod::Default);
	if (!TestNotNull(TEXT("Enum variable"), MethodVariable))
	{
		return false;
	}

	WireVariableToProperty(Graph, MethodVariable, CameraNode, GetRenderCameraMethodName());
	const UMovieGraphPin* MethodPin = CameraNode->GetInputPin(GetRenderCameraMethodName());
	TestTrue(TEXT("The variable is connected to the Render Camera Method pin"), MethodPin && MethodPin->IsConnected());

	// The local value is ignored while the pin is connected, but the node's collections are used, since the pin may choose Collection.
	CameraNode->bOverride_RenderCameraMethod = true;
	CameraNode->RenderCameraMethod = EMovieGraphRenderCameraMethod::AllCameras;
	CameraNode->AddRenderCameraCollection(TEXT("Heroes"));
	TestTrue(TEXT("A node whose method comes from a connected pin uses its collections"), CameraNode->UsesOwnRenderCameraCollections());

	UMoviePipelineExecutorJob* Job = NewObject<UMoviePipelineExecutorJob>(GetTransientPackage());
	UMoviePipelineExecutorShot* Shot = NewObject<UMoviePipelineExecutorShot>(Job);
	Job->ShotInfo.Add(Shot);
	Job->SetGraphPreset(Graph);

	const UMovieGraphCameraSettingNode* Evaluated = EvaluateCameraNode(Graph, Job, Shot);
	TestTrue(TEXT("The variable default drives Render Camera Method"), Evaluated && (Evaluated->RenderCameraMethod == EMovieGraphRenderCameraMethod::Default));

	UMovieJobVariableAssignmentContainer* JobAssignments = Job->GetOrCreateJobVariableAssignmentsForGraph(Graph);
	constexpr bool bIsForPrimaryOverrides = true;
	UMovieJobVariableAssignmentContainer* ShotAssignments = Shot->GetOrCreateJobVariableAssignmentsForGraph(Graph, bIsForPrimaryOverrides);
	if (!TestNotNull(TEXT("Job assignments"), JobAssignments) || !TestNotNull(TEXT("Shot assignments"), ShotAssignments))
	{
		return false;
	}

	JobAssignments->SetValueEnum(MethodVariable, EMovieGraphRenderCameraMethod::Collection);
	JobAssignments->SetVariableAssignmentEnableState(MethodVariable, true);
	Evaluated = EvaluateCameraNode(Graph, Job, nullptr);
	TestTrue(TEXT("A job override chooses Collection"), Evaluated && (Evaluated->RenderCameraMethod == EMovieGraphRenderCameraMethod::Collection));
	TestTrue(TEXT("A job override of Collection uses the node's collections"), Evaluated && (Evaluated->GetRenderCameraCollections() == TArray<FName>({ TEXT("Heroes") })));

	ShotAssignments->SetValueEnum(MethodVariable, EMovieGraphRenderCameraMethod::AllCameras);
	ShotAssignments->SetVariableAssignmentEnableState(MethodVariable, true);
	Evaluated = EvaluateCameraNode(Graph, Job, Shot);
	TestTrue(TEXT("A shot override chooses All Cameras for this shot"), Evaluated && (Evaluated->RenderCameraMethod == EMovieGraphRenderCameraMethod::AllCameras));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphRenderCameraMethodFindCollectionsTest, "VirtualProduction.MovieGraph.RenderCameraMethod.FindCollections",
	UE::MovieGraph::Private::Tests::RenderCameraMethodEditor::GraphTestFlags);

bool FMovieGraphRenderCameraMethodFindCollectionsTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieGraph::Private::Tests;
	using namespace UE::MovieGraph::Private::Tests::RenderCameraMethodEditor;

	// "Globals" is on the Globals branch; "Layer" is only on the render layer's branch.
	UMovieGraphConfig* Graph = CreateNewMovieGraphConfig("RenderCameraMethodFindCollectionsGraph");
	UMovieGraphCollectionNode* LayerCollection = AddCollectionNode(Graph, TEXT("Layer"), { TEXT("Unused") });
	AddRenderLayer(Graph, LayerCollection);
	UMovieGraphCollectionNode* GlobalsCollection = AddCollectionNode(Graph, TEXT("Globals"), { TEXT("Unused") });
	UMovieGraphCameraSettingNode* CameraNode = Graph->ConstructRuntimeNode<UMovieGraphCameraSettingNode>();
	Graph->AddLabeledEdge(GlobalsCollection, NAME_None, CameraNode, NAME_None);
	Graph->AddLabeledEdge(CameraNode, NAME_None, Graph->GetOutputNode(), UMovieGraphNode::GlobalsPinName);

	// The node's collections are only evaluated when it chooses Collection.
	CameraNode->bOverride_RenderCameraMethod = true;
	CameraNode->RenderCameraMethod = EMovieGraphRenderCameraMethod::Collection;
	CameraNode->AddRenderCameraCollection(TEXT("Layer"));
	CameraNode->AddRenderCameraCollection(TEXT("Missing"));
	CameraNode->AddRenderCameraCollection(TEXT("Globals"));

	// Evaluates the graph and finds the evaluated node's collections. Returns the found collections' names joined with '|', or false on failure.
	TArray<FName> MissingCollectionNames;
	auto FindCollectionNames = [Graph, &MissingCollectionNames](FString& OutFoundNames)
	{
		const UMovieGraphEvaluatedConfig* Config = FlattenGraph(Graph);
		const UMovieGraphCameraSettingNode* Evaluated = Config ? Config->GetSettingForBranch<UMovieGraphCameraSettingNode>(UMovieGraphNode::GlobalsPinName) : nullptr;
		if (!Evaluated)
		{
			return false;
		}

		MissingCollectionNames.Reset();
		TArray<FString> FoundNames;
		for (const UMovieGraphCollection* Collection : Evaluated->FindRenderCameraCollections(Config, &MissingCollectionNames))
		{
			FoundNames.Add(Collection->GetCollectionName());
		}

		OutFoundNames = FString::Join(FoundNames, TEXT("|"));
		return true;
	};

	FString FoundNames;
	if (!TestTrue(TEXT("The graph evaluates"), FindCollectionNames(FoundNames)))
	{
		return false;
	}

	TestEqual(TEXT("Collections on the Globals and layer branches are found, in the node's order"), FoundNames, FString(TEXT("Layer|Globals")));
	TestEqual(TEXT("A collection that isn't in the graph is missing"), MissingCollectionNames, TArray<FName>({ TEXT("Missing") }));

	// Disabled collections are skipped, and aren't missing.
	CameraNode->SetRenderCameraCollectionEnabled(TEXT("Layer"), false);
	CameraNode->SetRenderCameraCollectionEnabled(TEXT("Missing"), false);
	if (TestTrue(TEXT("The graph evaluates with disabled collections"), FindCollectionNames(FoundNames)))
	{
		TestEqual(TEXT("Only enabled collections are found"), FoundNames, FString(TEXT("Globals")));
		TestTrue(TEXT("A disabled collection that isn't in the graph isn't missing"), MissingCollectionNames.IsEmpty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphRenderCameraMethodQuickRenderTest, "VirtualProduction.MovieGraph.RenderCameraMethod.QuickRenderFixedCamera",
	UE::MovieGraph::Private::Tests::RenderCameraMethodEditor::GraphTestFlags);

bool FMovieGraphRenderCameraMethodQuickRenderTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieGraph::Private::Tests;
	using namespace UE::MovieGraph::Private::Tests::RenderCameraMethodEditor;

	UMovieGraphConfig* Graph = CreateNewMovieGraphConfig("RenderCameraMethodQuickRenderGraph");
	AddRenderLayer(Graph);
	UMovieGraphCameraSettingNode* CameraNode = Graph->ConstructRuntimeNode<UMovieGraphCameraSettingNode>();
	Graph->AddLabeledEdge(CameraNode, NAME_None, Graph->GetOutputNode(), UMovieGraphNode::GlobalsPinName);
	CameraNode->AddRenderCameraCollection(TEXT("Heroes"));

	UMovieGraphEditorDataSource* DataSource = NewObject<UMovieGraphEditorDataSource>();
	FMovieGraphEditorRenderSettings Settings;
	Settings.bUseFixedCamera = true;
	DataSource->Configure(Settings);
	FText Error;
	TestTrue(TEXT("Collections alone don't conflict with a fixed camera"), DataSource->ValidateEvaluatedConfig(FlattenGraph(Graph), Error));

	CameraNode->bOverride_RenderCameraMethod = true;
	CameraNode->RenderCameraMethod = EMovieGraphRenderCameraMethod::Collection;
	TestFalse(TEXT("Fixed camera and Collection conflict"), DataSource->ValidateEvaluatedConfig(FlattenGraph(Graph), Error));
	TestTrue(TEXT("The Collection conflict is explained"), Error.ToString().Contains(TEXT("A Render Camera Method of Collection conflicts with Quick Render's fixed viewport/selected camera mode")));

	CameraNode->RenderCameraMethod = EMovieGraphRenderCameraMethod::AllCameras;
	TestFalse(TEXT("Fixed camera and All Cameras conflict"), DataSource->ValidateEvaluatedConfig(FlattenGraph(Graph), Error));
	TestTrue(TEXT("The All Cameras conflict is explained"), Error.ToString().Contains(TEXT("A Render Camera Method of All Cameras conflicts")));

	Settings.bUseFixedCamera = false;
	Settings.bStill = false;
	DataSource->Configure(Settings);
	TestTrue(TEXT("Sequence camera mode supports sidecar cameras"), DataSource->ValidateEvaluatedConfig(FlattenGraph(Graph), Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphRenderCameraMethodCollectionsEnabledTest, "VirtualProduction.MovieGraph.RenderCameraMethod.CollectionsEnabled",
	UE::MovieGraph::Private::Tests::RenderCameraMethodEditor::GraphTestFlags);

bool FMovieGraphRenderCameraMethodCollectionsEnabledTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieGraph::Private::Tests;
	using namespace UE::MovieGraph::Private::Tests::RenderCameraMethodEditor;

	UMovieGraphConfig* Graph = CreateNewMovieGraphConfig("RenderCameraMethodCollectionsEnabledGraph");
	UMovieGraphCameraSettingNode* Node = Graph->ConstructRuntimeNode<UMovieGraphCameraSettingNode>();

	TestFalse(TEXT("Not overridden: disabled (the value comes from upstream)"), FMovieGraphCameraSettingNodeCustomization::AreCollectionsEnabled(Node));
	Node->RenderCameraMethod = EMovieGraphRenderCameraMethod::Collection;
	TestFalse(TEXT("Collection, but not overridden: disabled"), FMovieGraphCameraSettingNodeCustomization::AreCollectionsEnabled(Node));
	Node->bOverride_RenderCameraMethod = true;
	TestTrue(TEXT("Overridden to Collection: enabled"), FMovieGraphCameraSettingNodeCustomization::AreCollectionsEnabled(Node));
	Node->RenderCameraMethod = EMovieGraphRenderCameraMethod::AllCameras;
	TestFalse(TEXT("Overridden to All Cameras: disabled"), FMovieGraphCameraSettingNodeCustomization::AreCollectionsEnabled(Node));

	Node->PromotePropertyToPin(GetRenderCameraMethodName());
	TestFalse(TEXT("Promoted but unconnected, overridden to All Cameras: disabled"), FMovieGraphCameraSettingNodeCustomization::AreCollectionsEnabled(Node));

	UMovieGraphVariable* MethodVariable = AddRenderCameraMethodVariable(Graph, EMovieGraphRenderCameraMethod::Default);
	UMovieGraphVariableNode* VariableNode = Graph->ConstructRuntimeNode<UMovieGraphVariableNode>();
	VariableNode->SetVariable(MethodVariable);
	Graph->AddLabeledEdge(VariableNode, FName(MethodVariable->GetMemberName()), Node, GetRenderCameraMethodName());
	TestTrue(TEXT("Driven by a connected pin: enabled"), FMovieGraphCameraSettingNodeCustomization::AreCollectionsEnabled(Node));

	Graph->RemoveLabeledEdge(VariableNode, FName(MethodVariable->GetMemberName()), Node, GetRenderCameraMethodName());
	TestFalse(TEXT("Disconnected again: disabled"), FMovieGraphCameraSettingNodeCustomization::AreCollectionsEnabled(Node));
	TestFalse(TEXT("Null node: disabled"), FMovieGraphCameraSettingNodeCustomization::AreCollectionsEnabled(nullptr));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphRenderCameraMethodDetailsTest, "VirtualProduction.MovieGraph.RenderCameraMethod.DetailsPanel",
	UE::MovieGraph::Private::Tests::RenderCameraMethodEditor::GraphTestFlags);

bool FMovieGraphRenderCameraMethodDetailsTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieGraph::Private::Tests;
	using namespace UE::MovieGraph::Private::Tests::RenderCameraMethodEditor;

	if (!FSlateApplication::IsInitialized())
	{
		AddInfo(TEXT("Skipped: this test needs Slate."));
		return true;
	}

	UMovieGraphConfig* Graph = CreateNewMovieGraphConfig("RenderCameraMethodDetailsGraph");
	UMovieGraphCameraSettingNode* Node = Graph->ConstructRuntimeNode<UMovieGraphCameraSettingNode>();
	Node->SetFlags(RF_Transactional);
	Node->AddRenderCameraCollection(TEXT("HeroCameras"));

	// The same customizations that the graph editor's details panel uses for this node.
	FPropertyEditorModule& PropertyEditorModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
	FDetailsViewArgs DetailsViewArgs;
	DetailsViewArgs.bAllowSearch = false;
	DetailsViewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	DetailsViewArgs.bHideSelectionTip = true;
	const TSharedRef<IDetailsView> DetailsView = PropertyEditorModule.CreateDetailView(DetailsViewArgs);
	DetailsView->RegisterInstancedCustomPropertyLayout(UMovieGraphNode::StaticClass(),
		FOnGetDetailCustomizationInstance::CreateStatic(&FMovieGraphNodeCustomization::MakeInstance));
	DetailsView->RegisterInstancedCustomPropertyLayout(UMovieGraphCameraSettingNode::StaticClass(),
		FOnGetDetailCustomizationInstance::CreateStatic(&FMovieGraphCameraSettingNodeCustomization::MakeInstance));
	DetailsView->SetObjects(TArray<UObject*>({ Node }));

	// Rows are only generated for a details view in a window.
	const TSharedRef<SWindow> Window = SNew(SWindow)
		.ClientSize(FVector2f(640.f, 480.f))
		.SupportsMaximize(false)
		.SupportsMinimize(false)
		[
			DetailsView
		];
	FSlateApplication::Get().AddWindow(Window);
	ON_SCOPE_EXIT
	{
		Window->RequestDestroyWindow();
		FSlateApplication::Get().Tick();
	};

	const FString CollectionsLabel = TEXT("Collections");
	const FString CollectionName = TEXT("HeroCameras");
	TickSlate();
	TestTrue(TEXT("Render Camera Method is shown"), HasTextBlock(DetailsView, TEXT("Render Camera Method")));
	TestFalse(TEXT("The deprecated Render All Cameras is hidden"), HasTextBlock(DetailsView, TEXT("Render All Cameras")));
	{
		const int32 MethodIndex = GetTextBlockIndex(DetailsView, TEXT("Render Camera Method"));
		const int32 ShutterTimingIndex = GetTextBlockIndex(DetailsView, TEXT("Shutter Timing"));
		TestTrue(TEXT("Render Camera Method is the first setting"), (MethodIndex != INDEX_NONE) && (ShutterTimingIndex != INDEX_NONE) && (MethodIndex < ShutterTimingIndex));
	}

	// The Collections section is always shown, but disabled unless the node renders the cameras in collections.
	TestTrue(TEXT("Not overridden: the Collections section is shown"), HasTextBlock(DetailsView, CollectionsLabel));
	TestTrue(TEXT("Not overridden: the chosen collection is listed"), HasTextBlock(DetailsView, CollectionName));
	TestFalse(TEXT("Not overridden: the Collections header is disabled"), IsTextBlockEnabled(DetailsView, CollectionsLabel));
	TestFalse(TEXT("Not overridden: the collections list is disabled"), IsTextBlockEnabled(DetailsView, CollectionName));

	// The enabled state is updated live, without a refresh.
	Node->bOverride_RenderCameraMethod = true;
	Node->RenderCameraMethod = EMovieGraphRenderCameraMethod::Collection;
	TickSlate();
	TestTrue(TEXT("Overridden to Collection: the Collections header is enabled"), IsTextBlockEnabled(DetailsView, CollectionsLabel));
	TestTrue(TEXT("Overridden to Collection: the collections list is enabled"), IsTextBlockEnabled(DetailsView, CollectionName));

	// Each collection has an enable checkbox, like a Modifier node's collections.
	const TSharedPtr<SCheckBox> CollectionCheckBox = FindCollectionCheckBox(DetailsView, CollectionName);
	if (TestTrue(TEXT("The chosen collection has an enable checkbox"), CollectionCheckBox.IsValid()))
	{
		TestTrue(TEXT("The enable checkbox is visible"), CollectionCheckBox->GetVisibility().IsVisible());
		TestTrue(TEXT("The enable checkbox shows that the collection is enabled"), CollectionCheckBox->IsChecked());

		CollectionCheckBox->ToggleCheckedState();
		TestFalse(TEXT("Unchecking the checkbox disables the collection"), Node->IsRenderCameraCollectionEnabled(FName(CollectionName)));
		TestFalse(TEXT("The enable checkbox shows that the collection is disabled"), CollectionCheckBox->IsChecked());

		GEditor->UndoTransaction();
		TestTrue(TEXT("Disabling the collection can be undone"), Node->IsRenderCameraCollectionEnabled(FName(CollectionName)));
	}

	// Collections that are added or removed outside of the details panel (eg, by a script) are shown.
	Node->AddRenderCameraCollection(TEXT("WideCameras"));
	TickSlate();
	TestTrue(TEXT("A collection added by a script is listed"), HasTextBlock(DetailsView, TEXT("WideCameras")));
	Node->RemoveRenderCameraCollection(TEXT("WideCameras"));
	TickSlate();
	TestFalse(TEXT("A collection removed by a script isn't listed"), HasTextBlock(DetailsView, TEXT("WideCameras")));

	Node->RenderCameraMethod = EMovieGraphRenderCameraMethod::AllCameras;
	TickSlate();
	TestTrue(TEXT("Overridden to All Cameras: the Collections section is shown"), HasTextBlock(DetailsView, CollectionsLabel));
	TestFalse(TEXT("Overridden to All Cameras: the Collections header is disabled"), IsTextBlockEnabled(DetailsView, CollectionsLabel));
	TestFalse(TEXT("Overridden to All Cameras: the collections list is disabled"), IsTextBlockEnabled(DetailsView, CollectionName));

	// Connecting the pin enables the section, since its value isn't known here.
	Node->PromotePropertyToPin(GetRenderCameraMethodName());
	UMovieGraphVariable* MethodVariable = AddRenderCameraMethodVariable(Graph, EMovieGraphRenderCameraMethod::Default);
	UMovieGraphVariableNode* VariableNode = Graph->ConstructRuntimeNode<UMovieGraphVariableNode>();
	VariableNode->SetVariable(MethodVariable);
	Graph->AddLabeledEdge(VariableNode, FName(MethodVariable->GetMemberName()), Node, GetRenderCameraMethodName());
	DetailsView->ForceRefresh();
	TickSlate();
	TestTrue(TEXT("Driven by a connected pin: the Collections section is enabled"), IsTextBlockEnabled(DetailsView, CollectionsLabel));

	Graph->RemoveLabeledEdge(VariableNode, FName(MethodVariable->GetMemberName()), Node, GetRenderCameraMethodName());
	TickSlate();
	TestFalse(TEXT("Disconnected again: the Collections section is disabled"), IsTextBlockEnabled(DetailsView, CollectionsLabel));

	// Several nodes can't share the section.
	UMovieGraphCameraSettingNode* OtherNode = Graph->ConstructRuntimeNode<UMovieGraphCameraSettingNode>();
	OtherNode->bOverride_RenderCameraMethod = true;
	OtherNode->RenderCameraMethod = EMovieGraphRenderCameraMethod::Collection;
	Node->RenderCameraMethod = EMovieGraphRenderCameraMethod::Collection;
	DetailsView->SetObjects(TArray<UObject*>({ Node, OtherNode }));
	TickSlate();
	TestFalse(TEXT("Multiple nodes selected: the Collections section is hidden"), HasTextBlock(DetailsView, CollectionsLabel));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphRenderCameraMethodRenderTest, "MovieGraph.EditorWorldRender.RenderCameraMethod.RenderCollectionCameras",
	UE::MovieGraph::Private::Tests::RenderCameraMethodEditor::RenderTestFlags);

bool FMovieGraphRenderCameraMethodRenderTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieGraph::Private::Tests::RenderCameraMethodEditor;

	// Both shots have CamA as their Camera Cut camera, and shot 1 also binds CamB. Witness is placed in the level but isn't in the sequence,
	// and Rig is an actor (not a camera actor) with a camera component. Collections match cameras in the world, so a matched camera renders in
	// every shot.
	FTestSceneDesc SceneDesc;
	SceneDesc.Shots = { { TEXT("CamA"), TEXT("CamB") }, { TEXT("CamA") } };
	SceneDesc.LevelOnlyCameras = { TEXT("Witness") };
	SceneDesc.ComponentCameras = { TEXT("Rig") };

	TArray<FRenderCase> Cases;
	{
		// A camera in the level that the sequence doesn't bind.
		FRenderCase& Case = Cases.AddDefaulted_GetRef();
		Case.Description = TEXT("Level camera that isn't in the sequence");
		Case.GraphCollections = { { TEXT("WitnessCollection"), { TEXT("Witness") } } };
		Case.ChosenCollections = { TEXT("WitnessCollection") };
		Case.ExpectedFileCount = 2 * FramesPerShot;
		Case.ExpectedCameraNames = { TEXT("Witness") };
		Case.UnexpectedCameraNames = { TEXT("CamA"), TEXT("CamB"), TEXT("Rig") };
	}
	{
		// A camera that the sequence binds (but that isn't the Camera Cut camera) renders in every shot, since it's in the world for both.
		FRenderCase& Case = Cases.AddDefaulted_GetRef();
		Case.Description = TEXT("Sequence camera");
		Case.GraphCollections = { { TEXT("CamBCollection"), { TEXT("CamB") } } };
		Case.ChosenCollections = { TEXT("CamBCollection") };
		Case.ExpectedFileCount = 2 * FramesPerShot;
		Case.ExpectedCameraNames = { TEXT("CamB") };
		Case.UnexpectedCameraNames = { TEXT("CamA"), TEXT("Witness") };
	}
	{
		// The union of the collections: the Camera Cut camera, and a level camera.
		FRenderCase& Case = Cases.AddDefaulted_GetRef();
		Case.Description = TEXT("Two collections");
		Case.GraphCollections = { { TEXT("CamACollection"), { TEXT("CamA") } }, { TEXT("WitnessCollection"), { TEXT("Witness") } } };
		Case.ChosenCollections = { TEXT("CamACollection"), TEXT("WitnessCollection") };
		Case.ExpectedFileCount = 2 * 2 * FramesPerShot;
		Case.ExpectedCameraNames = { TEXT("CamA"), TEXT("Witness") };
		Case.UnexpectedCameraNames = { TEXT("CamB") };
	}
	{
		// A disabled collection's cameras aren't rendered.
		FRenderCase& Case = Cases.AddDefaulted_GetRef();
		Case.Description = TEXT("Disabled collection");
		Case.GraphCollections = { { TEXT("CamACollection"), { TEXT("CamA") } }, { TEXT("WitnessCollection"), { TEXT("Witness") } } };
		Case.ChosenCollections = { TEXT("CamACollection"), TEXT("WitnessCollection") };
		Case.DisabledCollections = { TEXT("CamACollection") };
		Case.DisabledShots = { 1 };
		Case.ExpectedFileCount = FramesPerShot;
		Case.ExpectedCameraNames = { TEXT("Witness") };
		Case.UnexpectedCameraNames = { TEXT("CamA"), TEXT("CamB") };
	}
	{
		// A collection in the graph that isn't chosen is ignored.
		FRenderCase& Case = Cases.AddDefaulted_GetRef();
		Case.Description = TEXT("Unchosen collection, on the layer branch");
		Case.GraphCollections = { { TEXT("CamACollection"), { TEXT("CamA") } }, { TEXT("WitnessCollection"), { TEXT("Witness") } } };
		Case.bCollectionsOnLayerBranch = true;
		Case.ChosenCollections = { TEXT("WitnessCollection") };
		Case.DisabledShots = { 1 };
		Case.ExpectedFileCount = FramesPerShot;
		Case.ExpectedCameraNames = { TEXT("Witness") };
	}
	{
		// The collection only matches a camera component (on an actor that isn't a camera actor), so the camera matches through its component.
		FRenderCase& Case = Cases.AddDefaulted_GetRef();
		Case.Description = TEXT("Camera component");
		Case.GraphCollections = { { TEXT("RigCollection"), { TEXT("Rig") }, true } };
		Case.ChosenCollections = { TEXT("RigCollection") };
		Case.DisabledShots = { 1 };
		Case.ExpectedFileCount = FramesPerShot;
		Case.ExpectedCameraNames = { TEXT("Rig") };
	}
	{
		FRenderCase& Case = Cases.AddDefaulted_GetRef();
		Case.Description = TEXT("Collection chosen by a job variable override");
		Case.RenderCameraMethod = EMovieGraphRenderCameraMethod::Default;
		Case.RenderCameraMethodJobOverride = EMovieGraphRenderCameraMethod::Collection;
		Case.GraphCollections = { { TEXT("WitnessCollection"), { TEXT("Witness") } } };
		Case.ChosenCollections = { TEXT("WitnessCollection") };
		Case.ExpectedFileCount = 2 * FramesPerShot;
		Case.ExpectedCameraNames = { TEXT("Witness") };
	}
	{
		// The collections are ignored with Default: the Camera Cut camera renders.
		FRenderCase& Case = Cases.AddDefaulted_GetRef();
		Case.Description = TEXT("Collections chosen, Default method");
		Case.RenderCameraMethod = EMovieGraphRenderCameraMethod::Default;
		Case.GraphCollections = { { TEXT("WitnessCollection"), { TEXT("Witness") } } };
		Case.ChosenCollections = { TEXT("WitnessCollection") };
		Case.ExpectedFileCount = 2 * FramesPerShot;
		Case.ExpectedCameraNames = { TEXT("CamA") };
		Case.UnexpectedCameraNames = { TEXT("Witness") };
	}

	return RunRenderCases(this, SceneDesc, MoveTemp(Cases));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphRenderCameraMethodSpawnableTest, "MovieGraph.EditorWorldRender.RenderCameraMethod.RenderSpawnableCameras",
	UE::MovieGraph::Private::Tests::RenderCameraMethodEditor::RenderTestFlags);

bool FMovieGraphRenderCameraMethodSpawnableTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieGraph::Private::Tests::RenderCameraMethodEditor;

	// The shot's sequence spawns Spawned (which isn't its Camera Cut camera), and Witness is placed in the level.
	FTestSceneDesc SceneDesc;
	SceneDesc.Shots = { { TEXT("CamA") } };
	SceneDesc.LevelOnlyCameras = { TEXT("Witness") };
	SceneDesc.SpawnableCameras = { TEXT("Spawned") };

	TArray<FRenderCase> Cases;
	{
		// The camera that the sequence spawns renders once.
		FRenderCase& Case = Cases.AddDefaulted_GetRef();
		Case.Description = TEXT("Spawnable camera");
		Case.GraphCollections = { { TEXT("SpawnedCollection"), { TEXT("Spawned") } } };
		Case.ChosenCollections = { TEXT("SpawnedCollection") };
		Case.ExpectedFileCount = FramesPerShot;
		Case.ExpectedCameraNames = { TEXT("Spawned") };
		Case.UnexpectedCameraNames = { TEXT("CamA"), TEXT("Witness") };
	}
	{
		FRenderCase& Case = Cases.AddDefaulted_GetRef();
		Case.Description = TEXT("Spawnable camera and a level camera");
		Case.GraphCollections = { { TEXT("Cameras"), { TEXT("Spawned"), TEXT("Witness") } } };
		Case.ChosenCollections = { TEXT("Cameras") };
		Case.ExpectedFileCount = 2 * FramesPerShot;
		Case.ExpectedCameraNames = { TEXT("Spawned"), TEXT("Witness") };
		Case.UnexpectedCameraNames = { TEXT("CamA") };
	}

	return RunRenderCases(this, SceneDesc, MoveTemp(Cases));
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieGraphRenderCameraMethodAbortTest, "MovieGraph.EditorWorldRender.RenderCameraMethod.AbortOnInvalidCollections",
	UE::MovieGraph::Private::Tests::RenderCameraMethodEditor::RenderTestFlags);

bool FMovieGraphRenderCameraMethodAbortTest::RunTest(const FString& Parameters)
{
	using namespace UE::MovieGraph::Private::Tests::RenderCameraMethodEditor;

	FTestSceneDesc SceneDesc;
	SceneDesc.Shots = { { TEXT("CamA") }, { TEXT("CamA") } };
	SceneDesc.LevelOnlyCameras = { TEXT("Witness") };

	// The expected errors are only added if the cases render; otherwise they'd fail the skipped test.
	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("Skipped: this test renders frames and requires a renderer."));
		return true;
	}

	AddExpectedError(TEXT("no collections are chosen on the Camera Settings node for shot"), EAutomationExpectedErrorFlags::Contains, 1);
	// The patterns are regular expressions, so they avoid the parentheses in "collection(s)".
	AddExpectedError(TEXT("'Missing', which could not be found in the graph for shot"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedError(TEXT("'NobodyCollection' chosen on the Camera Settings node"), EAutomationExpectedErrorFlags::Contains, 1);
	AddExpectedError(TEXT("every collection on the Camera Settings node is disabled for shot"), EAutomationExpectedErrorFlags::Contains, 1);

	TArray<FRenderCase> Cases;
	{
		FRenderCase& Case = Cases.AddDefaulted_GetRef();
		Case.Description = TEXT("No collections chosen");
		Case.GraphCollections = { { TEXT("WitnessCollection"), { TEXT("Witness") } } };
		Case.bExpectSuccess = false;
		Case.ExpectedFileCount = 0;
	}
	{
		FRenderCase& Case = Cases.AddDefaulted_GetRef();
		Case.Description = TEXT("Every chosen collection disabled");
		Case.GraphCollections = { { TEXT("WitnessCollection"), { TEXT("Witness") } } };
		Case.ChosenCollections = { TEXT("WitnessCollection") };
		Case.DisabledCollections = { TEXT("WitnessCollection") };
		Case.bExpectSuccess = false;
		Case.ExpectedFileCount = 0;
	}
	{
		// A disabled collection doesn't need to be in the graph.
		FRenderCase& Case = Cases.AddDefaulted_GetRef();
		Case.Description = TEXT("Disabled collection missing from the graph");
		Case.GraphCollections = { { TEXT("WitnessCollection"), { TEXT("Witness") } } };
		Case.ChosenCollections = { TEXT("WitnessCollection"), TEXT("Missing") };
		Case.DisabledCollections = { TEXT("Missing") };
		Case.DisabledShots = { 1 };
		Case.ExpectedFileCount = FramesPerShot;
		Case.ExpectedCameraNames = { TEXT("Witness") };
	}
	{
		// Nothing renders, because the first shot's collections are checked when the shot is set up.
		FRenderCase& Case = Cases.AddDefaulted_GetRef();
		Case.Description = TEXT("Chosen collection missing from the graph");
		Case.GraphCollections = { { TEXT("WitnessCollection"), { TEXT("Witness") } } };
		Case.ChosenCollections = { TEXT("WitnessCollection"), TEXT("Missing") };
		Case.bExpectSuccess = false;
		Case.ExpectedFileCount = 0;
	}
	{
		// The collection doesn't match any camera in the world, so the render stops when the first shot is set up.
		FRenderCase& Case = Cases.AddDefaulted_GetRef();
		Case.Description = TEXT("No matching camera");
		Case.GraphCollections = { { TEXT("NobodyCollection"), { TEXT("Nobody") } } };
		Case.ChosenCollections = { TEXT("NobodyCollection") };
		Case.bExpectSuccess = false;
		Case.ExpectedFileCount = 0;
	}

	return RunRenderCases(this, SceneDesc, MoveTemp(Cases));
}

#endif // WITH_DEV_AUTOMATION_TESTS
