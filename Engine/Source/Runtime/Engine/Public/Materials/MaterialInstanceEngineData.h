// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInterfaceEngineData.h"

#include "MaterialInstanceEngineData.generated.h"

class UPhysicalMaterial;
class UPhysicalMaterialMask;
class USpecularProfile;
class USubsurfaceProfile;
class UToonProfile;
struct FDefaultToonProfileEntry;

/**
 * Engine-layer overriding partial for UMaterialInstance: physical material and profile accessors.
 */
UPARTIAL(UMaterialInstance)
struct FMaterialInstanceEngineData : public FMaterialInterfaceEngineData
{
	GENERATED_BODY()

	ENGINE_API FMaterialInstanceEngineData();
	ENGINE_API virtual ~FMaterialInstanceEngineData() override;

	ENGINE_API virtual UPhysicalMaterial* GetPhysicalMaterial() const override;
	ENGINE_API virtual UPhysicalMaterialMask* GetPhysicalMaterialMask() const override;
	ENGINE_API virtual UPhysicalMaterial* GetPhysicalMaterialFromMap(int32 Index) const override;

	ENGINE_API virtual USubsurfaceProfile* GetSubsurfaceProfile_Internal() const override;
	ENGINE_API virtual USubsurfaceProfile* GetSubsurfaceProfileRoot_Internal() const override;
	ENGINE_API virtual uint32 NumSubsurfaceProfileRoot_Internal() const override;
	ENGINE_API virtual USubsurfaceProfile* GetSubsurfaceProfileRoot_Internal(uint32 Index) const override;
	ENGINE_API virtual USubsurfaceProfile* GetSubsurfaceProfileOverride_Internal() const override;
	ENGINE_API virtual uint32 NumSpecularProfile_Internal() const override;
	ENGINE_API virtual USpecularProfile* GetSpecularProfile_Internal(uint32 Index) const override;
	ENGINE_API virtual USpecularProfile* GetSpecularProfileOverride_Internal() const override;

	ENGINE_API virtual uint32 NumToonProfile_Internal() const override;
	ENGINE_API virtual UToonProfile* GetToonProfile_Internal(uint32 Index) const override;
	ENGINE_API virtual const FDefaultToonProfileEntry* GetToonProfileEntry_Internal(uint32 Index) const override;
	UE_DEPRECATED_OVERRIDE(5.8, "Deprecated, using toon profile parameters instead of a single override on instance.")
	ENGINE_API virtual UToonProfile* GetToonProfileOverride_Internal() const override;
};
