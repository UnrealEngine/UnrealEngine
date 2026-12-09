// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Graph/Nodes/MovieGraphCameraNode.h"

#include "Camera/CameraComponent.h"
#include "GameFramework/Actor.h"
#include "Graph/MovieGraphCollectionCameraSource.h"
#include "Graph/MovieGraphConfig.h"
#include "Graph/MovieGraphDataTypes.h"
#include "Graph/MovieGraphPin.h"
#include "Graph/MovieGraphRenderLayerSubsystem.h"
#include "Graph/Nodes/MovieGraphCollectionNode.h"
#include "Misc/Paths.h"
#include "MovieRenderPipelineCoreModule.h"
#include "MovieSceneCommonHelpers.h"
#include "Styling/AppStyle.h"

#if WITH_EDITORONLY_DATA
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieGraphCameraNode)

UMovieGraphCameraSettingNode::UMovieGraphCameraSettingNode()
	: RenderCameraMethod(EMovieGraphRenderCameraMethod::Default)
	, ShutterTiming(EMoviePipelineShutterTiming::FrameCenter)
	, OverscanPercentage(0.f)
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	, bRenderAllCameras(false)
PRAGMA_ENABLE_DEPRECATION_WARNINGS
{
}

void UMovieGraphCameraSettingNode::GetFormatResolveArgs(FMovieGraphResolveArgs& OutMergedFormatArgs, const FMovieGraphRenderDataIdentifier& InRenderDataIdentifier) const
{
	OutMergedFormatArgs.FilenameArguments.Add(TEXT("shutter_timing"), StaticEnum<EMoviePipelineShutterTiming>()->GetNameStringByValue(static_cast<int64>(ShutterTiming)));
	OutMergedFormatArgs.FilenameArguments.Add(TEXT("overscan_percentage"), FString::SanitizeFloat(OverscanPercentage));
	
	OutMergedFormatArgs.FileMetadata.Add(TEXT("unreal/camera/shutterTiming"), StaticEnum<EMoviePipelineShutterTiming>()->GetNameStringByValue(static_cast<int64>(ShutterTiming)));
	OutMergedFormatArgs.FileMetadata.Add(TEXT("unreal/camera/overscanPercentage"), FString::SanitizeFloat(OverscanPercentage));

	if (RenderCameraMethod == EMovieGraphRenderCameraMethod::Collection)
	{
		TArray<FString> CollectionNames;
		for (const FName& CollectionName : GetEnabledRenderCameraCollections())
		{
			CollectionNames.Add(CollectionName.ToString());
		}

		OutMergedFormatArgs.FileMetadata.Add(TEXT("unreal/camera/renderCameraCollections"), FString::Join(CollectionNames, TEXT(",")));
	}
}

void UMovieGraphCameraSettingNode::PrepareForEvaluation()
{
	Super::PrepareForEvaluation();

	DiscardDeprecatedRenderAllCamerasFromScript();

	// A connected deprecated Render All Cameras pin is merged separately from Render Camera Method. So that the pin keeps its node's
	// priority, each node that chooses the cameras to render says whether it does so with the deprecated pin, and the merge keeps the answer
	// of the most downstream one, which PostFlatten() uses. As before, a connected pin is used instead of the node's own value.
	const UMovieGraphPin* MethodPin = GetInputPin(GET_MEMBER_NAME_CHECKED(UMovieGraphCameraSettingNode, RenderCameraMethod));
	const bool bUsesMethodPin = MethodPin && MethodPin->HasEnabledValueConnection();
	const bool bUsesDeprecatedPin = CanDeprecatedRenderAllCamerasPinProvideValue();
	bUsesDeprecatedRenderAllCamerasPin = bUsesDeprecatedPin && !bUsesMethodPin;
	bOverride_bUsesDeprecatedRenderAllCamerasPin = bUsesDeprecatedPin || bUsesMethodPin || bOverride_RenderCameraMethod;

	// The node's collections only take part in the merge when the node chooses Collection (or a connected pin chooses the method), which is
	// also when the details panel lets them be edited. Otherwise collections left on the node would replace upstream collections.
	const bool bUsesOwnCollections = UsesOwnRenderCameraCollections() && !RenderCameraCollections.IsEmpty();
	bOverride_RenderCameraCollections = bUsesOwnCollections;
	bOverride_DisabledRenderCameraCollections = bUsesOwnCollections;
}

