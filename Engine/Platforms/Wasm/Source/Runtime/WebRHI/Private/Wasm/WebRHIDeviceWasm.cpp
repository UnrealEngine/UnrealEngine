// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WebRHIDevice.h"
#include "WebRHIShaders.h"
#include "Wasm/WebRHIBrowserDevice.h"
#include <emscripten/console.h>
#include <emscripten/proxying.h>
#include <emscripten/threading.h>
#include <pthread.h>
#include <cstdlib>

// The device and the canvas live on the browser's main thread, the executor; the engine's threads reach it through the proxying queue.
namespace UE::WebRHI
{
	static FWebRHIDevice GBrowserDevice;
	static pthread_mutex_t GDeviceMutex = PTHREAD_MUTEX_INITIALIZER;
	static pthread_cond_t GDeviceReady = PTHREAD_COND_INITIALIZER;
	static bool bDeviceReady = false;
	static bool bDeviceRequested = false;
	static void (*GOnBrowserDeviceReady)() = nullptr;
	static pthread_t GReadyThread;

	static void RunOnReady(void*)
	{
		GOnBrowserDeviceReady();
	}

	[[noreturn]] static void FailNoDevice(const TCHAR* What, int32 Status, WGPUStringView Message)
	{
		const FString Line = FString::Printf(TEXT("WebRHI: %s failed (%d): %s"), What, Status, *ToString(Message));
		emscripten_err(TCHAR_TO_UTF8(*Line));
		UE_LOGF(LogWebRHI, Fatal, "%ls", *Line);
		abort();
	}

	static void OnBrowserRequestDevice(WGPURequestDeviceStatus Status, WGPUDevice Device, WGPUStringView Message, void* UserData1, void* UserData2)
	{
		if (Status != WGPURequestDeviceStatus_Success || !Device)
		{
			FailNoDevice(TEXT("requestDevice"), int32(Status), Message);
		}

		GBrowserDevice.Device = Device;
		CompleteDevice(GBrowserDevice);

		pthread_mutex_lock(&GDeviceMutex);
		bDeviceReady = true;
		pthread_cond_broadcast(&GDeviceReady);
		pthread_mutex_unlock(&GDeviceMutex);

		if (GOnBrowserDeviceReady && !emscripten_proxy_async(emscripten_proxy_get_system_queue(), GReadyThread, &RunOnReady, nullptr))
		{
			UE_LOGF(LogWebRHI, Fatal, "WebRHI: the device-ready callback could not be queued");
		}
	}

	static void OnBrowserRequestAdapter(WGPURequestAdapterStatus Status, WGPUAdapter Adapter, WGPUStringView Message, void* UserData1, void* UserData2)
	{
		if (Status != WGPURequestAdapterStatus_Success || !Adapter)
		{
			FailNoDevice(TEXT("requestAdapter"), int32(Status), Message);
		}

		GBrowserDevice.Adapter = Adapter;

		static FDeviceRequest Request;
		MakeDeviceRequest(Adapter, Request);
		WGPURequestDeviceCallbackInfo DeviceCallback = WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT;
		DeviceCallback.mode = WGPUCallbackMode_AllowSpontaneous;
		DeviceCallback.callback = &OnBrowserRequestDevice;
		wgpuAdapterRequestDevice(Adapter, &Request.Descriptor, DeviceCallback);
	}

	static void RequestOnMainThread(void*)
	{
		FTaskTagScope::SetTagNone();
		GBrowserDevice.Instance = wgpuCreateInstance(nullptr);
		if (!GBrowserDevice.Instance)
		{
			UE_LOGF(LogWebRHI, Fatal, "wgpuCreateInstance failed");
		}

		WGPURequestAdapterOptions AdapterOptions = WGPU_REQUEST_ADAPTER_OPTIONS_INIT;
		AdapterOptions.powerPreference = WGPUPowerPreference_HighPerformance;
		WGPURequestAdapterCallbackInfo AdapterCallback = WGPU_REQUEST_ADAPTER_CALLBACK_INFO_INIT;
		AdapterCallback.mode = WGPUCallbackMode_AllowSpontaneous;
		AdapterCallback.callback = &OnBrowserRequestAdapter;
		wgpuInstanceRequestAdapter(GBrowserDevice.Instance, &AdapterOptions, AdapterCallback);
	}

	static void RequestDevice()
	{
		checkf(!emscripten_is_main_runtime_thread(), TEXT("WebRHI: the engine must run off the browser's main thread (PROXY_TO_PTHREAD)"));
		if (bDeviceRequested)
		{
			return;
		}

		bDeviceRequested = true;
		if (!emscripten_proxy_async(emscripten_proxy_get_system_queue(), emscripten_main_runtime_thread_id(), &RequestOnMainThread, nullptr))
		{
			UE_LOGF(LogWebRHI, Fatal, "WebRHI: the device request could not be queued to the browser's main thread");
		}
	}

	void BeginCreateBrowserDevice(void (*OnReady)())
	{
		GOnBrowserDeviceReady = OnReady;
		GReadyThread = pthread_self();
		RequestDevice();
	}

	FWebRHIDevice CreateDevice()
	{
		RequestDevice();
		pthread_mutex_lock(&GDeviceMutex);
		while (!bDeviceReady)
		{
			pthread_cond_wait(&GDeviceReady, &GDeviceMutex);
		}
		pthread_mutex_unlock(&GDeviceMutex);
		return GBrowserDevice;
	}

	WGPUSurface CreateSurface(WGPUInstance Instance, void* WindowHandle)
	{
		WGPUEmscriptenSurfaceSourceCanvasHTMLSelector Source = WGPU_EMSCRIPTEN_SURFACE_SOURCE_CANVAS_HTML_SELECTOR_INIT;
		Source.selector = { "#canvas", WGPU_STRLEN };

		WGPUSurfaceDescriptor Descriptor = WGPU_SURFACE_DESCRIPTOR_INIT;
		Descriptor.nextInChain = &Source.chain;
		return wgpuInstanceCreateSurface(Instance, &Descriptor);
	}

	void PresentSurface(WGPUSurface Surface)
	{
		// The browser presents the canvas when the main thread returns to its event loop.
	}

	void WaitForFuture(WGPUInstance Instance, WGPUFuture Future)
	{
		checkf(false, TEXT("WebRHI: the browser's main thread cannot block on a WebGPU future"));
	}
}
