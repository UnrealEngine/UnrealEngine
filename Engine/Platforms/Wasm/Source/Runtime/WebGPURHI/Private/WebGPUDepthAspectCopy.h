// Copyright Epic Games, Inc. All Rights Reserved.
// Depth-stencil aspect copies, for implementations that track texture usage for the whole texture (GWebGPU.bPerAspectUsage
// false): there a pass that writes one aspect of a depth-stencil target may not sample the other aspect of that texture (a
// DepthRead_StencilWrite pass that reads SceneDepth: fog, shadow projection). A draw there samples a copy of the texture made
// before the pass instead. The copy is made only for textures whose draws asked for it, and refreshed only when the sampled
// aspect was written since.

#pragma once

#include "WebGPUContext.h"
#include "WebGPUShaderCode.h"

namespace UE::WebGPU
{
	/** A pass or a copy writes these aspects of a depth-stencil texture: copies of them made before are stale. Executor */
	void NoteDepthStencilWrites(FRHITexture* DepthWritten, FRHITexture* StencilWritten);

	/** Before a pass begins (no pass open on the encoder): when the pass writes one aspect of its depth target and draws asked
	 *  for the other aspect of that texture, brings the texture's copy up to date. Executor */
	void CopyDepthAspectForPass(FRHITexture* DepthWritten, FRHITexture* StencilWritten);

	/** The view of the copy of the aspect a binding samples (the stencil aspect for a stencil-plane view), when the copy holds
	 *  that aspect as it is now. Otherwise false, and the copy is made from the next pass of this kind on. Executor */
	bool DepthAspectCopyView(FWebGPUTexture* Texture, FRHIResource* Bound, const FWebGPUShaderBinding& Binding, bool bStencilView,
		WGPUTextureView& OutView, EWebGPUSampleType& OutType);
}
