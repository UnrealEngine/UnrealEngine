// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "Curves/CurveLinearColorAtlas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "MaterialDomain.h"
#include "MaterialExpressionIO.h"
#include "MaterialHLSLGenerator.h"
#include "MaterialHLSLTree.h"
#include "Materials/Material.h"
#include "Materials/MaterialAttributeDefinitionMap.h"
#include "Materials/MaterialExpression.h"
#include "Materials/MaterialExpressionAbs.h"
#include "Materials/MaterialExpressionAbsorptionMediumMaterialOutput.h"
#include "Materials/MaterialExpressionActorPositionWS.h"
#include "Materials/MaterialExpressionAdd.h"
#include "Materials/MaterialExpressionAntialiasedTextureMask.h"
#include "Materials/MaterialExpressionAppendVector.h"
#include "Materials/MaterialExpressionArccosine.h"
#include "Materials/MaterialExpressionArccosineFast.h"
#include "Materials/MaterialExpressionArcsine.h"
#include "Materials/MaterialExpressionArcsineFast.h"
#include "Materials/MaterialExpressionArctangent.h"
#include "Materials/MaterialExpressionArctangent2.h"
#include "Materials/MaterialExpressionArctangent2Fast.h"
#include "Materials/MaterialExpressionArctangentFast.h"
#include "Materials/MaterialExpressionAtmosphericLightColor.h"
#include "Materials/MaterialExpressionAtmosphericLightVector.h"
#include "Materials/MaterialExpressionBentNormalCustomOutput.h"
#include "Materials/MaterialExpressionBinaryOp.h"
#include "Materials/MaterialExpressionBlackBody.h"
#include "Materials/MaterialExpressionBlendMaterialAttributes.h"
#include "Materials/MaterialExpressionBreakMaterialAttributes.h"
#include "Materials/MaterialExpressionBumpOffset.h"
#include "Materials/MaterialExpressionCameraPositionWS.h"
#include "Materials/MaterialExpressionCameraVectorWS.h"
#include "Materials/MaterialExpressionCeil.h"
#include "Materials/MaterialExpressionChannelMaskParameter.h"
#include "Materials/MaterialExpressionClamp.h"
#include "Materials/MaterialExpressionClearCoatNormalCustomOutput.h"
#include "Materials/MaterialExpressionCloudLayer.h"
#include "Materials/MaterialExpressionCollectionParameter.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant2Vector.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionConstant4Vector.h"
#include "Materials/MaterialExpressionConstantBiasScale.h"
#include "Materials/MaterialExpressionCosine.h"
#include "Materials/MaterialExpressionCrossProduct.h"
#include "Materials/MaterialExpressionCurveAtlasRowParameter.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionDataDrivenShaderPlatformInfoSwitch.h"
#include "Materials/MaterialExpressionDBufferTexture.h"
#include "Materials/MaterialExpressionDDX.h"
#include "Materials/MaterialExpressionDDY.h"
#include "Materials/MaterialExpressionDecalColor.h"
#include "Materials/MaterialExpressionDecalDerivative.h"
#include "Materials/MaterialExpressionDecalLifetimeOpacity.h"
#include "Materials/MaterialExpressionDecalMipmapLevel.h"
#include "Materials/MaterialExpressionDeltaTime.h"
#include "Materials/MaterialExpressionDepthFade.h"
#include "Materials/MaterialExpressionDepthOfFieldFunction.h"
#include "Materials/MaterialExpressionDeriveNormalZ.h"
#include "Materials/MaterialExpressionDesaturation.h"
#include "Materials/MaterialExpressionDistance.h"
#include "Materials/MaterialExpressionDistanceCullFade.h"
#include "Materials/MaterialExpressionDistanceFieldApproxAO.h"
#include "Materials/MaterialExpressionDistanceFieldGradient.h"
#include "Materials/MaterialExpressionDistanceFieldsRenderingSwitch.h"
#include "Materials/MaterialExpressionDistanceToNearestSurface.h"
#include "Materials/MaterialExpressionDivide.h"
#include "Materials/MaterialExpressionDotProduct.h"
#include "Materials/MaterialExpressionDoubleVectorParameter.h"
#include "Materials/MaterialExpressionDynamicParameter.h"
#include "Materials/MaterialExpressionExecBegin.h"
#include "Materials/MaterialExpressionExecEnd.h"
#include "Materials/MaterialExpressionExponential.h"
#include "Materials/MaterialExpressionExponential2.h"
#include "Materials/MaterialExpressionEyeAdaptation.h"
#include "Materials/MaterialExpressionEyeAdaptationInverse.h"
#include "Materials/MaterialExpressionFeatureLevelSwitch.h"
#include "Materials/MaterialExpressionFloor.h"
#include "Materials/MaterialExpressionFmod.h"
#include "Materials/MaterialExpressionAtmosphericFogColor.h"
#include "Materials/MaterialExpressionFontSample.h"
#include "Materials/MaterialExpressionForLoop.h"
#include "Materials/MaterialExpressionFrac.h"
#include "Materials/MaterialExpressionFresnel.h"
#include "Materials/MaterialExpressionFunctionInput.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionGenericConstant.h"
#include "Materials/MaterialExpressionGetLocal.h"
#include "Materials/MaterialExpressionGetMaterialAttributes.h"
#include "Materials/MaterialExpressionGIReplace.h"
#include "Materials/MaterialExpressionHairAttributes.h"
#include "Materials/MaterialExpressionHairColor.h"
#include "Materials/MaterialExpressionHsvToRgb.h"
#include "Materials/MaterialExpressionIf.h"
#include "Materials/MaterialExpressionIfThenElse.h"
#include "Materials/MaterialExpressionInverseLinearInterpolate.h"
#include "Materials/MaterialExpressionIsOrthographic.h"
#include "Materials/MaterialExpressionLength.h"
#include "Materials/MaterialExpressionLightmapUVs.h"
#include "Materials/MaterialExpressionLightVector.h"
#include "Materials/MaterialExpressionLinearInterpolate.h"
#include "Materials/MaterialExpressionLightmassReplace.h"
#include "Materials/MaterialExpressionLocalPosition.h"
#include "Materials/MaterialExpressionLogarithm.h"
#include "Materials/MaterialExpressionLogarithm10.h"
#include "Materials/MaterialExpressionLogarithm2.h"
#include "Materials/MaterialExpressionMakeMaterialAttributes.h"
#include "Materials/MaterialExpressionMapARPassthroughCameraUV.h"
#include "Materials/MaterialExpressionMaterialAttributeLayers.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionMaterialProxyReplace.h"
#include "Materials/MaterialExpressionMax.h"
#include "Materials/MaterialExpressionMin.h"
#include "Materials/MaterialExpressionModulo.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionNamedReroute.h"
#include "Materials/MaterialExpressionNaniteReplace.h"
#include "Materials/MaterialExpressionNoise.h"
#include "Materials/MaterialExpressionNormalize.h"
#include "Materials/MaterialExpressionNeuralPostProcessNode.h"
#include "Materials/MaterialExpressionObjectBounds.h"
#include "Materials/MaterialExpressionObjectLocalBounds.h"
#include "Materials/MaterialExpressionBounds.h"
#include "Materials/MaterialExpressionObjectOrientation.h"
#include "Materials/MaterialExpressionObjectPositionWS.h"
#include "Materials/MaterialExpressionObjectRadius.h"
#include "Materials/MaterialExpressionOneMinus.h"
#include "Materials/MaterialExpressionPanner.h"
#include "Materials/MaterialExpressionParameter.h"
#include "Materials/MaterialExpressionParticleColor.h"
#include "Materials/MaterialExpressionParticleDirection.h"
#include "Materials/MaterialExpressionParticleMacroUV.h"
#include "Materials/MaterialExpressionParticleMotionBlurFade.h"
#include "Materials/MaterialExpressionParticlePositionWS.h"
#include "Materials/MaterialExpressionParticleRadius.h"
#include "Materials/MaterialExpressionParticleRandom.h"
#include "Materials/MaterialExpressionParticleRelativeTime.h"
#include "Materials/MaterialExpressionParticleSize.h"
#include "Materials/MaterialExpressionParticleSpeed.h"
#include "Materials/MaterialExpressionParticleSubUVProperties.h"
#include "Materials/MaterialExpressionPathTracingBufferTexture.h"
#include "Materials/MaterialExpressionPathTracingQualitySwitch.h"
#include "Materials/MaterialExpressionPathTracingRayTypeSwitch.h"
#include "Materials/MaterialExpressionPerInstanceCustomData.h"
#include "Materials/MaterialExpressionPerInstanceFadeAmount.h"
#include "Materials/MaterialExpressionPerInstanceRandom.h"
#include "Materials/MaterialExpressionPixelDepth.h"
#include "Materials/MaterialExpressionPixelNormalWS.h"
#include "Materials/MaterialExpressionPower.h"
#include "Materials/MaterialExpressionPrecomputedAOMask.h"
#include "Materials/MaterialExpressionPreSkinnedLocalBounds.h"
#include "Materials/MaterialExpressionPreSkinnedNormal.h"
#include "Materials/MaterialExpressionPreSkinnedPosition.h"
#include "Materials/MaterialExpressionPreviousFrameSwitch.h"
#include "Materials/MaterialExpressionSamplePhysicsField.h"
#include "Materials/MaterialExpressionSphericalParticleOpacity.h"
#include "Materials/MaterialExpressionQualitySwitch.h"
#include "Materials/MaterialExpressionRayTracingQualitySwitch.h"
#include "Materials/MaterialExpressionReflectionCapturePassSwitch.h"
#include "Materials/MaterialExpressionReflectionVectorWS.h"
#include "Materials/MaterialExpressionReroute.h"
#include "Materials/MaterialExpressionRgbToHsv.h"
#include "Materials/MaterialExpressionRotateAboutAxis.h"
#include "Materials/MaterialExpressionRotator.h"
#include "Materials/MaterialExpressionRound.h"
#include "Materials/MaterialExpressionRuntimeVirtualTextureOutput.h"
#include "Materials/MaterialExpressionRuntimeVirtualTextureReplace.h"
#include "Materials/MaterialExpressionRuntimeVirtualTextureSample.h"
#include "Materials/MaterialExpressionRuntimeVirtualTextureSampleParameter.h"
#include "Materials/MaterialExpressionSaturate.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionSceneColor.h"
#include "Materials/MaterialExpressionSceneDepth.h"
#include "Materials/MaterialExpressionSceneDepthWithoutWater.h"
#include "Materials/MaterialExpressionSceneTexelSize.h"
#include "Materials/MaterialExpressionSceneTexture.h"
#include "Materials/MaterialExpressionScreenPosition.h"
#include "Materials/MaterialExpressionSetLocal.h"
#include "Materials/MaterialExpressionSetMaterialAttributes.h"
#include "Materials/MaterialExpressionShaderStageSwitch.h"
#include "Materials/MaterialExpressionShadingModel.h"
#include "Materials/MaterialExpressionShadingPathSwitch.h"
#include "Materials/MaterialExpressionShadowReplace.h"
#include "Materials/MaterialExpressionSingleLayerWaterMaterialOutput.h"
#include "Materials/MaterialExpressionSign.h"
#include "Materials/MaterialExpressionSine.h"
#include "Materials/MaterialExpressionSkyAtmosphereLightDirection.h"
#include "Materials/MaterialExpressionSkyAtmosphereLightIlluminance.h"
#include "Materials/MaterialExpressionSkyAtmosphereViewLuminance.h"
#include "Materials/MaterialExpressionSkyLightEnvMapSample.h"
#include "Materials/MaterialExpressionSmoothStep.h"
#include "Materials/MaterialExpressionSobol.h"
#include "Materials/MaterialExpressionSpeedTree.h"
#include "Materials/MaterialExpressionSphereMask.h"
#include "Materials/MaterialExpressionSquareRoot.h"
#include "Materials/MaterialExpressionSRGBColorToWorkingColorSpace.h"
#include "Materials/MaterialExpressionStaticBool.h"
#include "Materials/MaterialExpressionStaticComponentMaskParameter.h"
#include "Materials/MaterialExpressionStaticSwitch.h"
#include "Materials/MaterialExpressionStaticSwitchParameter.h"
#include "Materials/MaterialExpressionStep.h"
#include "Materials/MaterialExpressionSubtract.h"
#include "Materials/MaterialExpressionSwitch.h"
#include "Materials/MaterialExpressionTangent.h"
#include "Materials/MaterialExpressionTangentOutput.h"
#include "Materials/MaterialExpressionTemporalSobol.h"
#include "Materials/MaterialExpressionTextureCollection.h"
#include "Materials/MaterialExpressionTextureCollectionParameter.h"
#include "Materials/MaterialExpressionTextureCoordinate.h"
#include "Materials/MaterialExpressionTextureObject.h"
#include "Materials/MaterialExpressionTextureObjectFromCollection.h"
#include "Materials/MaterialExpressionTextureObjectParameter.h"
#include "Materials/MaterialExpressionTextureProperty.h"
#include "Materials/MaterialExpressionTextureSample.h"
#include "Materials/MaterialExpressionTextureSampleParameter.h"
#include "Materials/MaterialExpressionThinTranslucentMaterialOutput.h"
#include "Materials/MaterialExpressionTime.h"
#include "Materials/MaterialExpressionTransform.h"
#include "Materials/MaterialExpressionTransformPosition.h"
#include "Materials/MaterialExpressionTruncate.h"
#include "Materials/MaterialExpressionTruncateLWC.h"
#include "Materials/MaterialExpressionTwoSidedSign.h"
#include "Materials/MaterialExpressionVectorNoise.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "Materials/MaterialExpressionVertexInterpolator.h"
#include "Materials/MaterialExpressionVertexNormalWS.h"
#include "Materials/MaterialExpressionVertexTangentWS.h"
#include "Materials/MaterialExpressionViewProperty.h"
#include "Materials/MaterialExpressionViewSize.h"
#include "Materials/MaterialExpressionVirtualTextureFeatureSwitch.h"
#include "Materials/MaterialExpressionVolumetricAdvancedMaterialInput.h"
#include "Materials/MaterialExpressionVolumetricAdvancedMaterialOutput.h"
#include "Materials/MaterialExpressionWhileLoop.h"
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Materials/MaterialFunctionInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "MaterialShared.h"
#include "Misc/MemStackUtility.h"
#include "RenderUtils.h"
#include "ColorManagement/ColorSpace.h"

