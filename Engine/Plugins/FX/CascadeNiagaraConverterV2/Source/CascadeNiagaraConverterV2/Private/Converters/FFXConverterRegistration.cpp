// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Converters/FFXConverterRegistry.h"
#include "Converters/FXConverterFactories.h"

// Explicit construction + registration of every converter.
// Grows as converters are ported in later phases.
void FFXConverterRegistry::RegisterAllConverters()
{
	using namespace CascadeConvFactories;

	// Emitter properties
	RegisterEmitterProperties(MakeDefaultEmitterPropertiesConverter());

	// Renderers
	RegisterRenderer(MakeSpriteRendererConverter());
	RegisterRenderer(MakeMeshRendererConverter());
	RegisterRenderer(MakeRibbonRendererConverter());
	RegisterRenderer(MakeBeamRendererConverter());
	RegisterRenderer(MakeGpuRendererConverter());

	// Modules
	RegisterModule(MakeColorConverter());
	RegisterModule(MakeLifetimeConverter());
	RegisterModule(MakeSpawnConverter());
	RegisterModule(MakeSpawnPerUnitConverter());
	RegisterModule(MakeParticleSizeConverter());
	RegisterModule(MakeParticleVelocityConverter());
	RegisterModule(MakeColorOverLifeConverter());
	RegisterModule(MakeConstantAccelerationConverter());
	RegisterModule(MakeSizeMultiplyLifeConverter());
	RegisterModule(MakeRotationConverter());
	RegisterModule(MakeRotationByLifeConverter());
	RegisterModule(MakeRotationRateConverter());
	RegisterModule(MakeRotationRateMultiplyLifeConverter());
	RegisterModule(MakeSubUVConverter());
	RegisterModule(MakeInitialLocationConverter());
	RegisterModule(MakeWorldOffsetConverter());
	RegisterModule(MakeLocationSphereConverter());
	RegisterModule(MakeLocationCylinderConverter());
	RegisterModule(MakeSizeScaleConverter());
	RegisterModule(MakeVelocityByLifeConverter());
	RegisterModule(MakeColorScaleOverLifeConverter());
	RegisterModule(MakeAccelerationConverter());
	RegisterModule(MakeCameraOffsetConverter());
	RegisterModule(MakeInheritParentVelocityConverter());
	RegisterModule(MakeAccelerationOverLifetimeConverter());
	RegisterModule(MakeAccelerationDragConverter());
	RegisterModule(MakeAccelerationDragScaleOverLifeConverter());
	RegisterModule(MakeVelocityConeConverter());
	RegisterModule(MakeMeshMaterialConverter());
	RegisterModule(MakeMeshRotationConverter());
	RegisterModule(MakeMeshRotationRateConverter());
	RegisterModule(MakePivotOffsetConverter());
	RegisterModule(MakeOrbitConverter());
	RegisterModule(MakeAttractorPointConverter());
	RegisterModule(MakeAttractorPointGravityConverter());
	RegisterModule(MakeAttractorLineConverter());
	RegisterModule(MakeAttractorParticleConverter());
	RegisterModule(MakeParameterDynamicConverter());
	RegisterModule(MakeLocationDirectConverter());
	RegisterModule(MakeSubUVMovieConverter());
	RegisterModule(MakeLightConverter());
	RegisterModule(MakeBeamSourceConverter());
	RegisterModule(MakeBeamTargetConverter());
	RegisterModule(MakeBeamModifierConverter());
	RegisterModule(MakeBeamNoiseConverter());
	RegisterModule(MakeTrailSourceConverter());
	RegisterModule(MakeLocationSkelVertSurfaceConverter());
	RegisterModule(MakeLocationBoneSocketConverter());
	RegisterModule(MakeSizeScaleBySpeedConverter());
	RegisterModule(MakeLocationEmitterConverter());
	RegisterModule(MakeLocationEmitterDirectConverter());
	RegisterModule(MakeLocationPrimitiveBaseConverter());
	RegisterModule(MakeLocationTriangleConverter());
	RegisterModule(MakeKillBoxConverter());
	RegisterModule(MakeKillHeightConverter());
	RegisterModule(MakeAxisLockConverter());
	RegisterModule(MakeMeshRotationRateOverLifeConverter());
	RegisterModule(MakeMeshRotationRateMultiplyLifeConverter());
	RegisterModule(MakeCollisionConverter());
	RegisterModule(MakeSourceMovementConverter());
	RegisterModule(MakeVectorFieldLocalConverter());
	RegisterModule(MakeVectorFieldRotationConverter());
	RegisterModule(MakeVectorFieldRotationRateConverter());
	RegisterModule(MakeVectorFieldScaleConverter());
	RegisterModule(MakeVectorFieldScaleOverLifeConverter());
	RegisterModule(MakeEventGeneratorConverter());
	RegisterModule(MakeEventReceiverKillParticlesConverter());
	RegisterModule(MakeEventReceiverSpawnConverter());
}
