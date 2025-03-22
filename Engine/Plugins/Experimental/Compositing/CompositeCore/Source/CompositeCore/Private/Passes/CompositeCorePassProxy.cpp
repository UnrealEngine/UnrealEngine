// Copyright Epic Games, Inc. All Rights Reserved.

#include "Passes/CompositeCorePassProxy.h"

#include "Passes/CompositeCorePassMergeProxy.h"

namespace UE
{
	namespace CompositeCore
	{
		FBuiltInRenderPassOptions::FBuiltInRenderPassOptions()
			: ViewUserFlagsOverride{}
			, bEnableUnlitViewmode{true}
			, OutputDilationSize{1}
		{
		}

		const FPostRenderWork& FPostRenderWork::GetDefault()
		{
			static FPostRenderWork DefaultRenderWork = []() -> FPostRenderWork
				{
					FPostRenderWork RenderWork;

					constexpr ECompositeCorePassInput Input0 = ECompositeCorePassInput::Default;
					constexpr ECompositeCorePassInput Input1 = ECompositeCorePassInput::CompositeRenderPass;

					TArray<const ICompositeCorePassProxy*>& SSRInputWork = RenderWork.FramePasses.Add(ISceneViewExtension::EPostProcessingPass::SSRInput);
					TArray<const ICompositeCorePassProxy*>& AfterTonemapWork = RenderWork.FramePasses.Add(ISceneViewExtension::EPostProcessingPass::Tonemap);

					SSRInputWork.Add(RenderWork.FrameAllocator->Create<FMergePassProxy>(Input0, Input1));
					AfterTonemapWork.Add(RenderWork.FrameAllocator->Create<FMergePassProxy>(Input0, Input1));

					return RenderWork;
				}();

			return DefaultRenderWork;
		}

		FPostRenderWork::FPostRenderWork()
			: InputProcessing{}
			, FramePasses{}
			, FrameAllocator{new FSceneRenderingBulkObjectAllocator}
		{ }
	}
}

