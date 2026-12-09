// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Animation/InterchangeLevelSequenceFactory.h"

#include "Animation/InterchangeAnimationPayloadInterface.h"
#include "Animation/InterchangeLevelSequenceHelper.h"
#include "InterchangeAnimationTrackSetNode.h"
#include "InterchangeAnimationDefinitions.h"
#include "InterchangeAnimSequenceFactoryNode.h"
#include "InterchangeImportCommon.h"
#include "InterchangeLevelSequenceFactoryNode.h"
#include "InterchangeResult.h"
#include "InterchangeSourceData.h"
#include "InterchangeTranslatorBase.h"
#include "Nodes/InterchangeBaseNode.h"
#include "Nodes/InterchangeBaseNodeContainer.h"

#include "Channels/MovieSceneBoolChannel.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Channels/MovieSceneDoubleChannel.h"
#include "Channels/MovieSceneIntegerChannel.h"
#include "Channels/MovieSceneByteChannel.h"
#include "Channels/MovieSceneObjectPathChannel.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "EntitySystem/MovieSceneSharedPlaybackState.h"
#include "GameFramework/Actor.h"
#include "LevelSequence.h"
#include "MovieScene.h"
#include "MovieSceneCommonHelpers.h"
#include "MovieSceneSection.h"
#include "MovieSceneSequence.h"
#include "Sections/MovieScene3DTransformSection.h"
#include "Sections/MovieSceneSubSection.h"
#include "Tracks/MovieScene3DTransformTrack.h"
#include "Tracks/MovieScenePropertyTrack.h"
#include "Tracks/MovieSceneSubTrack.h"

#if WITH_EDITOR
#include "Editor.h"
#endif

#if WITH_EDITORONLY_DATA

#include "EditorFramework/AssetImportData.h"

#endif //WITH_EDITORONLY_DATA

#include UE_INLINE_GENERATED_CPP_BY_NAME(InterchangeLevelSequenceFactory)

#define LOCTEXT_NAMESPACE "InterchangeLevelSequenceFactory"

#if WITH_EDITOR
namespace UE::Interchange::Private
{
	ULevelSequence* GetTargetLevelSequence(const UInterchangeLevelSequenceFactoryNode* FactoryNode)
	{
		FSoftObjectPath TargetPath;
		if (!FactoryNode || !FactoryNode->GetTargetLevelSequence(TargetPath) || !TargetPath.IsValid())
		{
			return nullptr;
		}

		// This also runs from the async import task, where loading is not allowed. The game thread pass always resolves
		// the target first, so by then the asset is in memory and a plain resolve is all we need.
		if (ULevelSequence* ResolvedLevelSequence = Cast<ULevelSequence>(TargetPath.ResolveObject()))
		{
			return ResolvedLevelSequence;
		}

		return IsInGameThread() ? Cast<ULevelSequence>(TargetPath.TryLoad()) : nullptr;
	}

	/**
	 * Decides which level actor an animation track should be applied to. An actor the caller listed as bindable wins,
	 * then an actor created by this import. When importing into an existing Level Sequence we additionally fall back to
	 * an actor that is already in the level and whose name matches the source scene node, so that existing bindings can
	 * be reused.
	 */
	class FTrackActorResolver
	{
	public:
		FTrackActorResolver(const UInterchangeBaseNodeContainer& InNodeContainer, const UInterchangeLevelSequenceFactoryNode& InFactoryNode)
			: NodeContainer(InNodeContainer)
			, bMatchActorsInLevelByName(GetTargetLevelSequence(&InFactoryNode) != nullptr)
		{
			TArray<FString> BindableActorPaths;
			InFactoryNode.GetBindableActors(BindableActorPaths);
			for (const FString& BindableActorPath : BindableActorPaths)
			{
				// Resolving is all we can do here, as this also runs from the async import task where loading is not
				// allowed. Entries that no longer resolve, like actors of another level left over from a previous
				// import, are dropped instead of restricting this import to nothing
				if (AActor* BindableActor = Cast<AActor>(FSoftObjectPath{BindableActorPath}.ResolveObject()))
				{
					BindableActors.Add(BindableActor);

					// Matching within the listed actors instead of through the whole level is what keeps this
					// deterministic: by now the import may have spawned an actor carrying that same name
					BindableActorsByName.Add(BindableActor->GetName().ToLower(), BindableActor);
				}
			}

			// Labels are not unique and can even match another actor's name, so they never replace an earlier match
			for (AActor* BindableActor : BindableActors)
			{
				BindableActorsByName.FindOrAdd(BindableActor->GetActorLabel().ToLower(), BindableActor);
			}
		}

		AActor* GetActor(const UInterchangeAnimationTrackNode& TrackNode);

	private:
		AActor* FindImportedActor(const UInterchangeBaseNode* SceneNode);
		AActor* FindActorInLevelByName(const FString& Name);

		const UInterchangeBaseNodeContainer& NodeContainer;
		bool bMatchActorsInLevelByName = false;
		TSet<AActor*> BindableActors;
		TMap<FString, AActor*> BindableActorsByName;
		TMap<FString, AActor*> ActorsInLevelByName;
		bool bActorsInLevelGathered = false;
	};

	AActor* FTrackActorResolver::GetActor(const UInterchangeAnimationTrackNode& TrackNode)
	{
		FString ActorNodeUid;
		if (!TrackNode.GetCustomActorDependencyUid(ActorNodeUid))
		{
			return nullptr;
		}

		const UInterchangeBaseNode* SceneNode = NodeContainer.GetNode(ActorNodeUid);

		// An actor the caller listed takes priority over one this import created, which is what makes it possible to
		// import a scene into the level and still have its animation land on the actors that were already there
		AActor* Actor = SceneNode ? BindableActorsByName.FindRef(SceneNode->GetDisplayLabel().ToLower()) : nullptr;

		if (!Actor)
		{
			Actor = FindImportedActor(SceneNode);
		}

		if (!Actor && bMatchActorsInLevelByName && SceneNode)
		{
			Actor = FindActorInLevelByName(SceneNode->GetDisplayLabel());
		}

		if (Actor && !BindableActors.IsEmpty() && !BindableActors.Contains(Actor))
		{
			return nullptr;
		}

		return Actor;
	}

	AActor* FTrackActorResolver::FindImportedActor(const UInterchangeBaseNode* SceneNode)
	{
		if (!SceneNode)
		{
			return nullptr;
		}

		// Pipelines record the factory nodes they created for a scene node as its target nodes, which is the only
		// reliable way back: not every pipeline names its factory nodes with BuildFactoryNodeUid
		TArray<FString> TargetNodeUids;
		SceneNode->GetTargetNodeUids(TargetNodeUids);

		for (const FString& TargetNodeUid : TargetNodeUids)
		{
			const UInterchangeFactoryBaseNode* FactoryNode = NodeContainer.GetFactoryNode(TargetNodeUid);
			if (!FactoryNode)
			{
				continue;
			}

			// A scene node can target more than one factory node (its mesh asset, for instance), so make sure we only
			// consider the one that produces the actor
			const UClass* ObjectClass = FactoryNode->GetObjectClass();
			if (!ObjectClass || !ObjectClass->IsChildOf(AActor::StaticClass()))
			{
				continue;
			}

			FSoftObjectPath ReferenceObject;
			FactoryNode->GetCustomReferenceObject(ReferenceObject);
			if (ReferenceObject.IsValid())
			{
				if (AActor* ImportedActor = Cast<AActor>(ReferenceObject.TryLoad()))
				{
					return ImportedActor;
				}
			}
		}

		return nullptr;
	}

