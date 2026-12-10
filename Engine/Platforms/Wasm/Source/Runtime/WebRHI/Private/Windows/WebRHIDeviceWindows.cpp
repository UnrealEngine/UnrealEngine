// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WebRHIDevice.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTLS.h"
#include "Hash/CityHash.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/Archive.h"
#include "Templates/UniquePtr.h"
#include "Windows/WindowsHWrapper.h"

namespace UE::WebRHI
{
	static void OnRequestAdapter(WGPURequestAdapterStatus Status, WGPUAdapter Adapter, WGPUStringView Message, void* UserData1, void* UserData2)
	{
		if (Status != WGPURequestAdapterStatus_Success)
		{
			UE_LOGF(LogWebRHI, Fatal, "requestAdapter failed (%d): %ls", int32(Status), *ToString(Message));
		}

		*static_cast<WGPUAdapter*>(UserData1) = Adapter;
	}

	static void OnRequestDevice(WGPURequestDeviceStatus Status, WGPUDevice Device, WGPUStringView Message, void* UserData1, void* UserData2)
	{
		if (Status != WGPURequestDeviceStatus_Success)
		{
			UE_LOGF(LogWebRHI, Fatal, "requestDevice failed (%d): %ls", int32(Status), *ToString(Message));
		}

		*static_cast<WGPUDevice*>(UserData1) = Device;
	}

	// Dawn's blob cache (compiled pipelines among them), one file per key under the project's Saved folder. The folder is named for
	// the adapter, its driver and the Dawn library, so entries from another driver or Dawn build are never read; a file whose key
	// does not match, or that is cut short, reads as a miss.
	struct FPipelineCacheStore
	{
		FString Directory;
		std::atomic<uint32> Hits = 0;
		std::atomic<uint32> Misses = 0;
		std::atomic<uint32> Stores = 0;

		FString GetPath(const uint8_t* Key, size_t KeySize) const
		{
			return Directory / FString::Printf(TEXT("%016llx.bin"), CityHash64(reinterpret_cast<const char*>(Key), KeySize));
		}

		void LogProgress(uint32 Count)
		{
			UE_CLOGF(Count % 256 == 0, LogWebRHI, Log, "Dawn pipeline cache: %u hits, %u misses, %u stores", uint32(Hits), uint32(Misses), uint32(Stores));
		}
	};
	static constexpr uint32 PipelineCacheMagic = 0x43505258;
	static FPipelineCacheStore GPipelineCache;

	static size_t LoadPipelineCacheData(size_t KeySize, const uint8_t* Key, size_t ValueSize, uint8_t* Value, void* UserData, void*)
	{
		FPipelineCacheStore& Store = *static_cast<FPipelineCacheStore*>(UserData);
		const TUniquePtr<FArchive> Reader(IFileManager::Get().CreateFileReader(*Store.GetPath(Key, KeySize), FILEREAD_Silent));
		uint32 Header[3] = {};
		const int64 HeaderSize = sizeof(Header);
		TArray<uint8> FileKey;
		bool bIsEntry = Reader && Reader->TotalSize() >= HeaderSize + int64(KeySize);
		if (bIsEntry)
		{
			Reader->Serialize(Header, HeaderSize);
			FileKey.SetNumUninitialized(int64(KeySize));
			Reader->Serialize(FileKey.GetData(), int64(KeySize));
			bIsEntry = !Reader->IsError() && Header[0] == PipelineCacheMagic && Header[1] == uint32(KeySize)
				&& Reader->TotalSize() == HeaderSize + int64(KeySize) + int64(Header[2]) && FMemory::Memcmp(FileKey.GetData(), Key, KeySize) == 0;
		}

		if (!bIsEntry)
		{
			if (!Value)
			{
				Store.LogProgress(++Store.Misses);
			}
			return 0;
		}

		const size_t Size = size_t(Header[2]);
		if (!Value)
		{
			return Size;
		}

		if (ValueSize < Size)
		{
			return 0;
		}

		Reader->Serialize(Value, int64(Size));
		if (Reader->IsError())
		{
			return 0;
		}

		Store.LogProgress(++Store.Hits);
		return Size;
	}

