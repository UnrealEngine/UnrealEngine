// Copyright Epic Games, Inc. All Rights Reserved.

#include "Passes/HoldoutCompositePassMaterial.h"

#include "Materials/MaterialInterface.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "SceneView.h"
#include "ScreenPass.h"
#include "PostProcess/PostProcessMaterialInputs.h"

class FHoldoutCompositePassMaterialProxy : public IHoldoutCompositePassProxy
{
public:
	using IHoldoutCompositePassProxy::IHoldoutCompositePassProxy;

	TWeakObjectPtr<UMaterialInterface> Material;

	FScreenPassTexture Add(FRDGBuilder& GraphBuilder, const FSceneView& InView, const FPostProcessMaterialInputs& Inputs, ISceneViewExtension::EPostProcessingPass InLocation) const override
	{
		constexpr bool bEvenIfPendingKill = false;
		constexpr bool bThreadsafeTest = true;
		if (Material.IsValid(bEvenIfPendingKill, bThreadsafeTest))
		{
			return AddPostProcessMaterialPass(GraphBuilder, InView, Inputs, Material.GetEvenIfUnreachable());
		}

		if (Inputs.OverrideOutput.IsValid())
		{
			return Inputs.OverrideOutput;
		}

		return FScreenPassTexture::CopyFromSlice(GraphBuilder, Inputs.GetInput(EPostProcessMaterialInput::SceneColor));
	}
};


UHoldoutCompositePassMaterial::UHoldoutCompositePassMaterial(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{

}

UHoldoutCompositePassMaterial::~UHoldoutCompositePassMaterial() = default;

bool UHoldoutCompositePassMaterial::GetProxy(FSceneRenderingBulkObjectAllocator& InFrameAllocator, IHoldoutCompositePassProxy*& OutProxy) const
{
	if (IsValid(PostProcessMaterial) && PostProcessMaterial->IsPostProcessMaterial())
	{
		FHoldoutCompositePassMaterialProxy* Proxy = InFrameAllocator.Create<FHoldoutCompositePassMaterialProxy>(Input0);
		Proxy->Material = PostProcessMaterial;
		
		OutProxy = Proxy;
		return true;
	}

	return false;
}