	AActor* FTrackActorResolver::FindActorInLevelByName(const FString& Name)
	{
		if (!bActorsInLevelGathered)
		{
			bActorsInLevelGathered = true;

			UWorld* World = nullptr;
#if WITH_EDITOR
			if (GEditor)
			{
				World = GEditor->GetEditorWorldContext().World();
			}
#endif
			if (!World)
			{
				World = GWorld;
			}

			if (World)
			{
				// The object name is the more reliable match because that is what the actor factories name actors after,
				// so all of those go in first. The label is what the user sees in the outliner and in Sequencer, but labels
				// are not unique and can even match another actor's name, so they never replace an earlier match
				for (TActorIterator<AActor> ActorIt(World); ActorIt; ++ActorIt)
				{
					AActor* Actor = *ActorIt;
					ActorsInLevelByName.Add(Actor->GetName().ToLower(), Actor);
				}

				for (TActorIterator<AActor> ActorIt(World); ActorIt; ++ActorIt)
				{
					AActor* Actor = *ActorIt;
					ActorsInLevelByName.FindOrAdd(Actor->GetActorLabel().ToLower(), Actor);
				}
			}
		}

		return ActorsInLevelByName.FindRef(Name.ToLower());
	}

	/**
	 * When appending, the imported animation goes into a brand new section on a row below the existing ones. Where they
	 * overlap, Sequencer blends them on tracks that support blending, and keeps evaluating the existing sections on the
	 * others. Otherwise we reuse the track's section at time zero like we always have.
	 */
	UMovieSceneSection* AddSectionToTrack(UMovieScenePropertyTrack& Track, bool bAppendSection, bool& bOutSectionAdded)
	{
		// The track survives the import while its section list doesn't, so it has to be recorded before that list
		// changes. Undo destroys the sections we add below, and it is this record that stops the track from being left
		// pointing at them once it does
		Track.Modify();

		if (!bAppendSection)
		{
			return Track.FindOrAddSection(0, bOutSectionAdded);
		}

		UMovieSceneSection* NewSection = Track.CreateNewSection();
		if (!NewSection)
		{
			return nullptr;
		}

		NewSection->SetRowIndex(Track.GetMaxRowIndex() + 1);
		Track.AddSection(*NewSection);
		bOutSectionAdded = true;

		return NewSection;
	}

	bool HasActorToUse(const UInterchangeBaseNodeContainer* NodeContainer, const UInterchangeLevelSequenceFactoryNode* FactoryNode)
	{
		TArray<FString> AnimationTrackUids;
		FactoryNode->GetCustomAnimationTrackUids(AnimationTrackUids);

		FTrackActorResolver ActorResolver{*NodeContainer, *FactoryNode};
		const bool bImportingIntoExistingLevelSequence = GetTargetLevelSequence(FactoryNode) != nullptr;

		for (const FString& AnimationTrackUid : AnimationTrackUids)
		{
			if (const UInterchangeBaseNode* TranslatedNode = NodeContainer->GetNode(AnimationTrackUid))
			{
				if (const UInterchangeTransformAnimationTrackNode* TransformTrackNode = Cast<UInterchangeTransformAnimationTrackNode>(TranslatedNode))
				{
					if (ActorResolver.GetActor(*TransformTrackNode))
					{
						return true;
					}
				}
				else if (const UInterchangeAnimationTrackSetInstanceNode* InstanceTrackNode = Cast<UInterchangeAnimationTrackSetInstanceNode>(TranslatedNode))
				{
					// These are skipped when importing into an existing Level Sequence (see PopulateLevelSequence)
					if (bImportingIntoExistingLevelSequence)
					{
						continue;
					}

					FString TrackSetNodeUid;
					if (!InstanceTrackNode->GetCustomTrackSetDependencyUid(TrackSetNodeUid))
					{
						continue;
					}

					const FString TrackSetFactoryNodeUid = UInterchangeFactoryBaseNode::BuildFactoryNodeUid(TrackSetNodeUid);
					const UInterchangeLevelSequenceFactoryNode* InstanceFactoryNode = Cast<UInterchangeLevelSequenceFactoryNode>(NodeContainer->GetNode(TrackSetFactoryNodeUid));

					if (!InstanceFactoryNode)
					{
						continue;
					}
					FSoftObjectPath ReferenceObject;
					InstanceFactoryNode->GetCustomReferenceObject(ReferenceObject);
					if (!ReferenceObject.IsValid())
					{
						continue;
					}

					return true;
				}
				else if (const UInterchangeAnimationTrackNode* TrackNode = Cast<UInterchangeAnimationTrackNode>(TranslatedNode))
				{
					if (ActorResolver.GetActor(*TrackNode))
					{
						return true;
					}
				}
			}
		}

		return false;
	}

	class FLevelSequenceHelper
	{
	public:
		FLevelSequenceHelper(ULevelSequence& InLevelSequence, UInterchangeLevelSequenceFactoryNode& InFactoryNode, const UInterchangeBaseNodeContainer& InNodeContainer, const IInterchangeAnimationPayloadInterface& InPayloadInterface)
			: LevelSequence(InLevelSequence)
			, MovieScene(InLevelSequence.MovieScene)
			, FactoryNode(InFactoryNode)
			, NodeContainer(InNodeContainer)
			, PayloadInterface(InPayloadInterface)
			, bImportingIntoExistingLevelSequence(GetTargetLevelSequence(&InFactoryNode) == &InLevelSequence)
			, ActorResolver(InNodeContainer, InFactoryNode)
		{
			InFactoryNode.GetTrackCollisionHandling(TrackCollisionHandling);
			InFactoryNode.GetAllowCreatingBindings(bAllowCreatingBindings);
			InFactoryNode.GetAllowCreatingTracks(bAllowCreatingTracks);
		}

		void PopulateLevelSequence();

	private:
		void PopulateTransformTrack(const UInterchangeTransformAnimationTrackNode& TransformTrackNode);
		void PopulateSubsequenceTrack(const UInterchangeAnimationTrackSetInstanceNode& InstanceNode);
		void PopulateAnimationTrack(const UInterchangeAnimationTrackNode& AnimationTrackNode);

		FGuid BindActorToLevelSequence(AActor* Actor);
		FGuid BindComponentToLevelSequence(AActor* Actor);
		/** Returns the binding of the Level Sequence that binds Object, or an invalid FGuid if there's none */
		FGuid FindExistingBinding(UObject& Object);
		void LogMissingActor(const UInterchangeAnimationTrackNode& TrackNode) const;
		void UpdateTransformChannels(TArrayView<FMovieSceneDoubleChannel*>& Channels, int32 IndexOffset, const TArray<FRichCurve>& Curves, const FFrameNumber& FrameDuration);

		/**
		 * Applies the track collision policy to a binding that may already carry a track of TrackClass.
		 * Returns the track to write the imported animation into, or nullptr when the animation should be discarded.
		 */
		template<typename TrackType>
		TrackType* FindOrAddTrack(const FGuid& ObjectBinding, bool& bOutShouldAppendSection);