#include "Materials/MaterialIREmitter.h"

namespace MIR = UE::MIR;

/* Constants */

void UMaterialExpression::Build(MIR::FEmitter& Emitter)
{
	Emitter.Error(TEXT("Unsupported material expression."));
} 

void UMaterialExpressionConstant::Build(MIR::FEmitter& Emitter)
{
	MIR::FValue* Value = Emitter.EmitConstantFloatScalar(R);
	Emitter.Output(GetOutput(0), Value);
}

void UMaterialExpressionConstant2Vector::Build(MIR::FEmitter& Emitter)
{
	MIR::FValue* Value = Emitter.EmitConstantFloat2({ R, G });
	Emitter.Output(GetOutput(0), Value);
	for (int i = 0; i < 2; ++i)
	{
		Emitter.Output(GetOutput(i + 1), Emitter.EmitSubscript(Value, i));
	}
}

void UMaterialExpressionConstant3Vector::Build(MIR::FEmitter& Emitter)
{
	MIR::FValue* Value = Emitter.EmitConstantFloat3({ Constant.R, Constant.G, Constant.B });
	Emitter.Output(GetOutput(0), Value);
	for (int i = 0; i < 3; ++i)
	{
		Emitter.Output(GetOutput(i + 1), Emitter.EmitSubscript(Value, i));
	}
}

