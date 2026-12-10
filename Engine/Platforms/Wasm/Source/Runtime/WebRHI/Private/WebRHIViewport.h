// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "WebRHIResources.h"

// Executor-side swap chain. Frames render into BackTexture; Present copies it into the surface's texture, which in the browser
// lives only until the current task returns, so it is acquired, written and submitted in one task.
struct FWebGpuViewport : public TRefCountingMixin<FWebGpuViewport>
{
	const FWebRHIDevice* Device = nullptr;
	WGPUSurface Surface = nullptr;
	WGPUTextureFormat Format = WGPUTextureFormat_Undefined;
	WGPUPresentMode PresentMode = WGPUPresentMode_Fifo;
	WGPUPresentMode UnlockedPresentMode = WGPUPresentMode_Fifo;
	uint32 SizeX = 0;
	uint32 SizeY = 0;
	WGPUTexture BackTexture = nullptr;
	WGPUTextureView BackView = nullptr;

	~FWebGpuViewport();

	WGPUTextureFormat GetFormat() const { return Format; }
	void ConfigureSurface();
	void Configure();
	WGPUTextureView AcquireBackBufferView() const { return BackView; }

	/** Acquires the surface texture and records the back buffer copy into Encoder. Returns false, recording nothing, when the surface has no texture. */
	bool EncodePresent(WGPUCommandEncoder Encoder, bool bIsLockedToVsync, WGPUSurfaceTexture& OutSurfaceTexture);

	/** Presents and releases a surface texture from EncodePresent, once the encoder holding its copy has been submitted. */
	void FinishPresent(WGPUSurfaceTexture& SurfaceTexture);
	void ReleaseBackTexture();
};

class FWebRHIViewport final : public FRHIViewport
{
public:
	FWebRHIViewport(const FWebRHIDevice& InDevice, const FRHIViewportCreateDesc& CreateDesc);
	virtual ~FWebRHIViewport() override;

	virtual void* GetNativeSwapChain() const override { return Gpu->Surface; }

	void Reconfigure(const FRHIViewportDesc& NewDesc);
	void SetClearColor(const FLinearColor& Color);

	FWebRHITexture* GetBackBuffer() const { return BackBuffer; }
	FWebGpuViewport* GetGpu() const { return Gpu.GetReference(); }

private:
	void CreateBackBuffer();

	// Shared with the back buffer textures, which can outlive this viewport; the last reference is dropped on the executor
	TRefCountPtr<FWebGpuViewport> Gpu;
	EPixelFormat PixelFormat = PF_Unknown;
	uint32 SizeX = 0;
	uint32 SizeY = 0;
	FClearValueBinding ClearValue;
	TRefCountPtr<FWebRHITexture> BackBuffer;
};

namespace UE::WebRHI
{
	// Executor: time blocked acquiring surface textures, for the frame stats
	inline uint64 GSurfaceAcquireCycles = 0;
}