		template<typename ChannelType, typename ValueType> 
		void UpdateStepChannel(ChannelType& Channel, const TArray<float>& KeyTimes, const TArray<ValueType>& Values, const FFrameNumber & FrameDuration)
		{
			const FFrameRate& FrameRate = MovieScene->GetTickResolution();

			auto Data = Channel.GetData();

			Data.Reset();

			TRange<FFrameNumber> MinMaxFrameNumber{ TRange<FFrameNumber>::Empty() };

			for (int32 KeyIndex = 0; KeyIndex < KeyTimes.Num(); ++KeyIndex)
			{
				FFrameNumber FrameNumber = FrameRate.AsFrameNumber(KeyTimes[KeyIndex]);

				if (MinMaxFrameNumber.IsEmpty())
				{
					MinMaxFrameNumber = TRange<FFrameNumber>{ FrameNumber };
				}
				else if (FrameNumber < MinMaxFrameNumber.GetLowerBoundValue())
				{
					MinMaxFrameNumber.SetLowerBoundValue(FrameNumber);
				}
				else if (FrameNumber > MinMaxFrameNumber.GetUpperBoundValue())
				{
					MinMaxFrameNumber.SetUpperBoundValue(FrameNumber);
				}

				if constexpr(std::is_same_v<ChannelType, FMovieSceneObjectPathChannel>)
				{
					Data.AddKey(FrameNumber, FSoftObjectPath{ Values[KeyIndex] }.TryLoad());
				}
				else
				{
					Data.AddKey(FrameNumber, Values[KeyIndex]);
				}
			}

			if (!MinMaxFrameNumber.IsEmpty())
			{
				MinMaxFrameNumber.SetUpperBound(TRangeBound<FFrameNumber>::Exclusive(MinMaxFrameNumber.GetUpperBoundValue() + FrameDuration));
				PlaybackRange = TRange<FFrameNumber>::Hull(PlaybackRange, MinMaxFrameNumber);
			}
		}

	private:
		ULevelSequence& LevelSequence;
		UMovieScene* MovieScene = nullptr;
		UInterchangeLevelSequenceFactoryNode& FactoryNode;
		const UInterchangeBaseNodeContainer& NodeContainer;
		const IInterchangeAnimationPayloadInterface& PayloadInterface;

		bool bImportingIntoExistingLevelSequence = false;
		FTrackActorResolver ActorResolver;

		EInterchangeLevelSequenceTrackCollision TrackCollisionHandling = EInterchangeLevelSequenceTrackCollision::Replace;
		bool bAllowCreatingBindings = true;
		bool bAllowCreatingTracks = true;

		// Which binding of the Level Sequence binds each object, filled in by FindExistingBinding and the Bind functions
		TMap<UObject*, FGuid> ObjectToBinding;
		bool bGatheredExistingBindings = false;

		TRange<FFrameNumber> PlaybackRange = TRange<FFrameNumber>::Empty(); // [StartFrame, EndFrame[ in TickResolution
		bool ClearSubsequenceTrack = true;
	};

	template<typename TrackType>
	TrackType* FLevelSequenceHelper::FindOrAddTrack(const FGuid& ObjectBinding, bool& bOutShouldAppendSection)
	{
		bOutShouldAppendSection = false;

		TrackType* ExistingTrack = MovieScene->FindTrack<TrackType>(ObjectBinding);
		if (!ExistingTrack)
		{
			return bAllowCreatingTracks ? MovieScene->AddTrack<TrackType>(ObjectBinding) : nullptr;
		}

		switch (TrackCollisionHandling)
		{
		case EInterchangeLevelSequenceTrackCollision::Ignore:
			return nullptr;

		case EInterchangeLevelSequenceTrackCollision::AppendSection:
			bOutShouldAppendSection = true;
			return ExistingTrack;

		case EInterchangeLevelSequenceTrackCollision::AppendTrack:
			return bAllowCreatingTracks ? MovieScene->AddTrack<TrackType>(ObjectBinding) : nullptr;

		case EInterchangeLevelSequenceTrackCollision::Replace:
		default:
			// Recorded before its animation data goes away, so that undo has the previous sections to bring back
			ExistingTrack->Modify();
			ExistingTrack->RemoveAllAnimationData();
			return ExistingTrack;
		}
	}

	void FLevelSequenceHelper::PopulateLevelSequence()
	{
		if (!MovieScene || FactoryNode.GetCustomAnimationTrackUidCount() == 0)
		{
			return;
		}

		// The target Level Sequence is authored content, so its frame rate and playback range are the user's to decide.
		// TODO: Resample the imported curves when the source frame rate does not match the
		// target's display rate, instead of just letting the keys land on sub-frames.
		if (!bImportingIntoExistingLevelSequence)
		{
			float FrameRate;
			if (FactoryNode.GetCustomFrameRate(FrameRate))
			{
				if (FrameRate <= 0.f)
				{
					FrameRate = 30.f;
				}

				MovieScene->SetDisplayRate(UE::Interchange::Animation::ConvertSampleRateToFrameRate(FrameRate));
			}
			// Set 30 FPS as the default frame rate
			else
			{
				MovieScene->SetDisplayRate(UE::Interchange::Animation::ConvertSampleRateToFrameRate(30.f));
			}
		}

		TArray<FString> AnimationTrackUids;
		FactoryNode.GetCustomAnimationTrackUids(AnimationTrackUids);

		for (const FString& AnimationTrackUid : AnimationTrackUids)
		{
			if (const UInterchangeBaseNode* TranslatedNode = NodeContainer.GetNode(AnimationTrackUid))
			{
				if (const UInterchangeTransformAnimationTrackNode* TransformTrackNode = Cast<UInterchangeTransformAnimationTrackNode>(TranslatedNode))
				{
					PopulateTransformTrack(*TransformTrackNode);
				}
				else if (const UInterchangeAnimationTrackSetInstanceNode* InstanceTrackNode = Cast<UInterchangeAnimationTrackSetInstanceNode>(TranslatedNode))
				{
					// When importing into an existing Level Sequence every track set goes into that same sequence, so the
					// one an instance refers to is the target itself, which can't be a subsequence of itself. This also
					// keeps the subsequences already authored in the target untouched
					if (bImportingIntoExistingLevelSequence)
					{
						UE_LOGF(LogInterchangeImport, Display, "Skipping subsequence %ls: subsequences are not imported into existing level sequences.", *InstanceTrackNode->GetDisplayLabel());
					}
					else
					{
						PopulateSubsequenceTrack(*InstanceTrackNode);
					}
				}
				else if (const UInterchangeAnimationTrackNode* TrackNode = Cast<UInterchangeAnimationTrackNode>(TranslatedNode))
				{
					PopulateAnimationTrack(*TrackNode);
				}
			}
		}

		// We don't want to modify these settings on existing level sequences for now
		if (!bImportingIntoExistingLevelSequence)
		{
			if (PlaybackRange.IsEmpty())
			{
				// No track contributed a range (e.g. every track was dropped during population). A single-tick range
				// makes the Sequencer collapse the view to a near-zero duration, which produces out-of-range Slate
				// vertex sizes (ensureMsgf on PixelSize) when the asset is opened. Fall back to a single display frame
				// (the smallest valid, non-degenerate range) so an empty sequence still opens cleanly.
				const FFrameNumber OneFrame = FFrameRate::TransformTime(1, LevelSequence.MovieScene->GetDisplayRate(), LevelSequence.MovieScene->GetTickResolution()).RoundToFrame();
				LevelSequence.MovieScene->SetPlaybackRange(TRange<FFrameNumber>(0, OneFrame));
				UE_LOGF(LogInterchangeImport, Warning, "Level sequence %ls imported with no animated tracks; using a single-frame playback range.", *FactoryNode.GetDisplayLabel());
			}
			else
			{
				LevelSequence.MovieScene->SetPlaybackRange(PlaybackRange);
			}
			LevelSequence.MovieScene->SetEvaluationType(EMovieSceneEvaluationType::FrameLocked);
		}
	}