void UMaterialExpressionConstant4Vector::Build(MIR::FEmitter& Emitter)
{
	MIR::FValue* Value = Emitter.EmitConstantFloat4(Constant);
	Emitter.Output(GetOutput(0), Value);
	for (int i = 0; i < 4; ++i)
	{
		Emitter.Output(GetOutput(i + 1), Emitter.EmitSubscript(Value, i));
	}
}

void UMaterialExpressionStaticBool::Build(MIR::FEmitter& Emitter)
{
	Emitter.Output(0, Emitter.EmitConstantBoolScalar(Value));
}

static MIR::FValue* BuildMaterialExpressionParameter(UMaterialExpressionParameter* ParameterExpr, UE::MIR::FEmitter& Emitter)
{
	FMaterialParameterMetadata Metadata;
	if (!ParameterExpr->GetParameterValue(Metadata))
	{
		Emitter.Error(TEXT("Could not get parameter value."));
		return nullptr;
	}

	// Is parameter a custom primitive data?
	if (Metadata.PrimitiveDataIndex != INDEX_NONE)
	{
		if (Metadata.Value.Type == EMaterialParameterType::Scalar)
		{
			return Emitter.EmitCustomPrimitiveData(Metadata.PrimitiveDataIndex);
		}
		else
		{
			MIR::FValue* X = Emitter.EmitCustomPrimitiveData(Metadata.PrimitiveDataIndex + 0);
			MIR::FValue* Y = Emitter.EmitCustomPrimitiveData(Metadata.PrimitiveDataIndex + 1);
			MIR::FValue* Z = Emitter.EmitCustomPrimitiveData(Metadata.PrimitiveDataIndex + 2);
			MIR::FValue* W = Emitter.EmitCustomPrimitiveData(Metadata.PrimitiveDataIndex + 3);
			return Emitter.EmitVector4(X, Y, Z, W);
		}
	}

	switch (Metadata.Value.Type)
	{
		case EMaterialParameterType::Scalar:
			return Emitter.EmitConstantFloatScalar(Metadata.Value.Float[0]);
			
		case EMaterialParameterType::Vector:
			return Emitter.EmitConstantFloat4(FVector4f{ Metadata.Value.Float[0], Metadata.Value.Float[1], Metadata.Value.Float[2], Metadata.Value.Float[3] });

		 case EMaterialParameterType::Texture:
		 	return Emitter.EmitTextureObject(Metadata.Value.Texture, SAMPLERTYPE_Color);

		case EMaterialParameterType::StaticSwitch:
			return Emitter.EmitConstantBoolScalar(Metadata.Value.Bool[0]);

		default:
			UE_MIR_TODO();
	}
}

