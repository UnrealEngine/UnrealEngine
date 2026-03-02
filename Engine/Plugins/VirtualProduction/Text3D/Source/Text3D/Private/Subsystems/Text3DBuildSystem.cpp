// Copyright Epic Games, Inc. All Rights Reserved.

#include "Text3DBuildSystem.h"
#include "Algo/Contains.h"
#include "Algo/ForEach.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "Logs/Text3DLogs.h"
#include "Misc/CoreDelegates.h"
#include "Renderers/Text3DRendererBase.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "Text3DComponent.h"
#include "Text3DSceneViewExtension.h"

namespace UE::Text3D::Private
{
TAutoConsoleVariable<int32> CVarFrameTimeBudgetMode(TEXT("Text3D.Build.FrameTimeBudgetMode")
	, 1
	, TEXT("The frame time budget mode to build Text3D components.\n")
	  TEXT("0: Frame time budget disabled\n")
	  TEXT("1: Frame time budget enabled only in playing worlds\n")
	  TEXT("2: Frame time budget enabled in both playing worlds and editor worlds.\n")
	);

TAutoConsoleVariable<float> CVarFrameTimeBudget(TEXT("Text3D.Build.FrameTimeBudget")
	, 0.016f
	, TEXT("The frame time cap to build Text3D components.\n")
	  TEXT("Only relevant if Text3DBuild.FrameTimeBudgetMode is non-zero.\n")
	  TEXT("If the current frame duration prior to the incremental build is past this limit, the build will be skipped (unless it has starved for more than the starve limit).\n")
	  TEXT("See Text3D.Build.StarveFrameLimit")
	);

TAutoConsoleVariable<int32> CVarStarveFrameLimit(TEXT("Text3D.Build.StarveFrameLimit")
	, 10
	, TEXT("The maximum number of frames that the build can starve before forcing an incremental build"));

TAutoConsoleVariable<bool> CVarEnableBuildTimeBudget(TEXT("Text3D.Build.EnableBuildTimeBudget")
	, true
	, TEXT("Whether to have a time budget when building Text3D components.\n"));

TAutoConsoleVariable<float> CVarBuildTimeBudget(TEXT("Text3D.Build.BuildTimeBudget")
	, 0.002f
	, TEXT("The time budget allocated for building Text3D components.\n")
	  TEXT("Requires Text3D.Build.EnableBuildTimeBudget to be true."));

/** Returns true if time budget is enabled for the given world */
bool IsFrameTimeBudgetEnabled(const UWorld* InWorld)
{
	if (!InWorld)
	{
		return false;
	}

	// Mode 0: Disabled
	// Mode 1: Only playing worlds
	// Mode 2: Any world
	const int32 Mode = CVarFrameTimeBudgetMode.GetValueOnGameThread();
	if (Mode <= 0 || Mode > 2)
	{
		return false;
	}

#if WITH_EDITOR
	constexpr EWorldType::Type PlayingWorldTypes[] = { EWorldType::Game, EWorldType::GamePreview, EWorldType::PIE };
	const bool bOnlyPlayingWorlds = Mode == 1;
	return !bOnlyPlayingWorlds || Algo::Contains(PlayingWorldTypes, InWorld->WorldType);
#else
	return true;
#endif
}

/** Returns the scene view extension to use for this build system */
TSharedRef<FText3DSceneViewExtension> GetSceneViewExtension()
{
	static TWeakPtr<FText3DSceneViewExtension> SceneViewExtensionWeak;
	TSharedPtr<FText3DSceneViewExtension> SceneViewExtension = SceneViewExtensionWeak.Pin();
	if (!SceneViewExtension.IsValid())
	{
		SceneViewExtension = FSceneViewExtensions::NewExtension<FText3DSceneViewExtension>();
		SceneViewExtensionWeak = SceneViewExtension;
	}
	return SceneViewExtension.ToSharedRef();
}

} // UE::Text3D::Private