	void FLevelSequenceHelper::PopulateTransformTrack(const UInterchangeTransformAnimationTrackNode& TransformTrackNode)
	{
		// Get targeted actor exists
		AActor* Actor = ActorResolver.GetActor(TransformTrackNode);
		FString SceneNodeUid;

		if (!Actor || !TransformTrackNode.GetCustomActorDependencyUid(SceneNodeUid))
		{
			LogMissingActor(TransformTrackNode);
			return;
		}

		// Get payload
		FInterchangeAnimationPayLoadKey PayloadKey;
		if (!TransformTrackNode.GetCustomAnimationPayloadKey(PayloadKey))
		{
			UE_LOGF(LogInterchangeImport, Warning, "No payload key for animation track %ls on actor %ls", *TransformTrackNode.GetDisplayLabel(), *Actor->GetActorLabel());
			return;
		}

		TArray<UE::Interchange::FAnimationPayloadData> PayloadDataArray = PayloadInterface.GetAnimationPayloadData({ FAnimationPayloadQuery(SceneNodeUid, PayloadKey) });
		
		if (PayloadDataArray.Num() != 1 || PayloadDataArray[0].Curves.Num() != 9)
		{
			UE_LOGF(LogInterchangeImport, Warning, "No payload for animation track %ls on actor %ls", *TransformTrackNode.GetDisplayLabel(), *Actor->GetActorLabel());
			return;
		}

		UE::Interchange::FAnimationPayloadData* PayloadData = &PayloadDataArray[0];

		FGuid ObjectBinding = BindActorToLevelSequence(Actor);
		if (!ObjectBinding.IsValid())
		{
			return;
		}

		bool bShouldAppendSection = false;
		UMovieScene3DTransformTrack* TransformTrack = FindOrAddTrack<UMovieScene3DTransformTrack>(ObjectBinding, bShouldAppendSection);
		if (!TransformTrack)
		{
			return;
		}

		bool bSectionAdded = false;
		UMovieScene3DTransformSection* TransformSection = Cast<UMovieScene3DTransformSection>(AddSectionToTrack(*TransformTrack, bShouldAppendSection, bSectionAdded));
		if (!TransformSection)
		{
			return;
		}

		if (bSectionAdded)
		{
			int32 CompletionMode;
			if (TransformTrackNode.GetCustomCompletionMode(CompletionMode))
			{
				// Make sure EMovieSceneCompletionMode enum value are still between 0 and 2
				static_assert((uint8)EInterchangeAimationCompletionMode::KeepState == (uint8)EMovieSceneCompletionMode::KeepState, "ENUM_VALUE_HAS_CHANGED");
				static_assert((uint8)EInterchangeAimationCompletionMode::RestoreState == (uint8)EMovieSceneCompletionMode::RestoreState, "ENUM_VALUE_HAS_CHANGED");
				static_assert((uint8)EInterchangeAimationCompletionMode::ProjectDefault == (uint8)EMovieSceneCompletionMode::ProjectDefault, "ENUM_VALUE_HAS_CHANGED");

				TransformSection->EvalOptions.CompletionMode = (EMovieSceneCompletionMode)CompletionMode;
			}
			// By default the completion mode is EMovieSceneCompletionMode::ProjectDefault
			else
			{
				TransformSection->EvalOptions.CompletionMode = EMovieSceneCompletionMode::ProjectDefault;
			}

			TransformSection->SetRange(TRange<FFrameNumber>::All());
		}

		const FFrameRate FrameRate = MovieScene->GetDisplayRate();
		const FFrameRate TickResolution = MovieScene->GetTickResolution();

		TArrayView<FMovieSceneDoubleChannel*> Channels = TransformSection->GetChannelProxy().GetChannels<FMovieSceneDoubleChannel>();

		const FFrameNumber FrameDuration = FFrameRate::TransformTime(1, MovieScene->GetDisplayRate(), MovieScene->GetTickResolution()).RoundToFrame();
		UpdateTransformChannels(Channels, 0, PayloadData->Curves, FrameDuration); // Translation
		UpdateTransformChannels(Channels, 3, PayloadData->Curves, FrameDuration); // Rotation
		UpdateTransformChannels(Channels, 6, PayloadData->Curves, FrameDuration); // Scaling

		// Remove unnecessary keys
		FKeyDataOptimizationParams OptimParams;
		OptimParams.DisplayRate = MovieScene->GetDisplayRate();
		for (FMovieSceneDoubleChannel* Channel : Channels)
		{
			Channel->Optimize(OptimParams);
		}


		int32 EnabledTransformChannels;
		if (TransformTrackNode.GetCustomUsedChannels(EnabledTransformChannels))
		{
			TransformSection->SetMask((EMovieSceneTransformChannel)EnabledTransformChannels);
		}
		// By default all channels are enabled
		else
		{
			TransformSection->SetMask(EMovieSceneTransformChannel::AllTransform);
		}

		if (USceneComponent* SceneComp = Actor->GetRootComponent())
		{
			SceneComp->SetMobility(EComponentMobility::Movable);
		}
	}

	template <class T>
	void ConvertRichCurveKeyToFloatValue(const FRichCurveKey& RichCurveKey, T& OutMovieSceneKey, double TangentRatio /*= 1.0*/, double SecondsPerFrame /*= 1.0*/)
	{
		OutMovieSceneKey.Value = RichCurveKey.Value;

		OutMovieSceneKey.Tangent.TangentWeightMode = RichCurveKey.TangentWeightMode;
		if (OutMovieSceneKey.Tangent.TangentWeightMode != RCTWM_WeightedNone &&
			OutMovieSceneKey.Tangent.TangentWeightMode != RCTWM_WeightedArrive &&
			OutMovieSceneKey.Tangent.TangentWeightMode != RCTWM_WeightedLeave &&
			OutMovieSceneKey.Tangent.TangentWeightMode != RCTWM_WeightedBoth
			)
		{
			OutMovieSceneKey.Tangent.TangentWeightMode = RCTWM_WeightedNone;
		}

		OutMovieSceneKey.Tangent.ArriveTangentWeight = RichCurveKey.ArriveTangentWeight;
		OutMovieSceneKey.Tangent.LeaveTangentWeight = RichCurveKey.LeaveTangentWeight;

		if (OutMovieSceneKey.Tangent.TangentWeightMode == RCTWM_WeightedNone)
		{
			OutMovieSceneKey.Tangent.ArriveTangent = static_cast<float>(RichCurveKey.ArriveTangent * TangentRatio);
			OutMovieSceneKey.Tangent.LeaveTangent = static_cast<float>(RichCurveKey.LeaveTangent * TangentRatio);
		}
		else
		{
			OutMovieSceneKey.Tangent.ArriveTangent = static_cast<float>(RichCurveKey.ArriveTangent * SecondsPerFrame);
			OutMovieSceneKey.Tangent.LeaveTangent = static_cast<float>(RichCurveKey.LeaveTangent * SecondsPerFrame);
		}

		OutMovieSceneKey.TangentMode = RichCurveKey.TangentMode;
		OutMovieSceneKey.InterpMode = RichCurveKey.InterpMode;
	}