void UMaterialExpressionParameter::Build(UE::MIR::FEmitter& Emitter)
{
	Emitter.Output(0, BuildMaterialExpressionParameter(this, Emitter));
}

void UMaterialExpressionStaticBoolParameter::Build(MIR::FEmitter& Emitter)
{
	MIR::FValue* Value = BuildMaterialExpressionParameter(this, Emitter);
	
	// Check value is a static bool scalar.
	Emitter.ToConstantBoolScalar(Value);

	Emitter.Output(0, Value);
}

void UMaterialExpressionStaticSwitch::Build(UE::MIR::FEmitter& Emitter)
{
	Emitter.DefaultInputToBoolScalar(&Value, (bool)DefaultValue);
	bool bCondition = Emitter.InputConstantBoolScalar(&Value);

	UE_MIR_CHECKPOINT();

	Emitter.Output(0, Emitter.Input(bCondition ? &A : &B));
}

void UMaterialExpressionStaticSwitchParameter::Build(UE::MIR::FEmitter& Emitter)
{
	MIR::FValue* Value = BuildMaterialExpressionParameter(this, Emitter);

	// Expect it to be a constant bool scalar, get its value.
	bool bCondition = Emitter.ToConstantBoolScalar(Value);

	UE_MIR_CHECKPOINT();

	// Select active input
	FExpressionInput* ActiveInput = bCondition ? &A : &B;

	// And bypass its value to our output
	Emitter.Output(0, Emitter.Input(ActiveInput));
}