	static void StorePipelineCacheData(size_t KeySize, const uint8_t* Key, size_t ValueSize, const uint8_t* Value, void* UserData, void*)
	{
		FPipelineCacheStore& Store = *static_cast<FPipelineCacheStore*>(UserData);
		TArray<uint8> File;
		const uint32 Header[3] = { PipelineCacheMagic, uint32(KeySize), uint32(ValueSize) };
		File.Reserve(int64(sizeof(Header) + KeySize + ValueSize));
		File.Append(reinterpret_cast<const uint8*>(Header), sizeof(Header));
		File.Append(Key, int64(KeySize));
		File.Append(Value, int64(ValueSize));
		const FString Path = Store.GetPath(Key, KeySize);
		const FString Temp = Path + FString::Printf(TEXT(".%u.tmp"), FPlatformTLS::GetCurrentThreadId());
		if (FFileHelper::SaveArrayToFile(File, *Temp) && IFileManager::Get().Move(*Path, *Temp, true, true, false, true))
		{
			Store.LogProgress(++Store.Stores);
		}
		else
		{
			IFileManager::Get().Delete(*Temp, false, false, true);
		}
	}

	static FString GetEngineDxcDir()
	{
		return FPaths::EngineDir() / TEXT("Binaries/ThirdParty/ShaderConductor/Win64");
	}

	// Dawn compiles with the engine's DXC. Dawn loads dxcompiler.dll and DXC loads dxil.dll by name, so both are loaded from
	// the engine's folder first; a name that is already loaded binds to that module.
	static void LoadEngineDxc()
	{
		for (const TCHAR* Library : { TEXT("dxil.dll"), TEXT("dxcompiler.dll") })
		{
			const FString Path = FPaths::ConvertRelativePathToFull(GetEngineDxcDir() / Library);
			if (!FPlatformProcess::GetDllHandle(*Path))
			{
				UE_LOGF(LogWebRHI, Warning, "WebRHI: could not load %ls; Dawn falls back to FXC", *Path);
			}
		}
	}

	static FString MakePipelineCacheIsolationKey(WGPUAdapter Adapter)
	{
		WGPUAdapterInfo Info = WGPU_ADAPTER_INFO_INIT;
		verify(wgpuAdapterGetInfo(Adapter, &Info) == WGPUStatus_Success);
		// The sizes and time stamps of Dawn and the shader compiler it loads stand for their revisions
		FString Key = FString::Printf(TEXT("%x-%x-%d-%s-%s"), Info.vendorID, Info.deviceID, int32(Info.backendType), *ToString(Info.device), *ToString(Info.description));
		for (const FString& Path : { FPaths::Combine(FPlatformProcess::BaseDir(), TEXT("webgpu_dawn.dll")), GetEngineDxcDir() / TEXT("dxcompiler.dll") })
		{
			Key += FString::Printf(TEXT("-%llx-%llx"), IFileManager::Get().FileSize(*Path), IFileManager::Get().GetTimeStamp(*Path).GetTicks());
		}
		wgpuAdapterInfoFreeMembers(Info);
		return Key;
	}

	void WaitForFuture(WGPUInstance Instance, WGPUFuture Future)
	{
		WGPUFutureWaitInfo WaitInfo = WGPU_FUTURE_WAIT_INFO_INIT;
		WaitInfo.future = Future;
		const WGPUWaitStatus Status = wgpuInstanceWaitAny(Instance, 1, &WaitInfo, UINT64_MAX);
		if (Status != WGPUWaitStatus_Success || !WaitInfo.completed)
		{
			UE_LOGF(LogWebRHI, Fatal, "wgpuInstanceWaitAny failed (%d)", int32(Status));
		}
	}

