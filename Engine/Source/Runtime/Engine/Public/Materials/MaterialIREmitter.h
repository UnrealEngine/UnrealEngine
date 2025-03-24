// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Materials/MaterialIRCommon.h"
#include "Materials/MaterialIR.h"
#include "Materials/MaterialIRTypes.h"

#if WITH_EDITOR

#define UE_MIR_CHECKPOINT() if (Emitter.CurrentExpressionHasErrors()) return

namespace MIR {

enum class EVectorComponent : uint8_t
{
	X, Y, Z, W, 
};

// Return the lower case string representation of specified component (e.g. "x")
const TCHAR* VectorComponentToString(EVectorComponent);

//
struct FSwizzleMask
{
	EVectorComponent Components[4];
	int NumComponents{};

	static FSwizzleMask XYZ();

	FSwizzleMask() {}
	FSwizzleMask(EVectorComponent X);
	FSwizzleMask(EVectorComponent X, EVectorComponent Y);
	FSwizzleMask(EVectorComponent X, EVectorComponent Y, EVectorComponent Z);
	FSwizzleMask(EVectorComponent X, EVectorComponent Y, EVectorComponent Z, EVectorComponent W);

	void Append(EVectorComponent Component);
	const EVectorComponent* begin() const { return Components; }
	const EVectorComponent* end() const { return Components + NumComponents; }
};

//
class FEmitter
{
public:
	/* Defaults */
	
	//
	FEmitter& DefaultInputToFloatScalarZero(const FExpressionInput* Input);
	
	//
	FEmitter& DefaultInputToBoolScalar(const FExpressionInput* Input, bool Value);

	//
	FEmitter& DefaultInputToIntScalar(const FExpressionInput* Input, TInteger Value);
	
	//
	FEmitter& DefaultInputToFloatScalar(const FExpressionInput* Input, TFloat Value);
	
	//
	FEmitter& DefaultInputToFloat4(const FExpressionInput* Input, FVector4f Value);

	//

	/* Input */

	// Tries to get a value from specified input. If it has no value (for instance
	// because it is not connected), it returns null.
	FValue* TryInput(const FExpressionInput* Input);

	// Gets and returns the value flowing into input with specified `Input`.
	// If no value is flowing in (e.g. bacause it is not connected) it reports
	// an error and returns null.
	FValue* Input(const FExpressionInput* Input);
	
	// Gets and returns the value flowing into input with specified `Input`.
	// Before returning the value, it checks that its type is of specified `Kind`.
	FValue* InputOfType(const FExpressionInput* Input, ETypeKind Kind);

	// Gets and returns the value flowing into input with specified `Input`.
	// Before returning the value, it checks that the value is a constant boolean scalar.
	bool InputConstantBoolScalar(const FExpressionInput* Input);
	
	// Gets and returns the value flowing into input with specified `Input`.
	// Before returning the value, it checks that it is a boolean scalar.
	FValue* InputBoolScalar(const FExpressionInput* Input);

	// Gets and returns the value flowing into input with specified `Input`.
	// Before returning the value, it checks that it is a float scalar.
	FValue* InputFloatScalar(const FExpressionInput* Input);

	// Gets and returns the value flowing into input with specified `Input`.
	// Before returning the value, it checks that it is a scalar.
	FValue* InputScalar(const FExpressionInput* Input);
	
	// Gets and returns the value flowing into input with specified `Input`.
	// Before returning the value, it checks that it has a primitive type.
	FValue* InputPrimitive(const FExpressionInput* Input);

	//
	FValue* InputTexture(const FExpressionInput* Input);

	/* Output */
	
	// Flows specified `Value` out of output with specified `OutputIndex`.
	FEmitter& Output(int OutputIndex, FValue* Value);

	// Flows specified `Value` out of specified expression `Output`.
	FEmitter& Output(const FExpressionOutput* Output, FValue* Value);
	
	/* Value manipulation */

	// Checks that specified value is a constant bool scalar and returns its value.
	// If value type is incorrect, it reports an error.
	bool ToConstantBoolScalar(MIR::FValue* Value);

	/* Error Checking */

	//
	void CheckInputIsScalar(const FExpressionInput* Input, FValue* InputValue);

	//
	void CheckInputIsScalar(const FExpressionInput* Input, FValue* InputValue, EScalarKind Kind);

	// Checks that the type of the value `InputValue` flowing into `Input` is of
	// specified type `Kind. If it isn't it reports an error. You may check whether
	// an error occurred with `IsInvalid()`.
	void CheckInputTypeIs(const FExpressionInput* Input, FValue* InputValue, ETypeKind Kind);
	
	//
	void CheckValueIsScalar(const FValue* Value, EScalarKind Kind);

	//
	void CheckValueIsTexture(const FValue* Value);

	/* Constants */

