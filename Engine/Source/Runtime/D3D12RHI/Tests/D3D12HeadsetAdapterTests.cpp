// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Only Windows lets a headset decide the adapter
#if WITH_LOW_LEVEL_TESTS && PLATFORM_WINDOWS

#include "CoreTypes.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DynamicRHI.h"
#include "IHeadMountedDisplayModule.h"
#include "Misc/ConfigCacheIni.h"
#include "Modules/ModuleManager.h"
#include "RHIGlobals.h"
#include "TestHarness.h"
#include "Windows/WindowsD3D.h"

namespace UE::D3D12RHI::HeadsetAdapterTests
{
	// A headset on an adapter that no machine has, so choosing it fails with or without a GPU
	class FHeadsetModule : public IHeadMountedDisplayModule
	{
	public:
		virtual FString GetModuleKeyName() const override { return TEXT("D3D12HeadsetAdapterTests"); }
		virtual TSharedPtr<IXRTrackingSystem, ESPMode::ThreadSafe> CreateTrackingSystem() override { return nullptr; }

		virtual uint64 GetGraphicsAdapterLuid() override
		{
			++NumAdapterLookups;
			return 0xFEDCBA9876543210ull;
		}

		int32 NumAdapterLookups = 0;
	};
}

// This executable links D3D12RHI without Engine, where the headset decides the adapter too.
// The module keeps the first adapter it finds, so the steps run in this order, in one test case.
TEST_CASE("D3D12RHI::HeadsetAdapter::Lookup", "[D3D12RHI][Headset]")
{
	using namespace UE::D3D12RHI::HeadsetAdapterTests;

	// The module checks the shader platforms of each adapter it can use
	FConfigCacheIni::InitializeConfigSystem();
	FGenericDataDrivenShaderPlatformInfo::Initialize();

	IDynamicRHIModule* const Module = FModuleManager::LoadModulePtr<IDynamicRHIModule>("D3D12RHI");
	REQUIRE(Module != nullptr);

	FHeadsetModule Headset;
	Headset.StartupModule();

	// Only the adapter of the headset will do
	CHECK_FALSE(Module->IsSupported());
	CHECK(Headset.NumAdapterLookups == 1);
	CHECK(GRHIVendorId == 0);

	Headset.ShutdownModule();

	// Without a headset the default adapter is used, if the machine has one. It may still lack a feature level, so only look at the choice.
	Module->IsSupported();
	CHECK((GRHIVendorId != 0) == (FWindowsD3D::ChooseD3D12Adapter(0) != 0));
	CHECK(Headset.NumAdapterLookups == 1);

	// The devices made to look at the adapters can't outlive the D3D12 DLLs
	FWindowsD3D::ReleaseCachedAdapterDevices();
}

#endif // WITH_LOW_LEVEL_TESTS && PLATFORM_WINDOWS
