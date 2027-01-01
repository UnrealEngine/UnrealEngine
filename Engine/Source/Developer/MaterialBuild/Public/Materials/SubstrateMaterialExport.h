// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

/** Whether we need some data export from a Substrate material from spatially varying properties, e.g. diffuse color for Lighmass to generate lightmaps. */
enum ESubstrateMaterialExport : uint8
{
	SME_None					= 0,
	SME_BaseColorPostCoverage	= 1,
	SME_BaseColor				= 2,
	SME_Normal					= 3,
	SME_Emissive				= 4,
	SME_Specular				= 5,
	SME_Roughness				= 6,
	SME_Anisotropy				= 7,
	SME_Metallic				= 8,
	SME_Transmittance			= 9,
	SME_Opacity					= 10,
	SME_OpacityMask				= 11,
	SME_CustomData0				= 12,
	SME_CustomData1				= 13,
	SME_SubsurfaceColor			= 14,
	SME_Tangent					= 15,
	SME_ShadingModel			= 16,
	SME_MaterialPreview			= 17
};

/** Exported materials are all opaque unlit. This is used to give some context to the export logic.*/
enum ESubstrateMaterialExportContext : uint8
{
	SMEC_Opaque = 0,
	SMEC_Translucent = 1
};
