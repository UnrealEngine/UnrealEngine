// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Shaders/MetalIoStoreShaderCodeArchive.h"
#include "MetalRHIPrivate.h"
#include "MetalShaderTypes.h"
#include "Misc/CoreDelegatesInternal.h"
#if METAL_RHI_RAYTRACING
#include "Shaders/Types/MetalRayShader.h"
#endif

FMetalIoStoreShaderCodeArchive::FMetalIoStoreShaderCodeArchive(EShaderPlatform InPlatform, const FString& InLibraryName, FIoDispatcher& InIoDispatcher)
	: FIoStoreShaderCodeArchive(InPlatform, InLibraryName, InIoDispatcher)
{
}

void FMetalIoStoreShaderCodeArchive::ForEachShaderObjects(FRHIShader* Shader, TFunctionRef<void(const TSharedRef<FMetalShaderObjects>&)> Visitor)
{
	switch (Shader->GetFrequency())
	{
	case SF_Vertex:        Visitor(static_cast<FMetalVertexShader*>(Shader)->Objects); break;
	case SF_Pixel:         Visitor(static_cast<FMetalPixelShader*>(Shader)->Objects); break;
	case SF_Compute:       Visitor(static_cast<FMetalComputeShader*>(Shader)->Objects); break;
#if PLATFORM_SUPPORTS_GEOMETRY_SHADERS
	case SF_Geometry:      Visitor(static_cast<FMetalGeometryShader*>(Shader)->Objects); break;
#endif
#if PLATFORM_SUPPORTS_MESH_SHADERS
	case SF_Mesh:          Visitor(static_cast<FMetalMeshShader*>(Shader)->Objects); break;
	case SF_Amplification: Visitor(static_cast<FMetalAmplificationShader*>(Shader)->Objects); break;
#endif
#if METAL_RHI_RAYTRACING
	case SF_RayGen:
	case SF_RayMiss:
	case SF_RayHitGroup:
	case SF_RayCallable:   static_cast<FMetalRayShader*>(Shader)->ForEachShaderObjects(Visitor); break;
#endif
	default: break;
	}
}

TRefCountPtr<FRHIShader> FMetalIoStoreShaderCodeArchive::CreateShader(int32 Index, bool bRequired)
{
	TRefCountPtr<FRHIShader> Shader = FIoStoreShaderCodeArchive::CreateShader(Index, bRequired);
	if (Shader)
	{
		ForEachShaderObjects(Shader.GetReference(), [this](const TSharedRef<FMetalShaderObjects>& Objects)
		{
			CreatedShaderObjects.Enqueue(Objects);
		});
	}
	return Shader;
}

void FMetalIoStoreShaderCodeArchive::WaitForPendingDispatchDataDestructors()
{
	if (PendingDispatchDataDestructorCount.load(std::memory_order_acquire) > 0)
	{
		constexpr double TimeoutSeconds = 5.0;
		const double StartTime = FPlatformTime::Seconds();
		const UE::FMonotonicTimePoint Deadline = UE::FMonotonicTimePoint::Now() + UE::FMonotonicTimeSpan::FromSeconds(TimeoutSeconds);

		while (PendingDispatchDataDestructorCount.load(std::memory_order_acquire) > 0)
		{
			UE::FEventCountToken Token = DispatchDataDestructorEvent.PrepareWait();
			if (PendingDispatchDataDestructorCount.load(std::memory_order_acquire) > 0)
			{
				const bool bNotified = DispatchDataDestructorEvent.WaitUntil(Token, Deadline);
				if (!bNotified)
				{
					UE_LOGF(LogMetal, Warning, "Shader library '%ls' teardown: timed out after %.2f ms waiting for %d Metal shader buffer(s) still held by GCD to be released. Note: Xcode GPU Frame Capture & Metal Validation may hold an additional references to the MTLLibrary, preventing it from being released.",
						*GetName(), (FPlatformTime::Seconds() - StartTime) * 1000.0, PendingDispatchDataDestructorCount.load());
					break;
				}
			}
		}

		UE_LOGF(LogMetal, Display, "Shader library '%ls' teardown: waited %.2f ms for Metal shader buffers held by GCD to be released.",
			*GetName(), (FPlatformTime::Seconds() - StartTime) * 1000.0);
	}
}

void FMetalIoStoreShaderCodeArchive::OnShaderGroupDataOwnerCreated()
{
	PendingDispatchDataDestructorCount.fetch_add(1, std::memory_order_acq_rel);
}

void FMetalIoStoreShaderCodeArchive::OnShaderGroupDataOwnerReleased()
{
	PendingDispatchDataDestructorCount.fetch_sub(1, std::memory_order_acq_rel);
	DispatchDataDestructorEvent.Notify();
}

void FMetalIoStoreShaderCodeArchive::ReleaseMetalObjectsAndWait()
{
	{
		TWeakPtr<FMetalShaderObjects> WeakObjects;
		while (CreatedShaderObjects.Dequeue(WeakObjects))
		{
			if (const TSharedPtr<FMetalShaderObjects> Objects = WeakObjects.Pin())
			{
				Objects->Release();
			}
		}
	}
	WaitForPendingDispatchDataDestructors();
}

void FMetalIoStoreShaderCodeArchive::OnCloseShaderCode()
{
	FIoStoreShaderCodeArchive::OnCloseShaderCode();
	// With pins, shaders are still created and used after close and need their MTLLibrary for MTLFunctions; released in Teardown
	if (!FCoreInternalDelegates::AreIoChunkPinsEnabled())
	{
		ReleaseMetalObjectsAndWait();
	}
}

void FMetalIoStoreShaderCodeArchive::Teardown()
{
	ReleaseMetalObjectsAndWait();
	FIoStoreShaderCodeArchive::Teardown();
}
