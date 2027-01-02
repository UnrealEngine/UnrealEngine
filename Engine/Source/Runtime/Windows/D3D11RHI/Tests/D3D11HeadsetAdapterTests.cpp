// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "CoreTypes.h"
#include "DynamicRHI.h"
#include "IHeadMountedDisplayModule.h"
#include "Modules/ModuleManager.h"
#include "RHIGlobals.h"
#include "TestHarness.h"
#include "Windows/WindowsD3D.h"

namespace UE::D3D11RHI::HeadsetAdapterTests
{
	// A headset on an adapter that no machine has, so choosing it fails with or without a GPU
	class FHeadsetModule : public IHeadMountedDisplayModule
	{
	public:
		virtual FString GetModuleKeyName() const override { return TEXT("D3D11HeadsetAdapterTests"); }
		virtual TSharedPtr<IXRTrackingSystem, ESPMode::ThreadSafe> CreateTrackingSystem() override { return nullptr; }

		virtual uint64 GetGraphicsAdapterLuid() override
		{
			++NumAdapterLookups;
			return 0xFEDCBA9876543210ull;
		}

		int32 NumAdapterLookups = 0;
	};
}

// This executable links D3D11RHI without Engine, where the headset decides the adapter too.
// The module keeps the first adapter it finds, so the steps run in this order, in one test case.
TEST_CASE("D3D11RHI::HeadsetAdapter::Lookup", "[D3D11RHI][Headset]")
{
	using namespace UE::D3D11RHI::HeadsetAdapterTests;

	IDynamicRHIModule* const Module = FModuleManager::LoadModulePtr<IDynamicRHIModule>("D3D11RHI");
	REQUIRE(Module != nullptr);

	FHeadsetModule Headset;
	Headset.StartupModule();

	// Only the adapter of the headset will do
	CHECK_FALSE(Module->IsSupported());
	CHECK(Headset.NumAdapterLookups == 1);
	CHECK(GRHIVendorId == 0);

	Headset.ShutdownModule();

	// Without a headset the default adapter is used, if the machine has one
	const bool bHasDefaultAdapter = FWindowsD3D::ChooseD3D11Adapter(0) != 0;
	CHECK(Module->IsSupported() == bHasDefaultAdapter);
	CHECK((GRHIVendorId != 0) == bHasDefaultAdapter);
	CHECK(Headset.NumAdapterLookups == 1);
}

#endif // WITH_LOW_LEVEL_TESTS
