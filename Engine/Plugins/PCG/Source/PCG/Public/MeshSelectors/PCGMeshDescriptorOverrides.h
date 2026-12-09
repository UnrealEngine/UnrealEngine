// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Metadata/PCGObjectPropertyOverride.h"

#include "Containers/ArrayView.h"

class UPCGData;
class UScriptStruct;
struct FPCGContext;
struct FPCGMeshDescriptorWrapperBase;

/** Writes attribute values into a mesh descriptor as property overrides. */
class FPCGMeshDescriptorOverrides
{
public:
	FPCGMeshDescriptorOverrides() = default;
	FPCGMeshDescriptorOverrides(const FPCGMeshDescriptorOverrides&) = delete;
	FPCGMeshDescriptorOverrides(FPCGMeshDescriptorOverrides&&) = default;
	FPCGMeshDescriptorOverrides& operator=(const FPCGMeshDescriptorOverrides&) = delete;
	FPCGMeshDescriptorOverrides& operator=(FPCGMeshDescriptorOverrides&&) = default;

	/** Builds an override for each override description that resolves to a real property on the template descriptor. */
	PCG_API void Initialize(const FPCGMeshDescriptorWrapperBase& InTemplateWrapper,
		TConstArrayView<FPCGObjectPropertyOverrideDescription> InOverrideDescriptions,
		const UPCGData* InSourceData,
		FPCGContext* InOptionalContext);

	/** The input selector of each override that resolved. */
	PCG_API TArray<FPCGAttributePropertySelector> GetInputSelectors() const;

	/** Writes the override values at InSourceIndex into InOutWrapper's descriptor. */
	PCG_API void Apply(FPCGMeshDescriptorWrapperBase& InOutWrapper, int32 InSourceIndex);

private:
	/** Descriptor the overrides were resolved against. */
	const UScriptStruct* DescriptorStruct = nullptr;

	TArray<FPCGObjectSingleOverride> SingleOverrides;
};