void UMovieGraphCameraSettingNode::PostFlatten()
{
	Super::PostFlatten();

	// A connected deprecated Render All Cameras pin sets the deprecated properties on the flattened node. They're only applied if the most
	// downstream node that chooses the cameras to render does so with its deprecated pin (see PrepareForEvaluation()). Otherwise that node's
	// Render Camera Method is used, as its Render All Cameras was before it was deprecated. If no node provided a Render Camera Method after
	// all (eg, the pin that was expected to provide it is connected to a disabled node), the deprecated pin's value is all there is.
	if (!bUsesDeprecatedRenderAllCamerasPin && bOverride_RenderCameraMethod)
	{
		ClearDeprecatedRenderAllCameras();
		return;
	}

	// Only warn when the pin changes the merged method.
	const EMovieGraphRenderCameraMethod MergedMethod = RenderCameraMethod;
	MigrateDeprecatedRenderAllCameras();
	if (RenderCameraMethod != MergedMethod)
	{
		// The graph is flattened many times during a render, so the warning is only logged once.
		static bool bHasWarned = false;
		if (!bHasWarned)
		{
			bHasWarned = true;
			UE_LOGF(LogMovieRenderPipeline, Warning, "Render All Cameras on the Camera Settings node is deprecated, but it was set by a connected pin, and it replaced the Render Camera Method of another Camera Settings node. Use the Render Camera Method pin instead.");
		}
	}
}

void UMovieGraphCameraSettingNode::PostLoad()
{
	Super::PostLoad();

	MigrateDeprecatedRenderAllCameras();
	MigrateDeprecatedRenderAllCamerasPin();
}

void UMovieGraphCameraSettingNode::PostEditImport()
{
	Super::PostEditImport();

	// The pin isn't migrated here: the runtime connections of pasted nodes are only rebuilt afterwards (in PostPaste()), so a connected pin
	// would look unconnected and lose its connection. PostLoad() migrates it the next time the graph is loaded.
	MigrateDeprecatedRenderAllCameras();
}

bool UMovieGraphCameraSettingNode::UsesSidecarCameras() const
{
	return RenderCameraMethod == EMovieGraphRenderCameraMethod::AllCameras;
}

bool UMovieGraphCameraSettingNode::UsesOwnRenderCameraCollections() const
{
	// A pin that can't provide the method (eg, it's only connected to a disabled node) leaves the node's own setting in use.
	const UMovieGraphPin* MethodPin = GetInputPin(GET_MEMBER_NAME_CHECKED(UMovieGraphCameraSettingNode, RenderCameraMethod));
	if (MethodPin && MethodPin->HasEnabledValueConnection())
	{
		return true;
	}

	return bOverride_RenderCameraMethod && (RenderCameraMethod == EMovieGraphRenderCameraMethod::Collection);
}

TArray<FName> UMovieGraphCameraSettingNode::GetRenderCameraCollections() const
{
	return RenderCameraCollections;
}

void UMovieGraphCameraSettingNode::AddRenderCameraCollection(const FName& InCollectionName)
{
	if (InCollectionName.IsNone() || RenderCameraCollections.Contains(InCollectionName))
	{
		return;
	}

#if WITH_EDITOR
	Modify();
#endif

	RenderCameraCollections.Add(InCollectionName);
}

bool UMovieGraphCameraSettingNode::RemoveRenderCameraCollection(const FName& InCollectionName)
{
	if (!RenderCameraCollections.Contains(InCollectionName))
	{
		return false;
	}

#if WITH_EDITOR
	Modify();
#endif

	RenderCameraCollections.Remove(InCollectionName);
	DisabledRenderCameraCollections.Remove(InCollectionName);
	return true;
}

bool UMovieGraphCameraSettingNode::IsRenderCameraCollectionEnabled(const FName& InCollectionName) const
{
	return !DisabledRenderCameraCollections.Contains(InCollectionName);
}

void UMovieGraphCameraSettingNode::SetRenderCameraCollectionEnabled(const FName& InCollectionName, const bool bIsEnabled)
{
	if (!RenderCameraCollections.Contains(InCollectionName) || (IsRenderCameraCollectionEnabled(InCollectionName) == bIsEnabled))
	{
		return;
	}

#if WITH_EDITOR
	Modify();
#endif

	if (bIsEnabled)
	{
		DisabledRenderCameraCollections.Remove(InCollectionName);
	}
	else
	{
		DisabledRenderCameraCollections.Add(InCollectionName);
	}
}

