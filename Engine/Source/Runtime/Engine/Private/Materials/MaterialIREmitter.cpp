// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MaterialIREmitter.h"
#include "Materials/MaterialIRModule.h"
#include "Materials/MaterialIRModuleBuilder.h"
#include "Materials/MaterialIRInternal.h"
#include "Shader/ShaderTypes.h"
#include "MaterialShared.h"
#include "MaterialExpressionIO.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"

#if WITH_EDITOR

namespace UE::MIR
{

const TCHAR* VectorComponentToString(EVectorComponent Component)
{
	static const TCHAR* Strings[] = { TEXT("x"), TEXT("y"), TEXT("z"), TEXT("w") };
	return Strings[(int)Component];
}

FSwizzleMask::FSwizzleMask(EVectorComponent X)
: NumComponents{ 1 }
{
	Components[0] = X;
}

FSwizzleMask::FSwizzleMask(EVectorComponent X, EVectorComponent Y)
: NumComponents{ 2 }
{
	Components[0] = X;
	Components[1] = Y;
}

FSwizzleMask::FSwizzleMask(EVectorComponent X, EVectorComponent Y, EVectorComponent Z)
: NumComponents{ 3 }
{
	Components[0] = X;
	Components[1] = Y;
	Components[2] = Z;
}

FSwizzleMask::FSwizzleMask(EVectorComponent X, EVectorComponent Y, EVectorComponent Z, EVectorComponent W)
: NumComponents{ 4 }
{

	Components[0] = X;
	Components[1] = Y;
	Components[2] = Z;
	Components[3] = W;
}

FSwizzleMask FSwizzleMask::XYZ()
{
	return { EVectorComponent::X, EVectorComponent::Y, EVectorComponent::Z };
}

void FSwizzleMask::Append(EVectorComponent Component)
{
	check(NumComponents < 4);
	Components[NumComponents++] = Component;
}

struct FEmitter::FPrivate
{
	// Looks for an existing value in the module that matches `Prototype` and returns it if found.
	static FValue* FindValue(FEmitter* Emitter, const FValue* Prototype)
	{
		FValue** Value = Emitter->ValueSet.Find(Prototype);
		return Value ? *Value : nullptr;
	}

	// Allocates a block of memory using the emitter's allocator.
	static uint8* Allocate(FEmitter* Emitter, int Size, int Alignment)
	{
		uint8* Bytes = (uint8*) FMemory::Malloc(Size, Alignment); // Emitter->Module->Allocator.PushBytes(Size, Alignment);
		FMemory::Memzero(Bytes, Size);
		return Bytes;
	}