	template <class T>
	void ProcessRichCurveKeys(const FFrameRate& TargetFrameRate, const FRichCurve& Curve, FFrameNumber FrameDuration, TArray<FFrameNumber>& OutFrameNumbers, TArray<T>& OutValues, TRange<FFrameNumber>& PlaybackRange)
	{
		const TArray<FRichCurveKey>& CurveKeys = Curve.GetConstRefOfKeys();
		const int32 NumCurveKeys = CurveKeys.Num();
		TRange<FFrameNumber> MinMaxFrameNumber{ TRange<FFrameNumber>::Empty() };

		OutFrameNumbers.Reserve(NumCurveKeys);
		OutValues.Reserve(NumCurveKeys);

		for (int32 KeyIndex = 0; KeyIndex < CurveKeys.Num(); ++KeyIndex)
		{
			const FRichCurveKey* PrevKey = KeyIndex > 0 ? &CurveKeys[KeyIndex - 1] : nullptr;
			const FRichCurveKey* NextKey = KeyIndex < (NumCurveKeys - 1) ? &CurveKeys[KeyIndex + 1] : nullptr;
			const FRichCurveKey& RichCurveKey = CurveKeys[KeyIndex];

			FFrameNumber& FrameNumber = OutFrameNumbers.Add_GetRef(TargetFrameRate.AsFrameNumber(RichCurveKey.Time));

			if (MinMaxFrameNumber.IsEmpty())
			{
				MinMaxFrameNumber = TRange<FFrameNumber>{ FrameNumber };
			}
			else if (FrameNumber < MinMaxFrameNumber.GetLowerBoundValue())
			{
				MinMaxFrameNumber.SetLowerBoundValue(FrameNumber);
			}
			else if (FrameNumber > MinMaxFrameNumber.GetUpperBoundValue())
			{
				MinMaxFrameNumber.SetUpperBoundValue(FrameNumber);
			}

			const float SecondsDelta = [&]() -> float
				{
					if (PrevKey && NextKey)
					{
						return NextKey->Time - PrevKey->Time;
					}
					else if (PrevKey)
					{
						return RichCurveKey.Time - PrevKey->Time;
					}
					else if (NextKey)
					{
						return NextKey->Time - RichCurveKey.Time;
					}

					return 1.f;
				}();

			const int32 FrameNumberDelta = [&]() -> int32
				{
					if (PrevKey && NextKey)
					{
						return TargetFrameRate.AsFrameTime(NextKey->Time).RoundToFrame().Value - TargetFrameRate.AsFrameTime(PrevKey->Time).RoundToFrame().Value;
					}
					else if (PrevKey)
					{
						return TargetFrameRate.AsFrameTime(RichCurveKey.Time).RoundToFrame().Value - TargetFrameRate.AsFrameTime(PrevKey->Time).RoundToFrame().Value;
					}
					else if (NextKey)
					{
						return TargetFrameRate.AsFrameTime(NextKey->Time).RoundToFrame().Value - TargetFrameRate.AsFrameTime(RichCurveKey.Time).RoundToFrame().Value;
					}

					return 1;
				}();

			T& Value = OutValues.AddDefaulted_GetRef();

			// Ratio between rich-curve and moviescene key(s) timing, if there are any surrounding keys (otherwise default to a ratio of 1:1)
			const double KeyTimingRatio = (PrevKey || NextKey) ? SecondsDelta / FrameNumberDelta : 1.0;

			ConvertRichCurveKeyToFloatValue(RichCurveKey, Value, KeyTimingRatio, TargetFrameRate.AsInterval());
		}

		if (!MinMaxFrameNumber.IsEmpty())
		{
			MinMaxFrameNumber.SetUpperBound(TRangeBound<FFrameNumber>::Exclusive(MinMaxFrameNumber.GetUpperBoundValue() + FrameDuration));
			PlaybackRange = TRange<FFrameNumber>::Hull(PlaybackRange, MinMaxFrameNumber);
		}
	}

	void FLevelSequenceHelper::PopulateSubsequenceTrack(const UInterchangeAnimationTrackSetInstanceNode& InstanceNode)
	{
		FString TrackSetNodeUid;
		if (!InstanceNode.GetCustomTrackSetDependencyUid(TrackSetNodeUid))
		{
			UE_LOGF(LogInterchangeImport, Error, "No unique id specified for the animation track set referenced by animation track %ls.", *InstanceNode.GetDisplayLabel());
			return;
		}

		const FString TrackSetFactoryNodeUid = UInterchangeFactoryBaseNode::BuildFactoryNodeUid(TrackSetNodeUid);
		const UInterchangeLevelSequenceFactoryNode* InstanceFactoryNode = Cast<UInterchangeLevelSequenceFactoryNode>(NodeContainer.GetNode(TrackSetFactoryNodeUid));
		
		FString InstanceNodeDisplayLabel = InstanceNode.GetDisplayLabel();
		auto LogMissingTrackError = [&InstanceNodeDisplayLabel]()
		{
			UE_LOGF(LogInterchangeImport, Error, "Cannot find factory of animation track set referenced by animation track %ls.", *InstanceNodeDisplayLabel);
		};

		if (!InstanceFactoryNode)
		{
			LogMissingTrackError();
			return;
		}
		FSoftObjectPath ReferenceObject;
		InstanceFactoryNode->GetCustomReferenceObject(ReferenceObject);
		if (!ReferenceObject.IsValid())
		{
			LogMissingTrackError();
			return;
		}
		UMovieSceneSequence* TargetMovieSceneSequence = CastChecked<UMovieSceneSequence>(ReferenceObject.TryLoad());

		// Create SubTrack
		UMovieSceneSubTrack* SubTrack = MovieScene->FindTrack<UMovieSceneSubTrack>();
		if (!SubTrack)
		{
			SubTrack = MovieScene->AddTrack<UMovieSceneSubTrack>();
		}
		else if (SubTrack && ClearSubsequenceTrack)
		{
			// Recorded before its animation data goes away, so that undo has the previous subsequences to bring back
			SubTrack->Modify();
			SubTrack->RemoveAllAnimationData();
		}

		if (!SubTrack)
		{
			return;
		}

		FFrameRate DisplayRate = MovieScene->GetDisplayRate();

		float SrcLowerBound = 0.f;
		float SrcUpperBound = 0.f;
		int32 StartFrame = 0;
		if (InstanceNode.GetCustomStartFrame(StartFrame))
		{
			SrcLowerBound = DisplayRate.AsSeconds(StartFrame);
		}

		int32 Duration = 0;
		if (InstanceNode.GetCustomDuration(Duration))
		{
			SrcUpperBound = DisplayRate.AsSeconds(StartFrame + Duration);
		}

		const FFrameRate TickResolution = MovieScene->GetTickResolution();
		const FFrameNumber DstLowerBound = TickResolution.AsFrameNumber(SrcLowerBound);
		const FFrameNumber DstUpperBound = TickResolution.AsFrameNumber(SrcUpperBound);

		// Internally AddSequenceOnRow will automatically bump overlapping subsequences, so we can just add where it's ideal for us
		UMovieSceneSubSection* NewSection = SubTrack->AddSequenceOnRow(TargetMovieSceneSequence, DstLowerBound, DstUpperBound.Value - DstLowerBound.Value, INDEX_NONE);

		float TimeScale = 1.f;
		InstanceNode.GetCustomTimeScale(TimeScale);
		NewSection->Parameters.TimeScale.Set(TimeScale);
		
		int32 CompletionMode;
		if (InstanceNode.GetCustomCompletionMode(CompletionMode))
		{
			NewSection->EvalOptions.CompletionMode = (EMovieSceneCompletionMode)CompletionMode;
		}
		// By default the completion mode is EMovieSceneCompletionMode::ProjectDefault
		else
		{
			NewSection->EvalOptions.CompletionMode = EMovieSceneCompletionMode::ProjectDefault;
		}

		PlaybackRange = TRange<FFrameNumber>::Hull(PlaybackRange, NewSection->GetRange());

		ClearSubsequenceTrack = false;
	}