TArray<FName> UMovieGraphCameraSettingNode::GetEnabledRenderCameraCollections() const
{
	return RenderCameraCollections.FilterByPredicate([this](const FName& InCollectionName)
	{
		return IsRenderCameraCollectionEnabled(InCollectionName);
	});
}

TArray<const UMovieGraphCollection*> UMovieGraphCameraSettingNode::FindRenderCameraCollections(const UMovieGraphEvaluatedConfig* InEvaluatedConfig, TArray<FName>* OutMissingCollectionNames) const
{
	const TArray<FName> EnabledCollectionNames = GetEnabledRenderCameraCollections();

	TArray<const UMovieGraphCollection*> Collections;
	if (!InEvaluatedConfig)
	{
		if (OutMissingCollectionNames)
		{
			OutMissingCollectionNames->Append(EnabledCollectionNames);
		}

		return Collections;
	}

	// Search the Globals branch first, since this node is on it.
	TArray<FName> BranchNames = InEvaluatedConfig->GetBranchNames();
	if (BranchNames.Remove(UMovieGraphNode::GlobalsPinName) > 0)
	{
		BranchNames.Insert(UMovieGraphNode::GlobalsPinName, 0);
	}

	for (const FName& CollectionName : EnabledCollectionNames)
	{
		const UMovieGraphCollection* FoundCollection = nullptr;
		for (const FName& BranchName : BranchNames)
		{
			constexpr bool bIncludeCDOs = false;
			constexpr bool bExactMatch = true;
			for (const UMovieGraphCollectionNode* CollectionNode : InEvaluatedConfig->GetSettingsForBranch<UMovieGraphCollectionNode>(BranchName, bIncludeCDOs, bExactMatch))
			{
				if (CollectionNode && CollectionNode->Collection && (FName(CollectionNode->Collection->GetCollectionName()) == CollectionName))
				{
					FoundCollection = CollectionNode->Collection;
					break;
				}
			}

			if (FoundCollection)
			{
				break;
			}
		}

		if (FoundCollection)
		{
			Collections.Add(FoundCollection);
		}
		else if (OutMissingCollectionNames)
		{
			OutMissingCollectionNames->Add(CollectionName);
		}
	}

	return Collections;
}

