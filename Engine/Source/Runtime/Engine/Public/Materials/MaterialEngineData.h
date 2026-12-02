// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterfaceEngineData.h"

#include "MaterialEngineData.generated.h"

class UNeuralProfile;
class UPhysicalMaterial;
class UPhysicalMaterialMask;
class USpecularProfile;
class USubsurfaceProfile;
class UToonProfile;
struct FDefaultToonProfileEntry;

/**
 * Engine-layer overriding partial for UMaterial: physical material, profile, and RenderTrace output accessors.
 */
UPARTIAL(UMaterial)
struct FMaterialEngineData : public FMaterialInterfaceEngineData
{
	GENERATED_BODY()

	ENGINE_API FMaterialEngineData();
	ENGINE_API virtual ~FMaterialEngineData() override;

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
	ENGINE_API virtual UNeuralProfile* GetNeuralProfile_Internal() const override;
	ENGINE_API virtual uint32 NumToonProfile_Internal() const override;
	ENGINE_API virtual UToonProfile* GetToonProfile_Internal(uint32 Index) const override;
	ENGINE_API virtual const FDefaultToonProfileEntry* GetToonProfileEntry_Internal(uint32 Index) const override;

	/**
	 * Return the array of physical materials associated with the RenderTrace material outputs.
	 * @return The physical material array.
	 */
	ENGINE_API TArrayView<const TObjectPtr<UPhysicalMaterial>> GetRenderTracePhysicalMaterialOutputs() const;

	/**
	 * Set the array of physical materials associated with the RenderTrace material outputs.
	 */
	ENGINE_API void SetRenderTracePhysicalMaterialOutputs(TArrayView<TObjectPtr<UPhysicalMaterial>> PhysicalMaterials);
};
