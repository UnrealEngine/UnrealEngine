// Copyright Epic Games, Inc. All Rights Reserved.

#include "StatsToolset.h"

#include "Async/Async.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#if WITH_EDITOR
#include "Editor.h"
#endif
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CoreMiscDefines.h"
#include "PerfToolsetUtils.h"
#include "RHI.h"
#include "RenderTimer.h"
#include "Stats/Stats.h"
#include "Stats/StatsData.h"
#include "Templates/Function.h"
#include "UObject/StrongObjectPtr.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(StatsToolset)

TSharedRef<FJsonObject> UStatsFrameTreeResult::MakeJsonSchema() const
{
	TSharedRef<FJsonObject> NameProp = MakeShared<FJsonObject>();
	NameProp->SetStringField(TEXT("type"), TEXT("string"));

	TSharedRef<FJsonObject> InclusiveProp = MakeShared<FJsonObject>();
	InclusiveProp->SetStringField(TEXT("type"), TEXT("number"));

	TSharedRef<FJsonObject> ExclusiveProp = MakeShared<FJsonObject>();
	ExclusiveProp->SetStringField(TEXT("type"), TEXT("number"));

	TSharedRef<FJsonObject> NodeRef = MakeShared<FJsonObject>();
	NodeRef->SetStringField(TEXT("$ref"), TEXT("#/definitions/Node"));

	TSharedRef<FJsonObject> ChildrenProp = MakeShared<FJsonObject>();
	ChildrenProp->SetStringField(TEXT("type"), TEXT("array"));
	ChildrenProp->SetObjectField(TEXT("items"), NodeRef);

	TSharedRef<FJsonObject> NodeProperties = MakeShared<FJsonObject>();
	NodeProperties->SetObjectField(TEXT("Name"), NameProp);
	NodeProperties->SetObjectField(TEXT("InclusiveMs"), InclusiveProp);
	NodeProperties->SetObjectField(TEXT("ExclusiveMs"), ExclusiveProp);
	NodeProperties->SetObjectField(TEXT("Children"), ChildrenProp);

	TArray<TSharedPtr<FJsonValue>> NodeRequired;
	NodeRequired.Add(MakeShared<FJsonValueString>(TEXT("Name")));
	NodeRequired.Add(MakeShared<FJsonValueString>(TEXT("InclusiveMs")));
	NodeRequired.Add(MakeShared<FJsonValueString>(TEXT("ExclusiveMs")));

	TSharedRef<FJsonObject> NodeSchema = MakeShared<FJsonObject>();
	NodeSchema->SetStringField(TEXT("type"), TEXT("object"));
	NodeSchema->SetObjectField(TEXT("properties"), NodeProperties);
	NodeSchema->SetArrayField(TEXT("required"), NodeRequired);

	TSharedRef<FJsonObject> Definitions = MakeShared<FJsonObject>();
	Definitions->SetObjectField(TEXT("Node"), NodeSchema);

	TSharedRef<FJsonObject> RootItemRef = MakeShared<FJsonObject>();
	RootItemRef->SetStringField(TEXT("$ref"), TEXT("#/definitions/Node"));

	TSharedRef<FJsonObject> Schema = MakeShared<FJsonObject>();
	Schema->SetStringField(TEXT("type"), TEXT("array"));
	Schema->SetObjectField(TEXT("items"), RootItemRef);
	Schema->SetObjectField(TEXT("definitions"), Definitions);
	return Schema;
}

namespace
{
	using namespace UE::PerfToolset;

#if STATS
	// The synthetic child injected by FRawStatStackNode::AddSelf carries the
	// exclusive (self) time for its parent. We split it out at conversion
	// time so it doesn't appear as a regular descendant in the emitted
	// tree, and surface its value as the parent's "ExclusiveMs" field.
	const FName NAME_SelfChild = NAME_Self;

	struct FChild
	{
		const FRawStatStackNode* Node;
		double InclusiveMs;
	};

	// Collects Node's children sorted by descending InclusiveMs, skipping
	// the synthetic NAME_Self entry and dropping any child below the
	// threshold.
	TArray<FChild> GatherSurvivingChildren(const FRawStatStackNode& Node, float CullInclusiveMs)
	{
		TArray<FChild> Out;
		Out.Reserve(Node.Children.Num());

		for (TMap<FName, FRawStatStackNode*>::TConstIterator It(Node.Children); It; ++It)
		{
			if (It.Key() == NAME_SelfChild)
			{
				continue;
			}
			const double Inclusive = FPlatformTime::ToMilliseconds64(
				static_cast<uint64>(It.Value()->Meta.GetValue_Duration()));
			if (Inclusive < CullInclusiveMs)
			{
				continue;
			}
			Out.Add({ It.Value(), Inclusive });
		}
		Out.Sort([](const FChild& A, const FChild& B) { return A.InclusiveMs > B.InclusiveMs; });
		return Out;
	}