void UMovieGraphCameraSettingNode::GetCamerasInCollections(const TArray<const UMovieGraphCollection*>& InCollections, const UWorld* InWorld, TArray<UCameraComponent*>& OutCameras, TArray<FString>& OutCameraNames)
{
	OutCameras.Reset();
	OutCameraNames.Reset();

	FMovieGraphEvaluationResult CombinedResult;
	for (const UMovieGraphCollection* Collection : InCollections)
	{
		if (Collection)
		{
			CombinedResult.Append(Collection->EvaluateActorsAndComponents(InWorld));
		}
	}

	// Some queries only match components, so a camera can be matched through its camera component as well as its actor.
	TArray<UCameraComponent*> Cameras;
	TArray<UCameraComponent*> HiddenCameras;
	auto AddCamera = [&Cameras, &HiddenCameras](UCameraComponent* InCamera)
	{
		if (InCamera && InCamera->GetOwner())
		{
			TArray<UCameraComponent*>& MatchedCameras = UE::MovieGraph::Private::IsCameraHidden(InCamera) ? HiddenCameras : Cameras;
			MatchedCameras.AddUnique(InCamera);
		}
	};

	for (const TObjectPtr<AActor>& Actor : CombinedResult.MatchingActors)
	{
		AddCamera(Actor ? MovieSceneHelpers::CameraComponentFromActor(Actor) : nullptr);
	}

	for (const TObjectPtr<UActorComponent>& Component : CombinedResult.MatchingComponents)
	{
		AddCamera(Cast<UCameraComponent>(Component));
	}

	// Hidden cameras aren't rendered. An Editor World render relies on this: it hides an open Sequencer's Spawnables while it renders its own
	// copies of them, and the same camera would otherwise be rendered twice.
	for (const UCameraComponent* HiddenCamera : HiddenCameras)
	{
		UE_LOGF(LogMovieRenderPipeline, Log, "Camera '%ls' is in the Camera Settings node's collections, but it isn't rendered because its actor is hidden.",
			*HiddenCamera->GetPathName());
	}

	// The evaluation results aren't ordered, so sort the cameras to render (and name) them in the same order each time.
	auto GetActorName = [](const UCameraComponent* InCamera)
	{
		return InCamera->GetOwner()->GetActorNameOrLabel();
	};

	Cameras.Sort([&GetActorName](const UCameraComponent& A, const UCameraComponent& B)
	{
		const int32 NameComparison = GetActorName(&A).Compare(GetActorName(&B), ESearchCase::IgnoreCase);
		if (NameComparison != 0)
		{
			return NameComparison < 0;
		}

		return A.GetPathName() < B.GetPathName();
	});

	TMap<const AActor*, int32> NumCamerasPerActor;
	for (const UCameraComponent* Camera : Cameras)
	{
		++NumCamerasPerActor.FindOrAdd(Camera->GetOwner());
	}

	// The camera names are used for the {camera_name} token, so they're made unique (actor labels don't have to be unique). File names are
	// resolved with path separators normalized, repeated separators and periods collapsed, and a trailing period removed, so names that
	// only differ by those aren't unique either.
	auto GetFileNameKey = [](const FString& InName)
	{
		FString Key = InName;
		FPaths::NormalizeFilename(Key);
		FPaths::RemoveDuplicateSlashes(Key);
		while (Key.ReplaceInline(TEXT(".."), TEXT(".")) > 0)
		{
		}

		Key.RemoveFromStart(TEXT("."));
		Key.RemoveFromEnd(TEXT("."));
		return Key;
	};

	TSet<FString> UsedNames;
	for (UCameraComponent* Camera : Cameras)
	{
		FString BaseName = GetActorName(Camera);
		if (NumCamerasPerActor[Camera->GetOwner()] > 1)
		{
			BaseName = FString::Printf(TEXT("%s_%s"), *BaseName, *Camera->GetName());
		}

		FString CameraName = BaseName;
		for (int32 Suffix = 2; UsedNames.Contains(GetFileNameKey(CameraName)); ++Suffix)
		{
			CameraName = FString::Printf(TEXT("%s_%d"), *BaseName, Suffix);
		}

		UsedNames.Add(GetFileNameKey(CameraName));
		OutCameras.Add(Camera);
		OutCameraNames.Add(MoveTemp(CameraName));
	}
}

