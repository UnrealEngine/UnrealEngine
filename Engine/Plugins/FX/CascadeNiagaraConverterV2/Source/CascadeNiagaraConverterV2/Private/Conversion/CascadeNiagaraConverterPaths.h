// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

/**
 * Asset path constants for the Niagara dynamic-input scripts, module scripts and enums the converter references.
 * All are core-Niagara assets (V2 has no dependency on the original CascadeToNiagaraConverter plugin's content).
 * Entries are kept alphabetical within each group.
 */
namespace CascadeConvPaths
{
	// Dynamic-input scripts
	extern const TCHAR* const DI_AbsFloat;
	extern const TCHAR* const DI_AddFloats;
	extern const TCHAR* const DI_AddVector;
	extern const TCHAR* const DI_AddVectorToPosition;
	extern const TCHAR* const DI_AngleConversion;
	extern const TCHAR* const DI_BreakVec2;
	extern const TCHAR* const DI_BreakVector;
	extern const TCHAR* const DI_CascadeRandomFloat;
	extern const TCHAR* const DI_CascadeRandomVector;
	extern const TCHAR* const DI_ClampFloat;
	extern const TCHAR* const DI_ColorFromCurve;
	extern const TCHAR* const DI_ColorFromVecAndFloat;
	extern const TCHAR* const DI_DivideFloat;
	extern const TCHAR* const DI_FloatFromCurve;
	extern const TCHAR* const DI_FloatFromInt;
	extern const TCHAR* const DI_FloatFromVec2;
	extern const TCHAR* const DI_FloatFromVector;
	extern const TCHAR* const DI_IntFromFloat;
	extern const TCHAR* const DI_LerpFloat;
	extern const TCHAR* const DI_LerpVec2;
	extern const TCHAR* const DI_LerpVector;
	extern const TCHAR* const DI_MakeCustomFloatFromBool;
	extern const TCHAR* const DI_MakeCustomVectorFromBool;
	extern const TCHAR* const DI_MakeQuaternion;
	extern const TCHAR* const DI_MakeVector;
	extern const TCHAR* const DI_MakeVector2D;
	extern const TCHAR* const DI_MakeVector4FromVectorAndFloat;
	extern const TCHAR* const DI_MultiplyFloat;
	extern const TCHAR* const DI_MultiplyInt;
	extern const TCHAR* const DI_MultiplyLinearColor;
	extern const TCHAR* const DI_MultiplyQuaternions;
	extern const TCHAR* const DI_MultiplyVec2;
	extern const TCHAR* const DI_MultiplyVector;
	extern const TCHAR* const DI_MultiplyVectorByFloat;
	extern const TCHAR* const DI_ModuloInt;
	extern const TCHAR* const DI_NormalizedAngleToDegrees;
	extern const TCHAR* const DI_PosToVec;
	extern const TCHAR* const DI_QuaternionFromAxisAngle;
	extern const TCHAR* const DI_RandomRangeFloat;
	extern const TCHAR* const DI_RandomRangeInt;
	extern const TCHAR* const DI_RandomRangeVec2;
	extern const TCHAR* const DI_RandomRangeVector;
	extern const TCHAR* const DI_RotateVectorByQuaternion;
	extern const TCHAR* const DI_SelectVectorFromArray;
	extern const TCHAR* const DI_SetBoolByFloatComparison;
	extern const TCHAR* const DI_SplitVector;
	extern const TCHAR* const DI_SubtractVector;
	extern const TCHAR* const DI_TransformPosition;
	extern const TCHAR* const DI_TransformVector;
	extern const TCHAR* const DI_Vec2FromCurve;
	extern const TCHAR* const DI_Vec2FromFloat;
	extern const TCHAR* const DI_VecToPos;
	extern const TCHAR* const DI_VectorFromCurve;
	extern const TCHAR* const DI_VectorFromFloat;
	extern const TCHAR* const DI_VectorLengthSafe;

	// Attributes used as curve indices / linked-parameter sources. Emitter.LoopedAge (seconds) is Cascade's emitter time
	// (initial/spawn + emitter-time modules); Particles.NormalizedAge (0-1) is the particle's relative age (over-life modules).
	extern const FName Attr_EmitterLoopedAge;
	extern const FName Attr_ParticlesNormalizedAge;

