// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneRenderBuilder.h"
#include "RenderCaptureInterface.h"
#include "VisualizeTexture.h"
#include "SceneRendering.h"
#include "GPUDebugCrashUtils.h"
#include "ScenePrivate.h"
#include "DumpGPU.h"
#include "Materials/MaterialRenderProxy.h"
#include "SceneViewExtension.h"
#include "Containers/IntrusiveDoubleLinkedList.h"
#include "TextureResource.h"

/** This class is responsible for processing a batch of scene renderers. */
class FSceneRenderProcessor
{
	struct FRenderNode;

	struct FGroupNode : public TIntrusiveDoubleLinkedListNode<FGroupNode>
	{
		FGroupNode(FString&& InName, ESceneRenderGroupFlags InFlags)
			: Name(Forward<FString&&>(InName))
			, Flags(InFlags)
		{}

		TIntrusiveDoubleLinkedList<FRenderNode> RenderNodes;
		FString Name;
		ESceneRenderGroupFlags Flags;
	};

	struct FRenderNode : public TIntrusiveDoubleLinkedListNode<FRenderNode>
	{
		FRenderNode(FSceneRenderer* InRenderer, FString&& InName, FSceneRenderFunction&& InFunction, FGroupNode* InGroup)
			: Renderer(InRenderer)
			, Name(Forward<FString&&>(InName))
			, Function(Forward<FSceneRenderFunction&&>(InFunction))
			, Group(InGroup)
		{}

		FSceneRenderer* Renderer;
		FString Name;
		FSceneRenderFunction Function;
		FGroupNode* Group;
	};

	struct FOp
	{
		enum class EType
		{
			Render,
			FunctionCall,
			BeginGroup,
			EndGroup
		};

		static FOp Render(FRenderNode* Data)
		{
			check(Data);
			FOp Op;
			Op.Type = EType::Render;
			Op.Data_Render = Data;
			return Op;
		}

		static FOp FunctionCall(TUniqueFunction<void()>* Data)
		{
			check(Data);
			FOp Op;
			Op.Type = EType::FunctionCall;
			Op.Data_FunctionCall = Data;
			return Op;
		}

		static FOp BeginGroup(FGroupNode* Data)
		{
			check(Data);
			FOp Op;
			Op.Type = EType::BeginGroup;
			Op.Data_Group = Data;
			return Op;
		}
		
		static FOp EndGroup(FGroupNode* Data)
		{
			check(Data);
			FOp Op;
			Op.Type = EType::EndGroup;
			Op.Data_Group = Data;
			return Op;
		}

		EType Type;

		union
		{
			FRenderNode* Data_Render = nullptr;
			TUniqueFunction<void()>* Data_FunctionCall;
			FGroupNode* Data_Group;
		};
	};

	enum class FGroupEventLocation
	{
		GroupCommand,
		SceneRenderCommand
	};

	class FGroupEvent
	{
	public:
		void Begin(FGroupNode* Group, FRHICommandList& RHICmdList, FGroupEventLocation Location)
		{
#if WITH_RHI_BREADCRUMBS
			if (Group && IsLocationActive(Location))
			{
				FRHIBreadcrumbData BreadcrumbData(__FILE__, __LINE__);

				// User specified an explicit group name.
				if (!Group->Name.IsEmpty())
				{
					Event.Emplace(RHICmdList, MoveTemp(BreadcrumbData), TEXT("%s"), Group->Name);
				}
				// User didn't specify a name, but we have more than one renderer, so a group event is useful.
				else if (!Group->RenderNodes.IsEmpty() && Group->RenderNodes.GetHead() != Group->RenderNodes.GetTail())
				{
					Event.Emplace(RHICmdList, MoveTemp(BreadcrumbData), TEXT("SceneRenderGroup"));
				}
			}
#endif
		};

		void End(FRHICommandList& RHICmdList, FGroupEventLocation Location)
		{
#if WITH_RHI_BREADCRUMBS
			if (IsLocationActive(Location) && Event)
			{
				Event->End(RHICmdList);
				Event.Reset();
			}
#endif
		};