void UMaterialExpressionAppendVector::Build(MIR::FEmitter& Emitter)
{
	MIR::FValue* AValue = Emitter.InputPrimitive(&A);
	MIR::FValue* BValue = Emitter.TryInput(&B) ? Emitter.InputPrimitive(&B) : nullptr;

	UE_MIR_CHECKPOINT();

	MIR::FPrimitiveTypePtr AType = AValue->Type->AsPrimitive();
	if (AType->IsMatrix())
	{
		Emitter.Error(TEXT("Input A does not have scalar or vector type."));
		return;
	}

	MIR::FPrimitiveTypePtr BType = nullptr;
	if (BValue)
	{
		BType = BValue->Type->AsPrimitive();
		if (BType->IsMatrix()) 
		{
			Emitter.Error(TEXT("Input B does not have scalar or vector type."));
			return;
		}
	}

	int Dimensions = AType->NumRows + (BType ? BType->NumRows : 0);
	if (Dimensions > 4)
	{
		Emitter.Errorf(TEXT("The resulting vector would have %d component (it can have at most 4)."), Dimensions);
		return;
	}

	check(Dimensions >= 2 && Dimensions <= 4);

	// Construct the output vector type.
	MIR::FPrimitiveTypePtr ResultType = MIR::FPrimitiveType::GetVector(MIR::SK_Float, Dimensions);

	// Set up each output vector component 
	MIR::FValue* Components[4] = { nullptr, nullptr, nullptr, nullptr };
	int ComponentIndex = 0;
	for (int i = 0; i < AType->NumRows; ++i, ++ComponentIndex)
	{
		Components[ComponentIndex] = Emitter.EmitSubscript(AValue, i);
	}

	if (BType)
	{
		for (int i = 0; i < BType->NumRows; ++i, ++ComponentIndex)
		{
			Components[ComponentIndex] = Emitter.EmitSubscript(BValue, i);
		}
	}

	// Create the vector value and output it.
	MIR::FValue* Output{};
	if (Dimensions == 2)
	{
		Output = Emitter.EmitVector2(Components[0], Components[1]);
	}
	else if (Dimensions == 3)
	{
		Output = Emitter.EmitVector3(Components[0], Components[1], Components[2]);
	}
	else
	{
		Output = Emitter.EmitVector4(Components[0], Components[1], Components[2], Components[3]);
	}

	Emitter.Output(0, Output);
}

/* Unary Operators */