bool UMovieGraphCameraSettingNode::MigrateDeprecatedRenderAllCameras()
{
	if (HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
	{
		return false;
	}

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	// A false value without an override is the cleared state, so there's nothing to move.
	if (!bOverride_bRenderAllCameras && !bRenderAllCameras)
	{
		return false;
	}

	// Neither the value nor the override changes a Render Camera Method of Collection (an override would make leftover Collection active). A
	// value without its override had no effect, so it doesn't replace an overridden Render Camera Method either.
	const bool bIsInactiveValue = !bOverride_bRenderAllCameras && bOverride_RenderCameraMethod;
	if ((RenderCameraMethod != EMovieGraphRenderCameraMethod::Collection) && !bIsInactiveValue)
	{
		RenderCameraMethod = bRenderAllCameras ? EMovieGraphRenderCameraMethod::AllCameras : EMovieGraphRenderCameraMethod::Default;
		bOverride_RenderCameraMethod |= bOverride_bRenderAllCameras;
	}
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	ClearDeprecatedRenderAllCameras();
	return true;
}

void UMovieGraphCameraSettingNode::DiscardDeprecatedRenderAllCamerasFromScript()
{
	if (HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
	{
		return;
	}

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	const bool bHasDeprecatedValues = bOverride_bRenderAllCameras || bRenderAllCameras;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	if (!bHasDeprecatedValues)
	{
		return;
	}

	// A connected deprecated pin still works: its value is merged, and PostFlatten() moves it to Render Camera Method. If the pin can't
	// provide a value, the node's own values would be merged instead, so they're cleared like any other.
	if (CanDeprecatedRenderAllCamerasPinProvideValue())
	{
		return;
	}

	// The load and paste migrations clear the deprecated properties, so these values were set afterwards (eg, by a script). They aren't
	// applied, because there's no telling whether they were set before or after Render Camera Method.
	ClearDeprecatedRenderAllCameras();

	static bool bHasWarned = false;
	if (!bHasWarned)
	{
		bHasWarned = true;
		UE_LOGF(LogMovieRenderPipeline, Warning, "Render All Cameras was set on the Camera Settings node '%ls' after the node was loaded. It is deprecated, and the value is ignored. Set Render Camera Method (RenderCameraMethod in scripts) instead.",
			*GetPathName());
	}
}

bool UMovieGraphCameraSettingNode::CanDeprecatedRenderAllCamerasPinProvideValue() const
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	const FName DeprecatedPropertyName = GET_MEMBER_NAME_CHECKED(UMovieGraphCameraSettingNode, bRenderAllCameras);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	const UMovieGraphPin* DeprecatedPin = GetInputPin(DeprecatedPropertyName);
	return DeprecatedPin && DeprecatedPin->HasEnabledValueConnection();
}

void UMovieGraphCameraSettingNode::ClearDeprecatedRenderAllCameras()
{
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	bOverride_bRenderAllCameras = false;
	bRenderAllCameras = false;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

void UMovieGraphCameraSettingNode::MigrateDeprecatedRenderAllCamerasPin()
{
	if (HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
	{
		return;
	}

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	const FName DeprecatedPropertyName = GET_MEMBER_NAME_CHECKED(UMovieGraphCameraSettingNode, bRenderAllCameras);
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	auto IsDeprecatedPropertyInfo = [&DeprecatedPropertyName](const FMovieGraphPropertyInfo& InInfo)
	{
		return !InInfo.bIsDynamicProperty && (InInfo.Name == DeprecatedPropertyName);
	};

	if (!ExposedPropertyInfo.ContainsByPredicate(IsDeprecatedPropertyInfo))
	{
		return;
	}

	// Any edge counts, including one that's invalid for now (eg, to a node from a plugin that isn't loaded), so that the wiring isn't lost.
	UMovieGraphPin* DeprecatedPin = GetInputPin(DeprecatedPropertyName);
	if (DeprecatedPin && !DeprecatedPin->Edges.IsEmpty())
	{
		UE_LOGF(LogMovieRenderPipeline, Warning, "The Camera Settings node '%ls' has a connection to its deprecated Render All Cameras pin. The connection still works (true renders all cameras), but it should be replaced by a connection to the Render Camera Method pin.",
			*GetPathName());
		return;
	}

	// Nothing is connected to the pin, so removing it doesn't change the render.
	ExposedPropertyInfo.RemoveAll(IsDeprecatedPropertyInfo);
	if (DeprecatedPin)
	{
		InputPins.Remove(DeprecatedPin);
	}

#if WITH_EDITORONLY_DATA
	if (GraphNode)
	{
		if (UEdGraphPin* DeprecatedEditorPin = GraphNode->FindPin(DeprecatedPropertyName, EGPD_Input))
		{
			DeprecatedEditorPin->BreakAllPinLinks();
			GraphNode->Pins.Remove(DeprecatedEditorPin);
			DeprecatedEditorPin->MarkAsGarbage();
		}
	}
#endif
}

#if WITH_EDITOR
FText UMovieGraphCameraSettingNode::GetNodeTitle(const bool bGetDescriptive) const
{
	static const FText NodeName = NSLOCTEXT("MovieGraphNodes", "NodeName_CameraSettings", "Camera Settings");
	return NodeName;
}

FText UMovieGraphCameraSettingNode::GetMenuCategory() const
{
	static const FText NodeCategory_Globals = NSLOCTEXT("MovieGraphNodes", "NodeCategory_Globals", "Globals");
	return NodeCategory_Globals;
}

FLinearColor UMovieGraphCameraSettingNode::GetNodeTitleColor() const
{
	static const FLinearColor NodeColor = FLinearColor(0.65f, 0.60f, 0.75f);
	return NodeColor;
}

FSlateIcon UMovieGraphCameraSettingNode::GetIconAndTint(FLinearColor& OutColor) const
{
	static const FSlateIcon Icon = FSlateIcon(FAppStyle::GetAppStyleSetName(), "ClassIcon.CameraComponent");

	OutColor = FLinearColor::White;
	return Icon;
}
#endif // WITH_EDITOR
