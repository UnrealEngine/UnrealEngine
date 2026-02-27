// Copyright Epic Games, Inc. All Rights Reserved.

#include "Text3DBuildSystem.h"
#include "Engine/World.h"
#include "Logs/Text3DLogs.h"
#include "Misc/CoreDelegates.h"
#include "Text3DComponent.h"

namespace UE::Text3D::Private
{
TAutoConsoleVariable<float> CVarFrameTimeBudget(TEXT("Text3D.Build.FrameTimeBudget")
	, 0.016f
	, TEXT("The frame time budget to build Text3D components.\n")
	  TEXT("If the frame is already past this, the build will be skipped unless it has starved for a while.\n")
	  TEXT("See Text3D.Build.StarveFrameLimit")
	);

TAutoConsoleVariable<int32> CVarStarveFrameLimit(TEXT("Text3D.Build.StarveFrameLimit")
	, 10
	, TEXT("The maximum number of frames that the build can starve before forcing an incremental build"));

TAutoConsoleVariable<bool> CVarEnableBuildTimeBudget(TEXT("Text3D.Build.EnableBuildTimeBudget")
	, true
	, TEXT("Whether to have time budget to build Text3D components."));

TAutoConsoleVariable<float> CVarBuildTimeBudget(TEXT("Text3D.Build.BuildTimeBudget")
	, 0.002f
	, TEXT("The time budget to build Text3D components."));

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

	auto CanUseBuilder = 
		[InFlags, bInBlockingBuild, InComponent](const UE::Text3D::FTextBuilder& InBuilder)->bool
		{
			// matching component
			return InBuilder.GetComponent() == InComponent
				// not currently building
				&& !InBuilder.IsInProgress()
				// allow if build is incremental. If blocking ensure the flags are exactly equal. If there's another flag, it can't be used.
				&& (!bInBlockingBuild || InBuilder.GetFlags() == InFlags);
		};

	// Check in active builders. There could still be builders that haven't yet started where we could queue in our request.
	UE::Text3D::FTextBuilder* Builder = nullptr;
	for (UE::Text3D::FTextBuilder& CandidateBuilder : TextBuilders)
	{
		if (CanUseBuilder(CandidateBuilder) && EnumHasAllFlags(CandidateBuilder.GetFlags(), InFlags))
		{
			Builder = &CandidateBuilder;
			break;
		}
	}

	// Check in the queued builders.
	if (!Builder)
	{
		for (UE::Text3D::FTextBuilder& CandidateBuilder : QueuedBuilders)
		{
			if (CanUseBuilder(CandidateBuilder))
			{
				Builder = &CandidateBuilder;
				break;
			}
		}
	}

	if (!Builder)
	{
		Builder = &QueuedBuilders.Emplace_GetRef(InComponent);
	}
	Builder->PrepareFlags(InFlags);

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

void UText3DBuildSystem::RemoveTextBuild(TNotNull<UText3DComponent*> InComponent)
{
	for (int32 Index = QueuedBuilders.Num() - 1; Index >= 0; --Index)
	{
		if (QueuedBuilders[Index].GetComponent() == InComponent)
		{
			QueuedBuilders.RemoveAt(Index);
		}
	}
	for (int32 Index = TextBuilders.Num() - 1; Index >= 0; --Index)
	{
		if (TextBuilders[Index].GetComponent() == InComponent)
		{
			TextBuilders.RemoveAt(Index);
		}
	}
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

	TextBuilders.Append(MoveTemp(QueuedBuilders));
	QueuedBuilders.Reset();

	// Remove all finished builders
	TextBuilders.RemoveAll(
		[](const UE::Text3D::FTextBuilder& InBuilder)
		{
			return InBuilder.IsFinished();
		});

	if (TextBuilders.IsEmpty())
	{
		FCoreDelegates::OnEndFrame.Remove(EndFrameHandle);
		EndFrameHandle.Reset();
		return; // nothing to update
	}

	const uint64 CurrentCycles = FPlatformTime::Cycles64();

	// If the incremental build has starved for too long, force it to happen
	const bool bForceBuild = FramesStarved >= Private::CVarStarveFrameLimit.GetValueOnGameThread();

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
				UE_LOG(LogText3D, Verbose, TEXT("UText3DBuildSystem::IncrementalTextBuild ran out of build time budget due to blocking builds."));
				return;
			}
			*BudgetEnd -= BudgetDeficit;
		}
	}
	BudgetDeficit = 0;

	// Skip if the frame duration has already gone for too long
	const uint64 FrameDuration = CurrentCycles - *BeginFrameCycles;
	if (!bForceBuild && FrameDuration >= FPlatformTime::SecondsToCycles64(Private::CVarFrameTimeBudget.GetValueOnGameThread()))
	{
		++FramesStarved;
		UE_LOG(LogText3D, Verbose, TEXT("UText3DBuildSystem::IncrementalTextBuild ran out of frame time budget."));
		return;
	}
	FramesStarved = 0;

	// Update the builders that are still in the preparation phases
	for (UE::Text3D::FTextBuilder& Builder : TextBuilders)
	{
		const EBuildResult Result = Builder.IncrementalBuild(BudgetEnd, /*MaxPhase*/UE::Text3D::EBuildPhase::PrepareExtensions);
		if (Result == EBuildResult::OutOfBudget)
		{
			UE_LOG(LogText3D, VeryVerbose, TEXT("UText3DBuildSystem::IncrementalTextBuild ran out of budget while building. Continuing next frame"));
			return; // ran out of budget
		}
	}

	// Update all the builders with no phase limit
	for (UE::Text3D::FTextBuilder& Builder : TextBuilders)
	{
		const EBuildResult Result = Builder.IncrementalBuild(BudgetEnd);
		if (Result == EBuildResult::OutOfBudget)
		{
			UE_LOG(LogText3D, VeryVerbose, TEXT("UText3DBuildSystem::IncrementalTextBuild ran out of budget while building. Continuing next frame"));
			return; // ran out of budget
		}
	}
}

void UText3DBuildSystem::Initialize(FSubsystemCollectionBase& InCollection)
{
	Super::Initialize(InCollection);

#if WITH_EDITOR
	FCoreUObjectDelegates::OnObjectsReplaced.AddWeakLambda(this, 
		[this](const TMap<UObject*, UObject*>& InReplacementMap)
		{
			for (UE::Text3D::FTextBuilder& TextBuilder : QueuedBuilders)
			{
				TextBuilder.OnObjectsReplaced(InReplacementMap);	
			}
			for (UE::Text3D::FTextBuilder& TextBuilder : TextBuilders)
			{
				TextBuilder.OnObjectsReplaced(InReplacementMap);	
			}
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
}

bool UText3DBuildSystem::DoesSupportWorldType(const EWorldType::Type InWorldType) const
{
	return InWorldType == EWorldType::Game
		|| InWorldType == EWorldType::Editor
		|| InWorldType == EWorldType::PIE
		|| InWorldType == EWorldType::GamePreview;
}

bool UText3DBuildSystem::IsPendingBuildCompletion() const
{
	// Pending build if there are queued builders, or if there's at least one active builder that hasn't finished.
	return !QueuedBuilders.IsEmpty() || TextBuilders.ContainsByPredicate(
		[](const UE::Text3D::FTextBuilder& InTextBuilder)
		{
			return !InTextBuilder.IsFinished();
		});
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