static void BuildUnaryArithmeticOperator(
	MIR::FEmitter& Emitter,
	MIR::EOperator Op,
	FExpressionInput* Input,
	float Const)
{
	// Default input to its relative constants if disconnected, then get it after checking it has primitive type.
	MIR::FValue* Value = Emitter.DefaultInputToFloatScalar(Input, Const).Input(Input);

	UE_MIR_CHECKPOINT();

	// Finally emit the unary operator.
	Value = Emitter.EmitOperator(Op, Value);

	// And flow it out of the expression's only output.
	Emitter.Output(0, Value);
}

// TODO: Add the missing expressions 

/* Binary Operators */

static void BuildBinaryArithmeticOperator(
	MIR::FEmitter& Emitter,
	MIR::EOperator Op,
	FExpressionInput* LhsInput,
	float LhsConst,
	FExpressionInput* RhsInput,
	float RhsConst)
{
	// Default inputs to their relative constants if disconnected, then get each input after checking it has primitive type.
	MIR::FValue* LhsValue = Emitter.DefaultInputToFloatScalar(LhsInput, LhsConst).InputPrimitive(LhsInput);
	MIR::FValue* RhsValue = Emitter.DefaultInputToFloatScalar(RhsInput, RhsConst).InputPrimitive(RhsInput);

	UE_MIR_CHECKPOINT();

	// Determine operation input/output type by looking at the first connected input and picking float1 otherwise.
	MIR::FTypePtr ResultType = LhsValue ? LhsValue->Type
		: RhsValue ? RhsValue->Type
		: MIR::FPrimitiveType::GetScalar(MIR::SK_Float);

	// Convert operand values to determined result type. 
	LhsValue = Emitter.EmitConstruct(ResultType, LhsValue);
	RhsValue = Emitter.EmitConstruct(ResultType, RhsValue);

	UE_MIR_CHECKPOINT();

	// Finally emit the binary operator.
	MIR::FValue* Value = Emitter.EmitOperator(Op, LhsValue, RhsValue);

	// And flow it out of the expression's only output.
	Emitter.Output(0, Value);
}

void UMaterialExpressionAdd::Build(MIR::FEmitter& Emitter)
{ 
	BuildBinaryArithmeticOperator(Emitter, MIR::BO_Add, &A, ConstA, &B, ConstB);
}

void UMaterialExpressionSubtract::Build(MIR::FEmitter& Emitter)
{ 
	BuildBinaryArithmeticOperator(Emitter, MIR::BO_Subtract, &A, ConstA, &B, ConstB);
}

void UMaterialExpressionMultiply::Build(MIR::FEmitter& Emitter)
{ 
	BuildBinaryArithmeticOperator(Emitter, MIR::BO_Multiply, &A, ConstA, &B, ConstB);
}

void UMaterialExpressionDivide::Build(MIR::FEmitter& Emitter)
{ 
	BuildBinaryArithmeticOperator(Emitter, MIR::BO_Divide, &A, ConstA, &B, ConstB);
}

void UMaterialExpressionOneMinus::Build(MIR::FEmitter& Emitter)
{
	// Default input to zero if not connected, then get it as a primitive.
	MIR::FValue* Value = Emitter.DefaultInputToFloatScalar(&Input, 0.0f).InputPrimitive(&Input);
	
	UE_MIR_CHECKPOINT();

	// Make a "One" value of the same type and dimension as input's.
	MIR::FValue* OneValue = Emitter.EmitConstruct(Value->Type, Emitter.EmitConstantFloatScalar(1.0f));

	UE_MIR_CHECKPOINT();

	// Finally emit the binary operator.
	MIR::FValue* Output = Emitter.EmitOperator(MIR::BO_Subtract, OneValue, Value);

	// And flow it out of the expression's only output.
	Emitter.Output(0, Output);
}

void UMaterialExpressionIfThenElse::Build(MIR::FEmitter& Emitter)
{
	// If Condition isn't connected, default its value to false
	Emitter.DefaultInputToBoolScalar(&Condition, false);

	// Get the condition value checking it is a bool scalar
	MIR::FValue* ConditionValue = Emitter.InputBoolScalar(&Condition);

	UE_MIR_CHECKPOINT();
	
	// If condition boolean is constant, select which input is active and simply
	// bypass its value to our output.
	if (MIR::FConstant* Constant = ConditionValue->As<MIR::FConstant>())
	{
		FExpressionInput* ActiveInput = Constant->Boolean ? &True : &False;
		Emitter.Output(0, Emitter.Input(ActiveInput));
		return;
	}

	// The condition isn't static; Get the true and false values.
	// If any is disconnected, the emitter will report an error.
	MIR::FValue* ThenValue = Emitter.Input(&True);
	MIR::FValue* ElseValue = Emitter.Input(&False);
	
	UE_MIR_CHECKPOINT();

	// Convert the false type to the true's
	ElseValue = Emitter.EmitConstruct(ThenValue->Type, ElseValue);

	// Emit the branch instruction
	MIR::FValue* OutputValue = Emitter.EmitBranch(ConditionValue, ThenValue, ElseValue);

	Emitter.Output(0, OutputValue);
}

