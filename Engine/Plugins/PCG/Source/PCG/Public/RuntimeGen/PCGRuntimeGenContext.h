// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class APCGWorldActor;

/** Runtime generation scheduler context information. */
struct FPCGRuntimeGenContext
{
	const APCGWorldActor* PCGWorldActor = nullptr;

	bool bAnyRuntimeGenSourcesExist = false;
	bool bAnySourcesUseFrustumCulling = false;
	bool bAnySourcesUse2DGrids = false;
	bool bAnySourcesUse3DGrids = false;
};
