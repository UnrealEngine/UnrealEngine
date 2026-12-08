// Copyright Epic Games, Inc. All Rights Reserved.

#include "WebGPURHI.h"


wgpu::AddressMode TranslateAddressMode(ESamplerAddressMode Mode)
{
	switch (Mode)
	{
		case ESamplerAddressMode::AM_Wrap:		return wgpu::AddressMode::Repeat;
		case ESamplerAddressMode::AM_Clamp:		return wgpu::AddressMode::ClampToEdge;
		case ESamplerAddressMode::AM_Mirror:	return wgpu::AddressMode::MirrorRepeat;
		case ESamplerAddressMode::AM_Border:	return wgpu::AddressMode::ClampToEdge;
		default:
			unimplemented();  
			return wgpu::AddressMode::Undefined;
	}
}

/// @todo webgpu: aniso
constexpr bool ENABLE_FILTER_MODES = false;

wgpu::FilterMode TranslateFilterMode(ESamplerFilter Mode)
{
	if constexpr (ENABLE_FILTER_MODES)
	{
		switch (Mode)
		{
		case ESamplerFilter::SF_Point:				return wgpu::FilterMode::Nearest;
		case ESamplerFilter::SF_AnisotropicPoint:	return wgpu::FilterMode::Nearest;
		case ESamplerFilter::SF_Bilinear:			return wgpu::FilterMode::Linear;
		case ESamplerFilter::SF_Trilinear:			return wgpu::FilterMode::Linear;
		case ESamplerFilter::SF_AnisotropicLinear:	return wgpu::FilterMode::Linear;
		default:
			unimplemented();
			return wgpu::FilterMode::Undefined;
		}
	}

	return wgpu::FilterMode::Linear;
}

wgpu::MipmapFilterMode TranslateMipmapFilterMode(ESamplerFilter Mode)
{
	if constexpr (ENABLE_FILTER_MODES)
	{
		switch (Mode)
		{
		case ESamplerFilter::SF_Point:				return wgpu::MipmapFilterMode::Nearest;
		case ESamplerFilter::SF_AnisotropicPoint:	return wgpu::MipmapFilterMode::Nearest;

		case ESamplerFilter::SF_Bilinear:			return wgpu::MipmapFilterMode::Nearest;
		case ESamplerFilter::SF_Trilinear:			return wgpu::MipmapFilterMode::Linear;
		case ESamplerFilter::SF_AnisotropicLinear:	return wgpu::MipmapFilterMode::Linear;
		default:
			unimplemented();
			return wgpu::MipmapFilterMode::Undefined;
		}
	}

	return wgpu::MipmapFilterMode::Linear;
}

wgpu::CompareFunction TranslateCompareMode(ESamplerCompareFunction Mode)
{
	switch (Mode)
	{
		case ESamplerCompareFunction::SCF_Never:	return wgpu::CompareFunction::Never;
		case ESamplerCompareFunction::SCF_Less:		return wgpu::CompareFunction::Less;
		default:
			unimplemented();
			return wgpu::CompareFunction::Undefined;
	}
}

wgpu::CullMode TranslateCullMode(ERasterizerCullMode Mode)
{
	switch (Mode)
	{
		case ERasterizerCullMode::CM_None:			return wgpu::CullMode::None;
		// we choose frontface to be CCW
		case ERasterizerCullMode::CM_CW:			return wgpu::CullMode::Back;
		case ERasterizerCullMode::CM_CCW:			return wgpu::CullMode::Front;
		default:
			unimplemented();
			return wgpu::CullMode::Undefined;
	}
}

static wgpu::BlendOperation TranslateBlendOp(EBlendOperation BlendOp)
{
	switch (BlendOp)
	{
		case BO_Subtract:			return wgpu::BlendOperation::Subtract;
		case BO_Min:				return wgpu::BlendOperation::Min;
		case BO_Max:				return wgpu::BlendOperation::Max;
		case BO_ReverseSubtract:	return wgpu::BlendOperation::ReverseSubtract;
		default:					return wgpu::BlendOperation::Add;
	};
}