void UMaterialExpressionIf::Build(MIR::FEmitter& Emitter)
{
	// Create default values flowing into disconnected inputs
	Emitter.DefaultInputToFloatScalarZero(&A);
	Emitter.DefaultInputToFloatScalar(&B, ConstB);
	Emitter.DefaultInputToFloatScalarZero(&AGreaterThanB);
	Emitter.DefaultInputToFloatScalarZero(&AEqualsB);
	Emitter.DefaultInputToFloatScalarZero(&ALessThanB);

	UE_MIR_CHECKPOINT();

	// Get input values and check their types are what we expect.
	MIR::FValue* AValue = Emitter.InputScalar(&A);
	MIR::FValue* BValue = Emitter.InputScalar(&B);
	MIR::FValue* AGreaterThanBValue = Emitter.InputPrimitive(&AGreaterThanB);
	MIR::FValue* AEqualsBValue = Emitter.InputPrimitive(&AEqualsB);
	MIR::FValue* ALessThanBValue = Emitter.InputPrimitive(&ALessThanB);

	UE_MIR_CHECKPOINT();

	// Get the primitive common type between the conditional arguments (e.g. if inputs are int and float, it will return float).
	MIR::FPrimitiveTypePtr ConditionArgsType = Emitter.GetCommonPrimitiveType(AValue->Type->AsPrimitive(), BValue->Type->AsPrimitive());

	UE_MIR_CHECKPOINT();

	// Convert both conditional argument values to the common type. This is expected to work as the common type could be found.
	AValue = Emitter.EmitConstruct(ConditionArgsType, AValue);
	BValue = Emitter.EmitConstruct(ConditionArgsType, BValue);

	// Now determine the output type by taking the common primitive type between result values.
	MIR::FPrimitiveTypePtr OutputType = Emitter.GetCommonPrimitiveType(AGreaterThanBValue->Type->AsPrimitive(), AEqualsBValue->Type->AsPrimitive());
	OutputType = Emitter.GetCommonPrimitiveType(OutputType, ALessThanBValue->Type->AsPrimitive());

	UE_MIR_CHECKPOINT();

	// Convert result values to the common result type.
	AGreaterThanBValue = Emitter.EmitConstruct(OutputType, AGreaterThanBValue);
	AEqualsBValue = Emitter.EmitConstruct(OutputType, AEqualsBValue);
	ALessThanBValue = Emitter.EmitConstruct(OutputType, ALessThanBValue);

	UE_MIR_CHECKPOINT();

	// Emit the comparison expressions.
	MIR::FValue* ALessThanBConditionValue = Emitter.EmitOperator(MIR::BO_LowerThan, AValue, BValue);
	MIR::FValue* AEqualsBConditionValue = Emitter.EmitOperator(MIR::BO_Equals, AValue, BValue);

	// And finally emit the full conditional expression.
	MIR::FValue* OutputValue = Emitter.EmitBranch(AEqualsBConditionValue, AEqualsBValue, AGreaterThanBValue);
	OutputValue = Emitter.EmitBranch(ALessThanBConditionValue, ALessThanBValue, OutputValue);

	Emitter.Output(0, OutputValue);
}

void UMaterialExpressionTextureObject::Build(UE::MIR::FEmitter& Emitter)
{
	Emitter.Output(0, Emitter.EmitTextureObject(Texture, SamplerType));
}