	// Emitter.LoopedAge in 0.1 ms steps; an int, so interpolated spawning reads the end-of-tick value like Cascade's EmitterTime.
	extern const FName Attr_CascadeEmitterTime;

	// Spawn-script records a death-event handler reads: the position before the first position setter, and 1 when no setter replaced it.
	extern const FName Attr_CascadeEventKeepsPosition;
	extern const FName Attr_CascadeEventPreSetterPosition;

	// Normalized age at the last random sub-image pick (Cascade's SubUV payload RandomImageTime).
	extern const FName Attr_CascadeSubUVRandomImageTime;

	// The particle system's ranged delay, drawn once in System Spawn and added to every emitter's Loop Delay.
	extern const FName Attr_CascadeSystemDelay;

	// An axis-locked mesh's orientation before its spin about the locked axis.
	extern const FName Attr_CascadeMeshLockedAxisBase;

	// A rotating mesh's Cascade euler rotation (normalized), the owner rotation it inherited and the type data's pre-rotation.
	extern const FName Attr_CascadeMeshOwnerRotation;
	extern const FName Attr_CascadeMeshPreRotation;
	extern const FName Attr_CascadeMeshRotationEuler;

	// Module scripts
	extern const TCHAR* const Script_AccelerationForce;
	extern const TCHAR* const Script_AddVelocity;
	extern const TCHAR* const Script_AddVelocityFromPoint;
	extern const TCHAR* const Script_ApplyVectorField;
	extern const TCHAR* const Script_BeamEmitterSetup;
	extern const TCHAR* const Script_CameraOffset;
	extern const TCHAR* const Script_CascadeBoneSocketLocation;
	extern const TCHAR* const Script_CascadeBoneSocketLocationUpdate;
	extern const TCHAR* const Script_CascadeEventKill;
	extern const TCHAR* const Script_CascadeEventReceive;
	extern const TCHAR* const Script_CascadeEventWrite;
	extern const TCHAR* const Script_CascadeEventWriteSpawn;
	extern const TCHAR* const Script_CascadeLocalVectorField;
	extern const TCHAR* const Script_CascadeLocationEmitterDirect;
	extern const TCHAR* const Script_CascadeLocationEmitterDirectUpdate;
	extern const TCHAR* const Script_CascadeLocationEmitterFromCpu;
	extern const TCHAR* const Script_CascadeLocationTriangle;
	extern const TCHAR* const Script_CascadeSkelMeshRequireMesh;
	extern const TCHAR* const Script_CascadeSkelSurfaceCentroid;
	extern const TCHAR* const Script_CascadeSkelSurfaceCentroidUpdate;
	extern const TCHAR* const Script_CascadeTrailShared;
	extern const TCHAR* const Script_Collision;
	extern const TCHAR* const Script_Color;
	extern const TCHAR* const Script_Drag;
	extern const TCHAR* const Script_DynamicMaterialParameters;
	extern const TCHAR* const Script_EmitterState;
	extern const TCHAR* const Script_GenerateDeathEvent;
	extern const TCHAR* const Script_GenerateLocationEvent;
	extern const TCHAR* const Script_InheritParentVelocity;
	extern const TCHAR* const Script_InitialMeshOrientation;
	extern const TCHAR* const Script_InitializeParticle;
	extern const TCHAR* const Script_KillParticles;
	extern const TCHAR* const Script_KillParticlesInVolume;
	extern const TCHAR* const Script_LightProperties;
	extern const TCHAR* const Script_LineAttractor;
	extern const TCHAR* const Script_LocationShape;
	extern const TCHAR* const Script_MeshCameraFacingOption;
	extern const TCHAR* const Script_Orbit;
	extern const TCHAR* const Script_ParticleState;
	extern const TCHAR* const Script_PointAttractor;
	extern const TCHAR* const Script_ReceiveDeathEvent;
	extern const TCHAR* const Script_ReceiveLocationEvent;
	extern const TCHAR* const Script_SampleVectorField;
	extern const TCHAR* const Script_ScaleColor;
	extern const TCHAR* const Script_ScaleMeshSize;
	extern const TCHAR* const Script_ScaleMeshSizeBySpeed;
	extern const TCHAR* const Script_ScaleRibbonWidth;
	extern const TCHAR* const Script_ScaleSpriteSize;
	extern const TCHAR* const Script_ScaleSpriteSizeBySpeed;
	extern const TCHAR* const Script_ScaleVelocity;
	extern const TCHAR* const Script_SkeletalMeshLocation;
	extern const TCHAR* const Script_SolveForcesAndVelocity;
	extern const TCHAR* const Script_SolveOrbit;
	extern const TCHAR* const Script_SourceMovement;
	extern const TCHAR* const Script_SpawnBeam;
	extern const TCHAR* const Script_SpawnBurst;
	extern const TCHAR* const Script_SpawnPerUnit;
	extern const TCHAR* const Script_SpawnRate;
	extern const TCHAR* const Script_SpriteFacingAndAlignment;
	extern const TCHAR* const Script_SpriteRotationRate;
	extern const TCHAR* const Script_SubImageIndex;
	extern const TCHAR* const Script_SubUVAnimationV2;
	extern const TCHAR* const Script_UpdateBeam;
	extern const TCHAR* const Script_UpdateMeshOrientation;

