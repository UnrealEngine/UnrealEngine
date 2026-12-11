// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CascadeNiagaraConverterPaths.h"

namespace CascadeConvPaths
{
	// Dynamic-input scripts
	const TCHAR* const DI_AbsFloat = TEXT("/Niagara/DynamicInputs/Math/Abs_Float.Abs_Float");
	const TCHAR* const DI_AddFloats = TEXT("/Niagara/DynamicInputs/Add/Add_Float.Add_Float");
	const TCHAR* const DI_AddVector = TEXT("/Niagara/DynamicInputs/Add/Add_Vector.Add_Vector");
	const TCHAR* const DI_AddVectorToPosition = TEXT("/Niagara/DynamicInputs/Vectors/Position/AddVectorToPosition.AddVectorToPosition");
	const TCHAR* const DI_AngleConversion = TEXT("/Niagara/DynamicInputs/Angles/AngleConversion.AngleConversion");
	const TCHAR* const DI_BreakVec2 = TEXT("/Niagara/DynamicInputs/TypeConversions/BreakVector2D.BreakVector2D");
	const TCHAR* const DI_BreakVector = TEXT("/Niagara/DynamicInputs/TypeConversions/BreakVector.BreakVector");
	const TCHAR* const DI_CascadeRandomFloat = TEXT("/CascadeNiagaraConverterV2/DynamicInputs/CascadeRandomFloat.CascadeRandomFloat");
	const TCHAR* const DI_CascadeRandomVector = TEXT("/CascadeNiagaraConverterV2/DynamicInputs/CascadeRandomVector.CascadeRandomVector");
	const TCHAR* const DI_ClampFloat = TEXT("/Niagara/DynamicInputs/Clamp/ClampFloat.ClampFloat");
	const TCHAR* const DI_ColorFromCurve = TEXT("/Niagara/DynamicInputs/ValueFromCurve/ColorFromCurve.ColorFromCurve");
	const TCHAR* const DI_ColorFromVecAndFloat = TEXT("/Niagara/DynamicInputs/LinearColor/MakeLinearColorFromVectorAndFloat.MakeLinearColorFromVectorAndFloat");
	const TCHAR* const DI_DivideFloat = TEXT("/Niagara/DynamicInputs/Divide/Divide_Float.Divide_Float");
	const TCHAR* const DI_FloatFromCurve = TEXT("/Niagara/DynamicInputs/ValueFromCurve/FloatFromCurve.FloatFromCurve");
	const TCHAR* const DI_FloatFromInt = TEXT("/Niagara/DynamicInputs/TypeConversions/MakeFloatFromInt.MakeFloatFromInt");
	const TCHAR* const DI_FloatFromVec2 = TEXT("/Niagara/DynamicInputs/TypeConversions/MakeFloatFromVector2d.MakeFloatFromVector2d");
	const TCHAR* const DI_FloatFromVector = TEXT("/Niagara/DynamicInputs/TypeConversions/MakeFloatFromVector.MakeFloatFromVector");
	const TCHAR* const DI_IntFromFloat = TEXT("/Niagara/DynamicInputs/TypeConversions/MakeIntFromFloat.MakeIntFromFloat");
	const TCHAR* const DI_LerpFloat = TEXT("/Niagara/DynamicInputs/Lerp/Lerp_Float.Lerp_Float");
	const TCHAR* const DI_LerpVec2 = TEXT("/Niagara/DynamicInputs/Lerp/Lerp_Vector2.Lerp_Vector2");
	const TCHAR* const DI_LerpVector = TEXT("/Niagara/DynamicInputs/Lerp/Lerp_Vector.Lerp_Vector");
	const TCHAR* const DI_MakeCustomFloatFromBool = TEXT("/Niagara/DynamicInputs/TypeConversions/MakeCustomFloatFromBool.MakeCustomFloatFromBool");
	const TCHAR* const DI_MakeCustomVectorFromBool = TEXT("/Niagara/DynamicInputs/TypeConversions/MakeCustomVectorFromBool.MakeCustomVectorFromBool");
	const TCHAR* const DI_MakeQuaternion = TEXT("/Niagara/DynamicInputs/Rotation/MakeQuaternion.MakeQuaternion");
	const TCHAR* const DI_MakeVector = TEXT("/Niagara/DynamicInputs/TypeConversions/MakeVector.MakeVector");
	const TCHAR* const DI_MakeVector2D = TEXT("/Niagara/DynamicInputs/TypeConversions/MakeVector2D.MakeVector2D");
	const TCHAR* const DI_MakeVector4FromVectorAndFloat = TEXT("/Niagara/DynamicInputs/LinearColor/MakeVector4FromVectorAndFloat.MakeVector4FromVectorAndFloat");
	const TCHAR* const DI_MultiplyFloat = TEXT("/Niagara/DynamicInputs/Multiply/Multiply_Float.Multiply_Float");
	const TCHAR* const DI_MultiplyInt = TEXT("/Niagara/DynamicInputs/Multiply/Multiply_Int.Multiply_Int");
	const TCHAR* const DI_MultiplyLinearColor = TEXT("/Niagara/DynamicInputs/LinearColor/MultiplyLinearColor.MultiplyLinearColor");
	const TCHAR* const DI_MultiplyQuaternions = TEXT("/Niagara/DynamicInputs/Rotation/MultiplyQuaternion.MultiplyQuaternion");
	const TCHAR* const DI_MultiplyVec2 = TEXT("/Niagara/DynamicInputs/Multiply/Multiply_Vector2.Multiply_Vector2");
	const TCHAR* const DI_MultiplyVector = TEXT("/Niagara/DynamicInputs/Multiply/Multiply_Vector.Multiply_Vector");
	const TCHAR* const DI_MultiplyVectorByFloat = TEXT("/Niagara/DynamicInputs/Multiply/Multiply_VectorByFloat.Multiply_VectorByFloat");
	const TCHAR* const DI_ModuloInt = TEXT("/Niagara/DynamicInputs/Fmod/ModuloInt.ModuloInt");
	const TCHAR* const DI_NormalizedAngleToDegrees = TEXT("/Niagara/DynamicInputs/Angles/NormalizedAngleToDegrees.NormalizedAngleToDegrees");
	const TCHAR* const DI_PosToVec = TEXT("/Niagara/DynamicInputs/Transforms/ConvertPositionToVector.ConvertPositionToVector");
	const TCHAR* const DI_QuaternionFromAxisAngle = TEXT("/Niagara/DynamicInputs/TypeConversions/MakeQuatFromAxisAngle.MakeQuatFromAxisAngle");
	const TCHAR* const DI_RandomRangeFloat = TEXT("/Niagara/DynamicInputs/UniformRange/V2/RandomRangeFloat.RandomRangeFloat");
	const TCHAR* const DI_RandomRangeInt = TEXT("/Niagara/DynamicInputs/UniformRange/V2/RandomRangeInt.RandomRangeInt");
	const TCHAR* const DI_RandomRangeVec2 = TEXT("/Niagara/DynamicInputs/UniformRange/V2/RandomRangeVector2D.RandomRangeVector2D");
	const TCHAR* const DI_RandomRangeVector = TEXT("/Niagara/DynamicInputs/UniformRange/V2/RandomRangeVector.RandomRangeVector");
	const TCHAR* const DI_RotateVectorByQuaternion = TEXT("/Niagara/DynamicInputs/Vectors/RotateVectorByQuaternion.RotateVectorByQuaternion");
	const TCHAR* const DI_SelectVectorFromArray = TEXT("/Niagara/DynamicInputs/Arrays/SelectVectorFromArray.SelectVectorFromArray");
	const TCHAR* const DI_SetBoolByFloatComparison = TEXT("/Niagara/DynamicInputs/Bool/SetBoolByFloatComparison.SetBoolByFloatComparison");
	const TCHAR* const DI_SplitVector = TEXT("/Niagara/DynamicInputs/CascadeConversion/SplitVector.SplitVector");
	const TCHAR* const DI_SubtractVector = TEXT("/Niagara/DynamicInputs/Subtract/Subtract_Vector.Subtract_Vector");
	const TCHAR* const DI_TransformPosition = TEXT("/Niagara/DynamicInputs/Transforms/Position/TransformPosition.TransformPosition");
	const TCHAR* const DI_TransformVector = TEXT("/Niagara/DynamicInputs/Transforms/TransformVector.TransformVector");
	const TCHAR* const DI_Vec2FromCurve = TEXT("/Niagara/DynamicInputs/ValueFromCurve/Vector2DFromCurve.Vector2DFromCurve");
	const TCHAR* const DI_Vec2FromFloat = TEXT("/Niagara/DynamicInputs/TypeConversions/Vector2DFromFloat.Vector2DFromFloat");
	const TCHAR* const DI_VecToPos = TEXT("/Niagara/DynamicInputs/Transforms/ConvertVectorToPosition.ConvertVectorToPosition");
	const TCHAR* const DI_VectorFromCurve = TEXT("/Niagara/DynamicInputs/ValueFromCurve/VectorFromCurve.VectorFromCurve");
	const TCHAR* const DI_VectorFromFloat = TEXT("/Niagara/DynamicInputs/TypeConversions/VectorFromFloat.VectorFromFloat");
	const TCHAR* const DI_VectorLengthSafe = TEXT("/Niagara/DynamicInputs/TypeConversions/VectorLengthSafe.VectorLengthSafe");