static void BuildTextureSampleExpression(UTexture* Texture, UMaterialExpressionTextureSample* Expr, UE::MIR::FEmitter& Emitter)
{
	if (MIR::FValue* InputTextureValue = Emitter.TryInput(&Expr->TextureObject))
	{
		auto InputTextureSampler = InputTextureValue->GetTexture();
		if (!InputTextureSampler.IsSet())
		{
			Emitter.Error(TEXT("Value flowing into texture input is not a texture."));
			return;
		}

		if (InputTextureSampler->Get<EMaterialSamplerType>() != SAMPLERTYPE_Color)
		{
			Emitter.Error(TEXT("Input texture sampler type must be color."));
			return;
		}

		Texture = InputTextureSampler->Get<UTexture*>();
	}
	
	if (!Texture)
	{
		Emitter.Error("Unspecified texture.");
		return;
	}

	MIR::FValue* TexCoordsValue = Emitter.TryInput(&Expr->Coordinates);
	if (!TexCoordsValue)
	{
		TexCoordsValue = Emitter.EmitExternalInput(MIR::TexCoordIndexToExternalInput(Expr->ConstCoordinate));
	}

	UE_MIR_CHECKPOINT();

	MIR::FValue* OutputValue = Emitter.EmitTextureSample(Texture, TexCoordsValue, Expr->SamplerSource, Expr->MipValueMode, Expr->SamplerType);
	
	Emitter.Output(0, Emitter.EmitSwizzle(OutputValue, MIR::FSwizzleMask::XYZ()));
	Emitter.Output(1, Emitter.EmitSubscript(OutputValue, 0)); 
	Emitter.Output(2, Emitter.EmitSubscript(OutputValue, 1)); 
	Emitter.Output(3, Emitter.EmitSubscript(OutputValue, 2));
	Emitter.Output(4, Emitter.EmitSubscript(OutputValue, 3));
	Emitter.Output(5, OutputValue); 
}

void UMaterialExpressionTextureSample::Build(UE::MIR::FEmitter& Emitter)
{
	BuildTextureSampleExpression(Texture, this, Emitter);
}

void UMaterialExpressionTextureSampleParameter::Build(UE::MIR::FEmitter& Emitter)
{
	FMaterialParameterMetadata Param;
	if (!GetParameterValue(Param))
	{
		Emitter.Error(TEXT("Failed to get parameter value"));
		return;
	}

	UTexture* TheTexture = Cast<UTexture>(Param.Value.AsTextureObject());
	if (!TheTexture)
	{
		Emitter.Error(TEXT("Parameter does not have a texture object"));
		return;
	}

	BuildTextureSampleExpression(TheTexture, this, Emitter);
}

void UMaterialExpressionTextureCoordinate::Build(UE::MIR::FEmitter& Emitter)
{
	if (UnMirrorU || UnMirrorV)
	{
		Emitter.Error("unmirroring unsupported");
	}

	MIR::FValue* OutputValue = Emitter.EmitExternalInput(MIR::TexCoordIndexToExternalInput(CoordinateIndex));
	
	// Multiply the UV input by the UV tiling constants
	OutputValue = Emitter.EmitOperator(MIR::BO_Multiply, OutputValue, Emitter.EmitConstantFloat2({ UTiling, VTiling }));
	
	Emitter.Output(GetOutput(0), OutputValue);
}

void UMaterialExpressionReroute::Build(UE::MIR::FEmitter& Emitter)
{
	MIR::FValue* Value = Emitter.Input(&Input);
	Emitter.Output(0, Value);
}

void BuildTernaryArithmeticOperator(
	MIR::FEmitter& Emitter,
	MIR::EOperator Op,
	FExpressionInput* A,
	float ConstA,
	FExpressionInput* B,
	float ConstB,
	FExpressionInput* C,
	float ConstC)
{
	Emitter.DefaultInputToFloatScalar(A, ConstA);
	Emitter.DefaultInputToFloatScalar(B, ConstB);
	Emitter.DefaultInputToFloatScalar(C, ConstC);

	UE_MIR_CHECKPOINT();

	MIR::FValue* ValueA = Emitter.InputPrimitive(A);
	MIR::FValue* ValueB = Emitter.Input(B);
	MIR::FValue* ValueC = Emitter.Input(C);

	UE_MIR_CHECKPOINT();

	ValueB = Emitter.EmitConstruct(ValueA->Type, ValueB);
	ValueC = Emitter.EmitConstruct(ValueA->Type, ValueC);

	UE_MIR_CHECKPOINT();

	Emitter.Output(0, Emitter.EmitOperator(Op, ValueA, ValueB, ValueC));
}

void UMaterialExpressionLinearInterpolate::Build(UE::MIR::FEmitter& Emitter)
{
	BuildTernaryArithmeticOperator(Emitter, MIR::TO_Lerp, &A, ConstA, &B, ConstB, &Alpha, ConstAlpha);
}

void UMaterialExpressionSmoothStep::Build(UE::MIR::FEmitter& Emitter)
{
	BuildTernaryArithmeticOperator(Emitter, MIR::TO_Smoothstep, &Min, ConstMin, &Max, ConstMax, &Value, ConstValue);
}

#endif // WITH_EDITOR
