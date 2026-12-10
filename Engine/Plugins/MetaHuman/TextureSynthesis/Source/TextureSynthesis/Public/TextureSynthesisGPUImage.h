// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "ImageCore.h"
#include "Math/IntPoint.h"
#include "Misc/NotNull.h"
#include "Templates/Function.h"
#include "Templates/RefCounting.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

#define UE_API TEXTURESYNTHESIS_API

class UTexture;
struct IPooledRenderTarget;

namespace UE::TextureSynthesis
{
/**
 * One output of a texture synthesis result that stays in GPU memory (FTextureSynthesisResult::GPUImages): a pooled 2D
 * texture of one mip, PF_B8G8R8A8 without sRGB, whose bytes are the BGRA8 pixels the output's FImage would hold, encoded
 * in GetGammaSpace. A host shows it by a GPU copy into its own texture and reads it back only when it needs CPU pixels.
 *
 * Immutable once made; share it as TSharedRef<const FTextureSynthesisGPUImage>. The texture is released on the render
 * thread with the last reference, so a result that a newer one replaces keeps no GPU memory once the host drops it.
 */
class FTextureSynthesisGPUImage final : public TSharedFromThis<FTextureSynthesisGPUImage>
{
public:
	/** InTexture must be as described above; a model kind makes it, any thread. */
	UE_API FTextureSynthesisGPUImage(TRefCountPtr<IPooledRenderTarget> InTexture, EGammaSpace InGammaSpace);
	UE_API ~FTextureSynthesisGPUImage();
	UE_NONCOPYABLE(FTextureSynthesisGPUImage)

	FIntPoint GetSize() const
	{
		return Size;
	}

	EGammaSpace GetGammaSpace() const
	{
		return GammaSpace;
	}

	/** The format of the pixels ReadBackAsync gives. */
	static constexpr ERawImageFormat::Type GetFormat()
	{
		return ERawImageFormat::BGRA8;
	}

	/**
	 * Enqueues a GPU copy into the RHI texture of InTexture, whose resource must exist and have this size and
	 * PF_B8G8R8A8, with or without sRGB: the bytes are copied as they are. Render commands enqueued later (a bake, a draw)
	 * see the pixels; the CPU data of InTexture is not written. False, enqueuing nothing, when InTexture has no resource
	 * or another size or format. Game thread.
	 */
	UE_API bool EnqueueCopyTo(TNotNull<UTexture*> InTexture) const;

	/**
	 * Calls InOnReadBack on the game thread with the pixels on the CPU, an empty image when the readback failed (logged).
	 * The first call starts the one readback of this image (a task waits for the GPU; the game thread does not); later
	 * calls share it, and once it is done they call InOnReadBack at once. Without a rendering thread the readback runs in
	 * the first call. Game thread.
	 */
	UE_API void ReadBackAsync(TFunction<void(const FImage&)> InOnReadBack) const;

	/**
	 * The pixels on the CPU, read back now if no readback is done yet: the game thread waits for the GPU. An empty image
	 * when the readback failed (logged). A readback that ReadBackAsync started and that is still running completes with
	 * these pixels, so its callbacks run here. For a host that cannot wait, such as one releasing its session. Game thread.
	 */
	UE_API const FImage& ReadBackNow() const;

	/** The pixels once the readback is done; null before. Game thread. */
	UE_API const FImage* GetReadBackImage() const;

	/** Whether ReadBackAsync was called. */
	UE_API bool IsReadBackStarted() const;

	/** The readbacks ReadBackAsync started in the process, for logs and tests. */
	UE_API static int32 GetNumReadbacksStarted();

	/** The pooled texture, for a model kind's own passes. Render thread. */
	const TRefCountPtr<IPooledRenderTarget>& GetPooledTexture() const
	{
		return Texture;
	}

private:
	TRefCountPtr<IPooledRenderTarget> Texture;
	FIntPoint Size = FIntPoint::ZeroValue;
	EGammaSpace GammaSpace = EGammaSpace::sRGB;
	struct FReadBackState;
	mutable TSharedPtr<FReadBackState> ReadBack;
};
}

#undef UE_API