	void FLevelSequenceHelper::PopulateAnimationTrack(const UInterchangeAnimationTrackNode& AnimationTrackNode)
	{
		EInterchangePropertyTracks PropertyTrack;
		if(!AnimationTrackNode.GetCustomPropertyTrack(PropertyTrack))
		{
			return;
		}

		// Get targeted actor exists
		AActor* Actor = ActorResolver.GetActor(AnimationTrackNode);
		FString SceneNodeUid;

		if (!Actor || !AnimationTrackNode.GetCustomActorDependencyUid(SceneNodeUid))
		{
			LogMissingActor(AnimationTrackNode);
			return;
		}

		// Get payload
		FInterchangeAnimationPayLoadKey PayloadKey;
		if (!AnimationTrackNode.GetCustomAnimationPayloadKey(PayloadKey))
		{
			UE_LOGF(LogInterchangeImport, Warning, "No payload key for animation track %ls on actor %ls", *AnimationTrackNode.GetDisplayLabel(), *Actor->GetActorLabel());
			return;
		}

		TArray<UE::Interchange::FAnimationPayloadData> PayloadDataArray = PayloadInterface.GetAnimationPayloadData({ FAnimationPayloadQuery(SceneNodeUid, PayloadKey) });
		
		if (PayloadDataArray.Num() != 1 || (PayloadDataArray[0].StepCurves.IsEmpty() && PayloadDataArray[0].Curves.IsEmpty()))
		{
			UE_LOGF(LogInterchangeImport, Warning, "No payload for animation track %ls on actor %ls", *AnimationTrackNode.GetDisplayLabel(), *Actor->GetActorLabel());
			return;
		}

		UE::Interchange::FAnimationPayloadData* PayloadData = &PayloadDataArray[0];

		FGuid ObjectBinding;
		if(PropertyTrack == EInterchangePropertyTracks::ActorHiddenInGame)
		{
			ObjectBinding = BindActorToLevelSequence(Actor);
		}
		else
		{
			ObjectBinding = BindComponentToLevelSequence(Actor);
		}

		if(!ObjectBinding.IsValid())
		{
			return;
		}

		FInterchangePropertyTrackPolicy TrackPolicy;
		TrackPolicy.TrackCollisionHandling = TrackCollisionHandling;
		TrackPolicy.bAllowCreatingTracks = bAllowCreatingTracks;

		UMovieSceneSection * Section = FInterchangePropertyTracksHelper::GetInstance().GetSection(MovieScene, AnimationTrackNode, ObjectBinding, PropertyTrack, TrackPolicy);

		if(!Section)
		{
			return;
		}

		const FName DoubleChannelTypeName = FMovieSceneDoubleChannel::StaticStruct()->GetFName();
		const FName FloatChannelTypeName = FMovieSceneFloatChannel::StaticStruct()->GetFName();
		const FName IntegerChannelTypeName = FMovieSceneIntegerChannel::StaticStruct()->GetFName();
		const FName BoolChannelTypeName = FMovieSceneBoolChannel::StaticStruct()->GetFName();
		const FName EnumChannelTypeName = FMovieSceneByteChannel::StaticStruct()->GetFName();
		const FName ObjectPathChannelTypeName = FMovieSceneObjectPathChannel::StaticStruct()->GetFName();

		const FFrameNumber FrameDuration = FFrameRate::TransformTime(1, MovieScene->GetDisplayRate(), MovieScene->GetTickResolution()).RoundToFrame();

		auto CopyToChannel = [this, &FrameDuration](auto Channel, const FRichCurve& Curve)
		{
			TArray<FFrameNumber> FrameNumbers;

			using FMovieSceneValue = typename std::remove_pointer_t<decltype(Channel)>::ChannelValueType;
			TArray<FMovieSceneValue> Values;

			ProcessRichCurveKeys(MovieScene->GetTickResolution(), Curve, FrameDuration, FrameNumbers, Values, PlaybackRange);

			if(!Values.IsEmpty())
			{
				Channel->Set(FrameNumbers, Values);
			}
			else
			{
				Channel->RemoveDefault();
			}
		};

		FMovieSceneChannelProxy& ChannelProxy = Section->GetChannelProxy();
		TArrayView<const FMovieSceneChannelEntry> ChannelEntries = ChannelProxy.GetAllEntries();

		for(const FMovieSceneChannelEntry& ChannelEntry : ChannelEntries)
		{
			const FName ChannelTypeName = ChannelEntry.GetChannelTypeName();
			const bool bIsBoolChannel = (ChannelTypeName == BoolChannelTypeName);
			const bool bIsEnumChannel = (ChannelTypeName == EnumChannelTypeName);
			const bool bIsIntegerChannel = (ChannelTypeName == IntegerChannelTypeName);
			const bool bIsDoubleChannel = (ChannelTypeName == DoubleChannelTypeName);
			const bool bIsFloatChannel = (ChannelTypeName == FloatChannelTypeName);
			const bool bIsObjectPathChannel = (ChannelTypeName == ObjectPathChannelTypeName);

			if(!bIsBoolChannel &&
			   !bIsEnumChannel &&
			   !bIsIntegerChannel &&
			   !bIsDoubleChannel &&
			   !bIsFloatChannel &&
			   !bIsObjectPathChannel)
			{
				continue;
			}

			TArrayView<FMovieSceneChannel* const> Channels = ChannelEntry.GetChannels();
			int32 NumChannels = (bIsBoolChannel || bIsEnumChannel || bIsIntegerChannel || bIsObjectPathChannel) ? PayloadData->StepCurves.Num() : PayloadData->Curves.Num();
			NumChannels = FMath::Min(NumChannels, Channels.Num());
			for(int32 Index = 0; Index < NumChannels; ++Index)
			{
				FMovieSceneChannelHandle Channel = ChannelProxy.MakeHandle(ChannelTypeName, Index);
				if(bIsBoolChannel)
				{
					UpdateStepChannel(*(Channel.Cast<FMovieSceneBoolChannel>().Get()), PayloadData->StepCurves[Index].KeyTimes, PayloadData->StepCurves[Index].BooleanKeyValues.GetValue(), FrameDuration);
				}
				else if(bIsEnumChannel)
				{
					UpdateStepChannel(*(Channel.Cast<FMovieSceneByteChannel>().Get()), PayloadData->StepCurves[Index].KeyTimes, PayloadData->StepCurves[Index].ByteKeyValues.GetValue(), FrameDuration);
				}
				else if(bIsIntegerChannel)
				{
					UpdateStepChannel(*(Channel.Cast<FMovieSceneIntegerChannel>().Get()), PayloadData->StepCurves[Index].KeyTimes, PayloadData->StepCurves[Index].IntegerKeyValues.GetValue(), FrameDuration);
				}
				else if(bIsObjectPathChannel)
				{
					UpdateStepChannel(*(Channel.Cast<FMovieSceneObjectPathChannel>().Get()), PayloadData->StepCurves[Index].KeyTimes, PayloadData->StepCurves[Index].StringKeyValues.GetValue(), FrameDuration);
				}
				else if(bIsFloatChannel)
				{
					CopyToChannel(Channel.Cast<FMovieSceneFloatChannel>().Get(), PayloadData->Curves[Index]);
				}
				else if(bIsDoubleChannel)
				{
					CopyToChannel(Channel.Cast<FMovieSceneDoubleChannel>().Get(), PayloadData->Curves[Index]);
				}
			}
		}

		if(USceneComponent* SceneComp = Actor->GetRootComponent())
		{
			SceneComp->SetMobility(EComponentMobility::Movable);
		}
	}

