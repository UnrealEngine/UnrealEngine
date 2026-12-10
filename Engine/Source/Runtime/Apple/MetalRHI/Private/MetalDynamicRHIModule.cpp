// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*==============================================================================
	MetalDynamicRHIModule.cpp: Metal Dynamic RHI Module Class Implementation.
==============================================================================*/

#include "MetalDynamicRHIModule.h"
#include "MetalDynamicRHI.h"
#include "MetalLLM.h"
#include "DynamicRHI.h"
#include "RHIValidation.h"
#include "Modules/ModuleManager.h"
#include "Shaders/MetalIoStoreShaderCodeArchive.h"
#include "Shaders/MetalUnloadingIoStoreShaderCodeArchive.h"


//------------------------------------------------------------------------------

#pragma mark - Metal Dynamic RHI Module Implementation


IMPLEMENT_MODULE(FMetalDynamicRHIModule, MetalRHI);


//------------------------------------------------------------------------------

#pragma mark - Metal Dynamic RHI Module Class Methods


bool FMetalDynamicRHIModule::IsSupported()
{
	return true;
}

bool FMetalDynamicRHIModule::IsSupported(ERHIFeatureLevel::Type RequestedFeatureLevel)
{
#if PLATFORM_MAC
	if (RequestedFeatureLevel == ERHIFeatureLevel::SM6)
	{
		MTL_SCOPED_AUTORELEASE_POOL;

		MTL::Device* MTLDevice = MTL::CreateSystemDefaultDevice();
		const bool bSupportsSM6 = MTLDevice && FMetalDynamicRHI::SupportsSM6(MTLDevice);
		if (MTLDevice)
		{
			MTLDevice->release();
		}
		return bSupportsSM6;
	}
#endif
	return IsSupported();
}

FDynamicRHI* FMetalDynamicRHIModule::CreateRHI(ERHIFeatureLevel::Type RequestedFeatureLevel)
{
	if (FMetalUnloadingIoStoreShaderCodeArchive::ShouldUse())
	{
		FMetalUnloadingIoStoreShaderCodeArchive::Initialize();
	}

	FIoStoreShaderCodeArchive::RegisterIoStoreShaderCodeArchiveFactory([](EShaderPlatform Platform, const FString& Name, FIoDispatcher& IoDispatcher)
	{
		if (FMetalUnloadingIoStoreShaderCodeArchive::ShouldUse())
		{
			return static_cast<FIoStoreShaderCodeArchive*>(new FMetalUnloadingIoStoreShaderCodeArchive(Platform, Name, IoDispatcher));
		}
		return static_cast<FIoStoreShaderCodeArchive*>(new FMetalIoStoreShaderCodeArchive(Platform, Name, IoDispatcher));
	});

	LLM(MetalLLM::Initialise());
	FDynamicRHI* FinalRHI =  new FMetalDynamicRHI(RequestedFeatureLevel);
	
#if ENABLE_RHI_VALIDATION
	if (FParse::Param(FCommandLine::Get(), TEXT("RHIValidation")))
	{
		FinalRHI = new FValidationRHI(FinalRHI);
	}
#endif
	
	return FinalRHI;
}
