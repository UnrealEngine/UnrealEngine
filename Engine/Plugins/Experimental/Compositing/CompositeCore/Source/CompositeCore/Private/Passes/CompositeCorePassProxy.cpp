// Copyright Epic Games, Inc. All Rights Reserved.

#include "Passes/CompositeCorePassProxy.h"

#include "Passes/CompositeCorePassMergeProxy.h"

#include "FXRenderingUtils.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "ScreenPass.h"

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
					TArray<const FCompositeCorePassProxy*>& SSRInputWork = RenderWork.FramePasses.Add(ISceneViewExtension::EPostProcessingPass::SSRInput);
					TArray<const FCompositeCorePassProxy*>& AfterTonemapWork = RenderWork.FramePasses.Add(ISceneViewExtension::EPostProcessingPass::Tonemap);

					FPassInputArray PassInputs;
					// Input 0: Default
					PassInputs.Add({});
					
					// Input 1: Built-in custom render pass
					FPassResourceDesc Desc;
					Desc.Id = BUILT_IN_CRP_ID;
					Desc.bInvertedAlpha = true;
					PassInputs.Add(Desc);

					SSRInputWork.Add(RenderWork.FrameAllocator->Create<FMergePassProxy>(PassInputs));
					AfterTonemapWork.Add(RenderWork.FrameAllocator->Create<FMergePassProxy>(PassInputs));

					return RenderWork;
				}();

			return DefaultRenderWork;
		}

		FPostRenderWork::FPostRenderWork()
			: FramePasses{}
			, FrameAllocator{new FSceneRenderingBulkObjectAllocator}
		{ }
	}
}

FScreenPassRenderTarget FCompositeCorePassProxy::CreateOutputRenderTarget(FRDGBuilder& GraphBuilder,
	const FSceneView& InView, const FIntRect& OutputViewRect, FRDGTextureDesc OutputDesc, const TCHAR* InName)
{
	OutputDesc.Format	= FSceneTexturesConfig::Get().ColorFormat;
	OutputDesc.NumMips	= 1;
	OutputDesc.Depth	= 1;
	OutputDesc.Flags	= TexCreate_RenderTargetable | TexCreate_ShaderResource; // TexCreate_UAV;
	OutputDesc.Extent	= OutputViewRect.Size();

	return FScreenPassRenderTarget(GraphBuilder.CreateTexture(OutputDesc, InName), OutputViewRect, InView.GetOverwriteLoadAction());
}