	// Recursive DFS that builds a JSON object for Node and descends into
	// surviving children. Children below CullInclusiveMs are dropped along
	// with their subtrees.
	TSharedRef<FJsonObject> BuildNode(const FRawStatStackNode& Node, float CullInclusiveMs)
	{
		TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
		Out->SetStringField(TEXT("Name"), Node.Meta.NameAndInfo.GetShortName().ToString());
		Out->SetField(TEXT("InclusiveMs"), MakeMsValue(FPlatformTime::ToMilliseconds64(
			static_cast<uint64>(Node.Meta.GetValue_Duration()))));

		// AddSelf injects a NAME_Self synthetic child on non-leaf nodes
		// carrying the parent's exclusive time; true leaves have no such
		// child, but self == inclusive there by definition. Emit ExclusiveMs
		// unconditionally so scripts can read it without branching on
		// whether the node has children.
		const FRawStatStackNode* Self = Node.Children.FindRef(NAME_SelfChild);
		const int64 ExclusiveCycles = Self
			? Self->Meta.GetValue_Duration()
			: Node.Meta.GetValue_Duration();
		Out->SetField(TEXT("ExclusiveMs"), MakeMsValue(FPlatformTime::ToMilliseconds64(
			static_cast<uint64>(ExclusiveCycles))));

		const TArray<FChild> SortedChildren = GatherSurvivingChildren(Node, CullInclusiveMs);
		if (!SortedChildren.IsEmpty())
		{
			TArray<TSharedPtr<FJsonValue>> ChildrenArr;
			ChildrenArr.Reserve(SortedChildren.Num());
			for (const FChild& Child : SortedChildren)
			{
				ChildrenArr.Add(MakeShared<FJsonValueObject>(BuildNode(*Child.Node, CullInclusiveMs)));
			}
			Out->SetArrayField(TEXT("Children"), ChildrenArr);
		}

		return Out;
	}

	TSharedRef<FJsonValue> BuildFrameJson(const FRawStatStackNode& FrameTree, float CullInclusiveMs)
	{
		const TArray<FChild> SortedRoots = GatherSurvivingChildren(FrameTree, CullInclusiveMs);
		TArray<TSharedPtr<FJsonValue>> RootArr;
		RootArr.Reserve(SortedRoots.Num());
		for (const FChild& Root : SortedRoots)
		{
			RootArr.Add(MakeShared<FJsonValueObject>(BuildNode(*Root.Node, CullInclusiveMs)));
		}
		return MakeShared<FJsonValueArray>(MoveTemp(RootArr));
	}

	// Number of rendered frames to wait through before subscribing to the
	// stats pipe. An agent driving this tool can briefly stall the game
	// thread around the call (waiting on an LLM response, blocking IO in
	// the assistant UI, etc.); deferring until a few OnEndFrame ticks have
	// landed gives the game thread time to resume normal ticking so the
	// sampled stats frame reflects real gameplay rather than the tail of
	// the stall.
	constexpr int32 StatsDeferRenderedFrames = 2;

	// Per-query lifetime: holds the stats-collection enable refcount and
	// (eventually) the NewFrameDelegate subscription. Created on the game
	// thread; counts a handful of rendered frames via OnEndFrame before
	// subscribing to the stats pipe, then on the next completed stats
	// frame builds the JSON tree, bounces the callback to the game thread,
	// and deletes itself. The destructor pairs Subtract with the
	// constructor's Add, mirroring the pattern in FDumpMultiple
	// (StatsCommand.cpp).
	struct FQueryState
	{
		using FCallback = TFunction<void(TSharedPtr<FJsonValue>)>;

		FStatsThreadState& Stats;
		float CullInclusiveMs;
		FCallback OnDone;
		int32 FramesUntilSubscribe;
		FDelegateHandle EndFrameHandle;
		FDelegateHandle NewFrameHandle;
		bool bFired = false;

