// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#if WITH_EDITORONLY_DATA

class UMaterialInstanceConstant;
struct FStaticParameterSet;

namespace NiagaraRendererPropertiesPrivate
{
	/**
	 * PostEditChange gives a MIC a new random LightingGuid and ParameterStateId. A renderer rebuilds its MICs on every load and
	 * compile, so this replaces both with ids derived from the MIC's path, parent and static switches.
	 */
	void SetDeterministicMICIds(UMaterialInstanceConstant& MIC, const FStaticParameterSet& StaticParameters);
}

#endif // WITH_EDITORONLY_DATA
