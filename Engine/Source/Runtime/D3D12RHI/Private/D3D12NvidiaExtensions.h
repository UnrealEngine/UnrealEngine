// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "D3D12ThirdParty.h"
#include "RHICoreNvidiaAftermath.h"

#if WITH_NVAPI
	#include "Microsoft/AllowMicrosoftPlatformTypes.h"
	THIRD_PARTY_INCLUDES_START
		#include <nvapi.h>
		#include <nvShaderExtnEnums.h>
	THIRD_PARTY_INCLUDES_END
	#include "Microsoft/HideMicrosoftPlatformTypes.h"
#endif // WITH_NVAPI

#if WITH_NVAPI
	// NVidia Shader Execution Reordering extension
	#define NV_SER_EXTENSION_SLOT  0
	#define NV_SER_EXTENSION_SPACE 1001
#endif

#if NV_AFTERMATH

	struct GFSDK_Aftermath_ContextHandle__;
	struct GFSDK_Aftermath_ResourceHandle__;

	namespace UE::RHICore::Nvidia::Aftermath::D3D12
	{
		typedef struct GFSDK_Aftermath_ContextHandle__* FCommandList;
		typedef struct GFSDK_Aftermath_ResourceHandle__* FResource;

		void InitializeDevice(ID3D12Device* RootDevice);
		void CreateShaderAssociations();

		FCommandList RegisterCommandList(ID3D12CommandList* D3DCommandList);
		void UnregisterCommandList(FCommandList CommandList);

		FResource RegisterResource(ID3D12Resource* D3DResource);
		void UnregisterResource(FResource Resource);

	#if WITH_RHI_BREADCRUMBS
		void BeginBreadcrumb(FCommandList CommandList, FRHIBreadcrumbNode* Breadcrumb);
		void EndBreadcrumb  (FCommandList CommandList, FRHIBreadcrumbNode* Breadcrumb);
	#endif
	}

#endif // NV_AFTERMATH
