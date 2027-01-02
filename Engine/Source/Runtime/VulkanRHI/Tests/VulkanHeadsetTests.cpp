// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "Async/TaskGraphInterfaces.h"
#include "CoreTypes.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DynamicRHI.h"
#include "IHeadMountedDisplayModule.h"
#include "IHeadMountedDisplayVulkanExtensions.h"
#include "Misc/ConfigCacheIni.h"
#include "Modules/ModuleManager.h"
#include "RHI.h"
#include "RHICommandList.h"
#include "TestHarness.h"

namespace UE::VulkanRHI::HeadsetTests
{
	class FHeadsetModule : public IHeadMountedDisplayModule
	{
	public:
		virtual FString GetModuleKeyName() const override { return TEXT("VulkanHeadsetTests"); }
		virtual TSharedPtr<IXRTrackingSystem, ESPMode::ThreadSafe> CreateTrackingSystem() override { return nullptr; }

		virtual TSharedPtr<IHeadMountedDisplayVulkanExtensions, ESPMode::ThreadSafe> GetVulkanExtensions() override
		{
			++NumExtensionLookups;
			return nullptr;
		}

		virtual bool IsStandaloneStereoOnlyDevice() override
		{
			++NumStandaloneLookups;
			return false;
		}

		int32 NumExtensionLookups = 0;
		int32 NumStandaloneLookups = 0;
	};
}

// This executable links VulkanRHI without Engine, where the RHI asks the headset for its needs too
TEST_CASE("VulkanRHI::Headset::LookupsDuringInit", "[VulkanRHI][Headset]")
{
	using namespace UE::VulkanRHI::HeadsetTests;

	FConfigCacheIni::InitializeConfigSystem();
	FGenericDataDrivenShaderPlatformInfo::Initialize();

	IDynamicRHIModule* const Module = FModuleManager::LoadModulePtr<IDynamicRHIModule>("VulkanRHI");
	REQUIRE(Module != nullptr);
	if (!Module->IsSupported(ERHIFeatureLevel::SM6))
	{
		SKIP("Needs a Vulkan device");
	}

	FHeadsetModule Headset;
	Headset.StartupModule();

	FTaskGraphInterface::Startup(FPlatformMisc::NumberOfCores());
	FTaskGraphInterface::Get().AttachToThread(ENamedThreads::GameThread);

	// RHIInit only makes the null RHI in test programs
	GRHICommandList.LatchBypass();
	GDynamicRHI = Module->CreateRHI(ERHIFeatureLevel::SM6);
	REQUIRE(GDynamicRHI != nullptr);
	GDynamicRHI->Init();

	// Once for the instance and once for the device
	CHECK(Headset.NumExtensionLookups == 2);
	CHECK(Headset.NumStandaloneLookups == 1);

	Headset.ShutdownModule();
	RHIExit();
	FTaskGraphInterface::Shutdown();
}

#endif // WITH_LOW_LEVEL_TESTS