	// Attributes used as curve indices / linked-parameter sources. Emitter.LoopedAge (seconds) is Cascade's emitter time
	// (initial/spawn + emitter-time modules); Particles.NormalizedAge (0-1) is the particle's relative age (over-life modules).
	const FName Attr_EmitterLoopedAge = FName("Emitter.LoopedAge");
	const FName Attr_ParticlesNormalizedAge = FName("Particles.NormalizedAge");
	const FName Attr_CascadeEmitterTime = FName("Emitter.CascadeEmitterTime");
	const FName Attr_CascadeEventKeepsPosition = FName("Particles.CascadeEventKeepsPosition");
	const FName Attr_CascadeEventPreSetterPosition = FName("Particles.CascadeEventPreSetterPosition");
	const FName Attr_CascadeSubUVRandomImageTime = FName("Particles.CascadeSubUVRandomImageTime");
	const FName Attr_CascadeSystemDelay = FName("System.CascadeSystemDelay");
	const FName Attr_CascadeMeshLockedAxisBase = FName("Particles.CascadeMeshLockedAxisBase");
	const FName Attr_CascadeMeshOwnerRotation = FName("Particles.CascadeMeshOwnerRotation");
	const FName Attr_CascadeMeshPreRotation = FName("Particles.CascadeMeshPreRotation");
	const FName Attr_CascadeMeshRotationEuler = FName("Particles.CascadeMeshRotationEuler");

