// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"
#include "Templates/RefCounting.h"

struct IPooledRenderTarget;

namespace UE::TextureSynthesis::GPUImagePrivate
{
/** Waits up to InTimeoutSeconds for the readbacks of GPU images that still run; the module's shutdown calls it. */
void WaitForReadbacks(double InTimeoutSeconds);

/** Releases InTexture on the render thread; nothing for a null one. */
void ReleaseOnRenderThread(TRefCountPtr<IPooledRenderTarget>&& InTexture);
}