	private:
#if WITH_RHI_BREADCRUMBS
		bool IsLocationActive(FGroupEventLocation Location) const
		{
			// When the render command channel is enabled, we push a unique group scope for each scene render command.
			// Otherwise we push a scope inside of the group begin / end commands. This makes scopes behave properly.
			const bool bRenderCommandsChannelEnabled = UE_TRACE_CHANNELEXPR_IS_ENABLED(RenderCommandsChannel);
			const bool bGroupCommandLocation = Location == FGroupEventLocation::SceneRenderCommand;
			return (bRenderCommandsChannelEnabled == bGroupCommandLocation);
		};

		TOptional<FRHIBreadcrumbEventManual> Event;
#endif
	};

public:
	FSceneRenderProcessor(FScene* InScene)
		: Scene(InScene)
	{}

	void AddCommand(TUniqueFunction<void()>&& Function)
	{
		Ops.Emplace(FOp::FunctionCall(Allocator.Create<TUniqueFunction<void()>>(MoveTemp(Function))));
	}

	void AddRenderer(FSceneRenderer* Renderer, FString&& Name, FSceneRenderFunction&& Function)
	{
		check(Renderer);
		check(Renderer->Scene == Scene);
		check(Renderer->ViewFamily.Views.Num() > 0);
		check(Renderer->ViewFamily.Views[0]);

		FGroupNode* TailGroup = GroupNodes.GetTail();

		FRenderNode* RenderNode = Allocator.Create<FRenderNode>(
			Renderer,
			Forward<FString&&>(Name),
			Forward<FSceneRenderFunction&&>(Function),
			TailGroup);

		if (TailGroup)
		{
			TailGroup->RenderNodes.AddTail(RenderNode);
		}
		RenderNodes.AddTail(RenderNode);

		Ops.Emplace(FOp::Render(RenderNode));
		Renderers.Emplace(Renderer);
	}

	void BeginGroup(FString&& Name, ESceneRenderGroupFlags Flags)
	{
		checkf(!bInsideGroup, TEXT("SceneRenderBuilderGroup scope %s is being nested with the group %s. Groups do not currently support nesting."), *GroupNodes.GetTail()->Name, *Name);
		FGroupNode* Group = Allocator.Create<FGroupNode>(Forward<FString&&>(Name), Flags);
		GroupNodes.AddTail(Group);
		Ops.Emplace(FOp::BeginGroup(Group));
		bInsideGroup = true;
	}

	void EndGroup()
	{
		checkf(bInsideGroup, TEXT("EndGroup called without a matching BeginGroup"));
		Ops.Emplace(FOp::EndGroup(GroupNodes.GetTail()));
		bInsideGroup = false;
	}

	void Execute();

	FConcurrentLinearBulkObjectAllocator& GetAllocator()
	{
		return Allocator;
	}

private:
	FScene* Scene;
	TArray<FSceneRenderer*, FConcurrentLinearArrayAllocator> Renderers;
	TIntrusiveDoubleLinkedList<FRenderNode> RenderNodes;
	TIntrusiveDoubleLinkedList<FGroupNode> GroupNodes;
	TArray<FOp, FConcurrentLinearArrayAllocator> Ops;
	FConcurrentLinearBulkObjectAllocator Allocator;

	struct
	{
		FGroupNode* Group = nullptr;
		FGroupEvent GroupEvent;
		FString FullPath;

	} RenderState;
	
	bool bInsideGroup : 1 = false;
};

void FSceneRenderProcessor::Execute()
{
	checkf(!bInsideGroup, TEXT("FSceneRenderBuilder::Execute called within scene render group scope %s. You must end the scope first."), *GroupNodes.GetTail()->Name);

#if WITH_GPUDEBUGCRASH
	if (GRHIGlobals.TriggerGPUCrash != ERequestedGPUCrash::None)
	{
		ENQUEUE_RENDER_COMMAND(ScheduleGPUDebugCrash)([] (FRHICommandListImmediate& RHICmdList)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(TriggerGPUCrash);
			FRDGBuilder GraphBuilder(RHICmdList);
			ScheduleGPUDebugCrash(GraphBuilder);
			GraphBuilder.Execute();
		});
	}