	void FLevelSequenceHelper::LogMissingActor(const UInterchangeAnimationTrackNode& TrackNode) const
	{
		// Name the source node we tried to match, as that is the name an actor or object binding needs to carry for this
		// animation to be imported
		FString SourceNodeName = TrackNode.GetDisplayLabel();
		FString ActorNodeUid;
		if (TrackNode.GetCustomActorDependencyUid(ActorNodeUid))
		{
			if (const UInterchangeBaseNode* SceneNode = NodeContainer.GetNode(ActorNodeUid))
			{
				SourceNodeName = SceneNode->GetDisplayLabel();
			}
		}

		// When adding animation to an existing sequence the source will usually describe far more than the handful of
		// things the user wants animated, so an unmatched track is the expected case rather than a problem
		if (bImportingIntoExistingLevelSequence)
		{
			UE_LOGF(LogInterchangeImport, Display, "Skipping the animation of %ls: found no actor to apply it to.", *SourceNodeName);
		}
		else
		{
			UE_LOGF(LogInterchangeImport, Warning, "Cannot find actor for the animation of %ls", *SourceNodeName);
		}
	}

	FGuid FLevelSequenceHelper::BindActorToLevelSequence(AActor* Actor)
	{
		FGuid ActorBinding = FindExistingBinding(*Actor);
		if(!ActorBinding.IsValid())
		{
			if(!bAllowCreatingBindings)
			{
				UE_LOGF(LogInterchangeImport, Display, "Skipping animation for actor %ls because it has no object binding in level sequence %ls and creating bindings is disabled.", *Actor->GetActorLabel(), *LevelSequence.GetName());
				return FGuid();
			}

			ActorBinding = MovieScene->AddPossessable(Actor->GetActorLabel(), Actor->GetClass());
			LevelSequence.BindPossessableObject(ActorBinding, *Actor, Actor->GetWorld());
			ObjectToBinding.Add(Actor, ActorBinding);
		}

		return ActorBinding;
	}

	FGuid FLevelSequenceHelper::BindComponentToLevelSequence(AActor* Actor)
	{
		USceneComponent* Component = Actor->GetDefaultAttachComponent();
		if(!Component)
		{
			return FGuid();
		}

		FGuid ComponentBinding = FindExistingBinding(*Component);
		if(!ComponentBinding.IsValid())
		{
			if(!bAllowCreatingBindings)
			{
				UE_LOGF(LogInterchangeImport, Display, "Skipping animation for component %ls because it has no object binding in level sequence %ls and creating bindings is disabled.", *Component->GetReadableName(), *LevelSequence.GetName());
				return FGuid();
			}

			// The actor binding is the parent of the component binding, so it has to exist first
			FGuid ActorBinding = BindActorToLevelSequence(Actor);
			if(!ActorBinding.IsValid())
			{
				return FGuid();
			}

			ComponentBinding = MovieScene->AddPossessable(Component->GetReadableName(), Component->GetClass());

			if(ComponentBinding.IsValid())
			{
				if(FMovieScenePossessable* ComponentPossessable = MovieScene->FindPossessable(ComponentBinding))
				{
					ComponentPossessable->SetParent(ActorBinding, MovieScene);
				}
			}

			// Bind component
			LevelSequence.BindPossessableObject(ComponentBinding, *Component, Actor);
			ObjectToBinding.Add(Component, ComponentBinding);
		}

		return ComponentBinding;
	}

	FGuid FLevelSequenceHelper::FindExistingBinding(UObject& Object)
	{
		// Asking the Level Sequence which binding binds an object makes it resolve all of its bindings every time, which gets very
		// slow when an import animates thousands of actors. So we resolve the bindings the Level Sequence already had only once,
		// and the Bind functions remember the bindings they create
		if (!bGatheredExistingBindings)
		{
			bGatheredExistingBindings = true;

			TSharedRef<const UE::MovieScene::FSharedPlaybackState> SharedPlaybackState = MovieSceneHelpers::CreateTransientSharedPlaybackState(&Object, &LevelSequence);
			for (int32 Index = 0; Index < MovieScene->GetPossessableCount(); ++Index)
			{
				const FGuid Binding = MovieScene->GetPossessable(Index).GetGuid();
				for (const TWeakObjectPtr<>& BoundObject : SharedPlaybackState->FindBoundObjects(Binding, MovieSceneSequenceID::Root))
				{
					if (UObject* BoundObjectPtr = BoundObject.Get())
					{
						// If several bindings bind the same object, keep the first one, which is the one the Level Sequence would return
						ObjectToBinding.FindOrAdd(BoundObjectPtr, Binding);
					}
				}
			}
		}

		return ObjectToBinding.FindRef(&Object);
	}

	void FLevelSequenceHelper::UpdateTransformChannels(TArrayView<FMovieSceneDoubleChannel*>& Channels, int32 IndexOffset, const TArray<FRichCurve>& Curves, const FFrameNumber& FrameDuration)
	{
		auto CopyToChannel = [this, &FrameDuration](FMovieSceneDoubleChannel* Channel, const FRichCurve& Curve)
		{
			TArray<FFrameNumber> FrameNumbers;
			TArray<FMovieSceneDoubleValue> Values;

			ProcessRichCurveKeys(MovieScene->GetTickResolution(), Curve, FrameDuration, FrameNumbers, Values, PlaybackRange);

			if (!Values.IsEmpty())
			{
				Channel->Set(FrameNumbers, Values);
			}
			else
			{
				Channel->RemoveDefault();
			}
		};

		CopyToChannel(Channels[IndexOffset + 0], Curves[IndexOffset + 0]);
		CopyToChannel(Channels[IndexOffset + 1], Curves[IndexOffset + 1]);
		CopyToChannel(Channels[IndexOffset + 2], Curves[IndexOffset + 2]);
	}
} //namespace UE::Interchange::Private
#endif //WITH_EDITOR

UClass* UInterchangeLevelSequenceFactory::GetFactoryClass() const
{
	return ULevelSequence::StaticClass();
}

UObject* UInterchangeLevelSequenceFactory::GetObjectToReimport(UObject* ReimportObject, const UInterchangeFactoryBaseNode& FactoryNode, const FString& PackageName, const FString& AssetName, const FString& SubPathString)
{
#if WITH_EDITOR
	// Redirecting to the target sequence here is what makes the rest of the import machinery use the target's own
	// package instead of creating a brand new asset, and what gets it passed back to us as Arguments.ReimportObject
	if (const UInterchangeLevelSequenceFactoryNode* LevelSequenceFactoryNode = Cast<UInterchangeLevelSequenceFactoryNode>(&FactoryNode))
	{
		if (ULevelSequence* TargetLevelSequence = UE::Interchange::Private::GetTargetLevelSequence(LevelSequenceFactoryNode))
		{
			return TargetLevelSequence;
		}
	}
#endif

	return Super::GetObjectToReimport(ReimportObject, FactoryNode, PackageName, AssetName, SubPathString);
}

UInterchangeFactoryBase::FImportAssetResult UInterchangeLevelSequenceFactory::BeginImportAsset_GameThread(const FImportAssetObjectParams& Arguments)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UInterchangeLevelSequenceFactory::BeginImportAsset_GameThread);

	FImportAssetResult ImportAssetResult;
#if !WITH_EDITOR || !WITH_EDITORONLY_DATA

	UE_LOGF(LogInterchangeImport, Error, "Cannot import levelsequence asset in runtime, this is an editor only feature.");
	return ImportAssetResult;
