// Copyright Epic Games, Inc. All Rights Reserved.
// Depth-stencil aspect copies, for implementations that track texture usage for the whole texture (GWebGPU.bPerAspectUsage
// false): there a pass that writes one aspect of a depth-stencil target may not sample the other aspect of that texture (a
// DepthRead_StencilWrite pass that reads SceneDepth: fog, shadow projection). A draw there samples a copy of the texture made
// before the pass instead. The copy is made only for textures whose draws asked for it, and refreshed only when the sampled
// aspect was written since.
//
// The copy has a second user, on every implementation: a depth target attached writable only because read-only depth fails
// (GWebGPU.bWritableDepthAttachments; the texture's bForcedWritableDepth, set by every RHI pass that attaches it as depth and
// read only while that pass is open). Its draws sample the copy of whichever aspect they asked for. The pass writes no depth;
// it writes stencil only when it is DepthRead_StencilWrite (bForcedPassWritesStencil), and those writes still count, so then
// only the depth in the copy is current and stencil views bind the stand-in. The depth copy is made at every forced pass's
// begin when it is stale (at most one copy per depth write); the stencil copy once a draw has asked for it, or in kept-work
// scopes and passes whose draws must not be skipped. Not covered: a multisampled forced target (no copy is made at more than
// one sample; its sampling binds the stand-in).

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