UText3DBuildSystem* UText3DBuildSystem::Get(TNotNull<const UText3DComponent*> InComponent)
{
	if (const UWorld* const World = InComponent->GetWorld())
	{
		return World->GetSubsystem<UText3DBuildSystem>();
	}
	return nullptr;
}

void UText3DBuildSystem::RequestTextBuild(TNotNull<UText3DComponent*> InComponent, EText3DRendererFlags InFlags, bool bInBlockingBuild)
{
	if (InFlags == EText3DRendererFlags::None)
	{
		return;
	}

	UE_LOG(LogText3D, Verbose, TEXT("[%llu] Requesting %s text build for component '%s'. Flags: %d")
		, GFrameCounter
		, bInBlockingBuild ? TEXT("BLOCKING") : TEXT("incremental")
		, *InComponent->GetFullName()
		, static_cast<int32>(InFlags));

	// allow if build is incremental. If blocking ensure the flags are exactly equal. If there's another flag, it can't be used.
	auto IsBuilderFlagsCompatible = 
		[InFlags, bInBlockingBuild](const UE::Text3D::FTextBuilder& InBuilder)->bool
		{
			return !bInBlockingBuild || InBuilder.GetFlags() == InFlags;
		};

	// Cancel builders in progress if flags overlap. There could still be builders that haven't yet started where we could queue in our request.
	UE::Text3D::FTextBuilder* Builder = nullptr;
	for (UE::Text3D::FTextBuilder& CandidateBuilder : TextBuilders)
	{
		if (CandidateBuilder.GetComponent() == InComponent && EnumHasAnyFlags(CandidateBuilder.GetFlags(), InFlags))
		{
			// Cancel builder if already in progress. A newer update is available.
			if (CandidateBuilder.IsInProgress())
			{
				UE_LOG(LogText3D, Verbose, TEXT("\tCanceling active builder '%s'. A newer build request was made."), *CandidateBuilder.GetDebugString());
				CandidateBuilder.CancelBuild();
				continue;
			}

			if (IsBuilderFlagsCompatible(CandidateBuilder) && EnumHasAllFlags(CandidateBuilder.GetFlags(), InFlags))
			{
				UE_LOG(LogText3D, Verbose, TEXT("\tFound candidate active builder '%s'."), *CandidateBuilder.GetDebugString());
				Builder = &CandidateBuilder;
				break;
			}
		}
	}

	// Check in the queued builders.
	if (!Builder)
	{
		for (UE::Text3D::FTextBuilder& CandidateBuilder : QueuedBuilders)
		{
			if (CandidateBuilder.GetComponent() == InComponent && IsBuilderFlagsCompatible(CandidateBuilder))
			{
				UE_LOG(LogText3D, Verbose, TEXT("\tFound candidate queued builder '%s'."), *CandidateBuilder.GetDebugString());
				Builder = &CandidateBuilder;
				break;
			}
		}
	}

	if (Builder)
	{
		Builder->PrepareFlags(InFlags);
	}
	else
	{
		Builder = &QueuedBuilders.Emplace_GetRef(InComponent);
		Builder->PrepareFlags(InFlags);
		UE_LOG(LogText3D, Verbose, TEXT("\tNo candidate text builder was found. Queueing a new builder '%s'"), *Builder->GetDebugString());
	}

	ConditionallyRegisterDelegates();

	if (bInBlockingBuild)
	{
		const uint64 StartCycles = FPlatformTime::Cycles64();
		Builder->BlockingBuild();
		const uint64 EndCycles = FPlatformTime::Cycles64();

		// Accumulate the deficit so as not to impact next tick due to multiple blocking builds
		BudgetDeficit += (EndCycles - StartCycles);
	}
}

