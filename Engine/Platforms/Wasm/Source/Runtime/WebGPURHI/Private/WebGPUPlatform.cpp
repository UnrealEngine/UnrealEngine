// Copyright Epic Games, Inc. All Rights Reserved.

#include "WebGPUPlatform.h"
#include "WebGPURHI.h"

#include <webgpu/webgpu_cpp.h>

wgpu::Surface FWebGPUPlatform::CreateSurface(wgpu::Instance Instance, void* WindowHandle, const TCHAR* Name)
{
	wgpu::SurfaceDescriptor SurfaceDescriptor = {};

#if PLATFORM_WASM
	wgpu::EmscriptenSurfaceSourceCanvasHTMLSelector SurfaceSource = {};
	auto CanvasStr = StringCast<ANSICHAR>(Name ? Name : TEXT("#canvas"));
	SurfaceSource.selector = wgpu::StringView(CanvasStr.Get());
	SurfaceDescriptor.nextInChain = reinterpret_cast<wgpu::EmscriptenSurfaceSourceCanvasHTMLSelector*>(&SurfaceSource);

#elif PLATFORM_WINDOWS
	static wgpu::SurfaceSourceWindowsHWND SurfaceSource = {};
	SurfaceSource.hinstance = hInstance;
	SurfaceSource.hwnd = static_cast<void*>(WindowHandle);
	SurfaceDescriptor.nextInChain = reinterpret_cast<wgpu::SurfaceSourceWindowsHWND*>(&SurfaceSource);
#endif
	
	auto LabelStr = StringCast<ANSICHAR>(Name ? Name : TEXT("DefaultWebGPUSurface"));
	SurfaceDescriptor.label = wgpu::StringView(LabelStr.Get());
	wgpu::Surface Surface = Instance.CreateSurface(&SurfaceDescriptor);
	check(Surface);

	return Surface;
}
