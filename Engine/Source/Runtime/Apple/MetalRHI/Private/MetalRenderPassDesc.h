// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MetalRenderPassDesc.h: Metal RHI render pass descriptor wrapper definitions.
=============================================================================*/

#pragma once

#include "MetalThirdParty.h"

/**
 * FMetalRenderPassDesc: Zero-overhead wrapper for Metal 3/4 render pass descriptors.
 * Uses tag + union pattern for runtime selection with minimal branch overhead.
 * The branch on bIsMetal4 is well-predicted since it's constant for the entire session.
 */
class FMetalRenderPassDesc
{
private:
	union
	{
		MTL::RenderPassDescriptor* Metal3;
		MTL4::RenderPassDescriptor* Metal4;
	};
	bool bIsMetal4;

public:
	FMetalRenderPassDesc()
		: Metal3(nullptr)
		, bIsMetal4(false)
	{
	}

	static FMetalRenderPassDesc CreateMetal3(MTL::RenderPassDescriptor* Desc)
	{
		FMetalRenderPassDesc Result;
		Result.Metal3 = Desc;
		Result.bIsMetal4 = false;
		return Result;
	}

	static FMetalRenderPassDesc CreateMetal4(MTL4::RenderPassDescriptor* Desc)
	{
		FMetalRenderPassDesc Result;
		Result.Metal4 = Desc;
		Result.bIsMetal4 = true;
		return Result;
	}

	bool IsMetal4() const { return bIsMetal4; }
	bool IsValid() const { return bIsMetal4 ? (Metal4 != nullptr) : (Metal3 != nullptr); }

	MTL::RenderPassDescriptor* GetMetal3() const
	{
		check(!bIsMetal4);
		return Metal3;
	}

	MTL4::RenderPassDescriptor* GetMetal4() const
	{
		check(bIsMetal4);
		return Metal4;
	}

	// Common API accessors - both MTL::RenderPassDescriptor and MTL4::RenderPassDescriptor
	// share the same attachment types and methods for these operations
	MTL::RenderPassColorAttachmentDescriptorArray* GetColorAttachments() const
	{
		return bIsMetal4 ? Metal4->colorAttachments() : Metal3->colorAttachments();
	}

	MTL::RenderPassDepthAttachmentDescriptor* GetDepthAttachment() const
	{
		return bIsMetal4 ? Metal4->depthAttachment() : Metal3->depthAttachment();
	}

	MTL::RenderPassStencilAttachmentDescriptor* GetStencilAttachment() const
	{
		return bIsMetal4 ? Metal4->stencilAttachment() : Metal3->stencilAttachment();
	}

	void SetDepthAttachment(MTL::RenderPassDepthAttachmentDescriptor* Attachment) const
	{
		if (bIsMetal4)
		{
			Metal4->setDepthAttachment(Attachment);
		}
		else
		{
			Metal3->setDepthAttachment(Attachment);
		}
	}

	void SetStencilAttachment(MTL::RenderPassStencilAttachmentDescriptor* Attachment) const
	{
		if (bIsMetal4)
		{
			Metal4->setStencilAttachment(Attachment);
		}
		else
		{
			Metal3->setStencilAttachment(Attachment);
		}
	}

	void SetVisibilityResultBuffer(MTL::Buffer* Buffer) const
	{
		if (bIsMetal4)
		{
			Metal4->setVisibilityResultBuffer(Buffer);
		}
		else
		{
			Metal3->setVisibilityResultBuffer(Buffer);
		}
	}

	void SetRenderTargetArrayLength(NS::UInteger Length) const
	{
		if (bIsMetal4)
		{
			Metal4->setRenderTargetArrayLength(Length);
		}
		else
		{
			Metal3->setRenderTargetArrayLength(Length);
		}
	}

	void SetRenderTargetWidth(NS::UInteger Width) const
	{
		if (bIsMetal4)
		{
			Metal4->setRenderTargetWidth(Width);
		}
		else
		{
			Metal3->setRenderTargetWidth(Width);
		}
	}

	void SetRenderTargetHeight(NS::UInteger Height) const
	{
		if (bIsMetal4)
		{
			Metal4->setRenderTargetHeight(Height);
		}
		else
		{
			Metal3->setRenderTargetHeight(Height);
		}
	}

	void SetDefaultRasterSampleCount(NS::UInteger Count) const
	{
		if (bIsMetal4)
		{
			Metal4->setDefaultRasterSampleCount(Count);
		}
		else
		{
			Metal3->setDefaultRasterSampleCount(Count);
		}
	}

	NS::UInteger GetRenderTargetArrayLength() const
	{
		return bIsMetal4 ? Metal4->renderTargetArrayLength() : Metal3->renderTargetArrayLength();
	}

	NS::String* GetDescription() const
	{
		return bIsMetal4 ? Metal4->description() : Metal3->description();
	}

	void Reset()
	{
		Metal3 = nullptr;
		bIsMetal4 = false;
	}
};
