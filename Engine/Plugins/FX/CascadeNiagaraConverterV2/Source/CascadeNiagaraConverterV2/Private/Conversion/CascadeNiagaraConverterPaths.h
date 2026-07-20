// Copyright Epic Games, Inc. All Rights Reserved.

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
	inline const TCHAR* const DI_AddFloats = TEXT("/Niagara/DynamicInputs/Add/Add_Float.Add_Float");
	inline const TCHAR* const DI_AddVector = TEXT("/Niagara/DynamicInputs/Add/Add_Vector.Add_Vector");
	inline const TCHAR* const DI_AddVectorToPosition = TEXT("/Niagara/DynamicInputs/Vectors/Position/AddVectorToPosition.AddVectorToPosition");
	inline const TCHAR* const DI_AngleConversion = TEXT("/Niagara/DynamicInputs/Angles/AngleConversion.AngleConversion");
	inline const TCHAR* const DI_BreakVec2 = TEXT("/Niagara/DynamicInputs/TypeConversions/BreakVector2D.BreakVector2D");
	inline const TCHAR* const DI_BreakVector = TEXT("/Niagara/DynamicInputs/TypeConversions/BreakVector.BreakVector");
	inline const TCHAR* const DI_ClampFloat = TEXT("/Niagara/DynamicInputs/Clamp/ClampFloat.ClampFloat");
	inline const TCHAR* const DI_ColorFromCurve = TEXT("/Niagara/DynamicInputs/ValueFromCurve/ColorFromCurve.ColorFromCurve");
	inline const TCHAR* const DI_ColorFromVecAndFloat = TEXT("/Niagara/DynamicInputs/LinearColor/MakeLinearColorFromVectorAndFloat.MakeLinearColorFromVectorAndFloat");
	inline const TCHAR* const DI_DivideFloat = TEXT("/Niagara/DynamicInputs/Divide/Divide_Float.Divide_Float");
	inline const TCHAR* const DI_FloatFromCurve = TEXT("/Niagara/DynamicInputs/ValueFromCurve/FloatFromCurve.FloatFromCurve");
	inline const TCHAR* const DI_FloatFromInt = TEXT("/Niagara/DynamicInputs/TypeConversions/MakeFloatFromInt.MakeFloatFromInt");
	inline const TCHAR* const DI_FloatFromVec2 = TEXT("/Niagara/DynamicInputs/TypeConversions/MakeFloatFromVector2d.MakeFloatFromVector2d");
	inline const TCHAR* const DI_FloatFromVector = TEXT("/Niagara/DynamicInputs/TypeConversions/MakeFloatFromVector.MakeFloatFromVector");
	inline const TCHAR* const DI_IntFromFloat = TEXT("/Niagara/DynamicInputs/TypeConversions/MakeIntFromFloat.MakeIntFromFloat");
	inline const TCHAR* const DI_LerpFloat = TEXT("/Niagara/DynamicInputs/Lerp/Lerp_Float.Lerp_Float");
	inline const TCHAR* const DI_LerpVec2 = TEXT("/Niagara/DynamicInputs/Lerp/Lerp_Vec2.Lerp_Vec2");
	inline const TCHAR* const DI_LerpVector = TEXT("/Niagara/DynamicInputs/Lerp/Lerp_Vector.Lerp_Vector");
	inline const TCHAR* const DI_MakeQuaternion = TEXT("/Niagara/DynamicInputs/Rotation/MakeQuaternion.MakeQuaternion");
	inline const TCHAR* const DI_MakeVector = TEXT("/Niagara/DynamicInputs/TypeConversions/MakeVector.MakeVector");
	inline const TCHAR* const DI_MakeVector2D = TEXT("/Niagara/DynamicInputs/TypeConversions/MakeVector2D.MakeVector2D");
	inline const TCHAR* const DI_MultiplyFloat = TEXT("/Niagara/DynamicInputs/Multiply/Multiply_Float.Multiply_Float");
	inline const TCHAR* const DI_MultiplyInt = TEXT("/Niagara/DynamicInputs/Multiply/Multiply_Int.Multiply_Int");
	inline const TCHAR* const DI_MultiplyQuaternions = TEXT("/Niagara/DynamicInputs/Rotation/MultiplyQuaternion.MultiplyQuaternion");
	inline const TCHAR* const DI_MultiplyVec2 = TEXT("/Niagara/DynamicInputs/Multiply/Multiply_Vector2.Multiply_Vector2");
	inline const TCHAR* const DI_MultiplyVector = TEXT("/Niagara/DynamicInputs/Multiply/Multiply_Vector.Multiply_Vector");
	inline const TCHAR* const DI_MultiplyVectorByFloat = TEXT("/Niagara/DynamicInputs/Multiply/Multiply_VectorByFloat.Multiply_VectorByFloat");
	inline const TCHAR* const DI_ModuloInt = TEXT("/Niagara/DynamicInputs/Fmod/ModuloInt.ModuloInt");
	inline const TCHAR* const DI_NormalizedAngleToDegrees = TEXT("/Niagara/DynamicInputs/Angles/NormalizedAngleToDegrees.NormalizedAngleToDegrees");
	inline const TCHAR* const DI_PosToVec = TEXT("/Niagara/DynamicInputs/Transforms/ConvertPositionToVector.ConvertPositionToVector");
	inline const TCHAR* const DI_QuaternionFromAxisAngle = TEXT("/Niagara/DynamicInputs/TypeConversions/MakeQuatFromAxisAngle.MakeQuatFromAxisAngle");
	inline const TCHAR* const DI_RandomRangeFloat = TEXT("/Niagara/DynamicInputs/UniformRange/V2/RandomRangeFloat.RandomRangeFloat");
	inline const TCHAR* const DI_RandomRangeInt = TEXT("/Niagara/DynamicInputs/UniformRange/V2/RandomRangeInt.RandomRangeInt");
	inline const TCHAR* const DI_RandomRangeVec2 = TEXT("/Niagara/DynamicInputs/UniformRange/V2/RandomRangeVector2D.RandomRangeVector2D");
	inline const TCHAR* const DI_RandomRangeVector = TEXT("/Niagara/DynamicInputs/UniformRange/V2/RandomRangeVector.RandomRangeVector");
	inline const TCHAR* const DI_SelectVectorFromArray = TEXT("/Niagara/DynamicInputs/Arrays/SelectVectorFromArray.SelectVectorFromArray");
	inline const TCHAR* const DI_SetBoolByFloatComparison = TEXT("/Niagara/DynamicInputs/Bool/SetBoolByFloatComparison.SetBoolByFloatComparison");
	inline const TCHAR* const DI_SplitVector = TEXT("/Niagara/DynamicInputs/CascadeConversion/SplitVector.SplitVector");
	inline const TCHAR* const DI_SubtractVector = TEXT("/Niagara/DynamicInputs/Subtract/Subtract_Vector.Subtract_Vector");
	inline const TCHAR* const DI_TransformPosition = TEXT("/Niagara/DynamicInputs/Transforms/Position/TransformPosition.TransformPosition");
	inline const TCHAR* const DI_TransformVector = TEXT("/Niagara/DynamicInputs/Transforms/TransformVector.TransformVector");
	inline const TCHAR* const DI_Vec2FromCurve = TEXT("/Niagara/DynamicInputs/ValueFromCurve/Vector2DFromCurve.Vector2DFromCurve");
	inline const TCHAR* const DI_Vec2FromFloat = TEXT("/Niagara/DynamicInputs/TypeConversions/Vector2DFromFloat.Vector2DFromFloat");
	inline const TCHAR* const DI_VecToPos = TEXT("/Niagara/DynamicInputs/Transforms/ConvertVectorToPosition.ConvertVectorToPosition");
	inline const TCHAR* const DI_VectorFromCurve = TEXT("/Niagara/DynamicInputs/ValueFromCurve/VectorFromCurve.VectorFromCurve");
	inline const TCHAR* const DI_VectorFromFloat = TEXT("/Niagara/DynamicInputs/TypeConversions/VectorFromFloat.VectorFromFloat");
	inline const TCHAR* const DI_VectorLengthSafe = TEXT("/Niagara/DynamicInputs/TypeConversions/VectorLengthSafe.VectorLengthSafe");

	// Module scripts
	inline const TCHAR* const Script_AccelerationForce = TEXT("/Niagara/Modules/Update/Forces/AccelerationForce.AccelerationForce");
	inline const TCHAR* const Script_AddVelocity = TEXT("/Niagara/Modules/Spawn/Velocity/AddVelocity.AddVelocity");
	inline const TCHAR* const Script_AddVelocityFromPoint = TEXT("/Niagara/Modules/Spawn/Velocity/AddVelocityFromPoint.AddVelocityFromPoint");
	inline const TCHAR* const Script_ApplyVectorField = TEXT("/Niagara/VectorFields/ApplyVectorField.ApplyVectorField");
	inline const TCHAR* const Script_BeamEmitterSetup = TEXT("/Niagara/Modules/Beams/BeamEmitterSetup.BeamEmitterSetup");
	inline const TCHAR* const Script_CameraOffset = TEXT("/Niagara/Modules/Update/Camera/CameraOffset.CameraOffset");
	inline const TCHAR* const Script_Collision = TEXT("/Niagara/Modules/Collision/Collision.Collision");
	inline const TCHAR* const Script_Color = TEXT("/Niagara/Modules/Update/Color/Color.Color");
	inline const TCHAR* const Script_Drag = TEXT("/Niagara/Modules/Update/Forces/Drag.Drag");
	inline const TCHAR* const Script_DynamicMaterialParameters = TEXT("/Niagara/Modules/Update/Material/DynamicMaterialParameters.DynamicMaterialParameters");
	inline const TCHAR* const Script_EmitterState = TEXT("/Niagara/Modules/Emitter/EmitterState.EmitterState");
	inline const TCHAR* const Script_GenerateLocationEvent = TEXT("/Niagara/Modules/Events/GenerateLocationEvent.GenerateLocationEvent");
	inline const TCHAR* const Script_InheritParentVelocity = TEXT("/Niagara/Modules/Update/Velocity/InheritVelocity.InheritVelocity");
	inline const TCHAR* const Script_InitialMeshOrientation = TEXT("/Niagara/Modules/Spawn/Orientation/V3/InitialMeshOrientation.InitialMeshOrientation");
	inline const TCHAR* const Script_InitializeParticle = TEXT("/Niagara/Modules/Spawn/Initialization/V2/InitializeParticle.InitializeParticle");
	inline const TCHAR* const Script_KillParticles = TEXT("/Niagara/Modules/Update/Lifetime/KillParticles.KillParticles");
	inline const TCHAR* const Script_KillParticlesInVolume = TEXT("/Niagara/Modules/Update/Lifetime/KillParticlesInVolume.KillParticlesInVolume");
	inline const TCHAR* const Script_LightProperties = TEXT("/Niagara/Modules/CascadeConversion/CascadeConversion_LightProperties.CascadeConversion_LightProperties");
	inline const TCHAR* const Script_LineAttractor = TEXT("/Niagara/Modules/Update/Forces/LineAttractionForce.LineAttractionForce");
	inline const TCHAR* const Script_LocationShape = TEXT("/Niagara/Modules/Spawn/Location/V2/ShapeLocation.ShapeLocation");
	inline const TCHAR* const Script_Orbit = TEXT("/Niagara/Modules/CascadeConversion/CascadeConversion_Orbit.CascadeConversion_Orbit");
	inline const TCHAR* const Script_ParticleState = TEXT("/Niagara/Modules/Update/Lifetime/ParticleState.ParticleState");
	inline const TCHAR* const Script_PointAttractor = TEXT("/Niagara/Modules/Update/Forces/PointAttractionForce.PointAttractionForce");
	inline const TCHAR* const Script_ReceiveLocationEvent = TEXT("/Niagara/Modules/Events/ReceiveLocationEvent.ReceiveLocationEvent");
	inline const TCHAR* const Script_SampleVectorField = TEXT("/Niagara/VectorFields/SampleVectorField.SampleVectorField");
	inline const TCHAR* const Script_ScaleColor = TEXT("/Niagara/Modules/Update/Color/ScaleColor.ScaleColor");
	inline const TCHAR* const Script_ScaleMeshSize = TEXT("/Niagara/Modules/Update/Size/ScaleMeshSize.ScaleMeshSize");
	inline const TCHAR* const Script_ScaleMeshSizeBySpeed = TEXT("/Niagara/Modules/Update/Size/ScaleMeshSizeBySpeed.ScaleMeshSizeBySpeed");
	inline const TCHAR* const Script_ScaleRibbonWidth = TEXT("/Niagara/Modules/Ribbons/ScaleRibbonWidth.ScaleRibbonWidth");
	inline const TCHAR* const Script_ScaleSpriteSize = TEXT("/Niagara/Modules/Update/Size/ScaleSpriteSize.ScaleSpriteSize");
	inline const TCHAR* const Script_ScaleSpriteSizeBySpeed = TEXT("/Niagara/Modules/Update/Size/ScaleSpriteSizeBySpeed.ScaleSpriteSizeBySpeed");
	inline const TCHAR* const Script_ScaleVelocity = TEXT("/Niagara/Modules/Update/Velocity/ScaleVelocity.ScaleVelocity");
	inline const TCHAR* const Script_SkeletalMeshLocation = TEXT("/Niagara/Modules/Spawn/Location/V2/SkeletalMeshLocation.SkeletalMeshLocation");
	inline const TCHAR* const Script_SolveForcesAndVelocity = TEXT("/Niagara/Modules/Solvers/SolveForcesAndVelocity.SolveForcesAndVelocity");
	inline const TCHAR* const Script_SolveOrbit = TEXT("/Niagara/Modules/CascadeConversion/CascadeConversion_SolveOrbit.CascadeConversion_SolveOrbit");
	inline const TCHAR* const Script_SpawnBeam = TEXT("/Niagara/Modules/Beams/SpawnBeam.SpawnBeam");
	inline const TCHAR* const Script_SpawnBurst = TEXT("/Niagara/Modules/Emitter/SpawnBurst_Instantaneous.SpawnBurst_Instantaneous");
	inline const TCHAR* const Script_SpawnPerUnit = TEXT("/Niagara/Modules/Emitter/SpawnPerUnit.SpawnPerUnit");
	inline const TCHAR* const Script_SpawnRate = TEXT("/Niagara/Modules/Emitter/SpawnRate.SpawnRate");
	inline const TCHAR* const Script_SpriteFacingAndAlignment = TEXT("/Niagara/Modules/Update/Renderers/Sprite/SpriteFacingAndAlignment.SpriteFacingAndAlignment");
	inline const TCHAR* const Script_SpriteRotationRate = TEXT("/Niagara/Modules/Update/Orientation/SpriteRotationRate.SpriteRotationRate");
	inline const TCHAR* const Script_SubUVAnimationV2 = TEXT("/Niagara/Modules/Update/SubUV/V2/SubUVAnimation.SubUVAnimation");
	inline const TCHAR* const Script_UpdateBeam = TEXT("/Niagara/Modules/Beams/UpdateBeam.UpdateBeam");
	inline const TCHAR* const Script_UpdateMeshOrientation = TEXT("/Niagara/Modules/Update/Orientation/V2/UpdateMeshOrientation.UpdateMeshOrientation");

	// Enums
	inline const TCHAR* const Enum_AngleInput = TEXT("/Niagara/Enums/Angles/ENiagara_AngleInput.ENiagara_AngleInput");
	inline const TCHAR* const Enum_ArraySamplingMode = TEXT("/Niagara/Enums/ENiagaraArraySamplingMode.ENiagaraArraySamplingMode");
	inline const TCHAR* const Enum_AttributeSamplingApplyOutput = TEXT("/Niagara/Enums/ENiagara_AttributeSamplingApplyOutput.ENiagara_AttributeSamplingApplyOutput");
	inline const TCHAR* const Enum_BoneSamplingMode = TEXT("/Niagara/Enums/ENiagaraBoneSamplingMode.ENiagaraBoneSamplingMode");
	inline const TCHAR* const Enum_BooleanLogicOps = TEXT("/Niagara/DynamicInputs/Bool/ENiagaraBooleanLogicOps.ENiagaraBooleanLogicOps");
	inline const TCHAR* const Enum_CascadeNiagaraTwoVecChannels = TEXT("/Niagara/Enums/CascadeConversion/ECascadeNiagaraTwoVectorChannels.ECascadeNiagaraTwoVectorChannels");
	inline const TCHAR* const Enum_CoordinateSpace = TEXT("/Niagara/Enums/ENiagaraCoordinateSpace.ENiagaraCoordinateSpace");
	inline const TCHAR* const Enum_DynamicMaterialParametersInputMode = TEXT("/Niagara/Enums/Utility/ENiagara_DynamicMaterialParametersInputMode.ENiagara_DynamicMaterialParametersInputMode");
	inline const TCHAR* const Enum_EmitterLifeCycleMode = TEXT("/Niagara/Enums/ENiagaraEmitterLifeCycleMode.ENiagaraEmitterLifeCycleMode");
	inline const TCHAR* const Enum_EmitterStateOptions = TEXT("/Niagara/Enums/ENiagara_EmitterStateOptions.ENiagara_EmitterStateOptions");
	inline const TCHAR* const Enum_FPSPlayrate = TEXT("/Niagara/Enums/SpriteRenderer/ENiagara_FPSPlayrate.ENiagara_FPSPlayrate");
	inline const TCHAR* const Enum_GPUCollisionType = TEXT("/Niagara/Enums/ENiagara_GPUCollisionType.ENiagara_GPUCollisionType");
	inline const TCHAR* const Enum_InactiveMode = TEXT("/Niagara/Enums/ENiagaraInactiveMode.ENiagaraInactiveMode");
	inline const TCHAR* const Enum_IntegerConversionMode = TEXT("/Niagara/Enums/Utility/ENiagara_IntegerConversion.ENiagara_IntegerConversion");
	inline const TCHAR* const Enum_KillVolumeOptions = TEXT("/Niagara/Enums/ENiagaraKillVolumeOptions.ENiagaraKillVolumeOptions");
	inline const TCHAR* const Enum_LWCConvertPosToVec = TEXT("/Niagara/Enums/Transforms/ENiagara_LWCConvertPosToVec.ENiagara_LWCConvertPosToVec");
	inline const TCHAR* const Enum_MeshOrientationOptions = TEXT("/Niagara/Enums/Transforms/ENiagara_MeshOrientationOptions.ENiagara_MeshOrientationOptions");
	inline const TCHAR* const Enum_OffsetMode = TEXT("/Niagara/Enums/Transforms/ENiagara_OffsetMode.ENiagara_OffsetMode");
	inline const TCHAR* const Enum_OrbitChainMode = TEXT("/Niagara/Enums/CascadeConversion/ECascadeNiagaraOrbitChainMode.ECascadeNiagaraOrbitChainMode");
	inline const TCHAR* const Enum_OrientationAxis = TEXT("/Niagara/Enums/ENiagaraOrientationAxis.ENiagaraOrientationAxis");
	inline const TCHAR* const Enum_PositionInitializationMode = TEXT("/Niagara/Enums/ENiagara_PositionInitializationMode.ENiagara_PositionInitializationMode");
	inline const TCHAR* const Enum_RandomnessEvaluation = TEXT("/Niagara/Enums/ENiagaraRandomnessEvaluation.ENiagaraRandomnessEvaluation");
	inline const TCHAR* const Enum_RotationMode = TEXT("/Niagara/Enums/Transforms/ENiagara_RotationMode.ENiagara_RotationMode");
	inline const TCHAR* const Enum_ScaleSpriteSize = TEXT("/Niagara/Enums/SpriteRenderer/ENiagara_ScaleSpriteSize.ENiagara_ScaleSpriteSize");
	inline const TCHAR* const Enum_ShapePrimitive = TEXT("/Niagara/Enums/Location/ENiagara_LocationShapes.ENiagara_LocationShapes");
	inline const TCHAR* const Enum_SizeScaleMode = TEXT("/Niagara/Enums/ENiagara_SizeScaleMode.ENiagara_SizeScaleMode");
	inline const TCHAR* const Enum_SkelSamplingModeFull = TEXT("/Niagara/Enums/ENiagaraSkelSamplingModeFull.ENiagaraSkelSamplingModeFull");
	inline const TCHAR* const Enum_SocketSamplingMode = TEXT("/Niagara/Enums/ENiagaraSocketSamplingMode.ENiagaraSocketSamplingMode");
	inline const TCHAR* const Enum_SpriteRotationMode = TEXT("/Niagara/Enums/ENiagara_SpriteRotationMode.ENiagara_SpriteRotationMode");
	inline const TCHAR* const Enum_SubUVLookupModeV2 = TEXT("/Niagara/Enums/ENiagara_SubUVLookupModeV2.ENiagara_SubUVLookupModeV2");
	inline const TCHAR* const Enum_UnsetDirectSet = TEXT("/Niagara/Enums/Ribbons/ENiagara_UnsetDirectSet.ENiagara_UnsetDirectSet");
	inline const TCHAR* const Enum_Vec3Channel = TEXT("/Niagara/Enums/ENiagaraVector3_Channels.ENiagaraVector3_Channels");
	inline const TCHAR* const Enum_VelocityMode = TEXT("/Niagara/Enums/Utility/ENiagara_VelocityMode.ENiagara_VelocityMode");
	inline const TCHAR* const Enum_Vector3Channels = TEXT("/Niagara/Enums/ENiagaraVector3_Channels.ENiagaraVector3_Channels");
	inline const TCHAR* const Enum_WrapClamp = TEXT("/Niagara/Enums/ENiagara_WrapClamp.ENiagara_WrapClamp");

	// Enum values
	// MakeQuaternion DI "Quaternion From" == build from X/Y/Z Euler angles.
	inline constexpr int32 MakeQuaternionFromXYZ = 2;

	// Empty emitter template
	inline const TCHAR* const Template_CompletelyEmpty = TEXT("/Niagara/DefaultAssets/Templates/CascadeConversion/CompletelyEmpty");
}