	FWebRHIDevice CreateDevice()
	{
		FWebRHIDevice Result;

		LoadEngineDxc();

		WGPUInstanceFeatureName InstanceFeatures[] = { WGPUInstanceFeatureName_TimedWaitAny };
		WGPUInstanceDescriptor InstanceDescriptor = WGPU_INSTANCE_DESCRIPTOR_INIT;
		InstanceDescriptor.requiredFeatureCount = UE_ARRAY_COUNT(InstanceFeatures);
		InstanceDescriptor.requiredFeatures = InstanceFeatures;
		Result.Instance = wgpuCreateInstance(&InstanceDescriptor);
		if (!Result.Instance)
		{
			UE_LOGF(LogWebRHI, Fatal, "wgpuCreateInstance failed");
		}

		WGPURequestAdapterOptions AdapterOptions = WGPU_REQUEST_ADAPTER_OPTIONS_INIT;
		AdapterOptions.powerPreference = WGPUPowerPreference_HighPerformance;
		WGPURequestAdapterCallbackInfo AdapterCallback = WGPU_REQUEST_ADAPTER_CALLBACK_INFO_INIT;
		AdapterCallback.mode = WGPUCallbackMode_WaitAnyOnly;
		AdapterCallback.callback = &OnRequestAdapter;
		AdapterCallback.userdata1 = &Result.Adapter;
		WaitForFuture(Result.Instance, wgpuInstanceRequestAdapter(Result.Instance, &AdapterOptions, AdapterCallback));

		FDeviceRequest Request;
		MakeDeviceRequest(Result.Adapter, Request);

		const FString IsolationKey = MakePipelineCacheIsolationKey(Result.Adapter);
		const FTCHARToUTF8 IsolationKeyUtf8(*IsolationKey);
		const FString CacheRoot = FPaths::ProjectSavedDir() / TEXT("WebRHI") / TEXT("PipelineCache");
		const FString CacheName = FString::Printf(TEXT("%016llx"), CityHash64(IsolationKeyUtf8.Get(), IsolationKeyUtf8.Length()));
		TArray<FString> CacheNames;
		const bool bShouldFindFiles = false;
		const bool bShouldFindDirectories = true;
		IFileManager::Get().FindFiles(CacheNames, *(CacheRoot / TEXT("*")), bShouldFindFiles, bShouldFindDirectories);
		for (const FString& StaleName : CacheNames)
		{
			const FString StalePath = CacheRoot / StaleName;
			const bool bIsLink = FPlatformFileManager::Get().GetPlatformFile().IsSymlink(*StalePath) == ESymlinkResult::Symlink;
			if (StaleName == CacheName || bIsLink)
			{
				continue;
			}

			TArray<FString> StaleFiles;
			const bool bShouldFindStaleFiles = true;
			const bool bShouldFindStaleDirectories = false;
			IFileManager::Get().FindFiles(StaleFiles, *(StalePath / TEXT("*")), bShouldFindStaleFiles, bShouldFindStaleDirectories);
			for (const FString& StaleFile : StaleFiles)
			{
				IFileManager::Get().Delete(*(StalePath / StaleFile));
			}

			const bool bShouldRequireExists = false;
			const bool bShouldDeleteTree = false;
			IFileManager::Get().DeleteDirectory(*StalePath, bShouldRequireExists, bShouldDeleteTree);
		}

		GPipelineCache.Directory = CacheRoot / CacheName;
		IFileManager::Get().MakeDirectory(*GPipelineCache.Directory, true);
		UE_LOGF(LogWebRHI, Log, "Dawn pipeline cache: %ls (%ls)", *FPaths::ConvertRelativePathToFull(GPipelineCache.Directory), *IsolationKey);
		WGPUDawnCacheDeviceDescriptor CacheDescriptor = WGPU_DAWN_CACHE_DEVICE_DESCRIPTOR_INIT;
		CacheDescriptor.isolationKey = { IsolationKeyUtf8.Get(), size_t(IsolationKeyUtf8.Length()) };
		CacheDescriptor.dawnLoadCacheDataCallbackInfo.callback = &LoadPipelineCacheData;
		CacheDescriptor.dawnLoadCacheDataCallbackInfo.userdata1 = &GPipelineCache;
		CacheDescriptor.dawnStoreCacheDataCallbackInfo.callback = &StorePipelineCacheData;
		CacheDescriptor.dawnStoreCacheDataCallbackInfo.userdata1 = &GPipelineCache;
		CacheDescriptor.chain.next = Request.Descriptor.nextInChain;
		Request.Descriptor.nextInChain = &CacheDescriptor.chain;
		WGPURequestDeviceCallbackInfo DeviceCallback = WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT;
		DeviceCallback.mode = WGPUCallbackMode_WaitAnyOnly;
		DeviceCallback.callback = &OnRequestDevice;
		DeviceCallback.userdata1 = &Result.Device;
		WaitForFuture(Result.Instance, wgpuAdapterRequestDevice(Result.Adapter, &Request.Descriptor, DeviceCallback));

		CompleteDevice(Result);
		return Result;
	}

	WGPUSurface CreateSurface(WGPUInstance Instance, void* WindowHandle)
	{
		WGPUSurfaceSourceWindowsHWND Source = WGPU_SURFACE_SOURCE_WINDOWS_HWND_INIT;
		Source.hinstance = GetModuleHandleW(nullptr);
		Source.hwnd = WindowHandle;

		WGPUSurfaceDescriptor Descriptor = WGPU_SURFACE_DESCRIPTOR_INIT;
		Descriptor.nextInChain = &Source.chain;
		return wgpuInstanceCreateSurface(Instance, &Descriptor);
	}

	void PresentSurface(WGPUSurface Surface)
	{
		const WGPUStatus Status = wgpuSurfacePresent(Surface);
		checkf(Status == WGPUStatus_Success, TEXT("WebRHI: wgpuSurfacePresent failed (%d)"), int32(Status));
	}
}