static wgpu::BlendFactor TranslateBlendFactor(EBlendFactor BlendFactor)
{
	switch (BlendFactor)
	{
		case BF_One:					return wgpu::BlendFactor::One;
		case BF_SourceColor:			return wgpu::BlendFactor::Src;
		case BF_InverseSourceColor:		return wgpu::BlendFactor::OneMinusSrc;
		case BF_SourceAlpha:			return wgpu::BlendFactor::SrcAlpha;
		case BF_InverseSourceAlpha:		return wgpu::BlendFactor::OneMinusSrcAlpha;
		case BF_DestAlpha:				return wgpu::BlendFactor::DstAlpha;
		case BF_InverseDestAlpha:		return wgpu::BlendFactor::OneMinusDstAlpha;
		case BF_DestColor:				return wgpu::BlendFactor::Dst;
		case BF_InverseDestColor:		return wgpu::BlendFactor::OneMinusDst;
		//case BF_Source1Color:			return wgpu::BlendFactor::;
		//case BF_InverseSource1Color:	return wgpu::BlendFactor::;
		//case BF_Source1Alpha:			return wgpu::BlendFactor::;
		//case BF_InverseSource1Alpha:	return wgpu::BlendFactor::;
		default:						return wgpu::BlendFactor::Zero;
	};
}

static wgpu::CompareFunction TranslateCompareFunc(ECompareFunction CompareFunction)
{
	switch (CompareFunction)
	{
		case CF_Less:			return wgpu::CompareFunction::Less;
		case CF_LessEqual:		return wgpu::CompareFunction::LessEqual;
		case CF_Greater:		return wgpu::CompareFunction::Greater;
		case CF_GreaterEqual:	return wgpu::CompareFunction::GreaterEqual;
		case CF_Equal:			return wgpu::CompareFunction::Equal;
		case CF_NotEqual:		return wgpu::CompareFunction::NotEqual;
		case CF_Never:			return wgpu::CompareFunction::Never;
		case CF_Always:			return wgpu::CompareFunction::Always;
		default:				return wgpu::CompareFunction::Undefined;
	};
}


FWebGPUSamplerState::FWebGPUSamplerState(const FSamplerStateInitializerRHI& Initializer)
{
	wgpu::SamplerDescriptor Desc{};
	
	Desc.addressModeU = wgpu::AddressMode::Repeat;//TranslateAddressMode(Initializer.AddressU);
	Desc.addressModeV = wgpu::AddressMode::Repeat;//TranslateAddressMode(Initializer.AddressV);
	Desc.addressModeW = wgpu::AddressMode::Repeat;//TranslateAddressMode(Initializer.AddressW);

//	Desc.magFilter = TranslateFilterMode(Initializer.Filter);
//	Desc.minFilter = Desc.magFilter;
//	Desc.mipmapFilter = TranslateMipmapFilterMode(Initializer.Filter);
//
//	Desc.lodMinClamp = Initializer.MinMipLevel;
//	Desc.lodMaxClamp = Initializer.MaxMipLevel;

//	Desc.compare = TranslateCompareMode(Initializer.SamplerComparisonFunction);

	State = WebGPUGlobals.Device.CreateSampler(&Desc);
}

FWebGPUSamplerState::~FWebGPUSamplerState()
{
//	State.Destroy();
}

FWebGPURasterizerState::FWebGPURasterizerState(const FRasterizerStateInitializerRHI& Initializer)
{
	State.frontFace = wgpu::FrontFace::CCW;
	State.cullMode = TranslateCullMode(Initializer.CullMode);

//	PrimitiveTopology topology = PrimitiveTopology::TriangleList;
//	IndexFormat stripIndexFormat = IndexFormat::Undefined;
//	FrontFace frontFace = FrontFace::CCW;
//	CullMode cullMode = CullMode::None;

}

FWebGPURasterizerState::~FWebGPURasterizerState()
{
}


FWebGPUBlendState::FWebGPUBlendState(const FBlendStateInitializerRHI& Initializer)
{
	State.color.operation = TranslateBlendOp(Initializer.RenderTargets[0].ColorBlendOp);
	State.color.srcFactor = TranslateBlendFactor(Initializer.RenderTargets[0].ColorSrcBlend);
	State.color.dstFactor = TranslateBlendFactor(Initializer.RenderTargets[0].ColorDestBlend);
	State.alpha.operation = TranslateBlendOp(Initializer.RenderTargets[0].AlphaBlendOp);
	State.alpha.srcFactor = TranslateBlendFactor(Initializer.RenderTargets[0].AlphaSrcBlend);
	State.alpha.dstFactor = TranslateBlendFactor(Initializer.RenderTargets[0].AlphaDestBlend);

	// the definitions match, just typecast
	uint32 T = Initializer.RenderTargets[0].ColorWriteMask;
	ColorMask = (wgpu::ColorWriteMask)T;
}