#endif

	UE::RenderCommandPipe::FSyncScope SyncScope;
	FUniformExpressionCacheAsyncUpdateScope AsyncUpdateScope;
	TOptional<UE::RenderCore::DumpGPU::FDumpScope> GpuDumpScope;
	TOptional<RenderCaptureInterface::FScopedCapture> GpuCaptureScope;

	// This has to be called first because it can actually recursively invoke scene renders.
	for (FSceneRenderer* Renderer : Renderers)
	{
		for (const FSceneViewExtensionRef& Extension : Renderer->ViewFamily.ViewExtensions)
		{
			Extension->BeginRenderViewFamily(Renderer->ViewFamily);
		}
	}

	ENQUEUE_RENDER_COMMAND(SceneRenderBuilder_Begin)([this](FRHICommandListImmediate& RHICmdList)
	{
		if (!Renderers.IsEmpty())
		{
			FSceneRenderer::RenderThreadBegin(RHICmdList, Renderers);
		}
	});

	for (FOp Op : Ops)
	{
		switch (Op.Type)
		{
		case FOp::EType::BeginGroup:
		{
			FGroupNode* Group = Op.Data_Group;

			if (EnumHasAnyFlags(Group->Flags, ESceneRenderGroupFlags::GpuCapture))
			{
				GpuCaptureScope.Emplace(true, *Group->Name);
			}

			if (EnumHasAnyFlags(Group->Flags, ESceneRenderGroupFlags::GpuDump))
			{
				GpuDumpScope.Emplace();
			}

			ENQUEUE_RENDER_COMMAND(SceneRenderBuilder_BeginGroup)([this, Group] (FRHICommandListImmediate& RHICmdList)
			{
				RenderState.Group = Group;
				RenderState.GroupEvent.Begin(Group, RHICmdList, FGroupEventLocation::GroupCommand);
				RenderState.FullPath += Group->Name;
			});
		}
		break;
		case FOp::EType::EndGroup:
		{
			ENQUEUE_RENDER_COMMAND(SceneRenderBuilder_EndGroup)([this](FRHICommandListImmediate& RHICmdList) mutable
			{
				RenderState.GroupEvent.End(RHICmdList, FGroupEventLocation::GroupCommand);
				RenderState.Group = nullptr;
				RenderState.FullPath.Reset();
			});

			GpuCaptureScope.Reset();
			GpuDumpScope.Reset();
		}
		break;
		case FOp::EType::FunctionCall:
		{
			(*Op.Data_FunctionCall)();
		}
		break;
		case FOp::EType::Render:
		{
			FRenderNode& RenderNode = *Op.Data_Render;

			ENQUEUE_RENDER_COMMAND(SceneRenderBuilder_Render)([this, &RenderNode] (FRHICommandListImmediate& RHICmdList)
			{
				LLM_SCOPE(ELLMTag::SceneRender);
				RenderState.GroupEvent.Begin(RenderState.Group, RHICmdList, FGroupEventLocation::SceneRenderCommand);

				ON_SCOPE_EXIT
				{
					RenderState.GroupEvent.End(RHICmdList, FGroupEventLocation::SceneRenderCommand);
				};

				RHI_BREADCRUMB_EVENT_CONDITIONAL(RHICmdList, !RenderNode.Name.IsEmpty(), "%s", RenderNode.Name);
				RHI_BREADCRUMB_EVENT_CONDITIONAL(RHICmdList,  RenderNode.Name.IsEmpty(), "SceneRender");

				FSceneRenderer& Renderer = *RenderNode.Renderer;

				if (!RenderNode.Name.IsEmpty())
				{
					RenderState.FullPath += TEXT("/");
					RenderState.FullPath += RenderNode.Name;
				}

				const FSceneRenderFunctionInputs FunctionInputs(&Renderer, *RenderNode.Name, *RenderState.FullPath);

				FRDGBuilder GraphBuilder(RHICmdList, RDG_EVENT_NAME("%s", FunctionInputs.FullPath), ERDGBuilderFlags::Parallel, Scene->GetShaderPlatform());

				if (!Renderer.ViewFamily.EngineShowFlags.HitProxies)
				{
					VISUALIZE_TEXTURE_BEGIN_VIEW(Scene->GetFeatureLevel(), Renderer.Views[0].GetViewKey(), FunctionInputs.FullPath, Renderer.Views[0].bIsSceneCapture);
				}

				RenderNode.Function(GraphBuilder, FunctionInputs);

				if (!Renderer.ViewFamily.EngineShowFlags.HitProxies)
				{
					VISUALIZE_TEXTURE_END_VIEW();
				}

				if (!RenderNode.Name.IsEmpty())
				{
					RenderState.FullPath.LeftChopInline(RenderNode.Name.Len() + 1, EAllowShrinking::No);
				}

				// The final graph builder is responsible for flushing resources.
				if (&Renderer == Renderers.Last())
				{
					GraphBuilder.SetFlushResourcesRHI();
				}

				GraphBuilder.Execute();
			});
		}
		break;
		}
	}

	ENQUEUE_RENDER_COMMAND(SceneRenderBuilder_End)([this](FRHICommandListImmediate& RHICmdList) mutable
	{
		if (!Renderers.IsEmpty())
		{
			FSceneRenderer::RenderThreadEnd(RHICmdList, Renderers);
		}

		delete this;
	});

	// NOTE: 'this' is queued for deletion and is no longer valid!
}

