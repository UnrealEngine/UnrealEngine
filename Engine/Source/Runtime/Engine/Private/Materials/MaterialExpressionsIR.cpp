// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "Curves/CurveLinearColorAtlas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "MaterialDomain.h"
#include "MaterialExpressionIO.h"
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
#include "Materials/MaterialExpressionConvert.h"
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
#include "Materials/MaterialExpressionExponential.h"
#include "Materials/MaterialExpressionExponential2.h"
#include "Materials/MaterialExpressionEyeAdaptation.h"
#include "Materials/MaterialExpressionEyeAdaptationInverse.h"
#include "Materials/MaterialExpressionFeatureLevelSwitch.h"
#include "Materials/MaterialExpressionFloor.h"
#include "Materials/MaterialExpressionFmod.h"
#include "Materials/MaterialExpressionAtmosphericFogColor.h"
#include "Materials/MaterialExpressionFontSample.h"
#include "Materials/MaterialExpressionFrac.h"
#include "Materials/MaterialExpressionFresnel.h"
#include "Materials/MaterialExpressionFunctionInput.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionGenericConstant.h"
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
#include "Materials/MaterialExpressionTextureSampleParameterCube.h"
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
#include "Materials/MaterialExpressionWorldPosition.h"
#include "Materials/MaterialExternalCodeRegistry.h"
#include "Materials/MaterialFunctionInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "MaterialShared.h"
#include "Misc/MemStackUtility.h"
#include "RenderUtils.h"
#include "ColorManagement/ColorSpace.h"

#include "Materials/MaterialIREmitter.h"

/* Constants */

void UMaterialExpression::Build(MIR::FEmitter& Emitter)
{
	Emitter.Error(TEXT("Unsupported material expression."));
} 

void UMaterialExpressionFunctionInput::Build(MIR::FEmitter& Emitter)
{
	MIR::FValue* OutputValue = Emitter.TryInput(&Preview);
	if (OutputValue)
	{
		Emitter.Output(0, OutputValue);
		return;
	}

	switch (InputType)
	{
		case FunctionInput_Scalar:
			OutputValue = Emitter.EmitConstantFloatScalar(PreviewValue.X);
			break;

		case FunctionInput_Vector2:
			OutputValue = Emitter.EmitConstantFloat2({ PreviewValue.X, PreviewValue.Y });
			break;

		case FunctionInput_Vector3:
			OutputValue = Emitter.EmitConstantFloat3({ PreviewValue.X, PreviewValue.Y, PreviewValue.Z });
			break;

		case FunctionInput_Vector4:
			OutputValue = Emitter.EmitConstantFloat4(PreviewValue);
			break;

		case FunctionInput_Bool:
		case FunctionInput_StaticBool:
			OutputValue = Emitter.EmitConstantBoolScalar(PreviewValue.X != 0.0f);

		case FunctionInput_Texture2D:
		case FunctionInput_TextureCube:
		case FunctionInput_Texture2DArray:
		case FunctionInput_VolumeTexture:
		case FunctionInput_MaterialAttributes:
		case FunctionInput_TextureExternal:
		case FunctionInput_Substrate:
			Emitter.Error(TEXT("Function input of object type requires preview input to be provided."));
			return;

		default:
			UE_MIR_UNREACHABLE();
	}

	Emitter.Output(0, OutputValue);
}