		FQueryState(float InCullInclusiveMs, FCallback&& InOnDone)
			: Stats(FStatsThreadState::GetLocalState())
			, CullInclusiveMs(InCullInclusiveMs)
			, OnDone(MoveTemp(InOnDone))
			, FramesUntilSubscribe(StatsDeferRenderedFrames)
		{
			StatsPrimaryEnableAdd();
			EndFrameHandle = FCoreDelegates::OnEndFrame.AddRaw(this, &FQueryState::OnEndFrame);
		}

		~FQueryState()
		{
			if (EndFrameHandle.IsValid())
			{
				FCoreDelegates::OnEndFrame.Remove(EndFrameHandle);
			}
			if (NewFrameHandle.IsValid())
			{
				Stats.NewFrameDelegate.Remove(NewFrameHandle);
			}
			StatsPrimaryEnableSubtract();
		}

		// Fired on the game thread at end-of-frame. Kicks a level editor
		// viewport redraw each frame so the sampled stats frame reflects
		// real viewport work, not a Slate-only tick driven by the agent
		// UI panel invalidating itself. Counts down, then subscribes to
		// the stats pipe — but stays subscribed to OnEndFrame so the
		// viewport keeps being kicked while we wait for the stats thread
		// to deliver a completed frame (which may be several game-thread
		// ticks later). Both delegates are torn down in the destructor.
		void OnEndFrame()
		{
#if WITH_EDITOR
			if (GEditor)
			{
				GEditor->RedrawLevelEditingViewports(/*bInvalidateHitProxies=*/false);
			}
#endif

			if (NewFrameHandle.IsValid())
			{
				return;
			}
			if (--FramesUntilSubscribe > 0)
			{
				return;
			}
			NewFrameHandle = Stats.NewFrameDelegate.AddRaw(this, &FQueryState::OnNewFrame);
		}

		// Fired on the stats pipe once a complete frame is available.
		void OnNewFrame(int64 Frame)
		{
			if (bFired)
			{
				return;
			}
			bFired = true;

			// Remove the stats subscription while we're on the firing thread —
			// re-entrant remove from the broadcaster's own thread is safe;
			// cross-thread removal of a TMulticastDelegate is not. The
			// OnEndFrame handler is left for the game-thread teardown task
			// below, since OnEndFrame fires on the game thread.
			Stats.NewFrameDelegate.Remove(NewFrameHandle);
			NewFrameHandle = FDelegateHandle();

			FRawStatStackNode FrameTree;
			Stats.UncondenseStackStats(Frame, FrameTree);
			FrameTree.AddSelf();

			TSharedPtr<FJsonValue> Tree = BuildFrameJson(FrameTree, CullInclusiveMs);

			AsyncTask(ENamedThreads::GameThread,
				[OnDone = MoveTemp(OnDone), Tree = MoveTemp(Tree), Self = this]() mutable
				{
					OnDone(MoveTemp(Tree));
					delete Self;
				});
		}
	};
#endif // STATS
}

FFrameTimings UStatsToolset::GetFrameTimings()
{
	FFrameTimings Out;
	Out.FrameMs        = static_cast<float>((FApp::GetCurrentTime() - FApp::GetLastTime()) * 1000.0);
	Out.GameThreadMs   = FPlatformTime::ToMilliseconds(GGameThreadTime);
	Out.RenderThreadMs = FPlatformTime::ToMilliseconds(GRenderThreadTime);
	Out.RhiThreadMs    = FPlatformTime::ToMilliseconds(GRHIThreadTime);
	Out.GpuMs          = FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles(0));
	return Out;
}

UStatsFrameTreeResult* UStatsToolset::GetFrameTree(float MinInclusiveMs)
{
	UStatsFrameTreeResult* Result = NewObject<UStatsFrameTreeResult>();
	TStrongObjectPtr<UStatsFrameTreeResult> StrongResult(Result);

	const float Clamped = FMath::Max(0.f, MinInclusiveMs);

#if STATS
	// Self-managing: enables stats collection, defers by a few rendered
	// frames, subscribes to NewFrameDelegate for the next completed frame,
	// then deletes itself after firing the callback.
	new FQueryState(Clamped,
		[StrongResult](TSharedPtr<FJsonValue> Tree) mutable
		{
			StrongResult->SetValue(MoveTemp(Tree));
			StrongResult.Reset();
		});
#else
	(void)Clamped;
	// Preserve the async-result contract: resolve on the next game-thread
	// tick rather than synchronously inside this call.
	AsyncTask(ENamedThreads::GameThread,
		[StrongResult]() mutable
		{
			StrongResult->SetValue(MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>()));
			StrongResult.Reset();
		});
#endif // STATS

	return Result;
}