int32 UText3DBuildSystem::RemoveTextBuild(TNotNull<UText3DComponent*> InComponent)
{
	auto IsMatchingComponent = 
		[InComponent](const UE::Text3D::FTextBuilder& InTextBuilder)
		{
			return InTextBuilder.GetComponent() == InComponent;
		};

	int32 RemovedCount = 0;
	RemovedCount += QueuedBuilders.RemoveAll(IsMatchingComponent);
	RemovedCount += TextBuilders.RemoveAll(IsMatchingComponent);

	UE_CLOG(RemovedCount > 0, LogText3D, Verbose, TEXT("Removed '%s' from %d builders"), *InComponent->GetFullName(), RemovedCount);
	return RemovedCount;
}

void UText3DBuildSystem::IncrementalTextBuild()
{
	using namespace UE::Text3D;

	TRACE_CPUPROFILER_EVENT_SCOPE(UText3DWorldSubsystem::TextIncrementalUpdate);

	// This was called within the same frame of the request. Skip to next frame to gather the frame duration
	if (!BeginFrameCycles.IsSet())
	{
		return;
	}

	ON_SCOPE_EXIT
	{
		// Invalidate the gotten frame cycles
		BeginFrameCycles.Reset();
	};

	UE_LOG(LogText3D, Verbose, TEXT("[%llu] Performing incremental Text3D build..."), GFrameCounter);

	TextBuilders.Append(MoveTemp(QueuedBuilders));
	QueuedBuilders.Reset();

	// Remove all finished builders
	const int32 RemovedCount = TextBuilders.RemoveAll(
		[](const UE::Text3D::FTextBuilder& InBuilder)
		{
			UE_CLOG(InBuilder.IsComplete(), LogText3D, Verbose, TEXT("\tRemoving finished Text3D builders '%s'"), *InBuilder.GetDebugString());
			return InBuilder.IsComplete();
		});

	if (TextBuilders.IsEmpty())
	{
		UE_LOG(LogText3D, Verbose, TEXT("\tIncremental Text3D build finished. No more build jobs left."));
		FCoreDelegates::OnEndFrame.Remove(EndFrameHandle);
		EndFrameHandle.Reset();
		return; // nothing to update
	}

	const uint64 CurrentCycles = FPlatformTime::Cycles64();

	// If the incremental build has starved for too long, force it to happen
	const bool bForceBuild = FramesStarved >= Private::CVarStarveFrameLimit.GetValueOnGameThread();
	UE_CLOG(bForceBuild, LogText3D, Verbose, TEXT("\tIncremental Text3D build starved for more than %d frames. Forcing incremental build..."), Private::CVarStarveFrameLimit.GetValueOnGameThread());

	TOptional<uint64> BudgetEnd;
	if (UE::Text3D::Private::CVarEnableBuildTimeBudget.GetValueOnGameThread())
	{
		BudgetEnd = CurrentCycles + FPlatformTime::SecondsToCycles64(UE::Text3D::Private::CVarBuildTimeBudget.GetValueOnGameThread());
		// Only consider the budget deficit if not forcing a build
		if (!bForceBuild)
		{
			if (*BudgetEnd <= BudgetDeficit)
			{
				++FramesStarved;
				BudgetDeficit = 0;
				UE_LOG(LogText3D, Verbose, TEXT("\tIncremental Text3D build ran out of build time budget due to blocking builds."));
				return;
			}
			*BudgetEnd -= BudgetDeficit;
		}
	}
	BudgetDeficit = 0;

	// Skip if the frame duration has already gone for too long
	if (!bForceBuild && Private::IsFrameTimeBudgetEnabled(GetWorld()) && (CurrentCycles - *BeginFrameCycles) >= FPlatformTime::SecondsToCycles64(Private::CVarFrameTimeBudget.GetValueOnGameThread()))
	{
		++FramesStarved;
		UE_LOG(LogText3D, Verbose, TEXT("\tIncremental Text3D build ran out of frame time budget."));
		return;
	}
	FramesStarved = 0;

	// Update all the builders with no phase limit
	for (UE::Text3D::FTextBuilder& Builder : TextBuilders)
	{
		const EBuildResult Result = Builder.IncrementalBuild(BudgetEnd);
		if (Result == EBuildResult::OutOfBudget)
		{
			UE_LOG(LogText3D, Verbose, TEXT("\t\tIncremental Text3D build ran out of budget while building '%s'. Continuing next frame"), *Builder.GetDebugString());
			return; // ran out of budget
		}
	}
}