	// Enums
	extern const TCHAR* const Enum_AngleInput;
	extern const TCHAR* const Enum_ArraySamplingMode;
	extern const TCHAR* const Enum_AttributeSamplingApplyOutput;
	extern const TCHAR* const Enum_BoneSamplingMode;
	extern const TCHAR* const Enum_BooleanLogicOps;
	extern const TCHAR* const Enum_CascadeNiagaraTwoVecChannels;
	extern const TCHAR* const Enum_CoordinateSpace;
	extern const TCHAR* const Enum_DynamicMaterialParametersInputMode;
	extern const TCHAR* const Enum_EmitterLifeCycleMode;
	extern const TCHAR* const Enum_EmitterStateOptions;
	extern const TCHAR* const Enum_FPSPlayrate;
	extern const TCHAR* const Enum_GPUCollisionType;
	extern const TCHAR* const Enum_InactiveMode;
	extern const TCHAR* const Enum_InfiniteLoopDuration;
	extern const TCHAR* const Enum_IntegerConversionMode;
	extern const TCHAR* const Enum_KillVolumeOptions;
	extern const TCHAR* const Enum_LWCConvertPosToVec;
	extern const TCHAR* const Enum_MeshOrientationOptions;
	extern const TCHAR* const Enum_OffsetMode;
	extern const TCHAR* const Enum_OrbitChainMode;
	extern const TCHAR* const Enum_OrientationAxis;
	extern const TCHAR* const Enum_PositionInitializationMode;
	extern const TCHAR* const Enum_RandomnessEvaluation;
	extern const TCHAR* const Enum_RotationMode;
	extern const TCHAR* const Enum_ScaleMode;
	extern const TCHAR* const Enum_ScaleSpriteSize;
	extern const TCHAR* const Enum_ShapePrimitive;
	extern const TCHAR* const Enum_SizeScaleMode;
	extern const TCHAR* const Enum_SkelMeshPositionSamplingMode;
	extern const TCHAR* const Enum_SkelSamplingModeFull;
	extern const TCHAR* const Enum_SocketSamplingMode;
	extern const TCHAR* const Enum_SpriteRotationMode;
	extern const TCHAR* const Enum_SubUVLookupModeV2;
	extern const TCHAR* const Enum_UnsetDirectSet;
	extern const TCHAR* const Enum_Vec3Channel;
	extern const TCHAR* const Enum_VelocityMode;
	extern const TCHAR* const Enum_Vector3Channels;
	extern const TCHAR* const Enum_WrapClamp;

	// Enum values
	// MakeQuaternion DI "Quaternion From" values.
	constexpr int32 MakeQuaternionFromAxisAngle = 0;
	constexpr int32 MakeQuaternionFromXYZ = 2;

	// Empty emitter template
	extern const TCHAR* const Template_CompletelyEmpty;
}