//////////////////////////////////////////////////////////////////////////////

FSceneRenderBuilder::FSceneRenderBuilder(FSceneInterface* InScene)
	: Scene(InScene->GetRenderScene())
{}

FSceneRenderBuilder::~FSceneRenderBuilder()
{
	if (Processor)
	{
	#if !USE_NULL_RHI
		checkf(false, TEXT("SceneRenderBuilder is being destructed without having called Execute."));
	#endif

		delete Processor;
		Processor = nullptr;
	}
}

void FSceneRenderBuilder::LazyInit()
{
	if (!Processor)
	{
		Processor = new FSceneRenderProcessor(Scene);
	}
}

void FSceneRenderBuilder::AddCommand(TUniqueFunction<void()>&& Function)
{
#if !USE_NULL_RHI
	LazyInit();
	Processor->AddCommand(MoveTemp(Function));
#endif
}

void FSceneRenderBuilder::AddRenderer(FSceneRenderer* Renderer, FString&& Name, FSceneRenderFunction&& Function)
{
#if !USE_NULL_RHI
	LazyInit();
	Processor->AddRenderer(Renderer, Forward<FString&&>(Name), MoveTemp(Function));
#endif
}

void FSceneRenderBuilder::BeginGroup(FString&& Name, ESceneRenderGroupFlags Flags)
{
#if !USE_NULL_RHI
	// If user sets both capture and dump flags, prefer capturing over dumping (or clear flag if dumping is not available or we are currently dumping already).
	if (EnumHasAnyFlags(Flags, ESceneRenderGroupFlags::GpuCapture) || !(WITH_ENGINE && WITH_DUMPGPU) || FRDGBuilder::IsDumpingFrame())
	{
		EnumRemoveFlags(Flags, ESceneRenderGroupFlags::GpuDump);
	}

	LazyInit();
	Processor->BeginGroup(Forward<FString&&>(Name), Flags);
#endif
}

void FSceneRenderBuilder::EndGroup()
{
#if !USE_NULL_RHI
	checkf(Processor, TEXT("EndGroup called on an empty scene render builder."));
	Processor->EndGroup();
#endif
}

void FSceneRenderBuilder::Execute()
{
#if !USE_NULL_RHI
	if (Processor)
	{
		Processor->Execute();
		Processor = nullptr;
	}
#endif
}

FConcurrentLinearBulkObjectAllocator& FSceneRenderBuilder::GetAllocator()
{
	LazyInit();
	return Processor->GetAllocator();
}