FWebGPUBlendState::~FWebGPUBlendState()
{

}

FWebGPUDepthStencilState::FWebGPUDepthStencilState(const FDepthStencilStateInitializerRHI& Initializer)
{
//	struct DepthStencilState {
//		ChainedStruct const * nextInChain = nullptr;
//		TextureFormat format;
//		Bool depthWriteEnabled = false;
//		CompareFunction depthCompare = CompareFunction::Undefined;
//		StencilFaceState stencilFront;
//		StencilFaceState stencilBack;
//		uint32_t stencilReadMask = 0xFFFFFFFF;
//		uint32_t stencilWriteMask = 0xFFFFFFFF;
//		int32_t depthBias = 0;
//		float depthBiasSlopeScale = 0.0f;
//		float depthBiasClamp = 0.0f;
//	};

//	
//	bool bEnableDepthWrite;
//	TEnumAsByte<ECompareFunction> DepthTest;
//
//	bool bEnableFrontFaceStencil;
//	TEnumAsByte<ECompareFunction> FrontFaceStencilTest;
//	TEnumAsByte<EStencilOp> FrontFaceStencilFailStencilOp;
//	TEnumAsByte<EStencilOp> FrontFaceDepthFailStencilOp;
//	TEnumAsByte<EStencilOp> FrontFacePassStencilOp;
//	bool bEnableBackFaceStencil;
//	TEnumAsByte<ECompareFunction> BackFaceStencilTest;
//	TEnumAsByte<EStencilOp> BackFaceStencilFailStencilOp;
//	TEnumAsByte<EStencilOp> BackFaceDepthFailStencilOp;
//	TEnumAsByte<EStencilOp> BackFacePassStencilOp;
//	uint8 StencilReadMask;
//	uint8 StencilWriteMask;
	
	State.depthWriteEnabled = Initializer.bEnableDepthWrite;
	State.depthCompare = TranslateCompareFunc(Initializer.DepthTest);
}

FWebGPUDepthStencilState::~FWebGPUDepthStencilState()
{

}


FSamplerStateRHIRef FWebGPURHI::RHICreateSamplerState(const FSamplerStateInitializerRHI& Initializer)
{
	return new FWebGPUSamplerState(Initializer);
}

FRasterizerStateRHIRef FWebGPURHI::RHICreateRasterizerState(const FRasterizerStateInitializerRHI& Initializer)
{
	return new FWebGPURasterizerState(Initializer);
}

FBlendStateRHIRef FWebGPURHI::RHICreateBlendState(const FBlendStateInitializerRHI& Initializer)
{
	return new FWebGPUBlendState(Initializer);
}

FDepthStencilStateRHIRef FWebGPURHI::RHICreateDepthStencilState(const FDepthStencilStateInitializerRHI& Initializer)
{
	return new FWebGPUDepthStencilState(Initializer);
}