	// Pushes a new value to the list of values.
	static void PushNewValue(FEmitter* Emitter, FValue* Value)
	{
		Emitter->Module->Values.Add(Value);
		Emitter->ValueSet.Add(Value);
	}
};

// Creates a new `FDimensional` value of specified `Type` and returns it.
static FDimensional* NewDimensionalValue(FEmitter* Emitter, FPrimitiveTypePtr Type)
{
	check(!Type->IsScalar());

	int Dimensions = Type->NumRows * Type->NumColumns;
	int SizeInBytes = sizeof(FDimensional) + sizeof(FValue*) * Dimensions;

	uint8* Bytes = FEmitter::FPrivate::Allocate(Emitter, SizeInBytes, alignof(FDimensional));

	FDimensional* Value = new (Bytes) FDimensional{};
	Value->Kind = VK_Dimensional;
	Value->Type = Type;

	return Value;
}

// Emits specified newly created `Value`. If the exact value already exists,
// specified one is *destroyed* and existing one is returned instead.
static FValue* EmitNew(FEmitter* Emitter, FValue* Value)
{
	if (FValue* Existing = FEmitter::FPrivate::FindValue(Emitter, Value))
	{
		delete Value;
		return Existing;
	}

	FEmitter::FPrivate::PushNewValue(Emitter, Value);
	return Value;
}

template <typename T>
static T MakePrototype(FTypePtr InType)
{
	T Value;
	FMemory::Memzero(Value);
	Value.Kind = T::TypeKind;
	Value.Type = InType;
	return Value;
}

// Searches for an existing value in module that matches specified `Prototype`.
// If none found, it creates a new value as a copy of the prototype, adds it to
// the module then returns it.
template <typename TValueType>
static FValue* EmitPrototype(FEmitter* Emitter, const TValueType& Prototype)
{
	if (FValue* Existing = FEmitter::FPrivate::FindValue(Emitter, &Prototype))
	{
		return Existing;
	}

	uint8* Bytes = FEmitter::FPrivate::Allocate(Emitter, sizeof(TValueType), alignof(TValueType));
	TValueType* Value = new (Bytes) TValueType{ Prototype };

	FEmitter::FPrivate::PushNewValue(Emitter, Value);

	return Value;
}

// Finds the expression input index. Although the implementation has O(n) complexity, it is only used for error reporting.
static int SlowFindExpressionInputIndex(UMaterialExpression* Expression, const FExpressionInput* InInput)
{
	for (FExpressionInputIterator It{ Expression }; It; ++It)
	{
		if (It.Input == InInput)
		{
			return It.Index;
		}
	}
	check(false && "No input found.");
	return -1;
}

// Finds the expression input name. Although the implementation has O(n) complexity, it is only used for error reporting.
static FName SlowFindInputName(UMaterialExpression* Expression, const FExpressionInput* InInput)
{
	int InputIndex = SlowFindExpressionInputIndex(Expression, InInput);
	return Expression->GetInputName(InputIndex);
}

// FEmitter API

FEmitter& FEmitter::DefaultInputToFloatScalarZero(const FExpressionInput* InInput)
{
	return DefaultInputToFloatScalar(InInput, 0.0f);
}

FEmitter& FEmitter::DefaultInputToBoolScalar(const FExpressionInput* InInput, bool Value)
{
	if (!InInput->IsConnected())
	{
		Internal::SetInputValue(BuilderImpl, InInput, EmitConstantBoolScalar(Value));
	}

	return *this;
}

FEmitter& FEmitter::DefaultInputToFloatScalar(const FExpressionInput* InInput, TFloat Value)
{
	if (!InInput->IsConnected())
	{
		Internal::SetInputValue(BuilderImpl, InInput, EmitConstantFloatScalar(Value));
	}

	return *this;
}

FValue* FEmitter::TryInput(const FExpressionInput* InInput)
{
	FValue* Value = MIR::Internal::GetInputValue(BuilderImpl, InInput);
	return Value ? Value : nullptr;
}

FValue* FEmitter::Input(const FExpressionInput* InInput)
{
	FValue* Value = TryInput(InInput);
	if (!Value)
	{
		// Add the node type to the error message
		const int32 ChopCount = FCString::Strlen(TEXT("MaterialExpression"));
		const FString ErrorClassName = Expression->GetClass()->GetName();

		Errorf(TEXT("(Node %s) Missing '%s' input value."), *ErrorClassName.Right(ErrorClassName.Len() - ChopCount), *SlowFindInputName(Expression, InInput).ToString());
		return MIR::FPoison::Get();
	}
	return Value;
}

FValue* FEmitter::InputOfType(const FExpressionInput* InInput, ETypeKind Kind)
{
	FValue* Value = Input(InInput);
	if (Value->IsPoison())
	{
		return Value;
	}
	CheckInputTypeIs(InInput, Value, Kind);
	return Value;
}

bool FEmitter::InputConstantBoolScalar(const FExpressionInput* InInput)
{
	FValue* Value = InputBoolScalar(InInput);
	if (Value->IsPoison())
	{
		return false;
	}

	auto Constant = Value->As<FConstant>();
	if (!Constant)
	{
		Errorf(TEXT("Expected constant bool value through '%s' input."), *SlowFindInputName(Expression, InInput).ToString());
		return false;
	}

	return Constant->Boolean;
}

FValue* FEmitter::InputBoolScalar(const FExpressionInput* InInput)
{
	FValue* Value = Input(InInput);
	CheckInputIsScalar(InInput, Value, ScalarKind_Bool);
	return Value;
}

FValue* FEmitter::InputFloatScalar(const FExpressionInput* InInput)
{
	FValue* Value = Input(InInput);
	CheckInputIsScalar(InInput, Value, ScalarKind_Float);
	return Value;
}

FValue* FEmitter::InputScalar(const FExpressionInput* InInput)
{
	FValue* Value = InputPrimitive(InInput);
	if (Value->IsPoison())
	{
		return Value;
	}

	FPrimitiveTypePtr ScalarType = Value->Type->AsPrimitive()->ToScalar();
	return EmitConstruct(ScalarType, Value);
}

FValue* FEmitter::InputPrimitive(const FExpressionInput* InInput)
{
	FValue* Value = Input(InInput);
	if (Value->IsPoison())
	{
		return Value;
	}
	CheckInputTypeIs(InInput, Value, TypeKind_Primitive);
	return Value;
}

FValue* FEmitter::InputTexture(const FExpressionInput* InInput)
{
	FValue* Value = Input(InInput);
	if (Value->IsPoison())
	{
		return Value;
	}
	CheckValueIsTexture(Value);
	return Value;
}

FEmitter& FEmitter::Output(int OutputIndex, FValue* Value)
{
	Output(Expression->GetOutput(OutputIndex), Value);
	return *this;
}

FEmitter& FEmitter::Output(const FExpressionOutput* Output, FValue* Value)
{
	MIR::Internal::SetOutputValue(BuilderImpl, Output, Value);
	return *this;
}

bool FEmitter::ToConstantBoolScalar(MIR::FValue* Value)
{
	CheckValueIsScalar(Value, ScalarKind_Bool);

	if (!bExpressionHasError)
	{
		return false;
	}

	if (MIR::FConstant* Constant = Value->As<MIR::FConstant>())
	{
		return Constant->Boolean;
	}

	Errorf(TEXT("Value is not a constant bool."));
	return false;
}

void FEmitter::CheckInputIsScalar(const FExpressionInput* InInput, FValue* InputValue)
{
	FPrimitiveTypePtr PrimitiveType = InputValue->Type->AsPrimitive();
	if (!PrimitiveType || !PrimitiveType->IsScalar())
	{
		Errorf(TEXT("Input '%s' expected to be a scalar. It is %s instead."), *SlowFindInputName(Expression, InInput).ToString(), InputValue->Type->GetSpelling().GetData());
	}
}

void FEmitter::CheckInputIsScalar(const FExpressionInput* InInput, FValue* InputValue, EScalarKind Kind)
{
	FPrimitiveTypePtr PrimitiveType = InputValue->Type->AsPrimitive();
	if (!PrimitiveType || !PrimitiveType->IsScalar() || PrimitiveType->ScalarKind != Kind)
	{
		Errorf(TEXT("Input '%s' expected to be a %s scalar. It is %s instead."), *SlowFindInputName(Expression, InInput).ToString(), ScalarKindToString(Kind), InputValue->Type->GetSpelling().GetData());
	}
}

void FEmitter::CheckInputTypeIs(const FExpressionInput* InInput, FValue* InputValue, ETypeKind Kind)
{
	if (InputValue && InputValue->Type->Kind != Kind)
	{
		Errorf(TEXT("Input '%s' expected to be have type %s. It is %s instead."), *SlowFindInputName(Expression, InInput).ToString(), TypeKindToString(Kind), InputValue->Type->GetSpelling().GetData());
	}
}

void FEmitter::CheckValueIsScalar(const FValue* Value, EScalarKind Kind)
{
	if (Value->IsPoison())
	{
		return;
	}

	FPrimitiveTypePtr PrimitiveType = Value->Type->AsPrimitive();
	if (!PrimitiveType || !PrimitiveType->IsScalar() || PrimitiveType->ScalarKind != Kind)
	{
		Errorf(TEXT("Value expected to be a %s scalar. It is %s instead."), ScalarKindToString(Kind), Value->Type->GetSpelling().GetData());
		return;
	}
}

void FEmitter::CheckValueIsTexture(const FValue* Value)
{
	if (Value->IsPoison())
	{
		return;
	}

	if (!Value->Type->IsTexture())
	{
		Errorf(TEXT("Value expected to be a texture. It is %s instead."), Value->Type->GetSpelling().GetData());
		return;
	}
}

FValue* FEmitter::EmitConstantFromShaderValue(const UE::Shader::FValue& InValue)
{
	using namespace UE::Shader;

	switch (InValue.Type.ValueType)
	{
		case UE::Shader::EValueType::Float1: return EmitConstantFloatScalar(InValue.AsFloatScalar());
		case UE::Shader::EValueType::Float2: return EmitConstantFloat2(FVector2f{ InValue.Component[0].Float, InValue.Component[1].Float });
		case UE::Shader::EValueType::Float3: return EmitConstantFloat3(FVector3f{ InValue.Component[0].Float, InValue.Component[1].Float, InValue.Component[2].Float });
		case UE::Shader::EValueType::Float4: return EmitConstantFloat4(FVector4f{ InValue.Component[0].Float, InValue.Component[1].Float, InValue.Component[2].Float, InValue.Component[3].Float });

		case UE::Shader::EValueType::Int1: return EmitConstantIntScalar(InValue.AsFloatScalar());
		case UE::Shader::EValueType::Int2: return EmitConstantInt2(FIntVector2{ InValue.Component[0].Int, InValue.Component[1].Int });
		case UE::Shader::EValueType::Int3: return EmitConstantInt3(FIntVector3{ InValue.Component[0].Int, InValue.Component[1].Int, InValue.Component[2].Int });
		case UE::Shader::EValueType::Int4: return EmitConstantInt4(FIntVector4{ InValue.Component[0].Int, InValue.Component[1].Int, InValue.Component[2].Int, InValue.Component[3].Int });
	}

	UE_MIR_UNREACHABLE();
} 

FValue* FEmitter::EmitConstantScalarZero(EScalarKind Kind)
{
	switch (Kind)
	{
		case ScalarKind_Bool: return EmitConstantFalse();
		case ScalarKind_Int: return EmitConstantIntScalar(0);
		case ScalarKind_Float: return EmitConstantFloatScalar(0.0f);
		default: UE_MIR_UNREACHABLE();
	}
}

FValue* FEmitter::EmitConstantTrue()
{
	return ConstantTrue;
}

FValue* FEmitter::EmitConstantFalse()
{
	return ConstantFalse;
}

FValue* FEmitter::EmitConstantBoolScalar(bool InX)
{
	return InX ? EmitConstantTrue() : EmitConstantFalse();
}

FValue* FEmitter::EmitConstantFloatScalar(TFloat InX)
{
	FConstant Scalar = MakePrototype<FConstant>(FPrimitiveType::GetScalar(ScalarKind_Float));
	Scalar.Float = InX;
	return EmitPrototype(this, Scalar);
}

FValue* FEmitter::EmitConstantFloat2(const FVector2f& InValue)
{
	FValue* X = EmitConstantFloatScalar(InValue.X);
	FValue* Y = EmitConstantFloatScalar(InValue.Y);
	return EmitVector2(X, Y);
}

FValue* FEmitter::EmitConstantFloat3(const FVector3f& InValue)
{
	FValue* X = EmitConstantFloatScalar(InValue.X);
	FValue* Y = EmitConstantFloatScalar(InValue.Y);
	FValue* Z = EmitConstantFloatScalar(InValue.Z);
	return EmitVector3(X, Y, Z);
}

FValue* FEmitter::EmitConstantFloat4(const FVector4f& InValue)
{
	FValue* X = EmitConstantFloatScalar(InValue.X);
	FValue* Y = EmitConstantFloatScalar(InValue.Y);
	FValue* Z = EmitConstantFloatScalar(InValue.Z);
	FValue* W = EmitConstantFloatScalar(InValue.W);
	return EmitVector4(X, Y, Z, W);
}

FValue* FEmitter::EmitConstantIntScalar(TInteger InX)
{
	FConstant Scalar = MakePrototype<FConstant>(FPrimitiveType::GetScalar(ScalarKind_Int));
	Scalar.Integer = InX;
	return EmitPrototype(this, Scalar);
}

FValue* FEmitter::EmitConstantInt2(const FIntVector2& InValue)
{
	FValue* X = EmitConstantIntScalar(InValue.X);
	FValue* Y = EmitConstantIntScalar(InValue.Y);
	return EmitVector2(X, Y);
}

FValue* FEmitter::EmitConstantInt3(const FIntVector3& InValue)
{
	FValue* X = EmitConstantIntScalar(InValue.X);
	FValue* Y = EmitConstantIntScalar(InValue.Y);
	FValue* Z = EmitConstantIntScalar(InValue.Z);
	return EmitVector3(X, Y, Z);
}

FValue* FEmitter::EmitConstantInt4(const FIntVector4& InValue)
{
	FValue* X = EmitConstantIntScalar(InValue.X);
	FValue* Y = EmitConstantIntScalar(InValue.Y);
	FValue* Z = EmitConstantIntScalar(InValue.Z);
	FValue* W = EmitConstantIntScalar(InValue.W);
	return EmitVector4(X, Y, Z, W);
}

FValue* FEmitter::EmitVector2(FValue* InX, FValue* InY)
{
	check(InX->Type->AsScalar());
	check(InX->Type == InY->Type);

	TDimensional<2> Vector = MakePrototype<TDimensional<2>>(FPrimitiveType::GetVector(InX->Type->AsPrimitive()->ScalarKind, 2));
	TArrayView<FValue*> Components = Vector.GetComponents();
	Components[0] = InX;
	Components[1] = InY;

	return EmitPrototype(this, Vector);
}

FValue* FEmitter::EmitVector3(FValue* InX, FValue* InY, FValue* InZ)
{
	check(InX->Type->AsScalar());
	check(InX->Type == InY->Type);
	check(InY->Type == InZ->Type);

	TDimensional<3> Vector = MakePrototype<TDimensional<3>>(FPrimitiveType::GetVector(InX->Type->AsPrimitive()->ScalarKind, 3));
	TArrayView<FValue*> Components = Vector.GetComponents();
	Components[0] = InX;
	Components[1] = InY;
	Components[2] = InZ;

	return EmitPrototype(this, Vector);
}

FValue* FEmitter::EmitVector4(FValue* InX, FValue* InY, FValue* InZ, FValue* InW)
{
	check(InX->Type->AsScalar());
	check(InX->Type == InY->Type);
	check(InY->Type == InZ->Type);
	check(InZ->Type == InW->Type);

	TDimensional<4> Vector = MakePrototype<TDimensional<4>>(FPrimitiveType::GetVector(InX->Type->AsPrimitive()->ScalarKind, 4));
	TArrayView<FValue*> Components = Vector.GetComponents();
	Components[0] = InX;
	Components[1] = InY;
	Components[2] = InZ;
	Components[3] = InW;

	return EmitPrototype(this, Vector);
}

FValue* FEmitter::EmitExternalInput(EExternalInput Id)
{
	MIR::FExternalInput Prototype = MakePrototype<MIR::FExternalInput>(GetExternalInputType(Id));
	Prototype.Id = Id;
	return EmitPrototype(this, Prototype);
}

FValue* FEmitter::EmitSubscript(FValue* Value, int Index)
{
	FPrimitiveTypePtr PrimitiveType = Value->Type->AsPrimitive();
	if (!PrimitiveType)
	{
		Errorf(TEXT("Value of type `%s` cannot be subscripted."), Value->Type->GetSpelling().GetData());
		return MIR::FPoison::Get();
	}

	// Getting first component and Value is already a scalar, just return itself.
	if (Index == 0 && Value->Type->AsScalar())
	{
		return Value;
	}

	// Getting first component and Value is already a scalar, just return itself.
	if (FDimensional* DimensionalValue = Value->As<FDimensional>())
	{
		check(Index < DimensionalValue->GetComponents().Num());
		return DimensionalValue->GetComponents()[Index];
	}
	
	// Avoid subscripting a subscript (e.g. no value.xy.x)
	if (FSubscript* Subscript = Value->As<FSubscript>())
	{
		Value = Subscript->Arg;
	}

	// We can't resolve it at compile time: emit subscript value.
	FSubscript Prototype = MakePrototype<FSubscript>(PrimitiveType->ToScalar());
	Prototype.Arg = Value;
	Prototype.Index = Index;

	return EmitPrototype(this, Prototype);
}

FValue* FEmitter::EmitSwizzle(FValue* Value, FSwizzleMask Mask)
{
	// At least one component must have been specified.
	check(Mask.NumComponents > 0);

	// We can only swizzle on non-matrix primitive types.
	FPrimitiveTypePtr PrimitiveType = Value->Type->AsVector();
	if (!PrimitiveType || PrimitiveType->IsMatrix())
	{
		Errorf(TEXT("Cannot swizzle a `%s` value."), Value->Type->GetSpelling().GetData());
		return MIR::FPoison::Get();
	}

	// Make sure each component in the mask fits the number of components in Value.
	for (EVectorComponent Component : Mask)
	{
		if ((int)Component >= PrimitiveType->NumRows)
		{
			Errorf(TEXT("Value of type `%s` has no component `%s`."), PrimitiveType->Spelling.GetData(), VectorComponentToString(Component));
			return MIR::FPoison::Get();
		}
	}

	// If the requested number of components is the same as Value and the order in which the components
	// are specified in the mask is sequential (e.g. x, y, z) then this is a no op, simply return Value as is.
	if (Mask.NumComponents == PrimitiveType->GetNumComponents())
	{
		bool InOrder = true;
		for (int i = 0; i < Mask.NumComponents; ++i)
		{
			if (Mask.Components[i] != (EVectorComponent)i)
			{
				InOrder = false;
				break;
			}
		}

		if (InOrder)
		{
			return Value;
		}
	}
	
	// If only one component is requested, we can use EmitSubscript() to return the single component.
	if (Mask.NumComponents == 1)
	{
		return EmitSubscript(Value, (int)Mask.Components[0]);
	}

	// Make the result vector type.
	FPrimitiveTypePtr ResultType = FPrimitiveType::GetVector(PrimitiveType->ScalarKind, Mask.NumComponents);
	FDimensional* Result = NewDimensionalValue(this, ResultType);

	for (int i = 0; i < Mask.NumComponents; ++i)
	{
		Result->GetComponents()[i] = EmitSubscript(Value, (int)Mask.Components[i]);
	}

	return Result;
}

FValue* FEmitter::EmitTextureObject(UTexture* Texture, EMaterialSamplerType SamplerType)
{
	if (Texture->GetMaterialType() != MCT_Texture2D)
	{
		Error(TEXT("Only Textures 2D are supported for now."));
		return MIR::FPoison::Get();
	}

	FTextureObject Proto = MakePrototype<FTextureObject>(FObjectType::GetTexture2D());
	Proto.Texture = Texture;
	Proto.SamplerType = SamplerType;
	return EmitPrototype(this, Proto);
}

FValue* FEmitter::EmitParameter(FName Name, FMaterialParameterMetadata& Metadata, EMaterialSamplerType SamplerType)
{
	switch (Metadata.Value.Type)
	{
		case EMaterialParameterType::Scalar:
		{
			if (Metadata.PrimitiveDataIndex != INDEX_NONE)
			{
				return EmitCustomPrimitiveData(Metadata.PrimitiveDataIndex);
			}

			MIR::FUniformParameter Prototype = MakePrototype<MIR::FUniformParameter>(FPrimitiveType::GetFloat1());
			Prototype.Info.Name = Name;
			Prototype.Metadata = Metadata;
			return EmitPrototype(this, Prototype);
		}

		case EMaterialParameterType::Vector:
		{
			if (Metadata.PrimitiveDataIndex != INDEX_NONE)
			{
				MIR::FValue* X = EmitCustomPrimitiveData(Metadata.PrimitiveDataIndex + 0);
				MIR::FValue* Y = EmitCustomPrimitiveData(Metadata.PrimitiveDataIndex + 1);
				MIR::FValue* Z = EmitCustomPrimitiveData(Metadata.PrimitiveDataIndex + 2);
				MIR::FValue* W = EmitCustomPrimitiveData(Metadata.PrimitiveDataIndex + 3);
				return EmitVector4(X, Y, Z, W);
			}

			MIR::FUniformParameter Prototype = MakePrototype<MIR::FUniformParameter>(FPrimitiveType::GetFloat4());
			Prototype.Info.Name = Name;
			Prototype.Metadata = Metadata;
			return EmitPrototype(this, Prototype);
		}

		case EMaterialParameterType::Texture:
		{
			if (Metadata.Value.Texture->GetMaterialType() != MCT_Texture2D)
			{
				Errorf(TEXT("Unsupported texture type"));
				return MIR::FPoison::Get();
			}

			MIR::FUniformParameter Prototype = MakePrototype<MIR::FUniformParameter>(FObjectType::GetTexture2D());
			Prototype.Info.Name = Name;
			Prototype.Info.Index = -1;
			Prototype.Info.Association = GlobalParameter;
			Prototype.Metadata = Metadata;
			Prototype.SamplerType = SamplerType;
			return EmitPrototype(this, Prototype);
		}

		case EMaterialParameterType::StaticSwitch:
		{
			// Apply eventual parameter override
			for (const FStaticSwitchParameter& Param : StaticParameterSet->GetRuntime().StaticSwitchParameters)
			{
				if (Param.IsOverride() && Param.ParameterInfo.Name == Name)
				{
					Metadata.Value.Bool[0] = Param.Value;
					break;
				}
			}
			return EmitConstantBoolScalar(Metadata.Value.Bool[0]);
		}

		default:
			UE_MIR_TODO();
	}
}

FValue* FEmitter::EmitCustomPrimitiveData(uint32 PrimitiveDataIndex)
{
	// UE_MIR_TODO();
	return nullptr;
}

FSetMaterialOutput* FEmitter::EmitSetMaterialOutput(EMaterialProperty InProperty, FValue* InArgValue)
{
	FSetMaterialOutput* Instr = new FSetMaterialOutput;
	Instr->Kind 	= VK_SetMaterialOutput;
	Instr->Block 	= Module->RootBlock;
	Instr->Property = InProperty;
	Instr->Arg 		= InArgValue;

	Module->Values.Add(Instr);
	Module->Outputs.Add(Instr);
	return Instr;
}

template <typename T>
static bool FoldComparisonOperatorScalar(EOperator Operator, T A, T B)
{
	switch (Operator)
	{
		case UO_Not: return !A;
		case BO_GreaterThan: return A > B;
		case BO_GreaterThanOrEquals: return A >= B;
		case BO_LowerThan: return A < B;
		case BO_LowerThanOrEquals: return A <= B;
		case BO_Equals: return A == B;
		case BO_NotEquals: return A != B;
		default: UE_MIR_UNREACHABLE();
	}
}

template <typename T>
static bool ValidateFoldScalarArithmeticOperator(FEmitter* Emitter, EOperator Operator, T A, T B, T C)
{
	switch (Operator)
	{
		case UO_Logarithm:
		case UO_Logarithm2:
		case UO_Logarithm10:
		{
			if (A <= 0)
			{
				Emitter->Errorf(TEXT("Logarithm of 0 or a negative number is not valid."));
				return false;
			}
		}
	}

	return true;
}

template <typename T>
static T FoldFloatScalarArithmeticOperator(EOperator Operator, T A, T B, T C)
{
	if constexpr (std::is_same<T, float>::value || std::is_same<T, double>::value)
	{
		switch (Operator)
		{
			case UO_ACos: return FMath::Acos(A);
			case UO_ASin: return FMath::Asin(A);
			case UO_ATan: return FMath::Atan(A);
			case UO_Cos: return FMath::Cos(A);
			case UO_Sin: return FMath::Sin(A);
			case UO_Tan: return FMath::Tan(A);
			default: UE_MIR_UNREACHABLE();
		}
	}
	else
	{
		UE_MIR_UNREACHABLE();
	}
}

template <typename T>
static T FoldScalarArithmeticOperator(EOperator Operator, T A, T B, T C)
{
	switch (Operator)
	{
		case UO_Abs: return FGenericPlatformMath::Abs<T>(A);
		case UO_Ceil:
		{
			if constexpr (std::is_same<T, float>::value || std::is_same<T, double>::value)
			{
				return FMath::CeilToFloat(A);
			}
			else if constexpr (std::is_same<T, TInteger>::value)
			{
				return A;
			}
		}
		case UO_Floor:
		{
			if constexpr (std::is_same<T, float>::value || std::is_same<T, double>::value)
			{
				return FGenericPlatformMath::FloorToFloat(A);
			}
			else if constexpr (std::is_same<T, TInteger>::value)
			{
				return A;
			}
		}
		case UO_Negate: return -A;
		case UO_ACos: [[fallthrough]];
		case UO_ASin: [[fallthrough]];
		case UO_ATan: [[fallthrough]];
		case UO_Cos: [[fallthrough]];
		case UO_Sin: [[fallthrough]];
		case UO_Tan:
		{
			return FoldFloatScalarArithmeticOperator<T>(Operator, A, B, C);
		}
		case UO_Exponential: return FGenericPlatformMath::Pow(UE_EULERS_NUMBER, A);
		case UO_Exponential2: return FGenericPlatformMath::Pow(2.0f, A);
		case UO_Logarithm: return FGenericPlatformMath::LogX(UE_EULERS_NUMBER, A);
		case UO_Logarithm2: return FGenericPlatformMath::LogX(2.0f, A);
		case UO_Logarithm10: return FGenericPlatformMath::LogX(10.0f, A);
		case UO_Round:
		{
			if constexpr (std::is_same<T, float>::value || std::is_same<T, double>::value)
			{
				return FGenericPlatformMath::RoundToFloat(A);
			}
			else if constexpr (std::is_same<T, TInteger>::value)
			{
				return A;
			}
		}
		case UO_Truncate:
		{
			if constexpr (std::is_same<T, float>::value)
			{
				return FMath::TruncToFloat(A);
			}
			else if constexpr (std::is_same<T, double>::value)
			{
				return FMath::TruncToDouble(A);
			}
			else
			{
				UE_MIR_UNREACHABLE();
			}
		}
		case BO_Add: return A + B;\
		case BO_Fmod:
		{
			if constexpr (std::is_same<T, float>::value || std::is_same<T, double>::value)
			{
				return FGenericPlatformMath::Fmod(A, B);
			}
			else if constexpr (std::is_same<T, TInteger>::value)
			{
				return 0.0f;
			}
		}
		case BO_Subtract: return A - B;
		case BO_Multiply: return A * B;
		case BO_Divide: return A / B;
		case BO_Min: return FMath::Min<T>(A, B);
		case BO_Max: return FMath::Max<T>(A, B);
		case TO_Lerp: return FMath::Lerp<T>(A, B, C);
		case TO_Smoothstep: return FMath::SmoothStep<T>(A, B, C);
		default: UE_MIR_UNREACHABLE();
	}
}

static TInteger FoldScalarBitOperator(EOperator Operator, TInteger A, TInteger B)
{
	switch (Operator)
	{
		case UO_Not: return !A;
		case BO_And: return A & B;
		case BO_Or: return A | B;
		case BO_Xor: return A ^ B;
		default: UE_MIR_UNREACHABLE();
	}
}

static FValue* TryFoldOperatorScalar(FEmitter* Emitter, EOperator Op, FValue* A, FValue* B, FValue* C)
{
	FPrimitiveTypePtr PrimitiveType = A->Type->AsPrimitive();

	// Check whether we can fold the operation based on identies (e.g. "x + 0 = x ∀ x ∈ R").
	// These simplifications don't requre that both lhs and rhs are constant.
	switch (Op)
	{
		/* Binary Comparisons */
		case BO_GreaterThan:
		case BO_LowerThan:
		case BO_NotEquals:
			if (A->Equals(B))
			{
				return Emitter->EmitConstantFalse();
			}
			break;

		case BO_GreaterThanOrEquals:
		case BO_LowerThanOrEquals:
		case BO_Equals:
			if (A->Equals(B))
			{
				return Emitter->EmitConstantTrue();
			}
			break;

		/* Arithmetic */
		case BO_Add:
			if (A->IsNearlyZero())
			{
				return B;
			}
			else if (B->IsNearlyZero())
			{
				return A;
			}
			break;

		case BO_Subtract:
			if (B->IsNearlyZero())
			{
				return A;
			}
			else if (A->IsNearlyZero())
			{
				// return Emitter->EmitUnaryOperator(UO_Minus, Rhs);
				UE_MIR_TODO();
			}
			break;

		case BO_Multiply:
			if (A->IsNearlyZero() || B->IsNearlyOne())
			{
				return A;
			}
			else if (A->IsNearlyOne() || B->IsNearlyZero())
			{
				return B;
			}
			break;

		case BO_Divide:
			if (A->IsNearlyZero() || B->IsNearlyOne())
			{
				return A;
			}
			break;

		case TO_Lerp:
			break; // todo

		case TO_Smoothstep:
			break; // todo

		/* No simplifications for these operations */
		case UO_ACos:
		case UO_ASin:
		case UO_ATan:
		case UO_Cos:
		case UO_Negate:
		case UO_Not:
		case UO_Sin:
		case UO_Tan:
		case UO_Truncate:
		case UO_Exponential:
		case UO_Exponential2:
		case UO_Logarithm:
		case UO_Logarithm2:
		case UO_Logarithm10:
		case BO_Fmod:
		case BO_Min:
		case BO_Max:
		case UO_Abs:
		case UO_Ceil:
		case UO_Floor:
		case UO_Round:
			break;

		default:
			UE_MIR_UNREACHABLE();
	}

	// Verify that both lhs and rhs are constants, otherwise we cannot fold the operation.
	const FConstant* AConstant = A->As<FConstant>();
	const FConstant* BConstant = B->As<FConstant>();
	const FConstant* CConstant = C->As<FConstant>();
	if (!AConstant ||  (IsBinaryOperator(Op) && !BConstant) || (IsTernaryOperator(Op) && !CConstant))
	{
		return nullptr;
	}

	// Call the appropriate helper function depending on what type of operator this is
	if (IsComparisonOperator(Op))
	{
		bool Result;
		switch (PrimitiveType->ScalarKind)
		{
		case ScalarKind_Int:
			Result = FoldComparisonOperatorScalar<TInteger>(Op, AConstant->Integer, BConstant->Integer);
			break;

		case ScalarKind_Float:
			Result = FoldComparisonOperatorScalar<TFloat>(Op, AConstant->Float, BConstant->Float);
			break;

		default:
			UE_MIR_UNREACHABLE();
		}
		return Emitter->EmitConstantBoolScalar(Result);
	}
	else if (IsBitOperator(Op))
	{
		switch (PrimitiveType->ScalarKind)
		{
			case ScalarKind_Bool:
			{
				bool Result = (bool)FoldScalarBitOperator(Op, AConstant->Boolean, BConstant ? BConstant->Boolean : 0);
				return Emitter->EmitConstantBoolScalar(Result);
			}

			case ScalarKind_Int:
			{
				TInteger Result = FoldScalarBitOperator(Op, AConstant->Integer, BConstant ? BConstant->Integer : 0);
				return Emitter->EmitConstantIntScalar(Result);
			}
			
			default:
				UE_MIR_UNREACHABLE();
		}
	}
	else
	{
		switch (PrimitiveType->ScalarKind)
		{
			case ScalarKind_Int:
			{
				if (!ValidateFoldScalarArithmeticOperator<TInteger>(Emitter, Op, AConstant->Integer, BConstant ? BConstant->Integer : 0, CConstant ? CConstant->Integer : 0))
				{
					return nullptr;
				}

				TInteger Result = FoldScalarArithmeticOperator<TInteger>(Op, AConstant->Integer, BConstant ? BConstant->Integer : 0, CConstant ? CConstant->Integer : 0);
				return Emitter->EmitConstantIntScalar(Result);
			}

			case ScalarKind_Float:
			{
				if (!ValidateFoldScalarArithmeticOperator<TFloat>(Emitter, Op, AConstant->Float, BConstant ? BConstant->Float : 0, CConstant ? CConstant->Float : 0))
				{
					return nullptr;
				}

				TFloat Result = FoldScalarArithmeticOperator<TFloat>(Op, AConstant->Float, BConstant ? BConstant->Float : 0, CConstant ? CConstant->Float : 0);
				return Emitter->EmitConstantFloatScalar(Result);
			}

			default:
				UE_MIR_UNREACHABLE();
		}
	}
}

FValue* FEmitter::EmitOperator(EOperator Op, FValue* A, FValue* B, FValue* C)
{
	// Assert that if C is specified, B must too
	check(!C || B);

	// Verify that B argument has been provided if operator is binary.
	check(!MIR::IsBinaryOperator(Op) || B);

	// Verify that C argument has been provided if operator is ternary.
	check(!MIR::IsTernaryOperator(Op) || C);

	// Argument value types must always match.
	if ((B && A->Type != B->Type) || 
		(C && (A->Type != C->Type || B->Type != C->Type)))
	{
		Errorf(TEXT("Operands of operator `%s` do not have the same type."), OperatorToString(Op));
		return MIR::FPoison::Get();
	}

	// Get the operands primitive type.
	FPrimitiveTypePtr PrimitiveType = A->Type->AsPrimitive();
	if (!PrimitiveType)
	{
		Errorf(TEXT("Operator on operands of non-primitive type."));
		return MIR::FPoison::Get();
	}
	
	// If operator is logical, arguments must be booleans.
	if (IsBitOperator(Op) && !A->Type->IsBoolean() && !A->Type->IsInteger())
	{
		Errorf(TEXT("Logical operator on non-boolean operands."));
		return MIR::FPoison::Get();
	}

	// Determine the result type. If the operator is arithmetic, the result type will be the same
	// as the arguments type. Otherwise it will have the same number of components but boolean.
	FPrimitiveTypePtr ResultType = IsComparisonOperator(Op) || IsBitOperator(Op)
		? FPrimitiveType::Get(ScalarKind_Bool, PrimitiveType->NumRows, PrimitiveType->NumColumns)
		: PrimitiveType;


	// Check that at least one component of the resulting dimensional value would folded.
	// If all components of resulting dimensional value are not folded, then instead of emitting
	// an individual operator instruction for each component, simply emit a single binary operator
	// instruction applied between lhs and rhs as a whole. (v1 + v2 rather than float2(v1.x + v2.x, v1.y + v2.y)
	bool bSomeResultComponentWasFolded = false;
	bool bResultIsIdenticalToA = true;
	bool bResultIsIdenticalToB = true;
	bool bResultIsIdenticalToC = true;

	// Allocate the temporary array to store the folded component results
	FMemMark Mark(FMemStack::Get());
	TArrayView<FValue*> TempResultComponents = MakeTemporaryArray<FValue*>(Mark, ResultType->GetNumComponents());
	
	for (int i = 0; i < ResultType->GetNumComponents(); ++i)
	{
		// Extract the arguments individual components
		FValue* AComponent = EmitSubscript(A, i);
		FValue* BComponent = B ? EmitSubscript(B, i) : nullptr;
		FValue* CComponent = C ? EmitSubscript(C, i) : nullptr;

		// Try folding the operation, it may return null
		FValue* ResultComponent = TryFoldOperatorScalar(this, Op, AComponent, BComponent, CComponent);

		// Update the flags
		bSomeResultComponentWasFolded |= (bool)ResultComponent;
		bResultIsIdenticalToA &= ResultComponent && ResultComponent->Equals(AComponent);
		bResultIsIdenticalToB &= BComponent && ResultComponent && ResultComponent->Equals(BComponent);
		bResultIsIdenticalToC &= CComponent && ResultComponent && ResultComponent->Equals(CComponent);

		// Cache the results
		TempResultComponents[i] = ResultComponent;
	}

	// If result is identical to either lhs or rhs, simply return it
	if (bResultIsIdenticalToA)
	{
		return A;
	}
	else if (bResultIsIdenticalToB)
	{
		return B;
	}
	else if (bResultIsIdenticalToC)
	{
		return C;
	}

	// If some component was folded (it is either constant or the operation was a NOP), it is worth
	// build the operation as a separate operation for each component, that is like
	//    float2(a.x + b.x, a.y + b.y)
	// rather than
	//    a + b
	// so that we retain as much compile-time information as possible.
	if (bSomeResultComponentWasFolded)
	{
		// If result type is scalar, simply return the single folded result (instead of creating a dimensional value)
		if (ResultType->IsScalar())
		{
			check(TempResultComponents[0]);
			return TempResultComponents[0];
		}

		// Make the new dimensional value
		FDimensional* Result = NewDimensionalValue(this, ResultType);

		// Fetch the components array from the result dimensional
		TArrayView<FValue*> ResultComponents = Result->GetComponents();

		// Also cache the type of a single component
		FPrimitiveTypePtr ComponentType = ResultType->ToScalar();

		// Create the operator instruction for each component pair
		for (int i = 0; i < ResultType->GetNumComponents(); ++i)
		{
			// Reuse cached result if possible
			ResultComponents[i] = TempResultComponents[i];

			// Otherwise emit the binary operation between the two components (this will create a new instruction)
			if (!ResultComponents[i])
			{
				FOperator Proto = MakePrototype<FOperator>(ComponentType);
				Proto.Op = Op;
				Proto.AArg = EmitSubscript(A, i);
				Proto.BArg = B ? EmitSubscript(B, i) : nullptr;
				Proto.CArg = C ? EmitSubscript(C, i) : nullptr;
				ResultComponents[i] = EmitPrototype(this, Proto);
			}
		}

		return Result;
	}

	// Finally, simply emit the binary operator instruction between lhs and rhs (i.e. "lhs + rhs")
	FOperator Proto = MakePrototype<FOperator>(ResultType);
	Proto.Op = Op;
	Proto.AArg = A;
	Proto.BArg = B;
	Proto.CArg = C;

	return EmitPrototype(this, Proto);
}

FValue* FEmitter::EmitBranch(FValue* Condition, FValue* True, FValue* False)
{
	// Condition must be of type bool
	check(Condition->Type->IsBoolScalar());

	// If the condition is a scalar constant, then simply evaluate the result now.
	if (const FConstant* ConstCondition = Condition->As<FConstant>())
	{
		return ConstCondition->Boolean ? True : False;
	}

	// Condition must be of type bool
	check(Condition->Type->IsBoolScalar());

	// If the condition is not static, the types of the true and false operands must match.
	// The resulting type will be that of the branch instruction created.
	check(True->Type == False->Type);

	// Create the branch instruction.
	FBranch Proto = MakePrototype<FBranch>(True->Type);
	Proto.ConditionArg = Condition;
	Proto.TrueArg = True;
	Proto.FalseArg = False;

	return EmitPrototype(this, Proto);
}

static FValue* CastConstant(FEmitter* Emitter, FConstant* Constant, EScalarKind ConstantScalarKind, EScalarKind TargetKind)
{
	if (ConstantScalarKind == TargetKind)
	{
		return Constant;
	}

	switch (ConstantScalarKind)
	{
		case ScalarKind_Bool:
		case ScalarKind_Int:
		{
			switch (TargetKind)
			{
				case ScalarKind_Bool: UE_MIR_TODO();
				case ScalarKind_Int: return Emitter->EmitConstantIntScalar(Constant->Integer);
				case ScalarKind_Float: return Emitter->EmitConstantFloatScalar((TFloat)Constant->Integer);
				default: UE_MIR_UNREACHABLE();
			}
		}

		case ScalarKind_Float:
		{
			switch (TargetKind)
			{
				case ScalarKind_Bool: UE_MIR_TODO();
				case ScalarKind_Int: return Emitter->EmitConstantIntScalar((int)Constant->Float);
				default: UE_MIR_UNREACHABLE();
			}
		}

		default: break;
	}

	UE_MIR_UNREACHABLE();
}

static FValue* ConstructPrimitiveValue(FEmitter* Emitter, FPrimitiveTypePtr TargetPrimitiveType, FValue* Initializer)
{
	FPrimitiveTypePtr InitializerPrimitiveType = Initializer->Type->AsPrimitive();
	if (!InitializerPrimitiveType)
	{
		Emitter->Errorf(TEXT("Cannot construct a '%s' from non primitive type '%s'."), TargetPrimitiveType->Spelling.GetData(), Initializer->Type->GetSpelling().GetData());
		return MIR::FPoison::Get();
	}

	// Construct a scalar from another scalar.
	if (TargetPrimitiveType->IsScalar())
	{
		//
		Initializer = Emitter->EmitSubscript(Initializer, 0);
		InitializerPrimitiveType = Initializer->Type->AsPrimitive();
		
		//
		if (InitializerPrimitiveType == TargetPrimitiveType)
		{
			return Initializer;
		}

		// Construct the scalar from a constant.
		if (FConstant* ConstantInitializer = Initializer->As<FConstant>())
		{
			return CastConstant(Emitter, ConstantInitializer, InitializerPrimitiveType->ScalarKind, TargetPrimitiveType->ScalarKind);
		}
		else
		{
			/* todo: emit conversion unary operator */
			UE_MIR_TODO();
		}
	}

	// Construct a vector or matrix from a scalar. E.g. float4(3.14f)
	if (!TargetPrimitiveType->IsScalar() && InitializerPrimitiveType->IsScalar())
	{
		// Create the result dimensional value.
		FDimensional* Result = NewDimensionalValue(Emitter, TargetPrimitiveType);

		// Create a dimensional and initialize each of its components to the conversion
		// of initializer value to the single component type.
		FValue* Component = Emitter->EmitConstruct(TargetPrimitiveType->ToScalar(), Initializer);

		// Initialize all result components to the same scalar.
		for (int i = 0; i < TargetPrimitiveType->GetNumComponents(); ++i)
		{
			Result->GetComponents()[i] = Component;
		}
		
		return EmitNew(Emitter, Result);
	}

	// Construct a vector from another vector. If constructed vector is larger, initialize
	// remaining components to zero. If it's smaller, truncate initializer vector and only use
	// the necessary components.
	if (TargetPrimitiveType->IsVector() && InitializerPrimitiveType->IsVector())
	{
		int TargetNumComponents = TargetPrimitiveType->GetNumComponents();
		int InitializerNumComponents = InitializerPrimitiveType->GetNumComponents();

		// Create the result dimensional value.
		FDimensional* Result = NewDimensionalValue(Emitter, TargetPrimitiveType);

		// Determine the result component type (scalar).
		FPrimitiveTypePtr ResultComponentType = TargetPrimitiveType->ToScalar();

		// For iterating over the components of the result dimensional value.
		int Index = 0;

		// Convert components from the initializer vector.
		int MinNumComponents = FMath::Min(TargetNumComponents, InitializerNumComponents);
		for (; Index < MinNumComponents; ++Index)
		{
			Result->GetComponents()[Index] = Emitter->EmitConstruct(ResultComponentType, Emitter->EmitSubscript(Initializer, Index));
		}

		// Initialize remaining result dimensional components to zero.
		for (; Index < TargetNumComponents; ++Index)
		{
			Result->GetComponents()[Index] = Emitter->EmitConstantScalarZero(ResultComponentType->ScalarKind);
		}

		return EmitNew(Emitter, Result);
	}
	
	// The two primitive types are identical matrices that differ only by their scalar type.
	if (TargetPrimitiveType->NumRows 	 == InitializerPrimitiveType->NumRows &&
		TargetPrimitiveType->NumColumns == InitializerPrimitiveType->NumColumns)
	{
		check(TargetPrimitiveType->IsMatrix());

		// 
		if (FDimensional* DimensionalInitializer = Initializer->As<FDimensional>())
		{
			// Create the result dimensional value.
			FDimensional* Result = NewDimensionalValue(Emitter, TargetPrimitiveType);
			
			// Determine the result component type (scalar).
			FPrimitiveTypePtr ResultComponentType = TargetPrimitiveType->ToScalar();

			// Convert components from the initializer vector.
			for (int Index = 0, Num = TargetPrimitiveType->GetNumComponents(); Index < Num; ++Index)
			{
				Result->GetComponents()[Index] = Emitter->EmitConstruct(ResultComponentType, DimensionalInitializer->GetComponents()[Index]);
			}

			return EmitNew(Emitter, Result);
		}
		else
		{
			// Initializer is an unknown value, construct target value casting initializer.
			FCast Prototype = MakePrototype<FCast>(TargetPrimitiveType);
			Prototype.Arg = Initializer;
			return EmitPrototype(Emitter, Prototype);
		}
	}

	// Initializer value cannot be used to construct this primitive type.
	return MIR::FPoison::Get();
}

FValue* FEmitter::EmitConstruct(FTypePtr Type, FValue* Initializer)
{
	// If target type matches initializer's, simply return the same value.
	FTypePtr InitializerType = Initializer->Type;
	if (InitializerType == Type)
	{
		return Initializer;
	}
	
	FValue* Result{};
	if (FPrimitiveTypePtr PrimitiveType = Type->AsPrimitive())
	{
		Result = ConstructPrimitiveValue(this, PrimitiveType, Initializer);
	}

	// No other legal conversions applicable. Report error if we haven't converted the value.
	if (!Result)
	{
		Errorf(TEXT("Cannot construct a '%s' from a '%s'."), TEXT(""), TEXT(""));
	}
	
	return Result;
}

FValue* FEmitter::EmitTextureSample(FValue* Texture, FValue* TexCoord, ESamplerSourceMode SamplerSourceMode, ETextureMipValueMode MipValueMode, EMaterialSamplerType SamplerType)
{
	MIR::FTextureSample Prototype = MakePrototype<MIR::FTextureSample>(FPrimitiveType::GetFloat4());
	Prototype.TextureObject = Texture;
	Prototype.TexCoordArg = TexCoord;
	Prototype.MipValueArg = nullptr;
	Prototype.AutomaticMipBiasArg = nullptr;
	Prototype.SamplerSourceMode = SamplerSourceMode;
	Prototype.MipValueMode = MipValueMode;
	Prototype.SamplerType = SamplerType;

	return EmitPrototype(this, Prototype);
}

FPrimitiveTypePtr FEmitter::GetCommonPrimitiveType(FPrimitiveTypePtr A, FPrimitiveTypePtr B)
{
	// Trivial case: types are equal
	if (A == B)
	{
		return A;
	}
	
	// If both A and B are matrices, their dimensions must match (equality check above didn't trigger).
	if (A->IsMatrix() || B->IsMatrix())
	{
		Errorf(TEXT("No common primitive type between `%s` and `%s`."), A->Spelling.GetData(), B->Spelling.GetData());
		return nullptr;
	}

	// Neither A nor B are matrices, but single scalar or vector. Return the largest.
	check(A->NumColumns == 1 && B->NumColumns == 1);
	EScalarKind ScalarKind = FMath::Max(A->ScalarKind, B->ScalarKind);
	int NumRows = FMath::Max(A->NumRows, B->NumRows);
	return FPrimitiveType::Get(ScalarKind, NumRows, 1);
}

void FEmitter::Error(FString Message)
{
	FMaterialIRModule::FError Error;
	Error.Expression = Expression;
	Error.Message = MoveTemp(Message);
	Module->Errors.Push(Error);
	bExpressionHasError = true;
}

void FEmitter::Initialize()
{
	// Create and reference the true/false constants.
	FConstant Temp = MakePrototype<FConstant>(FPrimitiveType::GetBool1());

	Temp.Boolean = true;
	ConstantTrue = EmitPrototype(this, Temp);

	Temp.Boolean = false;
	ConstantFalse = EmitPrototype(this, Temp);
}

bool FEmitter::FValueKeyFuncs::Matches(KeyInitType A, KeyInitType B)
{
	return A->Equals(B);
}

uint32 FEmitter::FValueKeyFuncs::GetKeyHash(KeyInitType Key)
{
	return Internal::HashBytes((char*)Key, Key->GetSizeInBytes());
}

} // namespace UE::MIR

#endif // #if WITH_EDITOR
