// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Templates/UniquePtr.h"

class IFXModuleConverter;
class IFXRendererConverter;
class IFXEmitterPropertiesConverter;

/**
 * Factory functions for each converter. Each converter class is defined privately in its own .cpp; these factories
 * are the only surface the registry needs, keeping converter classes out of shared headers.
 */
namespace CascadeConvFactories
{
	// Emitter properties
	TUniquePtr<IFXEmitterPropertiesConverter> MakeDefaultEmitterPropertiesConverter();

	// Renderers
	TUniquePtr<IFXRendererConverter> MakeSpriteRendererConverter();
	TUniquePtr<IFXRendererConverter> MakeMeshRendererConverter();
	TUniquePtr<IFXRendererConverter> MakeRibbonRendererConverter();
	TUniquePtr<IFXRendererConverter> MakeBeamRendererConverter();
	TUniquePtr<IFXRendererConverter> MakeGpuRendererConverter();

	// Modules
	TUniquePtr<IFXModuleConverter> MakeColorConverter();
	TUniquePtr<IFXModuleConverter> MakeLifetimeConverter();
	TUniquePtr<IFXModuleConverter> MakeSpawnConverter();
	TUniquePtr<IFXModuleConverter> MakeSpawnPerUnitConverter();
	TUniquePtr<IFXModuleConverter> MakeParticleSizeConverter();
	TUniquePtr<IFXModuleConverter> MakeParticleVelocityConverter();
	TUniquePtr<IFXModuleConverter> MakeColorOverLifeConverter();
	TUniquePtr<IFXModuleConverter> MakeConstantAccelerationConverter();
	TUniquePtr<IFXModuleConverter> MakeSizeMultiplyLifeConverter();
	TUniquePtr<IFXModuleConverter> MakeRotationConverter();
	TUniquePtr<IFXModuleConverter> MakeRotationByLifeConverter();
	TUniquePtr<IFXModuleConverter> MakeRotationRateConverter();
	TUniquePtr<IFXModuleConverter> MakeRotationRateMultiplyLifeConverter();
	TUniquePtr<IFXModuleConverter> MakeSubUVConverter();
	TUniquePtr<IFXModuleConverter> MakeInitialLocationConverter();
	TUniquePtr<IFXModuleConverter> MakeWorldOffsetConverter();
	TUniquePtr<IFXModuleConverter> MakeLocationSphereConverter();
	TUniquePtr<IFXModuleConverter> MakeLocationCylinderConverter();
	TUniquePtr<IFXModuleConverter> MakeSizeScaleConverter();
	TUniquePtr<IFXModuleConverter> MakeVelocityByLifeConverter();
	TUniquePtr<IFXModuleConverter> MakeColorScaleOverLifeConverter();
	TUniquePtr<IFXModuleConverter> MakeAccelerationConverter();
	TUniquePtr<IFXModuleConverter> MakeCameraOffsetConverter();
	TUniquePtr<IFXModuleConverter> MakeInheritParentVelocityConverter();
	TUniquePtr<IFXModuleConverter> MakeAccelerationOverLifetimeConverter();
	TUniquePtr<IFXModuleConverter> MakeAccelerationDragConverter();
	TUniquePtr<IFXModuleConverter> MakeAccelerationDragScaleOverLifeConverter();
	TUniquePtr<IFXModuleConverter> MakeVelocityConeConverter();
	TUniquePtr<IFXModuleConverter> MakeMeshMaterialConverter();
	TUniquePtr<IFXModuleConverter> MakeMeshRotationConverter();
	TUniquePtr<IFXModuleConverter> MakeMeshRotationRateConverter();
	TUniquePtr<IFXModuleConverter> MakePivotOffsetConverter();
	TUniquePtr<IFXModuleConverter> MakeOrbitConverter();
	TUniquePtr<IFXModuleConverter> MakeAttractorPointConverter();
	TUniquePtr<IFXModuleConverter> MakeAttractorPointGravityConverter();
	TUniquePtr<IFXModuleConverter> MakeAttractorLineConverter();
	TUniquePtr<IFXModuleConverter> MakeAttractorParticleConverter();
	TUniquePtr<IFXModuleConverter> MakeParameterDynamicConverter();
	TUniquePtr<IFXModuleConverter> MakeLocationDirectConverter();
	TUniquePtr<IFXModuleConverter> MakeSubUVMovieConverter();
	TUniquePtr<IFXModuleConverter> MakeLightConverter();
	TUniquePtr<IFXModuleConverter> MakeBeamSourceConverter();
	TUniquePtr<IFXModuleConverter> MakeBeamTargetConverter();
	TUniquePtr<IFXModuleConverter> MakeBeamModifierConverter();
	TUniquePtr<IFXModuleConverter> MakeBeamNoiseConverter();
	TUniquePtr<IFXModuleConverter> MakeTrailSourceConverter();
	TUniquePtr<IFXModuleConverter> MakeLocationSkelVertSurfaceConverter();
	TUniquePtr<IFXModuleConverter> MakeLocationBoneSocketConverter();
	TUniquePtr<IFXModuleConverter> MakeSizeScaleBySpeedConverter();
	TUniquePtr<IFXModuleConverter> MakeLocationEmitterConverter();
	TUniquePtr<IFXModuleConverter> MakeLocationEmitterDirectConverter();
	TUniquePtr<IFXModuleConverter> MakeLocationPrimitiveBaseConverter();
	TUniquePtr<IFXModuleConverter> MakeLocationTriangleConverter();
	TUniquePtr<IFXModuleConverter> MakeKillBoxConverter();
	TUniquePtr<IFXModuleConverter> MakeKillHeightConverter();
	TUniquePtr<IFXModuleConverter> MakeAxisLockConverter();
	TUniquePtr<IFXModuleConverter> MakeMeshRotationRateOverLifeConverter();
	TUniquePtr<IFXModuleConverter> MakeMeshRotationRateMultiplyLifeConverter();
	TUniquePtr<IFXModuleConverter> MakeCollisionConverter();
	TUniquePtr<IFXModuleConverter> MakeSourceMovementConverter();
	TUniquePtr<IFXModuleConverter> MakeVectorFieldLocalConverter();
	TUniquePtr<IFXModuleConverter> MakeVectorFieldRotationConverter();
	TUniquePtr<IFXModuleConverter> MakeVectorFieldRotationRateConverter();
	TUniquePtr<IFXModuleConverter> MakeVectorFieldScaleConverter();
	TUniquePtr<IFXModuleConverter> MakeVectorFieldScaleOverLifeConverter();
	TUniquePtr<IFXModuleConverter> MakeEventGeneratorConverter();
	TUniquePtr<IFXModuleConverter> MakeEventReceiverKillParticlesConverter();
	TUniquePtr<IFXModuleConverter> MakeEventReceiverSpawnConverter();
}