void UText3DBuildSystem::Initialize(FSubsystemCollectionBase& InCollection)
{
	Super::Initialize(InCollection);

	SceneViewExtension = UE::Text3D::Private::GetSceneViewExtension();

#if WITH_EDITOR
	FCoreUObjectDelegates::OnObjectsReplaced.AddWeakLambda(this, 
		[this](const TMap<UObject*, UObject*>& InReplacementMap)
		{
			auto ReplaceObjects = [&InReplacementMap](UE::Text3D::FTextBuilder& InBuilder)
				{
					InBuilder.OnObjectsReplaced(InReplacementMap);
				};
			Algo::ForEach(QueuedBuilders, ReplaceObjects);
			Algo::ForEach(TextBuilders, ReplaceObjects);
		});
#endif
}

void UText3DBuildSystem::Deinitialize()
{
	Super::Deinitialize();
#if WITH_EDITOR
	FCoreUObjectDelegates::OnObjectsReplaced.RemoveAll(this);
#endif
	UnregisterDelegates();
	SceneViewExtension.Reset();
}

bool UText3DBuildSystem::DoesSupportWorldType(const EWorldType::Type InWorldType) const
{
	return InWorldType != EWorldType::None;
}

bool UText3DBuildSystem::IsPendingBuildCompletion() const
{
	// Pending build if there are queued builders, or if there's at least one active builder that hasn't finished.
	return !QueuedBuilders.IsEmpty() || TextBuilders.ContainsByPredicate(
		[](const UE::Text3D::FTextBuilder& InTextBuilder)
		{
			return !InTextBuilder.IsComplete();
		});
}

void UText3DBuildSystem::HidePrimitivesBeingBuilt(FSceneView& InSceneView) const
{
	auto AddPendingBuildItem = 
		[&InSceneView](const UE::Text3D::FTextBuilder& InBuilder)
		{
			// Only consider builders that are building geometry and during or past the renderer update stage.
			const bool bBuildingGeometryInProgress = EnumHasAnyFlags(InBuilder.GetFlags(), EText3DRendererFlags::Geometry)
				&& InBuilder.GetPhase() >= UE::Text3D::EBuildPhase::RendererUpdate;

			if (!bBuildingGeometryInProgress)
			{
				return;
			}
			if (const UText3DComponent* const Component = InBuilder.GetComponent())
			{
				if (const UText3DRendererBase* const TextRenderer = Component->GetTextRenderer())
				{
					TextRenderer->IterateManagedPrimitives(
						[&InSceneView](TNotNull<const UPrimitiveComponent*> InComponent)
						{
							InSceneView.HiddenPrimitives.Add(InComponent->GetPrimitiveSceneId());
						});
				}
			}
		};
	Algo::ForEach(QueuedBuilders, AddPendingBuildItem);
	Algo::ForEach(TextBuilders, AddPendingBuildItem);
}

void UText3DBuildSystem::ConditionallyRegisterDelegates()
{
	if (!BeginFrameHandle.IsValid())
	{
		FramesStarved = 0;
		BeginFrameHandle = FCoreDelegates::OnBeginFrame.AddWeakLambda(this, [this]
			{
				BeginFrameCycles = FPlatformTime::Cycles64();
			});
	}

	if (!EndFrameHandle.IsValid())
	{
		EndFrameHandle = FCoreDelegates::OnEndFrame.AddUObject(this, &UText3DBuildSystem::IncrementalTextBuild);
	}
}

void UText3DBuildSystem::UnregisterDelegates()
{
	FCoreDelegates::OnBeginFrame.Remove(BeginFrameHandle);
	BeginFrameHandle.Reset();

	FCoreDelegates::OnEndFrame.Remove(EndFrameHandle);
	EndFrameHandle.Reset();
}