	// Module scripts
	const TCHAR* const Script_AccelerationForce = TEXT("/Niagara/Modules/Update/Forces/AccelerationForce.AccelerationForce");
	const TCHAR* const Script_AddVelocity = TEXT("/Niagara/Modules/Spawn/Velocity/AddVelocity.AddVelocity");
	const TCHAR* const Script_AddVelocityFromPoint = TEXT("/Niagara/Modules/Spawn/Velocity/AddVelocityFromPoint.AddVelocityFromPoint");
	const TCHAR* const Script_ApplyVectorField = TEXT("/Niagara/VectorFields/ApplyVectorField.ApplyVectorField");
	const TCHAR* const Script_BeamEmitterSetup = TEXT("/Niagara/Modules/Beams/BeamEmitterSetup.BeamEmitterSetup");
	const TCHAR* const Script_CameraOffset = TEXT("/Niagara/Modules/Update/Camera/CameraOffset.CameraOffset");
	const TCHAR* const Script_CascadeBoneSocketLocation = TEXT("/CascadeNiagaraConverterV2/Modules/CascadeBoneSocketLocation.CascadeBoneSocketLocation");
	const TCHAR* const Script_CascadeBoneSocketLocationUpdate = TEXT("/CascadeNiagaraConverterV2/Modules/CascadeBoneSocketLocationUpdate.CascadeBoneSocketLocationUpdate");
	const TCHAR* const Script_CascadeEventKill = TEXT("/CascadeNiagaraConverterV2/Modules/CascadeEventKill.CascadeEventKill");
	const TCHAR* const Script_CascadeEventReceive = TEXT("/CascadeNiagaraConverterV2/Modules/CascadeEventReceive.CascadeEventReceive");
	const TCHAR* const Script_CascadeEventWrite = TEXT("/CascadeNiagaraConverterV2/Modules/CascadeEventWrite.CascadeEventWrite");
	const TCHAR* const Script_CascadeEventWriteSpawn = TEXT("/CascadeNiagaraConverterV2/Modules/CascadeEventWriteSpawn.CascadeEventWriteSpawn");
	const TCHAR* const Script_CascadeLocalVectorField = TEXT("/CascadeNiagaraConverterV2/Modules/CascadeLocalVectorField.CascadeLocalVectorField");
	const TCHAR* const Script_CascadeLocationEmitterDirect = TEXT("/CascadeNiagaraConverterV2/Modules/CascadeLocationEmitterDirect.CascadeLocationEmitterDirect");
	const TCHAR* const Script_CascadeLocationEmitterDirectUpdate = TEXT("/CascadeNiagaraConverterV2/Modules/CascadeLocationEmitterDirectUpdate.CascadeLocationEmitterDirectUpdate");
	const TCHAR* const Script_CascadeLocationEmitterFromCpu =TEXT("/CascadeNiagaraConverterV2/Modules/CascadeLocationEmitterFromCpu.CascadeLocationEmitterFromCpu");
	const TCHAR* const Script_CascadeLocationTriangle = TEXT("/CascadeNiagaraConverterV2/Modules/CascadeLocationTriangle.CascadeLocationTriangle");
	const TCHAR* const Script_CascadeSkelMeshRequireMesh = TEXT("/CascadeNiagaraConverterV2/Modules/CascadeSkelMeshRequireMesh.CascadeSkelMeshRequireMesh");
	const TCHAR* const Script_CascadeSkelSurfaceCentroid = TEXT("/CascadeNiagaraConverterV2/Modules/CascadeSkelSurfaceCentroid.CascadeSkelSurfaceCentroid");
	const TCHAR* const Script_CascadeSkelSurfaceCentroidUpdate = TEXT("/CascadeNiagaraConverterV2/Modules/CascadeSkelSurfaceCentroidUpdate.CascadeSkelSurfaceCentroidUpdate");
	const TCHAR* const Script_CascadeTrailShared = TEXT("/CascadeNiagaraConverterV2/Modules/CascadeTrailShared.CascadeTrailShared");
	const TCHAR* const Script_Collision = TEXT("/Niagara/Modules/Collision/Collision.Collision");
	const TCHAR* const Script_Color = TEXT("/Niagara/Modules/Update/Color/Color.Color");
	const TCHAR* const Script_Drag = TEXT("/Niagara/Modules/Update/Forces/Drag.Drag");
	const TCHAR* const Script_DynamicMaterialParameters = TEXT("/Niagara/Modules/Update/Material/DynamicMaterialParameters.DynamicMaterialParameters");
	const TCHAR* const Script_EmitterState = TEXT("/Niagara/Modules/Emitter/EmitterState.EmitterState");
	const TCHAR* const Script_GenerateDeathEvent = TEXT("/Niagara/Modules/Events/GenerateDeathEvent.GenerateDeathEvent");
	const TCHAR* const Script_GenerateLocationEvent = TEXT("/Niagara/Modules/Events/GenerateLocationEvent.GenerateLocationEvent");
	const TCHAR* const Script_InheritParentVelocity = TEXT("/Niagara/Modules/Update/Velocity/InheritVelocity.InheritVelocity");
	const TCHAR* const Script_InitialMeshOrientation = TEXT("/Niagara/Modules/Spawn/Orientation/V3/InitialMeshOrientation.InitialMeshOrientation");
	const TCHAR* const Script_InitializeParticle = TEXT("/Niagara/Modules/Spawn/Initialization/V2/InitializeParticle.InitializeParticle");
	const TCHAR* const Script_KillParticles = TEXT("/Niagara/Modules/Update/Lifetime/KillParticles.KillParticles");
	const TCHAR* const Script_KillParticlesInVolume = TEXT("/Niagara/Modules/Update/Lifetime/KillParticlesInVolume.KillParticlesInVolume");
	const TCHAR* const Script_LightProperties = TEXT("/Niagara/Modules/CascadeConversion/CascadeConversion_LightProperties.CascadeConversion_LightProperties");
	const TCHAR* const Script_LineAttractor = TEXT("/Niagara/Modules/Update/Forces/LineAttractionForce.LineAttractionForce");
	const TCHAR* const Script_LocationShape = TEXT("/Niagara/Modules/Spawn/Location/V2/ShapeLocation.ShapeLocation");
	const TCHAR* const Script_MeshCameraFacingOption = TEXT("/CascadeNiagaraConverterV2/Modules/MeshCameraFacingOptionToNiagara.MeshCameraFacingOptionToNiagara");
	const TCHAR* const Script_Orbit = TEXT("/Niagara/Modules/CascadeConversion/CascadeConversion_Orbit.CascadeConversion_Orbit");
	const TCHAR* const Script_ParticleState = TEXT("/Niagara/Modules/Update/Lifetime/ParticleState.ParticleState");
	const TCHAR* const Script_PointAttractor = TEXT("/Niagara/Modules/Update/Forces/PointAttractionForce.PointAttractionForce");
	const TCHAR* const Script_ReceiveDeathEvent = TEXT("/Niagara/Modules/Events/ReceiveDeathEvent.ReceiveDeathEvent");
	const TCHAR* const Script_ReceiveLocationEvent = TEXT("/Niagara/Modules/Events/ReceiveLocationEvent.ReceiveLocationEvent");
	const TCHAR* const Script_SampleVectorField = TEXT("/Niagara/VectorFields/SampleVectorField.SampleVectorField");
	const TCHAR* const Script_ScaleColor = TEXT("/Niagara/Modules/Update/Color/ScaleColor.ScaleColor");
	const TCHAR* const Script_ScaleMeshSize = TEXT("/Niagara/Modules/Update/Size/ScaleMeshSize.ScaleMeshSize");
	const TCHAR* const Script_ScaleMeshSizeBySpeed = TEXT("/Niagara/Modules/Update/Size/ScaleMeshSizeBySpeed.ScaleMeshSizeBySpeed");
	const TCHAR* const Script_ScaleRibbonWidth = TEXT("/Niagara/Modules/Ribbons/ScaleRibbonWidth.ScaleRibbonWidth");
	const TCHAR* const Script_ScaleSpriteSize = TEXT("/Niagara/Modules/Update/Size/ScaleSpriteSize.ScaleSpriteSize");
	const TCHAR* const Script_ScaleSpriteSizeBySpeed = TEXT("/Niagara/Modules/Update/Size/ScaleSpriteSizeBySpeed.ScaleSpriteSizeBySpeed");
	const TCHAR* const Script_ScaleVelocity = TEXT("/Niagara/Modules/Update/Velocity/ScaleVelocity.ScaleVelocity");
	const TCHAR* const Script_SkeletalMeshLocation = TEXT("/Niagara/Modules/Spawn/Location/V2/SkeletalMeshLocation.SkeletalMeshLocation");
	const TCHAR* const Script_SolveForcesAndVelocity = TEXT("/Niagara/Modules/Solvers/SolveForcesAndVelocity.SolveForcesAndVelocity");
	const TCHAR* const Script_SolveOrbit = TEXT("/Niagara/Modules/CascadeConversion/CascadeConversion_SolveOrbit.CascadeConversion_SolveOrbit");
	const TCHAR* const Script_SourceMovement = TEXT("/CascadeNiagaraConverterV2/Modules/SourceMovementModule.SourceMovementModule");
	const TCHAR* const Script_SpawnBeam = TEXT("/Niagara/Modules/Beams/SpawnBeam.SpawnBeam");
	const TCHAR* const Script_SpawnBurst = TEXT("/Niagara/Modules/Emitter/SpawnBurst_Instantaneous.SpawnBurst_Instantaneous");
	const TCHAR* const Script_SpawnPerUnit = TEXT("/Niagara/Modules/Emitter/SpawnPerUnit.SpawnPerUnit");
	const TCHAR* const Script_SpawnRate = TEXT("/Niagara/Modules/Emitter/SpawnRate.SpawnRate");
	const TCHAR* const Script_SpriteFacingAndAlignment = TEXT("/Niagara/Modules/Update/Renderers/Sprite/SpriteFacingAndAlignment.SpriteFacingAndAlignment");
	const TCHAR* const Script_SpriteRotationRate = TEXT("/Niagara/Modules/Update/Orientation/SpriteRotationRate.SpriteRotationRate");
	const TCHAR* const Script_SubImageIndex = TEXT("/CascadeNiagaraConverterV2/Modules/CascadeSubImageIndex.CascadeSubImageIndex");
	const TCHAR* const Script_SubUVAnimationV2 = TEXT("/Niagara/Modules/Update/SubUV/V2/SubUVAnimation.SubUVAnimation");
	const TCHAR* const Script_UpdateBeam = TEXT("/Niagara/Modules/Beams/UpdateBeam.UpdateBeam");
	const TCHAR* const Script_UpdateMeshOrientation = TEXT("/Niagara/Modules/Update/Orientation/V2/UpdateMeshOrientation.UpdateMeshOrientation");