	FValue* EmitConstantFromShaderValue(const UE::Shader::FValue& InValue);
	FValue* EmitConstantScalarZero(EScalarKind Kind);
	FValue* EmitConstantScalarOne(EScalarKind Kind);
	FValue* EmitConstantTrue();
	FValue* EmitConstantFalse();
	FValue* EmitConstantBoolScalar(bool InX);
	FValue* EmitConstantFloatScalar(TFloat InX);
	FValue* EmitConstantFloat2(const FVector2f& InValue);
	FValue* EmitConstantFloat3(const FVector3f& InValue);
	FValue* EmitConstantFloat4(const FVector4f& InValue);
	FValue* EmitConstantIntScalar(TInteger InX);
	FValue* EmitConstantInt2(const FIntVector2& InValue);
	FValue* EmitConstantInt3(const FIntVector3& InValue);
	FValue* EmitConstantInt4(const FIntVector4& InValue);
	FValue* EmitVector2(FValue* InX, FValue* InY);
	FValue* EmitVector3(FValue* InX, FValue* InY, FValue* InZ);
	FValue* EmitVector4(FValue* InX, FValue* InY, FValue* InZ, FValue* InW);
	FValue* EmitExternalInput(EExternalInput Id);

	/* Other Values */

	FValue* EmitSubscript(FValue* Value, int ComponentIndex);
	FValue* EmitSwizzle(FValue* Value, FSwizzleMask Mask);
	FValue* EmitTextureObject(UTexture* Texture, EMaterialSamplerType SamplerType);
	FValue* EmitParameter(FName Name, FMaterialParameterMetadata& Metadata, EMaterialSamplerType SamplerType = SAMPLERTYPE_Color);
	FValue* EmitCustomPrimitiveData(uint32 PrimitiveDataIndex);

	/* Instructions */

	FSetMaterialOutput* EmitSetMaterialOutput(EMaterialProperty InProperty, FValue* Arg);
	FValue* EmitOperator(EOperator Operator, FValue* A, FValue* B = nullptr, FValue* C = nullptr);
	FValue* EmitBranch(FValue* Condition, FValue* True, FValue* False);
	FValue* EmitConstruct(const FType* Type, FValue* Initializer);

	/**
	 * @brief Emits a texture sampling instruction.
	 * 
	 * @param Texture The texture to sample. Must be of type MIR::FObjectType and represent a valid texture.
	 * @param TexCoord The UV coordinates at which to sample the texture.
	 * @param TexCoordDdx Optional. The manually provided partial derivative of TexCoord along the X axis. Required if MipValueMode is Derivative.
	 * @param TexCoordDdy Optional. The manually provided partial derivative of TexCoord along the Y axis. Required if MipValueMode is Derivative.
	 * @param MipValue Optional. The mip level or mip bias to apply. Required if MipValueMode is Level or Bias.
	 * @param SamplerSourceMode The sampler source mode to use.
	 * @param MipValueMode The mip value mode to use.
	 * @param SamplerType The sampler type to use.
	 * 
	 * @return A pointer to the emitted texture sample instruction.
	 */
	FValue* EmitTextureSample(FValue* Texture, FValue* TexCoord, FValue* TexCoordDdx, FValue* TexCoordDdy, FValue* MipValue, ESamplerSourceMode SamplerSourceMode, ETextureMipValueMode MipValueMode, EMaterialSamplerType SamplerType);
	
	FValue* EmitInlineHLSL(const FType* Type, FString Code, EValueFlags ValueFlags = EValueFlags::None, EGraphProperties UsedGraphProperties = EGraphProperties::None);
	FValue* EmitInlineHLSL(const FMaterialExternalCodeDeclaration* InExternalCodeDeclaration, EGraphProperties UsedGraphProperties = EGraphProperties::None);

	/* Types */

	const FType* TryGetCommonType(const FType* A, const FType* B);
	const FType* GetCommonType(const FType* A, const FType* B);

	/* Error reporting */

	bool CurrentExpressionHasErrors() const { return bCurrentExpressionHasErrors; }

	template <typename... TArgs>
	void Errorf(UE::Core::TCheckedFormatString<FString::FmtCharType, TArgs...> Format, TArgs... Args)
	{
		Error(FString::Printf(Format, Args...));
	}

	void Error(FStringView Message);

	struct FPrivate;

private:
	FEmitter() {}

	void Initialize();

	struct FValueKeyFuncs : DefaultKeyFuncs<FValue*>
	{
		static bool Matches(KeyInitType A, KeyInitType B);
		static uint32 GetKeyHash(KeyInitType Key);
	};

	FMaterialIRModuleBuilderImpl* BuilderImpl{};
	UMaterial* Material{};
	FMaterialIRModule* Module{};
	const FStaticParameterSet* StaticParameterSet{};
	UMaterialExpression* Expression{};
	bool bCurrentExpressionHasErrors = false;
	FValue* ConstantTrue;
	FValue* ConstantFalse;
	TSet<FValue*, FValueKeyFuncs> ValueSet;

	friend FMaterialIRModuleBuilder;
	friend FMaterialIRModuleBuilderImpl;
};

} // namespace MIR

#endif // #if WITH_EDITOR