#else

	auto CannotReimportMessage = [&Arguments, this]()
	{
		UInterchangeResultError_Generic* Message = AddMessage<UInterchangeResultError_Generic>();
		Message->SourceAssetName = Arguments.SourceData->GetFilename();
		Message->DestinationAssetName = Arguments.AssetName;
		Message->AssetType = ULevelSequence::StaticClass();
		Message->Text = LOCTEXT("CreateEmptyAssetUnsupportedReimport", "Re-import of ULevelSequence not supported yet.");
		Arguments.AssetNode->SetSkipNodeImport();
	};

	ULevelSequence* LevelSequence = nullptr;
	if (!Arguments.AssetNode || !Arguments.AssetNode->GetObjectClass()->IsChildOf(GetFactoryClass()))
	{
		return ImportAssetResult;
	}

	UInterchangeLevelSequenceFactoryNode* FactoryNode = Cast<UInterchangeLevelSequenceFactoryNode>(Arguments.AssetNode);
	if (FactoryNode == nullptr)
	{
		return ImportAssetResult;
	}

	ULevelSequence* TargetLevelSequence = UE::Interchange::Private::GetTargetLevelSequence(FactoryNode);
	if (!TargetLevelSequence && Arguments.ReimportObject)
	{
		CannotReimportMessage();
		return ImportAssetResult;
	}

	if (!UE::Interchange::Private::HasActorToUse(Arguments.NodeContainer, FactoryNode))
	{
		UE_LOGF(LogInterchangeImport, Warning, "Level sequence asset, %ls, not imported, because all referenced actors are missing.", *FactoryNode->GetDisplayLabel());
		return ImportAssetResult;
	}

	if (TargetLevelSequence)
	{
		// We are adding tracks to content the user already authored, so keep everything that is already in there
		LevelSequence = TargetLevelSequence;
	}
	else
	{
		UObject* ExistingAsset = nullptr;
		FSoftObjectPath ReferenceObject;
		if (FactoryNode->GetCustomReferenceObject(ReferenceObject))
		{
			ExistingAsset = ReferenceObject.TryLoad();
		}

		if (ExistingAsset)
		{
			// This is a reimport or an override, we are just re-updating the source data

			//TODO: put back the Cast when the LevelSequence will support re-import
			//LevelSequence = Cast<ULevelSequence>(ExistingAsset);
			CannotReimportMessage();
			return ImportAssetResult;
		}

		LevelSequence = NewObject<ULevelSequence>(Arguments.Parent, *Arguments.AssetName, RF_Public | RF_Standalone);
	}

	if (!LevelSequence)
	{
		UE_LOGF(LogInterchangeImport, Warning, "Could not create LevelSequence asset %ls", *Arguments.AssetName);
		return ImportAssetResult;
	}

	FactoryNode->SetCustomReferenceObject(LevelSequence);

	LevelSequence->PreEditChange(nullptr);

	ImportAssetResult.ImportedObject = ImportObjectSourceData(Arguments);
	return ImportAssetResult;
#endif //else !WITH_EDITOR || !WITH_EDITORONLY_DATA
}

UObject* UInterchangeLevelSequenceFactory::ImportObjectSourceData(const FImportAssetObjectParams& Arguments)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UInterchangeLevelSequenceFactory::ImportObjectSourceData);

#if !WITH_EDITOR || !WITH_EDITORONLY_DATA
	// TODO: Can we import ULevelSequence at runtime
	UE_LOGF(LogInterchangeImport, Error, "Cannot import LevelSequence asset in runtime, this is an editor only feature.");
	return nullptr;

#else
	using namespace UE::Interchange;

	if (!Arguments.NodeContainer || !Arguments.AssetNode || !Arguments.AssetNode->GetObjectClass()->IsChildOf(GetFactoryClass()))
	{
		return nullptr;
	}

	UInterchangeLevelSequenceFactoryNode* FactoryNode = Cast<UInterchangeLevelSequenceFactoryNode>(Arguments.AssetNode);
	if (!FactoryNode)
	{
		return nullptr;
	}

	ULevelSequence* TargetLevelSequence = Private::GetTargetLevelSequence(FactoryNode);

	// Re-import is not supported yet
	// Need to talk to the Sequencer team about adding an AssetImportData to ULevelSequence
	if (!TargetLevelSequence && Arguments.ReimportObject)
	{
		UInterchangeResultError_Generic* Message = AddMessage<UInterchangeResultError_Generic>();
		Message->SourceAssetName = Arguments.SourceData->GetFilename();
		Message->DestinationAssetName = Arguments.AssetName;
		Message->AssetType = ULevelSequence::StaticClass();
		Message->Text = LOCTEXT("CreateAssetUnsupportedReimport", "Re-import of ULevelSequence not supported yet.");

		return nullptr;
	}

	Translator = Arguments.Translator;
	const IInterchangeAnimationPayloadInterface* AnimSequenceTranslatorPayloadInterface = Cast<IInterchangeAnimationPayloadInterface>(Arguments.Translator);
	if (!AnimSequenceTranslatorPayloadInterface)
	{
		UE_LOGF(LogInterchangeImport, Error, "Cannot import LevelSequence, the translator do not implement the IInterchangeAnimationPayloadInterface.");
		return nullptr;
	}

	ULevelSequence* LevelSequence = TargetLevelSequence;
	if (!LevelSequence)
	{
		UObject* ExistingAsset = UE::Interchange::FFactoryCommon::AsyncFindObject(FactoryNode, GetFactoryClass(), Arguments.Parent, Arguments.AssetName);

		if (!ExistingAsset)
		{
			UE_LOGF(LogInterchangeImport, Error, "Could not import the LevelSequence asset %ls, because the asset do not exist.", *Arguments.AssetName);
			return nullptr;
		}

		LevelSequence = Cast<ULevelSequence>(ExistingAsset);

		if (!ensure(LevelSequence))
		{
			UInterchangeResultError_Generic* Message = AddMessage<UInterchangeResultError_Generic>();
			Message->SourceAssetName = Arguments.SourceData->GetFilename();
			Message->DestinationAssetName = Arguments.AssetName;
			Message->AssetType = ULevelSequence::StaticClass();
			Message->Text = FText::Format(LOCTEXT("CreateAssetFailed", "Could not create nor find LevelSequence asset {0}."), FText::FromString(Arguments.AssetName));
			return nullptr;
		}

		// Initialize() replaces the UMovieScene, so it can only ever run on a sequence we just created
		LevelSequence->Initialize();
	}

	LevelSequence->Modify();

	Private::FLevelSequenceHelper Helper(*LevelSequence, *FactoryNode, *Arguments.NodeContainer, *AnimSequenceTranslatorPayloadInterface);
	Helper.PopulateLevelSequence();

	/** Apply all FactoryNode custom attributes to the level sequence asset */
	FactoryNode->ApplyAllCustomAttributeToObject(LevelSequence);

	//Getting the file Hash will cache it into the source data
	Arguments.SourceData->GetFileContentHash();

	//The interchange completion task (call in the GameThread after the factories pass), will call PostEditChange which will trig another asynchronous system that will build all material in parallel
	return LevelSequence;
#endif //else !WITH_EDITOR || !WITH_EDITORONLY_DATA
}

/* This function is call in the completion task on the main thread, use it to call main thread post creation step for your assets*/
void UInterchangeLevelSequenceFactory::SetupObject_GameThread(const FSetupObjectParams& Arguments)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UInterchangeLevelSequenceFactory::SetupObject_GameThread);

	check(IsInGameThread());
	Super::SetupObject_GameThread(Arguments);

	// TODO: Talk with sequence team about adding AssetImportData to ULevelSequence for re-import 
}

#undef LOCTEXT_NAMESPACE
