// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Materials/MaterialFunctionInstance.h"
#include "Materials/MaterialFunctionInterfaceEditorEvents.h"

#include "MaterialFunctionInstanceEditorEvents.generated.h"

#if WITH_EDITOR
/** The editor steps of UMaterialFunctionInstance: the rule for final instances, its parameter values, asset registry tags and validation. */
UPARTIAL(UMaterialFunctionInstance)
struct FMaterialFunctionInstanceEditorEvents : public FMaterialFunctionInterfaceEditorEvents
{
	GENERATED_BODY()

	virtual void PostLoadEditorOnly() override;
	virtual void EnforceFinal() override;
	virtual void EnforceFinalOnDescendants() override;
	virtual bool GetParameterOverrideValue(EMaterialParameterType Type, const FName& ParameterName, FMaterialParameterMetadata& OutValue, FMFRecursionGuard RecursionGuard) const override;
	virtual void AddAssetRegistryTags(FAssetRegistryTagsContext& Context) const override;
	virtual bool ValidateData(FDataValidationContext& Context) const override;
};
#endif // WITH_EDITOR