	// Enums
	const TCHAR* const Enum_AngleInput = TEXT("/Niagara/Enums/Angles/ENiagara_AngleInput.ENiagara_AngleInput");
	const TCHAR* const Enum_ArraySamplingMode = TEXT("/Niagara/Enums/ENiagaraArraySamplingMode.ENiagaraArraySamplingMode");
	const TCHAR* const Enum_AttributeSamplingApplyOutput = TEXT("/Niagara/Enums/ENiagara_AttributeSamplingApplyOutput.ENiagara_AttributeSamplingApplyOutput");
	const TCHAR* const Enum_BoneSamplingMode = TEXT("/Niagara/Enums/ENiagaraBoneSamplingMode.ENiagaraBoneSamplingMode");
	const TCHAR* const Enum_BooleanLogicOps = TEXT("/Niagara/DynamicInputs/Bool/ENiagaraBooleanLogicOps.ENiagaraBooleanLogicOps");
	const TCHAR* const Enum_CascadeNiagaraTwoVecChannels = TEXT("/Niagara/Enums/CascadeConversion/ECascadeNiagaraTwoVectorChannels.ECascadeNiagaraTwoVectorChannels");
	const TCHAR* const Enum_CoordinateSpace = TEXT("/Niagara/Enums/ENiagaraCoordinateSpace.ENiagaraCoordinateSpace");
	const TCHAR* const Enum_DynamicMaterialParametersInputMode = TEXT("/Niagara/Enums/Utility/ENiagara_DynamicMaterialParametersInputMode.ENiagara_DynamicMaterialParametersInputMode");
	const TCHAR* const Enum_EmitterLifeCycleMode = TEXT("/Niagara/Enums/ENiagaraEmitterLifeCycleMode.ENiagaraEmitterLifeCycleMode");
	const TCHAR* const Enum_EmitterStateOptions = TEXT("/Niagara/Enums/ENiagara_EmitterStateOptions.ENiagara_EmitterStateOptions");
	const TCHAR* const Enum_FPSPlayrate = TEXT("/Niagara/Enums/SpriteRenderer/ENiagara_FPSPlayrate.ENiagara_FPSPlayrate");
	const TCHAR* const Enum_GPUCollisionType = TEXT("/Niagara/Enums/ENiagara_GPUCollisionType.ENiagara_GPUCollisionType");
	const TCHAR* const Enum_InactiveMode = TEXT("/Niagara/Enums/ENiagaraInactiveMode.ENiagaraInactiveMode");
	const TCHAR* const Enum_InfiniteLoopDuration = TEXT("/Niagara/Enums/ENiagara_InfiniteLoopDuration.ENiagara_InfiniteLoopDuration");
	const TCHAR* const Enum_IntegerConversionMode = TEXT("/Niagara/Enums/Utility/ENiagara_IntegerConversion.ENiagara_IntegerConversion");
	const TCHAR* const Enum_KillVolumeOptions = TEXT("/Niagara/Enums/ENiagaraKillVolumeOptions.ENiagaraKillVolumeOptions");
	const TCHAR* const Enum_LWCConvertPosToVec = TEXT("/Niagara/Enums/Transforms/ENiagara_LWCConvertPosToVec.ENiagara_LWCConvertPosToVec");
	const TCHAR* const Enum_MeshOrientationOptions = TEXT("/Niagara/Enums/Transforms/ENiagara_MeshOrientationOptions.ENiagara_MeshOrientationOptions");
	const TCHAR* const Enum_OffsetMode = TEXT("/Niagara/Enums/Transforms/ENiagara_OffsetMode.ENiagara_OffsetMode");
	const TCHAR* const Enum_OrbitChainMode = TEXT("/Niagara/Enums/CascadeConversion/ECascadeNiagaraOrbitChainMode.ECascadeNiagaraOrbitChainMode");
	const TCHAR* const Enum_OrientationAxis = TEXT("/Niagara/Enums/ENiagaraOrientationAxis.ENiagaraOrientationAxis");
	const TCHAR* const Enum_PositionInitializationMode = TEXT("/Niagara/Enums/ENiagara_PositionInitializationMode.ENiagara_PositionInitializationMode");
	const TCHAR* const Enum_RandomnessEvaluation = TEXT("/Niagara/Enums/ENiagaraRandomnessEvaluation.ENiagaraRandomnessEvaluation");
	const TCHAR* const Enum_RotationMode = TEXT("/Niagara/Enums/Transforms/ENiagara_RotationMode.ENiagara_RotationMode");
	const TCHAR* const Enum_ScaleMode = TEXT("/Niagara/Enums/Transforms/ENiagara_ScaleMode.ENiagara_ScaleMode");
	const TCHAR* const Enum_ScaleSpriteSize = TEXT("/Niagara/Enums/SpriteRenderer/ENiagara_ScaleSpriteSize.ENiagara_ScaleSpriteSize");
	const TCHAR* const Enum_ShapePrimitive = TEXT("/Niagara/Enums/Location/ENiagara_LocationShapes.ENiagara_LocationShapes");
	const TCHAR* const Enum_SizeScaleMode = TEXT("/Niagara/Enums/ENiagara_SizeScaleMode.ENiagara_SizeScaleMode");
	const TCHAR* const Enum_SkelMeshPositionSamplingMode = TEXT("/Niagara/Enums/ENiagaraSkelMeshPositionSamplingMode.ENiagaraSkelMeshPositionSamplingMode");
	const TCHAR* const Enum_SkelSamplingModeFull =TEXT("/Niagara/Enums/ENiagaraSkelSamplingModeFull.ENiagaraSkelSamplingModeFull");
	const TCHAR* const Enum_SocketSamplingMode = TEXT("/Niagara/Enums/ENiagaraSocketSamplingMode.ENiagaraSocketSamplingMode");
	const TCHAR* const Enum_SpriteRotationMode = TEXT("/Niagara/Enums/ENiagara_SpriteRotationMode.ENiagara_SpriteRotationMode");
	const TCHAR* const Enum_SubUVLookupModeV2 = TEXT("/Niagara/Enums/ENiagara_SubUVLookupModeV2.ENiagara_SubUVLookupModeV2");
	const TCHAR* const Enum_UnsetDirectSet = TEXT("/Niagara/Enums/Ribbons/ENiagara_UnsetDirectSet.ENiagara_UnsetDirectSet");
	const TCHAR* const Enum_Vec3Channel = TEXT("/Niagara/Enums/ENiagaraVector3_Channels.ENiagaraVector3_Channels");
	const TCHAR* const Enum_VelocityMode = TEXT("/Niagara/Enums/Utility/ENiagara_VelocityMode.ENiagara_VelocityMode");
	const TCHAR* const Enum_Vector3Channels = TEXT("/Niagara/Enums/ENiagaraVector3_Channels.ENiagaraVector3_Channels");
	const TCHAR* const Enum_WrapClamp = TEXT("/Niagara/Enums/ENiagara_WrapClamp.ENiagara_WrapClamp");

	// Empty emitter template
	const TCHAR* const Template_CompletelyEmpty = TEXT("/Niagara/DefaultAssets/Templates/CascadeConversion/CompletelyEmpty");
}