void UMaterialExpressionFunctionOutput::Build(MIR::FEmitter& Emitter)
{
	Emitter.Output(0, Emitter.Input(&A));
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

static MIR::FValue* BuildMaterialExpressionParameter(UMaterialExpressionParameter* ParameterExpr, MIR::FEmitter& Emitter)
{
	FMaterialParameterMetadata Metadata;
	if (!ParameterExpr->GetParameterValue(Metadata))
	{
		Emitter.Error(TEXT("Could not get parameter value."));
		return MIR::FPoison::Get();
	}

	return Emitter.EmitParameter(ParameterExpr->GetParameterName(), Metadata);
}

void UMaterialExpressionParameter::Build(MIR::FEmitter& Emitter)
{
	Emitter.Output(0, BuildMaterialExpressionParameter(this, Emitter));
}

void UMaterialExpressionVectorParameter::Build(MIR::FEmitter& Emitter)
{
	MIR::FValue* Value = BuildMaterialExpressionParameter(this, Emitter);
	Emitter.Output(0, Value);
	Emitter.Output(1, Emitter.EmitSubscript(Value, 0));
	Emitter.Output(2, Emitter.EmitSubscript(Value, 1));
	Emitter.Output(3, Emitter.EmitSubscript(Value, 2));
	Emitter.Output(4, Emitter.EmitSubscript(Value, 3));
}

void UMaterialExpressionChannelMaskParameter::Build(MIR::FEmitter& Emitter)
{
	MIR::FValue* InputValue = Emitter.Input(&Input);
	InputValue = Emitter.EmitConstruct(MIR::FPrimitiveType::GetVector(MIR::ScalarKind_Float, 4), InputValue);
	MIR::FValue* ParameterValue = BuildMaterialExpressionParameter(this, Emitter);
	MIR::FValue* DotResult = Emitter.EmitOperator(MIR::BO_Dot, InputValue, ParameterValue);

	Emitter.Output(0, DotResult);
	Emitter.Output(1, Emitter.EmitSubscript(DotResult, 0));
	Emitter.Output(2, Emitter.EmitSubscript(DotResult, 1));
	Emitter.Output(3, Emitter.EmitSubscript(DotResult, 2));
	Emitter.Output(4, Emitter.EmitSubscript(DotResult, 3));
}

void UMaterialExpressionStaticBoolParameter::Build(MIR::FEmitter& Emitter)
{
	MIR::FValue* Value = BuildMaterialExpressionParameter(this, Emitter);
	
	// Check value is a static bool scalar.
	Emitter.ToConstantBoolScalar(Value);

	Emitter.Output(0, Value);
}

void UMaterialExpressionStaticSwitch::Build(MIR::FEmitter& Emitter)
{
	Emitter.DefaultInputToBoolScalar(&Value, (bool)DefaultValue);
	bool bCondition = Emitter.InputConstantBoolScalar(&Value);

	UE_MIR_CHECKPOINT();

	Emitter.Output(0, Emitter.Input(bCondition ? &A : &B));
}

void UMaterialExpressionStaticSwitchParameter::Build(MIR::FEmitter& Emitter)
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

	const MIR::FPrimitiveType* AType = AValue->Type->AsPrimitive();
	if (AType->IsMatrix())
	{
		Emitter.Error(TEXT("Input A does not have scalar or vector type."));
		return;
	}

	const MIR::FPrimitiveType* BType = nullptr;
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
	const MIR::FPrimitiveType* ResultType = MIR::FPrimitiveType::GetVector(MIR::ScalarKind_Float, Dimensions);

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
static void BuildUnaryArithmeticOperatorFromValue(
	MIR::FEmitter& Emitter,
	MIR::EOperator Op,
	MIR::FValue* Value)
{
	// Emit the unary operator.
	Value = Emitter.EmitOperator(Op, Value);

	// And flow it out of the expression's only output.
	Emitter.Output(0, Value);
}

static void BuildUnaryArithmeticOperatorFromInputWithDefault(
	MIR::FEmitter& Emitter,
	MIR::EOperator Op,
	FExpressionInput* Input,
	float Const)
{
	// Default input to its relative constants if disconnected, then get it after checking it has primitive type.
	MIR::FValue* Value = Emitter.DefaultInputToFloatScalar(Input, Const).Input(Input);
	BuildUnaryArithmeticOperatorFromValue(Emitter, Op, Value);
}

// Special case function which doesn't try to emit a default value and will error if you don't have an Input
static void BuildUnaryArithmeticOperatorFromInput(
	MIR::FEmitter& Emitter,
	MIR::EOperator Op,
	FExpressionInput* Input)
{
	// Get input after checking it has primitive type.
	MIR::FValue* Value = Emitter.Input(Input);
	BuildUnaryArithmeticOperatorFromValue(Emitter, Op, Value);
}

static void BuildPeriodicTrigonometricOperatorFromInput(
	MIR::FEmitter& Emitter,
	MIR::EOperator Op,
	FExpressionInput* Input,
	float Period)
{
	// Get input after checking it has primitive type.
	MIR::FValue* Value = Emitter.Input(Input);

	if (Period > 0.0f)
	{
		Value = Emitter.EmitOperator(MIR::BO_Multiply, Value, Emitter.EmitConstantFloatScalar(2.0f * (float)UE_PI / Period));
	}

	BuildUnaryArithmeticOperatorFromValue(Emitter, Op, Value);
}


// TODO: Add the missing expressions

void UMaterialExpressionAbs::Build(MIR::FEmitter& Emitter)
{
	BuildUnaryArithmeticOperatorFromInput(Emitter, MIR::UO_Abs, &Input);
}

void UMaterialExpressionCeil::Build(MIR::FEmitter& Emitter)
{
	BuildUnaryArithmeticOperatorFromInput(Emitter, MIR::UO_Ceil, &Input);
}

void UMaterialExpressionFloor::Build(MIR::FEmitter& Emitter)
{
	BuildUnaryArithmeticOperatorFromInput(Emitter, MIR::UO_Floor, &Input);
}

void UMaterialExpressionFrac::Build(MIR::FEmitter& Emitter)
{
	BuildUnaryArithmeticOperatorFromInput(Emitter, MIR::UO_Frac, &Input);
}

void UMaterialExpressionLength::Build(MIR::FEmitter& Emitter)
{
	MIR::FValue* Value = Emitter.Input(&Input);
	BuildUnaryArithmeticOperatorFromValue(Emitter, MIR::UO_Length, Value);
}

void UMaterialExpressionRound::Build(MIR::FEmitter& Emitter)
{
	BuildUnaryArithmeticOperatorFromInput(Emitter, MIR::UO_Round, &Input);
}

void UMaterialExpressionExponential::Build(MIR::FEmitter& Emitter)
{
	BuildUnaryArithmeticOperatorFromInput(Emitter, MIR::UO_Exponential, &Input);
}

void UMaterialExpressionExponential2::Build(MIR::FEmitter& Emitter)
{
	BuildUnaryArithmeticOperatorFromInput(Emitter, MIR::UO_Exponential2, &Input);
}

void UMaterialExpressionLogarithm::Build(MIR::FEmitter& Emitter)
{
	BuildUnaryArithmeticOperatorFromInput(Emitter, MIR::UO_Logarithm, &Input);
}

void UMaterialExpressionLogarithm2::Build(MIR::FEmitter& Emitter)
{
	BuildUnaryArithmeticOperatorFromInput(Emitter, MIR::UO_Logarithm2, &X);
}

void UMaterialExpressionLogarithm10::Build(MIR::FEmitter& Emitter)
{
	BuildUnaryArithmeticOperatorFromInput(Emitter, MIR::UO_Logarithm10, &X);
}

void UMaterialExpressionTruncate::Build(MIR::FEmitter& Emitter)
{
	BuildUnaryArithmeticOperatorFromInput(Emitter, MIR::UO_Truncate, &Input);
}

void UMaterialExpressionArccosine::Build(MIR::FEmitter& Emitter)
{
	BuildUnaryArithmeticOperatorFromInput(Emitter, MIR::UO_ACos, &Input);
}

void UMaterialExpressionArcsine::Build(MIR::FEmitter& Emitter)
{
	BuildUnaryArithmeticOperatorFromInput(Emitter, MIR::UO_ASin, &Input);
}

void UMaterialExpressionArctangent::Build(MIR::FEmitter& Emitter)
{
	BuildUnaryArithmeticOperatorFromInput(Emitter, MIR::UO_ATan, &Input);
}

void UMaterialExpressionCosine::Build(MIR::FEmitter& Emitter)
{
	BuildPeriodicTrigonometricOperatorFromInput(Emitter, MIR::UO_Cos, &Input, Period);
}

void UMaterialExpressionSine::Build(MIR::FEmitter& Emitter)
{
	BuildPeriodicTrigonometricOperatorFromInput(Emitter, MIR::UO_Sin, &Input, Period);
}

void UMaterialExpressionSaturate::Build(MIR::FEmitter& Emitter)
{
	BuildUnaryArithmeticOperatorFromInput(Emitter, MIR::UO_Saturate, &Input);
}

void UMaterialExpressionSquareRoot::Build(MIR::FEmitter& Emitter)
{
	BuildUnaryArithmeticOperatorFromInput(Emitter, MIR::UO_Sqrt, &Input);
}

void UMaterialExpressionTangent::Build(MIR::FEmitter& Emitter)
{
	BuildPeriodicTrigonometricOperatorFromInput(Emitter, MIR::UO_Tan, &Input, Period);
}

void UMaterialExpressionComponentMask::Build(MIR::FEmitter& Emitter)
{
	MIR::FValue* Value = Emitter.Input(&Input);

	MIR::FSwizzleMask Mask;
	if (R)
	{
		Mask.Components[Mask.NumComponents++] = MIR::EVectorComponent::X;
	}
	if (G)
	{
		Mask.Components[Mask.NumComponents++] = MIR::EVectorComponent::Y;
	}
	if (B)
	{
		Mask.Components[Mask.NumComponents++] = MIR::EVectorComponent::Z;
	}
	if (A)
	{
		Mask.Components[Mask.NumComponents++] = MIR::EVectorComponent::W;
	}

	Emitter.Output(0, Emitter.EmitSwizzle(Value, Mask));
}

static MIR::FValue* EmitInlineHLSL(const UMaterialExpressionExternalCodeBase& InExternalCodeExpression, MIR::FEmitter& Emitter, int32 InExternalCodeIdentifierIndex, TConstArrayView<MIR::FValue*> InArguments)
{
	checkf(
		InExternalCodeIdentifierIndex >= 0 && InExternalCodeIdentifierIndex < InExternalCodeExpression.ExternalCodeIdentifiers.Num(),
		TEXT("External code identifier index (%d) out of bounds; Upper bound is %d"), InExternalCodeIdentifierIndex, InExternalCodeExpression.ExternalCodeIdentifiers.Num()
	);

	const FName& ExternalCodeIdentifier = InExternalCodeExpression.ExternalCodeIdentifiers[InExternalCodeIdentifierIndex];
	const FMaterialExternalCodeDeclaration* ExternalCodeDeclaration = MaterialExternalCodeRegistry::Get().FindExternalCode(ExternalCodeIdentifier);
	if (!ExternalCodeDeclaration)
	{
		Emitter.Errorf(TEXT("Missing external code declaration for '%s' [Index=%d]"), *ExternalCodeIdentifier.ToString(), InExternalCodeIdentifierIndex);
		return nullptr;
	}

	return Emitter.EmitInlineHLSL(ExternalCodeDeclaration, InArguments);
}

static void BuildInlineHLSLOutput(const UMaterialExpressionExternalCodeBase& InExternalCodeExpression, MIR::FEmitter& Emitter, TConstArrayView<MIR::FValue*> InArguments)
{
	for (int32 OutputIndex = 0; OutputIndex < InExternalCodeExpression.ExternalCodeIdentifiers.Num(); ++OutputIndex)
	{
		Emitter.Output(OutputIndex, EmitInlineHLSL(InExternalCodeExpression, Emitter, OutputIndex, InArguments));
	}
}

void UMaterialExpressionExternalCodeBase::Build(MIR::FEmitter& Emitter)
{
	BuildInlineHLSLOutput(*this, Emitter, {});
}

/* Binary Operators */

static void BuildBinaryOperatorFromValue(
	MIR::FEmitter& Emitter,
	MIR::EOperator Op,
	MIR::FValue* LhsValue,
	MIR::FValue* RhsValue)
{
	// Finally emit the binary operator.
	MIR::FValue* Value = Emitter.EmitOperator(Op, LhsValue, RhsValue);

	// And flow it out of the expression's only output.
	Emitter.Output(0, Value);
}

static void BuildBinaryOperatorFromInputWithDefault(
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

	BuildBinaryOperatorFromValue(Emitter, Op, LhsValue, RhsValue);
}

static void BuildBinaryOperatorFromInput(
	MIR::FEmitter& Emitter,
	MIR::EOperator Op,
	FExpressionInput* LhsInput,
	FExpressionInput* RhsInput)
{
	// Default inputs to their relative constants if disconnected, then get each input after checking it has primitive type.
	MIR::FValue* LhsValue = Emitter.Input(LhsInput);
	MIR::FValue* RhsValue = Emitter.Input(RhsInput);

	UE_MIR_CHECKPOINT();

	BuildBinaryOperatorFromValue(Emitter, Op, LhsValue, RhsValue);
}

void UMaterialExpressionAdd::Build(MIR::FEmitter& Emitter)
{ 
	BuildBinaryOperatorFromInputWithDefault(Emitter, MIR::BO_Add, &A, ConstA, &B, ConstB);
}

void UMaterialExpressionDesaturation::Build(MIR::FEmitter& Emitter)
{
	MIR::FValue* ColorValue = Emitter.Input(&Input);
	UE_MIR_CHECKPOINT();

	ColorValue = Emitter.EmitConstruct(MIR::FPrimitiveType::GetVector(MIR::ScalarKind_Float, 3), ColorValue);
	UE_MIR_CHECKPOINT();

	MIR::FValue* GreyOrLerpValue = Emitter.EmitOperator(MIR::BO_Dot, ColorValue, Emitter.EmitConstantFloat3(FVector3f(LuminanceFactors)));
	UE_MIR_CHECKPOINT();

	MIR::FValue* FractionValue = Emitter.TryInput(&Fraction);
	if (FractionValue)
	{
		// Cast the Grey and Fraction value to the color type value so the lerp op works below.
		GreyOrLerpValue = Emitter.EmitConstruct(ColorValue->Type, GreyOrLerpValue);
		FractionValue = Emitter.EmitConstruct(ColorValue->Type, FractionValue);

		UE_MIR_CHECKPOINT();

		GreyOrLerpValue = Emitter.EmitOperator(MIR::TO_Lerp, ColorValue, GreyOrLerpValue, FractionValue);
	}

	UE_MIR_CHECKPOINT();

	Emitter.Output(0, GreyOrLerpValue);
}

void UMaterialExpressionDistance::Build(MIR::FEmitter& Emitter)
{
	MIR::FValue* LhsValue = Emitter.Input(&A);
	MIR::FValue* RhsValue = Emitter.Input(&B);
	UE_MIR_CHECKPOINT();

	MIR::FValue* DeltaValue = Emitter.EmitOperator(MIR::BO_Subtract, LhsValue, RhsValue);
	UE_MIR_CHECKPOINT();

	MIR::FValue* ResultValue = Emitter.EmitOperator(MIR::UO_Length, DeltaValue);
	UE_MIR_CHECKPOINT();

	Emitter.Output(0, ResultValue);
}

void UMaterialExpressionFmod::Build(MIR::FEmitter& Emitter)
{ 
	BuildBinaryOperatorFromInput(Emitter, MIR::BO_Fmod, &A, &B);
}

void UMaterialExpressionSubtract::Build(MIR::FEmitter& Emitter)
{ 
	BuildBinaryOperatorFromInputWithDefault(Emitter, MIR::BO_Subtract, &A, ConstA, &B, ConstB);
}

void UMaterialExpressionMultiply::Build(MIR::FEmitter& Emitter)
{ 
	BuildBinaryOperatorFromInputWithDefault(Emitter, MIR::BO_Multiply, &A, ConstA, &B, ConstB);
}

void UMaterialExpressionDivide::Build(MIR::FEmitter& Emitter)
{ 
	BuildBinaryOperatorFromInputWithDefault(Emitter, MIR::BO_Divide, &A, ConstA, &B, ConstB);
}

void UMaterialExpressionMin::Build(MIR::FEmitter& Emitter)
{ 
	BuildBinaryOperatorFromInputWithDefault(Emitter, MIR::BO_Min, &A, ConstA, &B, ConstB);
}

void UMaterialExpressionDotProduct::Build(MIR::FEmitter& Emitter)
{
	BuildBinaryOperatorFromInput(Emitter, MIR::BO_Dot, &A, &B);
}

void UMaterialExpressionCrossProduct::Build(MIR::FEmitter& Emitter)
{
	BuildBinaryOperatorFromInput(Emitter, MIR::BO_Cross, &A, &B);
}

void UMaterialExpressionEyeAdaptationInverse::Build(MIR::FEmitter& Emitter)
{
	MIR::FValue* LightValue = Emitter
		.DefaultInputToFloat3(&LightValueInput, { 1.0f, 1.0f, 1.0f })
		.InputFloatVector(&LightValueInput, 3);

	MIR::FValue* AlphaValue = Emitter
		.DefaultInputToFloatScalar(&AlphaInput, 1.0f)
		.InputFloatScalar(&AlphaInput);

	UE_MIR_CHECKPOINT();

	check(ExternalCodeIdentifiers.Num() == 1);
	MIR::FValue* MultiplierValue = EmitInlineHLSL(*this, Emitter, 0, { AlphaValue });

	Emitter.Output(0, Emitter.EmitOperator(MIR::BO_Multiply, LightValue, MultiplierValue));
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

static MIR::FValue* EmitAlmostEquals(MIR::FEmitter& Emitter, MIR::FValue* A, MIR::FValue* B, float Threshold)
{
	return Emitter.EmitOperator(
		MIR::BO_LessThanOrEquals, 
		Emitter.EmitOperator(MIR::UO_Abs, Emitter.EmitOperator(MIR::BO_Subtract, A, B)),
		Emitter.EmitConstantFloatScalar(Threshold));
}

void UMaterialExpressionIf::Build(MIR::FEmitter& Emitter)
{
	// Create default values flowing into disconnected inputs
	Emitter.DefaultInputToFloatScalarZero(&A);
	Emitter.DefaultInputToFloatScalar(&B, ConstB);
	Emitter.DefaultInputToFloatScalarZero(&AGreaterThanB);
	Emitter.DefaultInputToFloatScalarZero(&AEqualsB);
	Emitter.DefaultInputToFloatScalarZero(&ALessThanB);

	// Get input values and check their types are what we expect.
	MIR::FValue* AValue = Emitter.InputScalar(&A);
	MIR::FValue* BValue = Emitter.InputScalar(&B);
	MIR::FValue* AGreaterThanBValue = Emitter.InputPrimitive(&AGreaterThanB);
	MIR::FValue* AEqualsBValue = Emitter.InputPrimitive(&AEqualsB);
	MIR::FValue* ALessThanBValue = Emitter.InputPrimitive(&ALessThanB);

	// Emit the comparison expressions.
	MIR::FValue* ALessThanBConditionValue = Emitter.EmitOperator(MIR::BO_LessThan, AValue, BValue);
	MIR::FValue* AEqualsBConditionValue = EmitAlmostEquals(Emitter, AValue, BValue, EqualsThreshold);

	// And finally emit the full conditional expression.
	MIR::FValue* OutputValue = Emitter.EmitBranch(AEqualsBConditionValue, AEqualsBValue, AGreaterThanBValue);
	OutputValue = Emitter.EmitBranch(ALessThanBConditionValue, ALessThanBValue, OutputValue);

	Emitter.Output(0, OutputValue);
}

void UMaterialExpressionSphericalParticleOpacity::Build(MIR::FEmitter& Emitter)
{
	MIR::FValue* DensityValue = Emitter
		.DefaultInputToFloatScalar(&Density, ConstantDensity)
		.Input(&Density);
		
	UE_MIR_CHECKPOINT();

	BuildInlineHLSLOutput(*this, Emitter, { DensityValue });
}

void UMaterialExpressionTextureObject::Build(MIR::FEmitter& Emitter)
{
	Emitter.Output(0, Emitter.EmitTextureObject(Texture, SamplerType));
}

static MIR::ETextureReadMode TextureGatherModeToMIR(::ETextureGatherMode Mode)
{
	switch (Mode)
	{
		case TGM_Red: return MIR::ETextureReadMode::GatherRed;
		case TGM_Green: return MIR::ETextureReadMode::GatherGreen;
		case TGM_Blue: return MIR::ETextureReadMode::GatherBlue;
		case TGM_Alpha: return MIR::ETextureReadMode::GatherAlpha;
		default: UE_MIR_UNREACHABLE();
	}
}

static void BuildTextureSampleExpression(MIR::FValue* Texture, UMaterialExpressionTextureSample* Expr, MIR::FEmitter& Emitter)
{
	MIR::FValue* TexCoords = Emitter.TryInput(&Expr->Coordinates);
	if (!TexCoords)
	{
		TexCoords = Emitter.EmitExternalInput(MIR::TexCoordIndexToExternalInput(Expr->ConstCoordinate));
	}

	MIR::FValue* TextureRead{};
	if (Expr->GatherMode != TGM_None)
	{
		if (Expr->MipValueMode != TMVM_None)
		{
			Emitter.Errorf(TEXT("Texture gather does not support mipmap overrides (it implicitly accesses a specific mip)."));
			return;
		}

		TextureRead = Emitter.EmitTextureGather(Texture, TexCoords, TextureGatherModeToMIR(Expr->GatherMode), Expr->SamplerSource, Expr->SamplerType);
	} 
	else
	{
		// Determine if automatic view mip bias should be used, by trying ot acquire a its input as a static boolean.
		bool bAutomaticViewMipBias = Emitter
			.DefaultInputToBoolScalar(&Expr->AutomaticViewMipBiasValue, Expr->AutomaticViewMipBias)
			.InputConstantBoolScalar(&Expr->AutomaticViewMipBiasValue);
	
		UE_MIR_CHECKPOINT();

		// Get the mip value level (either through the expression input or using the given constant if disconnected).
		MIR::FValue* MipValue = (Expr->MipValueMode == TMVM_MipLevel || Expr->MipValueMode == TMVM_MipBias)
			? Emitter.DefaultInputToFloatScalar(&Expr->MipValue, Expr->ConstMipValue).InputScalar(&Expr->MipValue)
			: MIR::FPoison::Get();

		switch (Expr->MipValueMode)
		{
			case TMVM_None:
				TextureRead = Emitter.EmitTextureSample(Texture, TexCoords, bAutomaticViewMipBias, Expr->SamplerSource, Expr->SamplerType);
				break;
		
			case TMVM_MipBias:
				TextureRead = Emitter.EmitTextureSampleBias(Texture, TexCoords, MipValue, bAutomaticViewMipBias, Expr->SamplerSource, Expr->SamplerType);
				break;
		
			case TMVM_MipLevel:
				TextureRead = Emitter.EmitTextureSampleLevel(Texture, TexCoords, MipValue, bAutomaticViewMipBias, Expr->SamplerSource, Expr->SamplerType);
				break;

			case TMVM_Derivative:
			{
				MIR::FValue* TexCoordsDdx = Emitter.EmitConstruct(TexCoords->Type, Emitter.Input(&Expr->CoordinatesDX));
				MIR::FValue* TexCoordsDdy = Emitter.EmitConstruct(TexCoords->Type, Emitter.Input(&Expr->CoordinatesDY));
				TextureRead = Emitter.EmitTextureSampleGrad(Texture, TexCoords, TexCoordsDdx, TexCoordsDdy, bAutomaticViewMipBias, Expr->SamplerSource, Expr->SamplerType);
				break;
			}
		}
	}

	Emitter.Output(0, Emitter.EmitSwizzle(TextureRead, MIR::FSwizzleMask::XYZ()));
	Emitter.Output(1, Emitter.EmitSubscript(TextureRead, 0));
	Emitter.Output(2, Emitter.EmitSubscript(TextureRead, 1)); 
	Emitter.Output(3, Emitter.EmitSubscript(TextureRead, 2));
	Emitter.Output(4, Emitter.EmitSubscript(TextureRead, 3));
	Emitter.Output(5, TextureRead); 
}

// Returns this value's textures if it has one (nullptr otherwise).
static EMaterialSamplerType GetValueMaterialSamplerType(const MIR::FValue* Value)
{
	if (auto TextureObject = MIR::As<MIR::FTextureObject>(Value))
	{
		return TextureObject->SamplerType;
	}
	else if (auto UniformParameter = MIR::As<MIR::FUniformParameter>(Value))
	{
		return UniformParameter->SamplerType;
	}
	return SAMPLERTYPE_MAX;
}

void UMaterialExpressionTextureSample::Build(MIR::FEmitter& Emitter)
{
	MIR::FValue* TextureValue = Emitter.TryInput(&TextureObject);
	if (TextureValue)
	{
		TextureValue = Emitter.InputTexture(&TextureObject);
	}
	else
	{
		if (!Texture)
		{
			Emitter.Error(TEXT("No texture specified for this expression."));
			return;
		}

		TextureValue = Emitter.EmitTextureObject(Texture.Get(), SamplerType);
	}

	UE_MIR_CHECKPOINT();

	if (TextureValue && GetValueMaterialSamplerType(TextureValue) != SAMPLERTYPE_Color)
	{
		Emitter.Error(TEXT("Input texture sampler type must be color."));
		return;
	}

	BuildTextureSampleExpression(TextureValue, this, Emitter);
}

static MIR::FValue* BuildTextureObjectParameter(MIR::FEmitter& Emitter, UMaterialExpressionTextureSampleParameter* Expr)
{
	FMaterialParameterMetadata Param;
	if (!Expr->GetParameterValue(Param))
	{
		Emitter.Error(TEXT("Failed to get parameter value"));
		return nullptr;
	}

	MIR::FValue* ParameterValue = Emitter.EmitParameter(Expr->GetParameterName(), Param, Expr->SamplerType);
	if (!ParameterValue->Type->IsTexture())
	{
		Emitter.Error(TEXT("Parameter is not a texture"));
		return nullptr;
	}

	return ParameterValue;
}

void UMaterialExpressionTextureSampleParameter::Build(MIR::FEmitter& Emitter)
{
	MIR::FValue* ParameterValue = BuildTextureObjectParameter(Emitter, this);
	UE_MIR_CHECKPOINT();
	BuildTextureSampleExpression(ParameterValue, this, Emitter);
}

void UMaterialExpressionTextureSampleParameterCube::Build(MIR::FEmitter& Emitter)
{
	if (!Coordinates.GetTracedInput().Expression)
	{
		Emitter.Error(TEXT("Cube sample needs UV input"));
		return;
	}

	UMaterialExpressionTextureSampleParameter::Build(Emitter);
}

void UMaterialExpressionTextureObjectParameter::Build(MIR::FEmitter& Emitter)
{
	MIR::FValue* ParameterValue = BuildTextureObjectParameter(Emitter, this);
	UE_MIR_CHECKPOINT();
	Emitter.Output(0, ParameterValue);
}

void UMaterialExpressionTextureCoordinate::Build(MIR::FEmitter& Emitter)
{
	if (UnMirrorU || UnMirrorV)
	{
		Emitter.Error(TEXT("Unmirroring unsupported"));
		return;
	}

	MIR::FValue* OutputValue = Emitter.EmitExternalInput(MIR::TexCoordIndexToExternalInput(CoordinateIndex));
	
	// Multiply the UV input by the UV tiling constants
	OutputValue = Emitter.EmitOperator(MIR::BO_Multiply, OutputValue, Emitter.EmitConstantFloat2({ UTiling, VTiling }));
	
	Emitter.Output(GetOutput(0), OutputValue);
}

void UMaterialExpressionTime::Build(MIR::FEmitter& Emitter)
{
	const MIR::FType* ScalarFloatType = MIR::FPrimitiveType::GetScalar(MIR::ScalarKind_Float);

	// When pausing the game is ignored for this time expression, use real-time instead of game-time.
	const TCHAR* TimeFieldName = bIgnorePause ? TEXT("View.<PREV>RealTime") : TEXT("View.<PREV>GameTime");

	if (!bOverride_Period)
	{
		Emitter.Output(0, Emitter.EmitInlineHLSL(ScalarFloatType, TimeFieldName, {}, MIR::EValueFlags::SubstituteTagsInInlineHLSL));
	}
	else if (Period == 0.0f)
	{
		Emitter.Output(0, Emitter.EmitConstantFloatScalar(0.0f));
	}
	else
	{
		// Note: Don't use IR intrinsic for Fmod() here to avoid conversion to fp16 on mobile.
		// We want full 32 bit float precision until the fmod when using a period.
		MIR::FValue* PeriodValue = Emitter.EmitConstantFloatScalar(Period);
		Emitter.Output(0, Emitter.EmitInlineHLSL(ScalarFloatType, FString::Printf(TEXT("fmod(%s,$0)"), TimeFieldName), { PeriodValue }, MIR::EValueFlags::SubstituteTagsInInlineHLSL));
	}
}

void UMaterialExpressionReroute::Build(MIR::FEmitter& Emitter)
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

	MIR::FValue* ValueA = Emitter.InputPrimitive(A);
	MIR::FValue* ValueB = Emitter.Input(B);
	MIR::FValue* ValueC = Emitter.Input(C);

	Emitter.Output(0, Emitter.EmitOperator(Op, ValueA, ValueB, ValueC));
}

void UMaterialExpressionClamp::Build(MIR::FEmitter& Emitter)
{
	MIR::FValue* InputValue = Emitter.Input(&Input);
	MIR::FValue* MinValue = Emitter.DefaultInputToFloatScalar(&Min, MinDefault).Input(&Min);
	MIR::FValue* MaxValue = Emitter.DefaultInputToFloatScalar(&Max, MaxDefault).Input(&Max);

	MIR::FValue* OutputValue = nullptr;
	if (ClampMode == CMODE_Clamp)
	{
		OutputValue = Emitter.EmitOperator(MIR::TO_Clamp, InputValue, MinValue, MaxValue);
	}
	else if (ClampMode == CMODE_ClampMin)
	{
		OutputValue = Emitter.EmitOperator(MIR::BO_Max, InputValue, MinValue);
	}
	else if (ClampMode == CMODE_ClampMax)
	{
		OutputValue = Emitter.EmitOperator(MIR::BO_Min, InputValue, MaxValue);
	}

	Emitter.Output(0, OutputValue);
}

void UMaterialExpressionLinearInterpolate::Build(MIR::FEmitter& Emitter)
{
	BuildTernaryArithmeticOperator(Emitter, MIR::TO_Lerp, &A, ConstA, &B, ConstB, &Alpha, ConstAlpha);
}

void UMaterialExpressionSmoothStep::Build(MIR::FEmitter& Emitter)
{
	BuildTernaryArithmeticOperator(Emitter, MIR::TO_Smoothstep, &Min, ConstMin, &Max, ConstMax, &Value, ConstValue);
}

void UMaterialExpressionConvert::Build(MIR::FEmitter& Emitter)
{
	TArray<MIR::FValue*, TInlineAllocator<8>> InputValues;
	InputValues.Init(nullptr, ConvertInputs.Num());

	for (int32 OutputIndex = 0; OutputIndex < ConvertOutputs.Num(); ++OutputIndex)
	{
		const FMaterialExpressionConvertOutput& ConvertOutput = ConvertOutputs[OutputIndex];
		MIR::FValue* OutComponents[4] = { nullptr, nullptr, nullptr, nullptr };

		for (const FMaterialExpressionConvertMapping& Mapping : ConvertMappings)
		{
			// We only care about mappings relevant to this output
			if (Mapping.OutputIndex != OutputIndex)
			{
				continue;
			}

			const int32 OutputComponentIndex = Mapping.OutputComponentIndex;
			if (!IsValidComponentIndex(OutputComponentIndex, ConvertOutput.Type))
			{
				Emitter.Errorf(TEXT("Convert mapping's output component `%d` is invalid."), OutputComponentIndex);
				continue;
			}

			const int32 InputIndex = Mapping.InputIndex;
			if (!ConvertInputs.IsValidIndex(InputIndex))
			{
				Emitter.Errorf(TEXT("Convert mapping's input `%d` is invalid."), InputIndex);
				continue;
			}

			FMaterialExpressionConvertInput& ConvertInput = ConvertInputs[InputIndex];
			const int32 InputComponentIndex = Mapping.InputComponentIndex;
			if (!IsValidComponentIndex(InputComponentIndex, ConvertInput.Type))
			{
				Emitter.Errorf(TEXT("Convert mapping's input component `%d` is invalid."), InputComponentIndex);
				continue;
			}

			// If not already emitted, read the input value, cast it to the specified input
			// type and cache it into an array, as each input could be used multiple times
			// by output values.
			if (!InputValues[InputIndex])
			{
				// Read the input's value (or read float zero if disconnected).
				InputValues[InputIndex] = Emitter.DefaultInputToFloat4(&ConvertInput.ExpressionInput, ConvertInput.DefaultValue).Input(&ConvertInput.ExpressionInput);

				// Expect type to be primitive.
				const MIR::FPrimitiveType* InputPrimitiveType = InputValues[InputIndex]->Type->AsPrimitive();
				if (!InputPrimitiveType)
				{
					Emitter.Errorf(TEXT("Input `%d` of type `%s` is not primitive."), InputComponentIndex, InputValues[InputIndex]->Type->GetSpelling().GetData());
					continue;
				}

				// Determine the target type.
				const MIR::FType* InputType = MIR::FPrimitiveType::GetVector(InputPrimitiveType->ScalarKind, MaterialExpressionConvertType::GetComponentCount(ConvertInput.Type));

				// Cast the input value to the target type.
				InputValues[InputIndex] = Emitter.EmitConstruct(InputType, InputValues[InputIndex]);
			}

			// Subscript the input value to the specified component index.
			OutComponents[OutputComponentIndex] = Emitter.EmitSubscript(InputValues[InputIndex], InputComponentIndex);
		}

		const int32 OutputNumComponents = MaterialExpressionConvertType::GetComponentCount(ConvertOutput.Type);

		// For any component still unset, give assign it to the default value.
		for (int32 OutputComponentIndex = 0; OutputComponentIndex < OutputNumComponents; ++OutputComponentIndex)
		{
			// If we don't have a compile result here, default it to a that component's default value
			if (!OutComponents[OutputComponentIndex])
			{
				OutComponents[OutputComponentIndex] = Emitter.EmitConstantFloatScalar(ConvertOutput.DefaultValue.Component(OutputComponentIndex));
			}
		}

		// Finally create the output dimensional value by combining the output components.
		MIR::FValue* OutValue = nullptr;
		switch (OutputNumComponents)
		{
			case 1: OutValue = OutComponents[0]; break;
			case 2: OutValue = Emitter.EmitVector2(OutComponents[0], OutComponents[1]); break;
			case 3: OutValue = Emitter.EmitVector3(OutComponents[0], OutComponents[1], OutComponents[2]); break;
			case 4: OutValue = Emitter.EmitVector4(OutComponents[0], OutComponents[1], OutComponents[2], OutComponents[3]); break;
			
			default:
				OutValue = MIR::FPoison::Get();
				Emitter.Errorf(TEXT("Convert node has an invalid component count of %d"), OutputNumComponents);
				break;
		}

		Emitter.Output(OutputIndex, OutValue);
	}
}

static MIR::FValue* BuildViewProperty(MIR::FEmitter& Emitter, EMaterialExposedViewProperty InProperty, bool bInvProperty = false)
{
	check(InProperty < MEVP_MAX);

	const FMaterialExposedViewPropertyMeta& PropertyMeta = MaterialExternalCodeRegistry::Get().GetExternalViewPropertyCode(InProperty);

	const bool bHasCustomInverseCode = PropertyMeta.InvPropertyCode != nullptr;

	FString HLSLCode = bInvProperty && bHasCustomInverseCode ? PropertyMeta.InvPropertyCode : PropertyMeta.PropertyCode;
	const MIR::FType* HLSLCodeType = MIR::FType::FromMaterialValueType(PropertyMeta.Type);

	if (bInvProperty && !bHasCustomInverseCode)
	{
		// Fall back to compute the property's inverse from PropertyCode
		return Emitter.EmitOperator(MIR::BO_Divide,
			Emitter.EmitConstantFloatScalar(1.0f),
			Emitter.EmitInlineHLSL(HLSLCodeType, MoveTemp(HLSLCode), {}, MIR::EValueFlags::SubstituteTagsInInlineHLSL));
	}
	else
	{
		// @todo-laura.hermanns - old translator used CastToNonLWCIfDisabled(), but LWC not supported in MIR yet
		return Emitter.EmitInlineHLSL(HLSLCodeType, MoveTemp(HLSLCode), {}, MIR::EValueFlags::SubstituteTagsInInlineHLSL);
	}
}

void UMaterialExpressionViewProperty::Build(MIR::FEmitter& Emitter)
{
	for (int32 OutputIndex = 0; OutputIndex < 2; ++OutputIndex)
	{
		const bool bInvProperty = OutputIndex == 1;
		Emitter.Output(OutputIndex, BuildViewProperty(Emitter, Property, bInvProperty));
	}
}

void UMaterialExpressionViewSize::Build(MIR::FEmitter& Emitter)
{
	Emitter.Output(0, BuildViewProperty(Emitter, MEVP_ViewSize));
}

void UMaterialExpressionCameraPositionWS::Build(MIR::FEmitter& Emitter)
{
	Emitter.Output(0, BuildViewProperty(Emitter, MEVP_WorldSpaceCameraPosition));
}

void UMaterialExpressionPixelNormalWS::Build(MIR::FEmitter& Emitter)
{
	MIR::FValue* Output = Emitter.EmitInlineHLSL(MIR::FPrimitiveType::GetFloat3(), "Parameters.WorldNormal", {}, MIR::EValueFlags::None, MIR::EGraphProperties::ReadsPixelNormal);
	Emitter.Output(0, Output);
}

void UMaterialExpressionDDX::Build(MIR::FEmitter& Emitter)
{
	Emitter.Output(0, Emitter.EmitPartialDerivative(Emitter.Input(&Value), MIR::EDerivativeAxis::X));
}

void UMaterialExpressionDDY::Build(MIR::FEmitter& Emitter)
{
	Emitter.Output(0, Emitter.EmitPartialDerivative(Emitter.Input(&Value), MIR::EDerivativeAxis::Y));
}

#endif // WITH_EDITOR
