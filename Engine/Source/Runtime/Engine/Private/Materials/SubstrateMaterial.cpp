// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubstrateMaterial.h"
#include "MaterialCompiler.h"
#include "Materials/MaterialInterface.h"
#include "SubstrateDefinitions.h"
#include "RenderUtils.h"

FString GetSubstrateBSDFName(uint8 BSDFType)
{
	switch (BSDFType)
	{
	case SUBSTRATE_BSDF_TYPE_SLAB:
		return TEXT("SLAB");
	case SUBSTRATE_BSDF_TYPE_VOLUMETRICFOGCLOUD:
		return TEXT("VOLUMETRICFOGCLOUD");
	case SUBSTRATE_BSDF_TYPE_UNLIT:
		return TEXT("UNLIT");
	case SUBSTRATE_BSDF_TYPE_HAIR:
		return TEXT("HAIR");
	case SUBSTRATE_BSDF_TYPE_EYE:
		return TEXT("EYE");
	case SUBSTRATE_BSDF_TYPE_SINGLELAYERWATER:
		return TEXT("SINGLELAYERWATER");
	case SUBSTRATE_BSDF_TYPE_TOON:
		return TEXT("TOON");
	case SUBSTRATE_BSDF_TYPE_VOLUMETRIC6AXIS:
		return TEXT("VOLUMETRIC6AXIS");
	}
	check(false);
	return "";
}

FSubstrateRegisteredSharedLocalBasis SubstrateCompilationInfoCreateNullSharedLocalBasis()
{
	return FSubstrateRegisteredSharedLocalBasis();
}

FSubstrateRegisteredSharedLocalBasis SubstrateCompilationInfoCreateSharedLocalBasis(FMaterialCompiler* Compiler, int32 NormalCodeChunk, int32 TangentCodeChunk)
{
	if (TangentCodeChunk == INDEX_NONE)
	{
		return Compiler->SubstrateCompilationInfoRegisterSharedLocalBasis(NormalCodeChunk);
	}
	return Compiler->SubstrateCompilationInfoRegisterSharedLocalBasis(NormalCodeChunk, TangentCodeChunk);
}