FWebGPUGraphicsPipelineState::FWebGPUGraphicsPipelineState(const FGraphicsPipelineStateInitializer& InInitializer)
	: Initializer(InInitializer)
{	
	// copy over states
	DepthStencilState = ResourceCast(Initializer.DepthStencilState)->State; 	
	BlendState = ResourceCast(Initializer.BlendState)->State;
	ColorMask = ResourceCast(Initializer.BlendState)->ColorMask;	
	RasterizerState = ResourceCast(Initializer.RasterizerState)->State;	
	
	// remember some extra info
	PrimitiveType = Initializer.PrimitiveType;
	
	// set up shaders
	VertexDecl = ResourceCast(Initializer.BoundShaderState.VertexDeclarationRHI);
	VertexShader = ResourceCast(Initializer.BoundShaderState.VertexShaderRHI);
	PixelShader = ResourceCast(Initializer.BoundShaderState.PixelShaderRHI);
	
	VertexState.module = VertexShader->ShaderModule;
	VertexState.bufferCount = VertexDecl->Layouts.Num();
	VertexState.buffers = VertexDecl->Layouts.GetData();

	FragmentState.module = PixelShader->ShaderModule;

	// track when the shaders are compiled
	VertexShaderCompiled = &VertexShader->bIsCompiled;
	FragmentShaderCompiled = &PixelShader->bIsCompiled;

	// finalize the layout
	BindGroupLayouts.AddDefaulted(2);
	{
		wgpu::BindGroupLayoutDescriptor BGLDesc = {};
		BGLDesc.entryCount = VertexShader->BGLEntries.Num();
		BGLDesc.entries = VertexShader->BGLEntries.GetData();
		BindGroupLayouts[0] = WebGPUGlobals.Device.CreateBindGroupLayout(&BGLDesc);

		VertexShader->BGDesc.layout = BindGroupLayouts[0];
		VertexShader->BGDesc.entryCount = VertexShader->BGEntries.Num();
		VertexShader->BGDesc.entries = VertexShader->BGEntries.GetData();
	}
	{
		wgpu::BindGroupLayoutDescriptor BGLDesc = {};
		BGLDesc.entryCount = PixelShader->BGLEntries.Num();
		BGLDesc.entries = PixelShader->BGLEntries.GetData();
		BindGroupLayouts[1] = WebGPUGlobals.Device.CreateBindGroupLayout(&BGLDesc);

		PixelShader->BGDesc.layout = BindGroupLayouts[1];
		PixelShader->BGDesc.entryCount = PixelShader->BGEntries.Num();
		PixelShader->BGDesc.entries = PixelShader->BGEntries.GetData();
	}

}

FWebGPUGraphicsPipelineState::~FWebGPUGraphicsPipelineState()
{
	
}


FGraphicsPipelineStateRHIRef FWebGPURHI::RHICreateGraphicsPipelineState(const FGraphicsPipelineStateInitializer& Initializer)
{
	return new FWebGPUGraphicsPipelineState(Initializer);
}

void FWebGPURHI::RHISetGraphicsPipelineState(FRHIGraphicsPipelineState* GraphicsState, uint32 StencilRef, bool bApplyAdditionalState)
{
	CurrentPSO = ResourceCast(GraphicsState);
	
//	FRHIGraphicsPipelineStateFallBack* FallbackGraphicsState = static_cast<FRHIGraphicsPipelineStateFallBack*>(GraphicsState);
//	IRHICommandContextPSOFallback::RHISetGraphicsPipelineState(GraphicsState, StencilRef, bApplyAdditionalState);
//	const FGraphicsPipelineStateInitializer& PsoInit = FallbackGraphicsState->Initializer;
//	
//	// Store the PSO's primitive (after since IRHICommandContext::RHISetGraphicsPipelineState sets the BSS)
//	PrimitiveType = PsoInit.PrimitiveType;
	
	if (bApplyAdditionalState)
	{
//		ApplyStaticUniformBuffers(static_cast<FWebGPUVertexShader*>(PsoInit.BoundShaderState.VertexShaderRHI));
//		ApplyStaticUniformBuffers(static_cast<FWebGPUGeometryShader*>(PsoInit.BoundShaderState.GetGeometryShader()));
//		ApplyStaticUniformBuffers(static_cast<FWebGPUPixelShader*>(PsoInit.BoundShaderState.PixelShaderRHI));
	}
	
	// this is just for catching bugs
#if !UE_BUILD_SHIPPING
	for (int i = 0; i < UE_ARRAY_COUNT(WebGPUGlobals.BoundUniformBuffers); i++)
	{
		for (int j = 0; j < UE_ARRAY_COUNT(WebGPUGlobals.BoundUniformBuffers[i]); j++)
		{
			WebGPUGlobals.BoundUniformBuffers[i][j] = nullptr;
		}
	}
#endif
}

FComputePipelineStateRHIRef FWebGPURHI::RHICreateComputePipelineState(const FComputePipelineStateInitializer& Initializer)
{
	return new FRHIComputePipelineState(Initializer.ComputeShader);
}

void FWebGPURHI::RHISetComputePipelineState(FRHIComputePipelineState* ComputeState)
{
	FWebGPUComputeShader* Shader = ResourceCast(ComputeState->GetComputeShader());
//	UE_CALL_ONCE([Shader]()
//	{
//		printf("COmpute shader: %s\n", TCHAR_TO_ANSI(*Shader->HlslSource));
//	});
}
