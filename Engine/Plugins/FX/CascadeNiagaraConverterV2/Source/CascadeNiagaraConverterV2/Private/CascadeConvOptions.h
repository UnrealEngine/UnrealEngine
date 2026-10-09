// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

enum class ECascadeConvMaterialUsagePolicy : uint8
{
	CreateCopies,
	UpdateExisting,
	Preserve,
};

/** User-facing options for a Cascade->Niagara conversion, chosen in the convert dialog (or defaulted for headless). */
struct FCascadeConvOptions
{
	/** Create compatible material instances when Niagara usage is missing, unless changing shared materials is explicitly requested. */
	ECascadeConvMaterialUsagePolicy MaterialUsagePolicy = ECascadeConvMaterialUsagePolicy::CreateCopies;

	/** When true, emitters that classify as Lightweight-eligible are emitted as stateless (LWE) emitters; the rest
	 *  fall back to the stateful stack. When false, every emitter is converted to the stateful stack (original behaviour). */
	bool bConvertToLightweightEmitters = false;

	/** Stateless emitters always simulate in local space. By default a world-space Cascade emitter falls back to the
	 *  stateful stack (fidelity). When true, world-space emitters are also converted to Lightweight — motion may differ. */
	bool bConvertWorldSpaceToLightweight = false;

	/** When true, a summary window listing material changes and conversion warnings/errors (asset -> emitter -> message) opens after the batch. */
	bool bShowWarningsWindow = false;

	/** When true, a Cascade actor parameter that selects a runtime source object (e.g. the bone/socket source mesh) is
	 *  exposed as an Object user parameter and bound to the relevant data interface. When false it is skipped (logged). */
	bool bBindActorParametersToUserParameters = false;
};
