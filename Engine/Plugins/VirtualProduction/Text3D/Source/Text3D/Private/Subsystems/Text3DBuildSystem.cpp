// Copyright Epic Games, Inc. All Rights Reserved.

#include "Text3DBuildSystem.h"
#include "Algo/Contains.h"
#include "Algo/ForEach.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Logs/Text3DLogs.h"
#include "Misc/CoreDelegates.h"
#include "Renderers/Text3DRendererBase.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "Text3DComponent.h"
#include "Text3DSceneViewExtension.h"
#include "Utilities/Text3DScopedLog.h"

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
	, 0.013f // default to 13 ms to account for the build time budget (default 2 ms) and the rest of the frame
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

UText3DBuildSystem::UText3DBuildSystem()
	: FTickableGameObject(ETickableTickType::Never)
{
}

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

	UE::Text3D::FScopedLog ScopedLog;
	UE_LOG(LogText3D, VeryVerbose, TEXT("%sRequesting %s text build for component '%s'. Flags %0.2d")
		, ScopedLog.GetLogPrefix()
		, bInBlockingBuild ? TEXT("BLOCKING") : TEXT("incremental")
		, *InComponent->GetReadableName()
		, static_cast<int32>(InFlags));

	// A builder is relevant if it matches the component and has not complete
	auto IsBuilderRelevant = 
		[InComponent](const UE::Text3D::FTextBuilder& InBuilder)->bool
		{
			return InBuilder.GetComponent() == InComponent && !InBuilder.IsComplete();
		};

	// Always allow if build is incremental. If blocking ensure the flags are exactly equal. If there's another flag, it can't be used.
	auto AreBuilderFlagsCompatible = 
		[InFlags, bInBlockingBuild](const UE::Text3D::FTextBuilder& InBuilder)->bool
		{
			return !bInBlockingBuild || InBuilder.GetFlags() == InFlags;
		};

	// Cancel builders in progress if flags overlap. There could still be builders that haven't yet started where we could queue in our request.
	UE::Text3D::FTextBuilder* Builder = nullptr;
	for (UE::Text3D::FTextBuilder& CandidateBuilder : TextBuilders)
	{
		if (IsBuilderRelevant(CandidateBuilder))
		{
			// Cancel builder if already in progress. A newer update is available.
			// Only applicable if the new flags contain all the builders flags
			// E.g. we don't want to cancel a Geometry&Material build when requesting a Material only build
			// But we do want to cancel a Layout build when requesting a Geometry&Layout build
			if (EnumHasAllFlags(InFlags, CandidateBuilder.GetFlags()))
			{
				UE_LOG(LogText3D, VeryVerbose, TEXT("%sCanceling active builder '%s'. A newer build request was made.")
					, UE::Text3D::FScopedLog().GetLogPrefix()
					, *CandidateBuilder.GetDebugName());
				CandidateBuilder.CancelBuild();
				continue;
			}

			if (AreBuilderFlagsCompatible(CandidateBuilder) && EnumHasAllFlags(CandidateBuilder.GetFlags(), InFlags))
			{
				UE_LOG(LogText3D, VeryVerbose, TEXT("%sFound candidate active builder '%s'.")
					, UE::Text3D::FScopedLog().GetLogPrefix()	
					, *CandidateBuilder.GetDebugName());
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
			if (IsBuilderRelevant(CandidateBuilder) && AreBuilderFlagsCompatible(CandidateBuilder))
			{
				UE_LOG(LogText3D, VeryVerbose, TEXT("%sFound candidate queued builder '%s'.")
					, UE::Text3D::FScopedLog().GetLogPrefix()
					, *CandidateBuilder.GetDebugName());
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

		UE_LOG(LogText3D, VeryVerbose, TEXT("%sNo candidate text builder was found. Queueing a new builder '%s'")
			, UE::Text3D::FScopedLog().GetLogPrefix()
			, *Builder->GetDebugName());
	}

	ConditionallyRegisterDelegates();
	SetTickableTickType(ETickableTickType::Always);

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

	UE_CLOG(RemovedCount > 0, LogText3D, Verbose, TEXT("Removed '%s' from %d builders"), *InComponent->GetReadableName(), RemovedCount);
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

	UE::Text3D::FScopedLog ScopedLog;
	UE_LOG(LogText3D, VeryVerbose, TEXT("%sPerforming incremental Text3D build..."), ScopedLog.GetLogPrefix());

	TextBuilders.Append(MoveTemp(QueuedBuilders));
	QueuedBuilders.Reset();

	// Remove all finished builders
	TextBuilders.RemoveAll(
		[](const UE::Text3D::FTextBuilder& InBuilder)
		{
			UE_CLOG(InBuilder.IsComplete(), LogText3D, VeryVerbose, TEXT("%sRemoving finished builder '%s'")
				, UE::Text3D::FScopedLog().GetLogPrefix()
				, *InBuilder.GetDebugName());
			return InBuilder.IsComplete();
		});

	if (!IsBuildingText())
	{
		UE_LOG(LogText3D, VeryVerbose, TEXT("%sIncremental Text3D build finished. No more build jobs left."), UE::Text3D::FScopedLog().GetLogPrefix());
		TextBuilders.Empty();
		QueuedBuilders.Empty();
		SetTickableTickType(ETickableTickType::Never);
		return; // nothing to update
	}

	const uint64 CurrentCycles = FPlatformTime::Cycles64();

	UE::Text3D::FTextBuilder::FIncrementalBuildParams Params;
	if (UE::Text3D::Private::CVarEnableBuildTimeBudget.GetValueOnGameThread())
	{
		Params.BudgetEnd = CurrentCycles + FPlatformTime::SecondsToCycles64(UE::Text3D::Private::CVarBuildTimeBudget.GetValueOnGameThread());
		if (*Params.BudgetEnd <= BudgetDeficit)
		{
			*Params.BudgetEnd = 0;
		}
		else
		{
			*Params.BudgetEnd -= BudgetDeficit;
		}
	}
	BudgetDeficit = 0;

	Params.MaxStarvedFrames = Private::CVarStarveFrameLimit.GetValueOnGameThread();
	Params.bFrameTimeExceeded = Private::IsFrameTimeBudgetEnabled(GetWorld()) 
		&& (CurrentCycles - *BeginFrameCycles) >= FPlatformTime::SecondsToCycles64(Private::CVarFrameTimeBudget.GetValueOnGameThread());

	Params.TempMaxUpdatePhase = EBuildPhase::PrepareExtensions;

	// Update all the builders that are preparing
	for (UE::Text3D::FTextBuilder& Builder : TextBuilders)
	{
		Builder.IncrementalBuild(Params);
	}

	Params.TempMaxUpdatePhase.Reset();

	// Update all the builders with no phase limit
	for (UE::Text3D::FTextBuilder& Builder : TextBuilders)
	{
		Builder.IncrementalBuild(Params);
	}
}

void UText3DBuildSystem::BlockBuildTexts()
{
	Algo::ForEach(TextBuilders, &UE::Text3D::FTextBuilder::BlockingBuild);
	Algo::ForEach(QueuedBuilders, &UE::Text3D::FTextBuilder::BlockingBuild);
	TextBuilders.Empty();
	QueuedBuilders.Empty();
}

bool UText3DBuildSystem::IsBuildingText() const
{
	if (!QueuedBuilders.IsEmpty() || !TextBuilders.IsEmpty())
	{
		return true;
	}

	// Assume that if there are levels that are still not fully registered, that text is still pending build.
	// There could be Text3D components that are yet to register to request builds.
	const UWorld* const World = GetWorld();
	for (const ULevel* Level : World->GetLevels())
	{
		if (Level && !Level->bAreComponentsCurrentlyRegistered)
		{
			return true;
		}
	}
	return false;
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

bool UText3DBuildSystem::IsTickableInEditor() const
{
	return true;
}

void UText3DBuildSystem::Tick(float InDeltaTime)
{
	IncrementalTextBuild();
}

TStatId UText3DBuildSystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UText3DBuildSystem, STATGROUP_Tickables);
}

bool UText3DBuildSystem::IsBuildInProgress() const
{
	return IsBuildingText();
}

void UText3DBuildSystem::FlushBuilds()
{
	BlockBuildTexts();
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
		BeginFrameHandle = FCoreDelegates::OnBeginFrame.AddWeakLambda(this, [this]
			{
				BeginFrameCycles = FPlatformTime::Cycles64();
			});
	}
}

void UText3DBuildSystem::UnregisterDelegates()
{
	FCoreDelegates::OnBeginFrame.Remove(BeginFrameHandle);
	BeginFrameHandle.Reset();
}
