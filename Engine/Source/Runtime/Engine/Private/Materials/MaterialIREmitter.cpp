// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MaterialIREmitter.h"
#include "Materials/MaterialIRModule.h"
#include "Materials/MaterialIRModuleBuilder.h"
#include "Materials/MaterialIRInternal.h"
#include "Materials/MaterialExternalCodeRegistry.h"
#include "Shader/ShaderTypes.h"
#include "MaterialShared.h"
#include "MaterialExpressionIO.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"

#if WITH_EDITOR

namespace MIR
{

const TCHAR* VectorComponentToString(EVectorComponent Component)
{
	static const TCHAR* Strings[] = { TEXT("x"), TEXT("y"), TEXT("z"), TEXT("w") };
	return Strings[(int32)Component];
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
	static uint8* Allocate(FEmitter* Emitter, int32 Size, int32 Alignment)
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
static FDimensional* NewDimensionalValue(FEmitter* Emitter, const FPrimitiveType* Type)
{
	check(!Type->IsScalar());

	int32 Dimensions = Type->NumRows * Type->NumColumns;
	int32 SizeInBytes = sizeof(FDimensional) + sizeof(FValue*) * Dimensions;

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
static T MakePrototype(const FType* InType)
{
	static_assert(std::is_trivially_constructible_v<T> && std::is_trivially_destructible_v<T> &&  std::is_trivially_copy_constructible_v<T> && std::is_trivially_copy_assignable_v<T>,
		"FValues are expected to be trivial types.");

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
static int32 SlowFindExpressionInputIndex(UMaterialExpression* Expression, const FExpressionInput* InInput)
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
	int32 InputIndex = SlowFindExpressionInputIndex(Expression, InInput);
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
		Internal::BindValueToExpressionInput(BuilderImpl, InInput, EmitConstantBoolScalar(Value));
	}

	return *this;
}

FEmitter& FEmitter::DefaultInputToIntScalar(const FExpressionInput* InInput, TInteger Value)
{
	if (!InInput->IsConnected())
	{
		Internal::BindValueToExpressionInput(BuilderImpl, InInput, EmitConstantIntScalar(Value));
	}

	return *this;
}

FEmitter& FEmitter::DefaultInputToFloatScalar(const FExpressionInput* InInput, TFloat Value)
{
	if (!InInput->IsConnected())
	{
		Internal::BindValueToExpressionInput(BuilderImpl, InInput, EmitConstantFloatScalar(Value));
	}

	return *this;
}

FEmitter& FEmitter::DefaultInputToFloat3(const FExpressionInput* InInput, FVector3f Value)
{
	if (!InInput->IsConnected())
	{
		Internal::BindValueToExpressionInput(BuilderImpl, InInput, EmitConstantFloat3(Value));
	}

	return *this;
}

FEmitter& FEmitter::DefaultInputToFloat4(const FExpressionInput* InInput, FVector4f Value)
{
	if (!InInput->IsConnected())
	{
		Internal::BindValueToExpressionInput(BuilderImpl, InInput, EmitConstantFloat4(Value));
	}

	return *this;
}

FValue* FEmitter::TryInput(const FExpressionInput* InInput)
{
	FValue* Value = MIR::Internal::FetchValueFromExpressionInput(BuilderImpl, InInput);
	return Value ? Value : nullptr;
}

FValue* FEmitter::Input(const FExpressionInput* InInput)
{
	if (FValue* Value = TryInput(InInput))
	{
		return Value;
	}

	Errorf(TEXT("Missing '%s' input value."), *SlowFindInputName(Expression, InInput).ToString());
	return MIR::FPoison::Get();
}

FValue* FEmitter::InputOfType(const FExpressionInput* InInput, ETypeKind Kind)
{
	FValue* Value = Input(InInput);
	if (IsAnyNonNullAPoison(Value))
	{
		return Value;
	}

	CheckInputTypeIs(InInput, Value, Kind);
	return Value;
}

bool FEmitter::InputConstantBoolScalar(const FExpressionInput* InInput)
{
	FValue* Value = InputBoolScalar(InInput);
	if (IsAnyNonNullAPoison(Value))
	{
		return false;
	}

	const FConstant* Constant = MIR::As<FConstant>(Value);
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
	if (IsAnyNonNullAPoison(Value))
	{
		return Value;
	}

	const FPrimitiveType* ScalarType = Value->Type->AsPrimitive()->ToScalar();
	return EmitConstruct(ScalarType, Value);
}

FValue* FEmitter::InputPrimitive(const FExpressionInput* InInput)
{
	FValue* Value = Input(InInput);
	if (IsAnyNonNullAPoison(Value))
	{
		return Value;
	}

	CheckInputTypeIs(InInput, Value, TypeKind_Primitive);
	return Value;
}

FValue* FEmitter::InputFloatVector(const FExpressionInput* InInput, int32 NumComponents)
{
	FValue* Value = Input(InInput);
	CheckInputIsVector(InInput, Value, NumComponents, ScalarKind_Float);
	return Value;
}

FValue* FEmitter::InputTexture(const FExpressionInput* InInput)
{
	FValue* Value = Input(InInput);
	if (IsAnyNonNullAPoison(Value))
	{
		return Value;
	}

	CheckValueIsTexture(Value);
	return Value;
}

FEmitter& FEmitter::Output(int32 OutputIndex, FValue* Value)
{
	Output(Expression->GetOutput(OutputIndex), Value);
	return *this;
}

FEmitter& FEmitter::Output(const FExpressionOutput* Output, FValue* Value)
{
	MIR::Internal::BindValueToExpressionOutput(BuilderImpl, Output, Value);
	return *this;
}

bool FEmitter::ToConstantBoolScalar(MIR::FValue* Value)
{
	CheckValueIsScalar(Value, ScalarKind_Bool);

	if (CurrentExpressionHasErrors())
	{
		return false;
	}

	if (MIR::FConstant* Constant = As<MIR::FConstant>(Value))
	{
		return Constant->Boolean;
	}

	Errorf(TEXT("Value is not a constant bool."));
	return false;
}

void FEmitter::CheckInputIsScalar(const FExpressionInput* InInput, FValue* InputValue)
{
	if (IsAnyNonNullAPoison(InputValue))
	{
		return;
	}

	const FPrimitiveType* PrimitiveType = InputValue->Type->AsPrimitive();
	if (!PrimitiveType || !PrimitiveType->IsScalar())
	{
		Errorf(TEXT("Input '%s' expected to be a scalar. It is a %s instead."), *SlowFindInputName(Expression, InInput).ToString(), InputValue->Type->GetSpelling().GetData());
	}
}

void FEmitter::CheckInputIsScalar(const FExpressionInput* InInput, FValue* InputValue, EScalarKind Kind)
{
	if (IsAnyNonNullAPoison(InputValue))
	{
		return;
	}

	const FPrimitiveType* PrimitiveType = InputValue->Type->AsPrimitive();
	if (!PrimitiveType || !PrimitiveType->IsScalar() || PrimitiveType->ScalarKind != Kind)
	{
		Errorf(TEXT("Input '%s' expected to be a %s scalar. It is %s instead."), *SlowFindInputName(Expression, InInput).ToString(), ScalarKindToString(Kind), InputValue->Type->GetSpelling().GetData());
	}
}

void FEmitter::CheckInputIsVector(const FExpressionInput* InInput, FValue* InputValue, int32 NumComponents, EScalarKind Kind)
{
	if (IsAnyNonNullAPoison(InputValue))
	{
		return;
	}

	const FPrimitiveType* PrimitiveType = InputValue->Type->AsPrimitive();
	if (!PrimitiveType || !PrimitiveType->IsVector() || PrimitiveType->NumRows != NumComponents || PrimitiveType->ScalarKind != Kind)
	{
		Errorf(TEXT("Input '%s' expected to be a %s %d-component vector. It is %s instead."), *SlowFindInputName(Expression, InInput).ToString(), ScalarKindToString(Kind), NumComponents, InputValue->Type->GetSpelling().GetData());
	}
}

void FEmitter::CheckInputTypeIs(const FExpressionInput* InInput, FValue* InputValue, ETypeKind Kind)
{
	if (IsAnyNonNullAPoison(InputValue))
	{
		return;
	}

	if (InputValue && InputValue->Type->Kind != Kind)
	{
		Errorf(TEXT("Input '%s' expected to be have type %s. It is %s instead."), *SlowFindInputName(Expression, InInput).ToString(), TypeKindToString(Kind), InputValue->Type->GetSpelling().GetData());
	}
}

void FEmitter::CheckValueIsScalar(const FValue* Value, EScalarKind Kind)
{
	if (IsAnyNonNullAPoison(Value))
	{
		return;
	}

	const FPrimitiveType* PrimitiveType = Value->Type->AsPrimitive();
	if (!PrimitiveType || !PrimitiveType->IsScalar() || PrimitiveType->ScalarKind != Kind)
	{
		Errorf(TEXT("Value expected to be a %s scalar. It is %s instead."), ScalarKindToString(Kind), Value->Type->GetSpelling().GetData());
		return;
	}
}

void FEmitter::CheckValueIsTexture(const FValue* Value)
{
	if (IsAnyNonNullAPoison(Value))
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

FValue* FEmitter::EmitConstantScalarOne(EScalarKind Kind)
{
	switch (Kind)
	{
		case ScalarKind_Bool: return EmitConstantTrue();
		case ScalarKind_Int: return EmitConstantIntScalar(1);
		case ScalarKind_Float: return EmitConstantFloatScalar(1.0f);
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

FValue* FEmitter::EmitConstantIntScalar(TInteger InX)
{
	FConstant Scalar = MakePrototype<FConstant>(FPrimitiveType::GetScalar(ScalarKind_Int));
	Scalar.Integer = InX;
	return EmitPrototype(this, Scalar);
}

FValue* FEmitter::EmitConstantScalar(EScalarKind Kind, TFloat FromFloat)
{
	switch (Kind)
	{
		case ScalarKind_Bool: return EmitConstantBoolScalar(FromFloat != 0.0f);
		case ScalarKind_Int: return EmitConstantIntScalar(TInteger(FromFloat));
		case ScalarKind_Float: return EmitConstantFloatScalar(FromFloat);
		default: UE_MIR_UNREACHABLE();
	}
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
	if (IsAnyNonNullAPoison(InX, InY))
	{
		return FPoison::Get();
	}

	check(InX->Type->AsScalar());
	check(InX->Type == InY->Type);

	TDimensional<2> Vector = MakePrototype<TDimensional<2>>(FPrimitiveType::GetVector(InX->Type->AsPrimitive()->ScalarKind, 2));
	TArrayView<FValue*> Components = Vector.GetMutableComponents();
	Components[0] = InX;
	Components[1] = InY;

	return EmitPrototype(this, Vector);
}

FValue* FEmitter::EmitVector3(FValue* InX, FValue* InY, FValue* InZ)
{
	if (IsAnyNonNullAPoison(InX, InY, InZ))
	{
		return FPoison::Get();
	}

	check(InX->Type->AsScalar());
	check(InX->Type == InY->Type);
	check(InY->Type == InZ->Type);

	TDimensional<3> Vector = MakePrototype<TDimensional<3>>(FPrimitiveType::GetVector(InX->Type->AsPrimitive()->ScalarKind, 3));
	TArrayView<FValue*> Components = Vector.GetMutableComponents();
	Components[0] = InX;
	Components[1] = InY;
	Components[2] = InZ;

	return EmitPrototype(this, Vector);
}

FValue* FEmitter::EmitVector4(FValue* InX, FValue* InY, FValue* InZ, FValue* InW)
{
	if (IsAnyNonNullAPoison(InX, InY, InZ, InW))
	{
		return FPoison::Get();
	}

	check(InX->Type->AsScalar());
	check(InX->Type == InY->Type);
	check(InY->Type == InZ->Type);
	check(InZ->Type == InW->Type);

	TDimensional<4> Vector = MakePrototype<TDimensional<4>>(FPrimitiveType::GetVector(InX->Type->AsPrimitive()->ScalarKind, 4));
	TArrayView<FValue*> Components = Vector.GetMutableComponents();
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

FValue* FEmitter::EmitSubscript(FValue* Value, int32 Index)
{
	if (IsAnyNonNullAPoison(Value))
	{
		return Value;
	}

	const FPrimitiveType* PrimitiveType = Value->Type->AsPrimitive();
	if (!PrimitiveType)
	{
		Errorf(TEXT("Value of type '%s' cannot be subscripted."), Value->Type->GetSpelling().GetData());
		return MIR::FPoison::Get();
	}

	// Getting first component and Value is already a scalar, just return itself.
	if (Index == 0 && Value->Type->AsScalar())
	{
		return Value;
	}

	if (Index >= PrimitiveType->GetNumComponents())
	{
		Errorf(TEXT("Value of type '%s' has fewer dimensions than subscript index `%d`."), Value->Type->GetSpelling().GetData(), Index);
		return MIR::FPoison::Get();
	}

	// Getting first component and Value is already a scalar, just return itself.
	if (FDimensional* DimensionalValue = As<FDimensional>(Value))
	{
		check(Index < DimensionalValue->GetComponents().Num());
		return DimensionalValue->GetComponents()[Index];
	}
	
	// Avoid subscripting a subscript (e.g. no value.xy.x)
	if (FSubscript* Subscript = As<FSubscript>(Value))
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
	if (IsAnyNonNullAPoison(Value))
	{
		return Value;
	}

	// At least one component must have been specified.
	check(Mask.NumComponents > 0);

	// We can only swizzle on non-matrix primitive types.
	const FPrimitiveType* PrimitiveType = Value->Type->AsVector();
	if (!PrimitiveType || PrimitiveType->IsMatrix())
	{
		Errorf(TEXT("Cannot swizzle a '%s' value."), Value->Type->GetSpelling().GetData());
		return MIR::FPoison::Get();
	}

	// Make sure each component in the mask fits the number of components in Value.
	for (EVectorComponent Component : Mask)
	{
		if ((int32)Component >= PrimitiveType->NumRows)
		{
			Errorf(TEXT("Value of type '%s' has no component '%s'."), PrimitiveType->Spelling.GetData(), VectorComponentToString(Component));
			return MIR::FPoison::Get();
		}
	}

	// If the requested number of components is the same as Value and the order in which the components
	// are specified in the mask is sequential (e.g. x, y, z) then this is a no op, simply return Value as is.
	if (Mask.NumComponents == PrimitiveType->GetNumComponents())
	{
		bool InOrder = true;
		for (int32 i = 0; i < Mask.NumComponents; ++i)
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
		return EmitSubscript(Value, (int32)Mask.Components[0]);
	}

	// Make the result vector type.
	const FPrimitiveType* ResultType = FPrimitiveType::GetVector(PrimitiveType->ScalarKind, Mask.NumComponents);
	FDimensional* Result = NewDimensionalValue(this, ResultType);
	TArrayView<FValue*> ResultComponents = Result->GetMutableComponents();

	for (int32 i = 0; i < Mask.NumComponents; ++i)
	{
		ResultComponents[i] = EmitSubscript(Value, (int32)Mask.Components[i]);
	}

	return EmitNew(this, Result);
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
	// Helper local function that register a parameter (info and metadata) to the module, and returns some uint32 ID.
	auto RegisterParameter = [] (FMaterialIRModule* InModule, FMaterialParameterInfo InInfo, const FMaterialParameterMetadata& InMetadata) -> uint32
	{
		uint32 Id;
		if (Internal::Find(InModule->ParameterInfoToId, InInfo, Id))
		{
			check(InModule->ParameterIdToData[Id].Get<FMaterialParameterMetadata>().Value == InMetadata.Value);
			return Id;
		}

		Id = InModule->ParameterIdToData.Num();
		InModule->ParameterInfoToId.Add(InInfo, Id);
		InModule->ParameterIdToData.Push({ InInfo, InMetadata });
		return Id;
	};

	FMaterialParameterInfo Info{ Name };

	switch (Metadata.Value.Type)
	{
		case EMaterialParameterType::Scalar:
		{
			if (Metadata.PrimitiveDataIndex != INDEX_NONE)
			{
				return EmitCustomPrimitiveData(Metadata.PrimitiveDataIndex);
			}

			MIR::FUniformParameter Prototype = MakePrototype<MIR::FUniformParameter>(FPrimitiveType::GetFloat1());
			Prototype.ParameterIdInModule = RegisterParameter(Module, Info, Metadata);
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
			Prototype.ParameterIdInModule = RegisterParameter(Module, Info, Metadata);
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
			Prototype.ParameterIdInModule = RegisterParameter(Module, Info, Metadata);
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

FValue* FEmitter::EmitStageSwitch(const FType* Type, TConstArrayView<FValue*> ValuePerStage)
{
	check(ValuePerStage.Num() <= NumStages);
	FStageSwitch Prototype = MakePrototype<FStageSwitch>(Type);
	for (int i = 0; i < ValuePerStage.Num(); ++i)
	{
		Prototype.Args[i] = ValuePerStage[i];
	}
	return EmitPrototype(this, Prototype);
}

FSetMaterialOutput* FEmitter::EmitSetMaterialOutput(EMaterialProperty InProperty, FValue* Arg)
{
	FSetMaterialOutput Proto = MakePrototype<FSetMaterialOutput>(nullptr);
	Proto.Property  			= InProperty;
	Proto.Arg 					= Arg;

	// Initialize the instruction block to the root of each stage it is evaluated in.
	for (int i = 0; i < NumStages; ++i)
	{
		if (MaterialOutputEvaluatesInStage(InProperty, (EStage)i))
		{
			Proto.Block[i]	= Module->RootBlock[i];
		}
	}

	// Make the instruction
	FSetMaterialOutput* Instr = static_cast<FSetMaterialOutput*>(EmitPrototype(this, Proto));

	// Add the instruction to list of outputs of the stages it is evaluated in.
	for (int i = 0; i < NumStages; ++i)
	{
		if (MaterialOutputEvaluatesInStage(InProperty, (EStage)i))
		{
			Module->Outputs[i].Add(Instr);
		}
	}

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
		case BO_LessThan: return A < B;
		case BO_LessThanOrEquals: return A <= B;
		case BO_Equals: return A == B;
		case BO_NotEquals: return A != B;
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
		default: UE_MIR_UNREACHABLE();
	}
}

template <typename T>
static TOptional<T> FoldScalarArithmeticOperator(FEmitter* Emitter, EOperator Operator, T A, T B, T C)
{
	if constexpr (std::is_same<T, float>::value || std::is_same<T, double>::value)
	{
		switch (Operator)
		{
			case UO_ACos: return FMath::Acos(A);
			case UO_ASin: return FMath::Asin(A);
			case UO_ATan: return FMath::Atan(A);
			case UO_Ceil:
				if constexpr (std::is_same<T, float>::value)
				{
					return FMath::CeilToFloat(A);
				}
				else
				{
					return FMath::CeilToDouble(A);
				}
			case UO_Cos: return FMath::Cos(A);
			case UO_Exponential: return FGenericPlatformMath::Pow(UE_EULERS_NUMBER, A);
			case UO_Exponential2: return FGenericPlatformMath::Pow(2.0f, A);
			case UO_Floor:
				if constexpr (std::is_same<T, float>::value)
				{
					return FMath::FloorToFloat(A);
				}
				else
				{
					return FMath::FloorToDouble(A);
				}
			case UO_Frac:
			{
				return FGenericPlatformMath::Fractional(A);
			}
			case UO_Logarithm:
			case UO_Logarithm2:
			case UO_Logarithm10:
			{
				if (A <= 0)
				{
					Emitter->Errorf(TEXT("Logarithm of 0 or a negative number is not valid."));
					return NullOpt;
				}
				const T Base = Operator == UO_Logarithm ? UE_EULERS_NUMBER
					: Operator == UO_Logarithm2 ? T(2)
					: T(10);
				return FGenericPlatformMath::LogX(Base, A);
			}
			case UO_Round:
				if constexpr (std::is_same<T, float>::value)
				{
					return FMath::RoundToFloat(A);
				}
				else
				{
					return FMath::RoundToDouble(A);
				}
			case UO_Sin: return FMath::Sin(A);
			case UO_Sqrt: return FMath::Sqrt(A);
			case UO_Tan: return FMath::Tan(A);
			case UO_Truncate:
				if constexpr (std::is_same<T, float>::value)
				{
					return FMath::TruncToFloat(A);
				}
				else
				{
					return FMath::TruncToDouble(A);
				}
			case BO_Fmod: return FGenericPlatformMath::Fmod(A, B);
			case TO_Lerp: return FMath::Lerp<T>(A, B, C);
			case TO_Smoothstep: return FMath::SmoothStep<T>(A, B, C);
			default: break;
		}
	}

	switch (Operator)
	{
		case UO_Abs: return FGenericPlatformMath::Abs<T>(A);
		case UO_Negate: return -A;
		case UO_Saturate: return FMath::Clamp(A, T(0), T(1));
		case BO_Add: return A + B;
		case BO_Subtract: return A - B;
		case BO_Multiply: return A * B;
		case BO_Divide: return A / B;
		case BO_Min: return FMath::Min<T>(A, B);
		case BO_Max: return FMath::Max<T>(A, B);
		case TO_Clamp: return FMath::Clamp(A, B, C);
		default: UE_MIR_UNREACHABLE();
	}
}

// It tries to apply a known identity of specified operator, e.g. "x + 0 = x ∀ x ∈ R".
// If it returns a value, the operation has been "folded" and the returned value is the
// result (in the example above, it would return "x").
// If it returns null, the end result could not be inferred, but the operator could have
// still been changed to some other (with lower complexity). For example "clamp(x, 0, 1)"
// will change to "saturate(x)".
static FValue* TrySimplifyOperator(FEmitter* Emitter, EOperator& Op, FValue*& A, FValue*& B, FValue*& C)
{
	switch (Op)
	{
		/* Unary Operators */
		case UO_Length:
			if (A->Type->AsScalar())
			{
				Op = UO_Abs;
			}
			break;

		/* Binary Comparisons */
		case BO_GreaterThan:
		case BO_LessThan:
		case BO_NotEquals:
			if (A->Equals(B))
			{
				return Emitter->EmitConstantFalse();
			}
			break;

		case BO_GreaterThanOrEquals:
		case BO_LessThanOrEquals:
		case BO_Equals:
			if (A->Equals(B))
			{
				return Emitter->EmitConstantTrue();
			}
			break;

		/* Binary Arithmetic */
		case BO_Add:
			if (A->AreAllNearlyZero())
			{
				return B;
			}
			else if (B->AreAllNearlyZero())
			{
				return A;
			}
			break;

		case BO_Subtract:
			if (B->AreAllNearlyZero())
			{
				return A;
			}
			else if (A->AreAllNearlyZero())
			{
				return Emitter->EmitOperator(UO_Negate, A);
			}
			break;

		case BO_Multiply:
			if (A->AreAllNearlyZero() || B->AreAllNearlyOne())
			{
				return A;
			}
			else if (A->AreAllNearlyOne() || B->AreAllNearlyZero())
			{
				return B;
			}
			break;

		case BO_Divide:
			if (A->AreAllNearlyZero() || B->AreAllNearlyOne())
			{
				return A;
			}
			break;
		
		case TO_Clamp:
			if (B->AreAllNearlyZero() && C->AreAllNearlyOne())
			{
				Op = UO_Saturate;
				B = nullptr;
				C = nullptr;
			}
			break;

		case TO_Lerp:
			if (C->AreAllNearlyZero())
			{
				return A;
			}
			else if (C->AreAllNearlyOne())
			{
				return B;
			}
			break;

		case TO_Select:
			if (A->AreAllTrue())
			{
				return B;
			}
			else if (A->AreAllFalse())
			{
				return C;
			}
			break;

		default:
			break;
	}

	return nullptr;
}

// Tries to fold (statically evaluate) the operator, assuming that the arguments are all scalar.
// It returns either the result of the operator or null if it could not be folded.
static FValue* TryFoldOperatorScalar(FEmitter* Emitter, EOperator Op, FValue* A, FValue* B, FValue* C)
{
	const FPrimitiveType* PrimitiveType = A->Type->AsPrimitive();

	// Try to simplify the operator. This could potentially change Op, A, B and C.
	if (FValue* Simplified = TrySimplifyOperator(Emitter, Op, A, B, C))
	{
		return Simplified;
	}

	// If TrySimplifyOperator did not already fold the `select` operator, there is nothing else to do.
	if (Op == TO_Select)
	{
		return nullptr;
	}

	// Verify that both lhs and rhs are constants, otherwise we cannot fold the operation.
	const FConstant* AConstant = As<FConstant>(A);
	const FConstant* BConstant = As<FConstant>(B);
	const FConstant* CConstant = As<FConstant>(C);
	if (!AConstant || (IsBinaryOperator(Op) && !BConstant) || (IsTernaryOperator(Op) && (!BConstant || !CConstant)))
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
				TOptional<TInteger> Result = FoldScalarArithmeticOperator<TInteger>(Emitter, Op, AConstant->Integer, BConstant ? BConstant->Integer : 0, CConstant ? CConstant->Integer : 0);
				return Result ? Emitter->EmitConstantIntScalar(*Result) : nullptr;
			}

			case ScalarKind_Float:
			{
				TOptional<TFloat> Result = FoldScalarArithmeticOperator<TFloat>(Emitter, Op, AConstant->Float, BConstant ? BConstant->Float : 0, CConstant ? CConstant->Float : 0);
				return Result ? Emitter->EmitConstantFloatScalar(*Result) : nullptr;
			}

			default:
				UE_MIR_UNREACHABLE();
		}
	}
}

/// Used to filter what parameter *primitive* types operators can take.
enum EOperatorParameterTypeFilter
{
	OPTF_Unknown = 0xff,					///< Unspecified
	OPTF_Any = 0,							///< Any primitive type (no filters)
	OPTF_Boolean = 1 << 0,					///< Boolean primitive type of any dimension
	OPTF_Arithmetic = 1 << 1,				///< Arithmetic primitive type of any dimension (i.e. that supports arithmetic operations)
	OPTF_NotMatrix = 1 << 2,				///< Any primitive type except matrices
	OPTF_Vector3 = 1 << 3,					///< 3D vector of any scalar type
	OPTF_CastToAnyFloat = 1 << 4,			///< Floating point primitive type of any dimension
	OPTF_CastToFirstArgumentType = 1 << 5,	///< Must be the same type as the first argument
	OPTF_CastToCommon = 1 << 6,	 			///< An argument with this flag will be automatically cast to the common type between arguments.
	OPTF_CastToCommonArithmetic = OPTF_Arithmetic | OPTF_CastToCommon,
	OPTF_CastToCommonFloat = OPTF_CastToAnyFloat | OPTF_CastToCommon,
};

inline EOperatorParameterTypeFilter operator|(EOperatorParameterTypeFilter A, EOperatorParameterTypeFilter B)
{
	return EOperatorParameterTypeFilter(uint32(A) | uint32(B));
}

/// Used to determine the operator result type based on argument types
enum EOperatorReturnType
{
	ORT_Unknown,							///< Unspecified
	ORT_FirstArgumentType,					///< The same type as the first argument
	ORT_BooleanWithFirstArgumentDimensions,	///< A boolean primitive type with the same dimensions (rows and columns) as the first argument type
	ORT_FirstArgumentTypeToScalar,			///< A scalar primitive type with the same kind as the scalar type of the first argument
	ORT_SecondArgumentType,					///< The same type as the second argument
};

/// The signature of an operator consisting of its parameter and return type information.
struct FOperatorSignature
{
	EOperatorParameterTypeFilter ParameterTypes[3] = { OPTF_Unknown, OPTF_Unknown, OPTF_Unknown };
	EOperatorReturnType ReturnType = ORT_Unknown;
};

/// Returns the signature of an operator.
static const FOperatorSignature* GetOperatorSignature(EOperator Op)
{
	static const FOperatorSignature* Signatures = [] ()
	{
		const FOperatorSignature UnaryFloat = { { OPTF_Arithmetic | OPTF_CastToAnyFloat }, ORT_FirstArgumentType };
		const FOperatorSignature BinaryArithmetic = { { OPTF_CastToCommonArithmetic, OPTF_CastToCommonArithmetic }, ORT_FirstArgumentType };
		const FOperatorSignature TernaryArithmetic = { { OPTF_CastToCommonArithmetic, OPTF_CastToCommonArithmetic, OPTF_CastToCommonArithmetic }, ORT_FirstArgumentType };
		const FOperatorSignature TernaryFloat = { { OPTF_CastToCommonArithmetic | OPTF_CastToAnyFloat, OPTF_CastToCommonArithmetic, OPTF_CastToCommonArithmetic }, ORT_FirstArgumentType };
		const FOperatorSignature BinaryArithmeticComparison = { { OPTF_CastToCommonArithmetic, OPTF_CastToCommonArithmetic }, ORT_BooleanWithFirstArgumentDimensions };
		const FOperatorSignature BinaryLogical = { { OPTF_Boolean | OPTF_CastToCommon, OPTF_Boolean | OPTF_CastToCommon }, ORT_FirstArgumentType };

		static FOperatorSignature S[MIR::OperatorCount];
		S[UO_Negate] 				= { { OPTF_Arithmetic }, ORT_FirstArgumentType };
		S[UO_Not] 					= { { OPTF_Boolean }, ORT_FirstArgumentType };
		S[UO_Abs] 					= UnaryFloat;
		S[UO_ACos] 					= UnaryFloat;
		S[UO_ASin] 					= UnaryFloat;
		S[UO_ATan] 					= UnaryFloat;
		S[UO_Ceil] 					= UnaryFloat;
		S[UO_Cos] 					= UnaryFloat;
		S[UO_Exponential] 			= UnaryFloat;
		S[UO_Exponential2] 			= UnaryFloat;
		S[UO_Floor] 				= UnaryFloat;
		S[UO_Frac]					= UnaryFloat;
		S[UO_Length]				= { { OPTF_Arithmetic | OPTF_NotMatrix | OPTF_CastToAnyFloat }, ORT_FirstArgumentTypeToScalar };
		S[UO_Logarithm] 			= UnaryFloat;
		S[UO_Logarithm2] 			= UnaryFloat;
		S[UO_Logarithm10] 			= UnaryFloat;
		S[UO_Round] 				= UnaryFloat;
		S[UO_Saturate]				= UnaryFloat;
		S[UO_Sin] 					= UnaryFloat;
		S[UO_Sqrt]					= UnaryFloat;
		S[UO_Tan] 					= UnaryFloat;
		S[UO_Truncate] 				= UnaryFloat;
		S[BO_GreaterThan] 			= BinaryArithmeticComparison;
		S[BO_GreaterThanOrEquals]	= BinaryArithmeticComparison;
		S[BO_LessThan]				= BinaryArithmeticComparison;
		S[BO_LessThanOrEquals]		= BinaryArithmeticComparison;
		S[BO_Equals]				= { { OPTF_CastToCommon, OPTF_CastToCommon }, ORT_BooleanWithFirstArgumentDimensions };
		S[BO_NotEquals]				= { { OPTF_CastToCommon, OPTF_CastToCommon }, ORT_BooleanWithFirstArgumentDimensions };
		S[BO_Add] 					= BinaryArithmetic;
		S[BO_Subtract] 				= BinaryArithmetic;
		S[BO_Multiply] 				= BinaryArithmetic;
		S[BO_Divide] 				= BinaryArithmetic;
		S[BO_Fmod] 					= BinaryArithmetic;
		S[BO_Max] 					= BinaryArithmetic;
		S[BO_Min] 					= BinaryArithmetic;
		S[BO_Or] 					= BinaryLogical;
		S[BO_And] 					= BinaryLogical;
		S[BO_Dot] 					= { { OPTF_Arithmetic | OPTF_NotMatrix, OPTF_CastToFirstArgumentType }, ORT_FirstArgumentTypeToScalar };
		S[BO_Cross] 				= { { OPTF_Arithmetic | OPTF_Vector3, OPTF_CastToFirstArgumentType }, ORT_FirstArgumentType };
		S[TO_Clamp]					= TernaryArithmetic;
		S[TO_Lerp] 					= TernaryFloat;
		S[TO_Select]				= { { OPTF_Boolean | OPTF_NotMatrix, OPTF_NotMatrix, OPTF_NotMatrix}, ORT_SecondArgumentType }; // Note: this is a special operator, which is handled manually in the Validate function
		S[TO_Smoothstep]			= TernaryFloat;
		return S;
	} ();
	return &Signatures[Op];
}
 
/// Validates that the types of the arguments are valid for specified operator.
/// If valid, it returns the type of the result. Otherwise if it is not valid, it returns nullptr.
static const FPrimitiveType* ValidateOperatorAndGetResultType(FEmitter* Emitter, EOperator Op, FValue*& A, FValue*& B, FValue*& C)
{
	// Argument A must have always been provided.
	check(A);

	// Assert that if C is specified, B must too.
	check(!C || B);

	// Verify that B argument has been provided if operator is binary.
	check(!MIR::IsBinaryOperator(Op) || B);

	// Verify that C argument has been provided if operator is ternary.
	check(!MIR::IsTernaryOperator(Op) || C);

	// Verify that the first argument type is primitive.
	FValue* Arguments[] = { A, B, C, nullptr };
	const FPrimitiveType* FirstArgumentPrimitiveType = A->Type->AsPrimitive();
	static const TCHAR* ArgumentsStr[] = { TEXT("first"), TEXT("second"), TEXT("third") };
	const FOperatorSignature* Signature = GetOperatorSignature(Op);
	const FType* ArgumentsCommonType = FirstArgumentPrimitiveType;

	bool bValid = true;
	for (int32 i = 0; Arguments[i]; ++i)
	{
		// Cast this argument type to primitive.
		const FPrimitiveType* ArgumentPrimitiveType = Arguments[i]->Type->AsPrimitive();

		// All operators have primitive parameter types.
		if (!ArgumentPrimitiveType)
		{
			Emitter->Errorf(TEXT("Operator '%s' %s argument does not have primitive type."), LexToString(Op), ArgumentsStr[i]);
			return nullptr;
		}
		
		EOperatorParameterTypeFilter Filter = Signature->ParameterTypes[i];
		check(Filter != OPTF_Unknown); // No signature specified for this operator.

		if (Filter & OPTF_CastToFirstArgumentType)
		{
			check(i > 0); // This check can't apply to the first argument.

			// Cast this argument to the first argument primitive type
			ArgumentPrimitiveType = FirstArgumentPrimitiveType;
			Arguments[i] = Emitter->EmitConstruct(ArgumentPrimitiveType, Arguments[i]);
			bValid &= !Arguments[i]->IsPoison();
		}
		else if (Filter & OPTF_CastToAnyFloat)
		{
			if (!ScalarKindIsAnyFloat(ArgumentPrimitiveType->ScalarKind))
			{
				ArgumentPrimitiveType = ArgumentPrimitiveType->ToScalarKind(MIR::ScalarKind_Float);
				Arguments[i] = Emitter->EmitConstruct(ArgumentPrimitiveType, Arguments[i]);
				bValid &= !Arguments[i]->IsPoison();
			}
		}
		
		if (Filter & OPTF_Boolean)
		{
			if (ArgumentPrimitiveType->ScalarKind != ScalarKind_Bool)
			{
				Emitter->Errorf(TEXT("Operator '%s' %s argument component types are not boolean."), LexToString(Op), ArgumentsStr[i]);
				bValid = false;
			}
		}
		
		if (Filter & OPTF_Arithmetic)
		{
			if (!ScalarKindIsArithmetic(ArgumentPrimitiveType->ScalarKind))
			{
				Emitter->Errorf(TEXT("Operator '%s' %s argument component types expected to be arithmetic (int, float, double, etc)."), LexToString(Op), ArgumentsStr[i]);
				bValid = false;
			}
		}
		
		if (Filter & OPTF_NotMatrix)
		{
			if (ArgumentPrimitiveType->IsMatrix())
			{
				Emitter->Errorf(TEXT("Operator '%s' %s argument type expected to be a scalar or vector."), LexToString(Op), ArgumentsStr[i]);
				bValid = false;
			}
		}

		if (Filter & OPTF_Vector3)
		{
			if (!ArgumentPrimitiveType->IsVector() || ArgumentPrimitiveType->GetNumComponents() != 3)
			{
				Emitter->Errorf(TEXT("Operator '%s' %s argument type expected to be a 3D vector."), LexToString(Op), ArgumentsStr[i]);
				bValid = false;
			}
		}
		
		// Update the common type.
		if (i >= 1)
		{
			ArgumentsCommonType = Emitter->TryGetCommonType(ArgumentsCommonType, ArgumentPrimitiveType);
		}
	}
	
	// The select operator is special insofar as its first argument is a boolean, while the second and third can be any primitive type.
	if (Op == TO_Select)
	{
		// Cast the second and third argument types to primitive. This is safe as it was already checked earlier.
		const FPrimitiveType* BPrimitiveType = static_cast<const FPrimitiveType*>(Arguments[1]->Type);
		const FPrimitiveType* CPrimitiveType = static_cast<const FPrimitiveType*>(Arguments[2]->Type);

		// Compute the maximum number of vector components between all arguments. We know they're scalar or vectors, as it was checked before.
		int32 MaxNumComponents = FMath::Max3(FirstArgumentPrimitiveType->GetNumComponents(), BPrimitiveType->GetNumComponents(), CPrimitiveType->GetNumComponents());

		// Cast the first argument (the boolean condition) to a bool vector of the maximum number of components.
		Arguments[0] = Emitter->EmitConstruct(FPrimitiveType::Get(ScalarKind_Bool, MaxNumComponents, 1), Arguments[0]);

		// Compute the common type between the second and third argument types with a number of components equal to the max of all three.
		const FType* CommonTypeBetweenSecondAndThirdArguments = Emitter->TryGetCommonType(
			FPrimitiveType::Get(BPrimitiveType->ScalarKind, MaxNumComponents, 1),
			FPrimitiveType::Get(CPrimitiveType->ScalarKind, MaxNumComponents, 1));
		
		// Getting the common type should always be possible.
		check(CommonTypeBetweenSecondAndThirdArguments);

		// Cast second and third arguments to their common type.
		Arguments[1] = Emitter->EmitConstruct(CommonTypeBetweenSecondAndThirdArguments, Arguments[1]);
		Arguments[2] = Emitter->EmitConstruct(CommonTypeBetweenSecondAndThirdArguments, Arguments[2]);

		// Update the valid flag to the results of the conditions above.
		bValid &= !Arguments[0]->IsPoison() && !Arguments[1]->IsPoison() && !Arguments[2]->IsPoison();
	}
	else
	{
		// Cast every argument with the `CastToCommon` to the common type, if necessary.
		for (int32 i = 0; Arguments[i]; ++i)
		{
			EOperatorParameterTypeFilter Filter = Signature->ParameterTypes[i];
			if (Filter & OPTF_CastToCommon)
			{
				check(ArgumentsCommonType && ArgumentsCommonType->AsPrimitive());
				Arguments[i] = Emitter->EmitConstruct(ArgumentsCommonType, Arguments[i]);
				bValid &= !Arguments[i]->IsPoison();
			}
		}
	}

	// Arguments might have changed, update the references.
	A = Arguments[0];
	B = Arguments[1];
	C = Arguments[2];

	if (!bValid)
	{
		return nullptr;
	}
	
	// Update the first argument type, as it might have changed.
	FirstArgumentPrimitiveType = Arguments[0]->Type->AsPrimitive();

	// Finally, determine operator result type.
	switch (Signature->ReturnType)
	{
		case ORT_Unknown:
			UE_MIR_UNREACHABLE(); // missing operator signature declaration

		case ORT_FirstArgumentType:
			return FirstArgumentPrimitiveType;

		case ORT_BooleanWithFirstArgumentDimensions:
			return FPrimitiveType::Get(ScalarKind_Bool, FirstArgumentPrimitiveType->NumRows, FirstArgumentPrimitiveType->NumColumns);

		case ORT_FirstArgumentTypeToScalar:
			return FPrimitiveType::GetScalar(FirstArgumentPrimitiveType->ScalarKind);

		case ORT_SecondArgumentType:
			return static_cast<const FPrimitiveType*>(B->Type);
	}

	UE_MIR_UNREACHABLE();
}

/// Returns whether the operator supports componentwise application. In other words, if the following is true:
/// 	op(v, w) == [op(v_0, w_0), ..., op(v_n, w_n)]
static bool IsComponentwiseOperator(EOperator Op)
{
	return Op != BO_Dot && Op != BO_Cross;
}

/// Tries to fold the operator by applying the operator componentwise on arguments components.
/// If a value is returned, it will be a dimensional with some component folded to a constant. If some argument
/// isn't a dimensional, or all arguments components are non-constant, the folding will not be carried out.
/// If no folding is carried out, this function simply returns nullptr.
static FValue* TryFoldComponentwiseOperator(FEmitter* Emitter, EOperator Op, FValue* A, FValue* B, FValue* C, const FPrimitiveType* ResultType)
{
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
	
	for (int32 i = 0; i < ResultType->GetNumComponents(); ++i)
	{
		// Extract the arguments individual components
		FValue* AComponent = Emitter->EmitSubscript(A, i);
		FValue* BComponent = B ? Emitter->EmitSubscript(B, i) : nullptr;
		FValue* CComponent = C ? Emitter->EmitSubscript(C, i) : nullptr;

		// Try folding the operation, it may return null
		FValue* ResultComponent = TryFoldOperatorScalar(Emitter, Op, AComponent, BComponent, CComponent);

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
		FDimensional* Result = NewDimensionalValue(Emitter, ResultType);

		// Fetch the components array from the result dimensional
		TArrayView<FValue*> ResultComponents = Result->GetMutableComponents();

		// Also cache the type of a single component
		const FPrimitiveType* ComponentType = ResultType->ToScalar();

		// Create the operator instruction for each component pair
		for (int32 i = 0; i < ResultType->GetNumComponents(); ++i)
		{
			// Reuse cached result if possible
			ResultComponents[i] = TempResultComponents[i];

			// Otherwise emit the binary operation between the two components (this will create a new instruction)
			if (!ResultComponents[i])
			{
				FOperator Proto = MakePrototype<FOperator>(ComponentType);
				Proto.Op = Op;
				Proto.AArg = Emitter->EmitSubscript(A, i);
				Proto.BArg = B ? Emitter->EmitSubscript(B, i) : nullptr;
				Proto.CArg = C ? Emitter->EmitSubscript(C, i) : nullptr;
				ResultComponents[i] = EmitPrototype(Emitter, Proto);
			}
		}
		
		return EmitNew(Emitter, Result);
	}

	return nullptr;
}

/// If V is a dimensional and all its components are constants, it unpacks the components into OutComponents and returns true.
/// If this is not possible for any reason, it returns false.
static bool TryUnpackConstantScalarOrVector(FValue* V, TArrayView<FConstant*> OutComponents, int32& OutNumComponents)
{
	// V not specified? Or not a scalar/vector?
	FDimensional* Dimensional = As<FDimensional>(V);
	if (!Dimensional || V->Type->AsPrimitive()->IsMatrix())
	{
		return false;
	}

	TConstArrayView<FValue*> Components = Dimensional->GetComponents();
	for (int32 i = 0; i < Components.Num(); ++i)
	{
		OutComponents[i] = As<FConstant>(Components[i]);
		if (!OutComponents[i])
		{
			return false;
		}
	}

	OutNumComponents = Components.Num();
	return true;
}

/// Computes the dot product on two arrays of constant float components.
static MIR::TFloat ConstantDotFloat(TArrayView<FConstant*> AComponents, TArrayView<FConstant*> BComponents, int32 NumComponents)
{
	float Result = 0.0f;
	for (int32 i = 0; i < NumComponents; ++i)
	{
		Result += AComponents[i]->Float * BComponents[i]->Float;
	}
	return Result;
}

/// Tries to fold the operator, that is to evaluate its result now at translation time if its arguments are constant.
/// If the operator could not be folded in any way, it returns nullptr.
static FValue* TryFoldOperator(FEmitter* Emitter, EOperator Op, FValue* A, FValue* B, FValue* C, const FPrimitiveType* ResultType)
{
	FConstant* AComponents[4];
	int32      ANumComponents;
	
	// Some operations like Length, Dot and Cross are not defined on individual scalar components.
	// For instance length(V) is not the same as [length(V.x), ..., length(V.z)]. These operations
	// folding is handled here as special cases.
	// First, try to unpack the first argument to an array of constants.
	if (TryUnpackConstantScalarOrVector(A, AComponents, ANumComponents))
	{
		FConstant* BComponents[4];
		int32      BNumComponents;
	
		if (Op == UO_Length)
		{
			if (ResultType->ScalarKind == ScalarKind_Float)
			{
				float Result = FMath::Sqrt(ConstantDotFloat(AComponents, AComponents, ANumComponents));
				return Emitter->EmitConstantFloatScalar(Result);
			}
			else
			{
				UE_MIR_UNREACHABLE();
			}
		}
		else if ((Op == BO_Dot || Op == BO_Cross) && TryUnpackConstantScalarOrVector(B, BComponents, BNumComponents))
		{
			// Verified before the operation is folded, here as a safety check.
			check(ANumComponents == BNumComponents);

			if (Op == BO_Dot)
			{
				if (ResultType->ScalarKind == ScalarKind_Float)
				{
					float Result = ConstantDotFloat(AComponents, BComponents, ANumComponents);
					return Emitter->EmitConstantFloatScalar(Result);
				}
				else
				{
					UE_MIR_UNREACHABLE();
				}
			}
			else
			{
				check(Op == BO_Cross);
				if (ResultType->ScalarKind == ScalarKind_Float)
				{
					FVector3f AVector{ AComponents[0]->Float, AComponents[1]->Float, AComponents[2]->Float };
					FVector3f BVector{ BComponents[0]->Float, BComponents[1]->Float, BComponents[2]->Float };
					FVector3f Result = AVector.Cross(BVector);
					return Emitter->EmitConstantFloat3(Result);
				}
				else
				{
					UE_MIR_UNREACHABLE();
				}
			}
		}
	}

	// If the operation supports componentwise application, try folding the operator componentwise.
	if (IsComponentwiseOperator(Op))
	{
		return TryFoldComponentwiseOperator(Emitter, Op, A, B, C, ResultType);
	}

	// No folding was possible, simply return null to indicate this.
	return nullptr;
}

FValue* FEmitter::EmitOperator(EOperator Op, FValue* A, FValue* B, FValue* C)
{
	if (IsAnyNonNullAPoison(A, B, C))
	{
		return FPoison::Get();
	}

	// Validate the operation and retrieve the result type.
	const FPrimitiveType* ResultType = ValidateOperatorAndGetResultType(this, Op, A, B, C);
	if (!ResultType)
	{
		return FPoison::Get();
	}

	// Try to apply some operator identity to simplify the operator.
	if (FValue* Simplified = TrySimplifyOperator(this, Op, A, B, C))
	{
		return Simplified;
	}

	// Try folding the operator first.
	if (FValue* FoldedValue = TryFoldOperator(this, Op, A, B, C, ResultType))
	{
		return FoldedValue;
	}

	// Otherwise, we must emit a new instruction that executes the operator.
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
	Condition = EmitConstruct(FPrimitiveType::GetBool1(), Condition);
	if (IsAnyNonNullAPoison(Condition))
	{
		return FPoison::Get();
	}

	// If the condition is a scalar constant, then simply evaluate the result now.
	if (const FConstant* ConstCondition = As<FConstant>(Condition))
	{
		return ConstCondition->Boolean ? True : False;
	}

	// Condition must be of type bool
	check(Condition->Type->IsBoolScalar());

	// If the condition is not static, make both true and false arguments have the same type,
	// by casting false argument into the true's type.
	const FType* CommonType = GetCommonType(True->Type, False->Type);
	if (!CommonType)
	{
		return FPoison::Get();
	}

	True = EmitConstruct(True->Type, True);
	False = EmitConstruct(True->Type, False);
	if (IsAnyNonNullAPoison(True, False))
	{
		return FPoison::Get();
	}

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
				case ScalarKind_Bool: return nullptr;
				case ScalarKind_Int: return Emitter->EmitConstantIntScalar(Constant->Integer);
				case ScalarKind_Float: return Emitter->EmitConstantFloatScalar((TFloat)Constant->Integer);
				default: UE_MIR_UNREACHABLE();
			}
		}

		case ScalarKind_Float:
		{
			switch (TargetKind)
			{
				case ScalarKind_Bool: return nullptr;
				case ScalarKind_Int: return Emitter->EmitConstantIntScalar((int32)Constant->Float);
				default: UE_MIR_UNREACHABLE();
			}
		}

		default: break;
	}

	UE_MIR_UNREACHABLE();
}

static FValue* ConstructPrimitiveValue(FEmitter* Emitter, const FPrimitiveType* TargetPrimitiveType, FValue* Initializer)
{
	const FPrimitiveType* InitializerPrimitiveType = Initializer->Type->AsPrimitive();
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
		if (FConstant* ConstantInitializer = As<FConstant>(Initializer))
		{
			return CastConstant(Emitter, ConstantInitializer, InitializerPrimitiveType->ScalarKind, TargetPrimitiveType->ScalarKind);
		}
		else
		{
			// Emit the cast to the target type of the subscript value
			FCast Prototype = MakePrototype<FCast>(TargetPrimitiveType);
			Prototype.Arg = Initializer;
			return EmitPrototype(Emitter, Prototype);
		}
	}

	// Construct a vector or matrix from a scalar. E.g. 3.14f -> float3(3.14f, 3.14f, 3.14f)
	// Note: we know target isn't scalar as it's been handled above.
	if (InitializerPrimitiveType->IsScalar())
	{
		// Create the result dimensional value.
		FDimensional* Result = NewDimensionalValue(Emitter, TargetPrimitiveType);

		// Create a dimensional and initialize each of its components to the conversion
		// of initializer value to the single component type.
		FValue* Component = Emitter->EmitConstruct(TargetPrimitiveType->ToScalar(), Initializer);

		// Get the mutable array of components.
		TArrayView<FValue*> ResultComponents = Result->GetMutableComponents();

		// Initialize all result components to the same scalar.
		for (int32 i = 0; i < TargetPrimitiveType->GetNumComponents(); ++i)
		{
			ResultComponents[i] = Component;
		}
		
		return EmitNew(Emitter, Result);
	}

	// Construct a vector from another vector. If constructed vector is larger, initialize
	// remaining components to zero. If it's smaller, truncate initializer vector and only use
	// the necessary components.
	if (TargetPrimitiveType->IsVector() && InitializerPrimitiveType->IsVector())
	{
		// #todo-massimo.tristano Use swizzle when scalartypes are the same, and target num components is less than initializer's.

		int32 TargetNumComponents = TargetPrimitiveType->GetNumComponents();
		int32 InitializerNumComponents = InitializerPrimitiveType->GetNumComponents();

		// Create the result dimensional value.
		FDimensional* Result = NewDimensionalValue(Emitter, TargetPrimitiveType);
		TArrayView<FValue*> ResultComponents = Result->GetMutableComponents();

		// Determine the result component type (scalar).
		const FPrimitiveType* ResultComponentType = TargetPrimitiveType->ToScalar();

		// For iterating over the components of the result dimensional value.
		int32 Index = 0;
		
		// Convert components from the initializer vector.
		const int32 MinNumComponents = FMath::Min(TargetNumComponents, InitializerNumComponents);
		for (; Index < MinNumComponents; ++Index)
		{
			ResultComponents[Index] = Emitter->EmitConstruct(ResultComponentType, Emitter->EmitSubscript(Initializer, Index));
		}

		// Initialize remaining result dimensional components to zero.
		for (; Index < TargetNumComponents; ++Index)
		{
			ResultComponents[Index] = Emitter->EmitConstantScalarZero(ResultComponentType->ScalarKind);
		}

		return EmitNew(Emitter, Result);
	}
	
	// The two primitive types are identical matrices that differ only by their scalar type.
	if (TargetPrimitiveType->NumRows 	 == InitializerPrimitiveType->NumRows &&
		TargetPrimitiveType->NumColumns == InitializerPrimitiveType->NumColumns)
	{
		check(TargetPrimitiveType->IsMatrix());

		//  If initializer is a dimensional, we can subscript components of interest.
		if (FDimensional* DimensionalInitializer = As<FDimensional>(Initializer))
		{
			// Create the result dimensional value.
			FDimensional* Result = NewDimensionalValue(Emitter, TargetPrimitiveType);
			TArrayView<FValue*> ResultComponents = Result->GetMutableComponents();
			
			// Determine the result component type (scalar).
			const FPrimitiveType* ResultComponentType = TargetPrimitiveType->ToScalar();

			// Convert components from the initializer vector.
			for (int32 Index = 0, Num = TargetPrimitiveType->GetNumComponents(); Index < Num; ++Index)
			{
				ResultComponents[Index] = Emitter->EmitConstruct(ResultComponentType, DimensionalInitializer->GetComponents()[Index]);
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

FValue* FEmitter::EmitConstruct(const FType* Type, FValue* Initializer)
{
	if (Initializer->IsPoison())
	{
		return FPoison::Get();
	}

	// If target type matches initializer's, simply return the same value.
	const FType* InitializerType = Initializer->Type;
	if (InitializerType == Type)
	{
		return Initializer;
	}
	
	FValue* Result{};
	if (const FPrimitiveType* PrimitiveType = Type->AsPrimitive())
	{
		Result = ConstructPrimitiveValue(this, PrimitiveType, Initializer);
	}

	// No other legal conversions applicable. Report error if we haven't converted the value.
	if (!Result)
	{
		Errorf(TEXT("Cannot construct a '%s' from a '%s'."), Type->GetSpelling().GetData(), Initializer->Type->GetSpelling().GetData());
		return FPoison::Get();
	}
	
	return Result;
}

FValue* FEmitter::EmitTextureGather(FValue* Texture, FValue* TexCoord, ETextureReadMode GatherMode, ESamplerSourceMode SamplerSourceMode, EMaterialSamplerType SamplerType)
{
	check(GatherMode >= ETextureReadMode::GatherRed && GatherMode <= ETextureReadMode::GatherAlpha);

	if (IsAnyAPoison(Texture, TexCoord))
	{
		return FPoison::Get();
	}

	FTextureRead Prototype = MakePrototype<FTextureRead>(FPrimitiveType::GetFloat4());
	Prototype.TextureObject = Texture;
	Prototype.TexCoord = TexCoord;
	Prototype.Mode = GatherMode;
	Prototype.SamplerSourceMode = SamplerSourceMode;
	Prototype.SamplerType = SamplerType;

	return EmitPrototype(this, Prototype);
}

FValue* FEmitter::EmitTextureSample(FValue* Texture, FValue* TexCoord, bool bAutomaticViewMipBias, ESamplerSourceMode SamplerSourceMode, EMaterialSamplerType SamplerType)
{
	if (IsAnyAPoison(Texture, TexCoord))
	{
		return FPoison::Get();
	}

	FTextureRead PrototypeHw = MakePrototype<FTextureRead>(FPrimitiveType::GetFloat4());
	PrototypeHw.TextureObject = Texture;
	PrototypeHw.TexCoord = TexCoord;
	PrototypeHw.Mode = ETextureReadMode::MipAuto;
	PrototypeHw.SamplerSourceMode = SamplerSourceMode;
	PrototypeHw.SamplerType = SamplerType;

	FTextureRead PrototypeAn = PrototypeHw;
	PrototypeAn.Mode = ETextureReadMode::Derivatives;
	PrototypeAn.TexCoordDdx = EmitAnalyticalPartialDerivative(TexCoord, EDerivativeAxis::X);
	PrototypeAn.TexCoordDdy = EmitAnalyticalPartialDerivative(TexCoord, EDerivativeAxis::Y);	

	if (bAutomaticViewMipBias)
	{
		FValue* ViewMaterialTextureMipBias = EmitExternalInput(EExternalInput::ViewMaterialTextureMipBias);
		PrototypeHw.Mode = ETextureReadMode::MipBias;
		PrototypeHw.MipValue = ViewMaterialTextureMipBias;

		FValue* Exp2ViewMaterialTextureMipBias = EmitOperator(UO_Exponential2, ViewMaterialTextureMipBias);
		PrototypeAn.TexCoordDdx = EmitOperator(BO_Multiply, PrototypeAn.TexCoordDdx, Exp2ViewMaterialTextureMipBias);
		PrototypeAn.TexCoordDdy = EmitOperator(BO_Multiply, PrototypeAn.TexCoordDdy, Exp2ViewMaterialTextureMipBias);
	}

	FStageSwitch StageSwitch = MakePrototype<FStageSwitch>(PrototypeHw.Type);
	StageSwitch.SetArgs(EmitPrototype(this, PrototypeHw), EmitPrototype(this, PrototypeAn));

	return EmitPrototype(this, StageSwitch);
}

FValue* FEmitter::EmitTextureSampleLevel(FValue* Texture, FValue* TexCoord, FValue* MipLevel, bool bAutomaticViewMipBias, ESamplerSourceMode SamplerSourceMode, EMaterialSamplerType SamplerType)
{
	if (IsAnyAPoison(Texture, TexCoord, MipLevel))
	{
		return FPoison::Get();
	}

	FTextureRead Prototype = MakePrototype<FTextureRead>(FPrimitiveType::GetFloat4());
	Prototype.TextureObject = Texture;
	Prototype.TexCoord = TexCoord;
	Prototype.MipValue = MipLevel;
	Prototype.Mode = ETextureReadMode::MipLevel;
	Prototype.SamplerSourceMode = SamplerSourceMode;
	Prototype.SamplerType = SamplerType;

	if (bAutomaticViewMipBias)
	{
		Prototype.MipValue = EmitOperator(BO_Add, MipLevel, EmitExternalInput(EExternalInput::ViewMaterialTextureMipBias));
	}

	return EmitPrototype(this, Prototype);
}

FValue* FEmitter::EmitTextureSampleBias(FValue* Texture, FValue* TexCoord, FValue* MipBias, bool bAutomaticViewMipBias, ESamplerSourceMode SamplerSourceMode, EMaterialSamplerType SamplerType)
{
	if (IsAnyAPoison(Texture, TexCoord, MipBias))
	{
		return FPoison::Get();
	}

	if (bAutomaticViewMipBias)
	{
		MipBias = EmitOperator(BO_Add, MipBias, EmitExternalInput(EExternalInput::ViewMaterialTextureMipBias));
	}

	FTextureRead PrototypeHw = MakePrototype<FTextureRead>(FPrimitiveType::GetFloat4());
	PrototypeHw.TextureObject = Texture;
	PrototypeHw.TexCoord = TexCoord;
	PrototypeHw.MipValue = MipBias;
	PrototypeHw.Mode = ETextureReadMode::MipBias;
	PrototypeHw.SamplerSourceMode = SamplerSourceMode;
	PrototypeHw.SamplerType = SamplerType;

	FTextureRead PrototypeAn = PrototypeHw;
	PrototypeAn.Mode = ETextureReadMode::Derivatives;

	FValue* Exp2MipBias = EmitOperator(UO_Exponential2, MipBias);
	PrototypeAn.TexCoordDdx = EmitOperator(BO_Multiply, EmitAnalyticalPartialDerivative(TexCoord, EDerivativeAxis::X), Exp2MipBias);
	PrototypeAn.TexCoordDdy = EmitOperator(BO_Multiply, EmitAnalyticalPartialDerivative(TexCoord, EDerivativeAxis::Y), Exp2MipBias);	

	FStageSwitch StageSwitch = MakePrototype<FStageSwitch>(PrototypeHw.Type);
	StageSwitch.SetArgs(EmitPrototype(this, PrototypeHw), EmitPrototype(this, PrototypeAn));

	return EmitPrototype(this, StageSwitch);
}

FValue* FEmitter::EmitTextureSampleGrad(FValue* Texture, FValue* TexCoord, FValue* TexCoordDdx, FValue* TexCoordDdy, bool bAutomaticViewMipBias, ESamplerSourceMode SamplerSourceMode, EMaterialSamplerType SamplerType)
{
	if (IsAnyAPoison(Texture, TexCoord, TexCoordDdx, TexCoordDdy))
	{
		return FPoison::Get();
	}

	FTextureRead Prototype = MakePrototype<MIR::FTextureRead>(FPrimitiveType::GetFloat4());
	Prototype.TextureObject = Texture;
	Prototype.TexCoord = TexCoord;
	Prototype.TexCoordDdx = TexCoordDdx;
	Prototype.TexCoordDdy = TexCoordDdy;
	Prototype.Mode = ETextureReadMode::Derivatives;
	Prototype.SamplerSourceMode = SamplerSourceMode;
	Prototype.SamplerType = SamplerType;

	if (bAutomaticViewMipBias)
	{
		FValue* ViewMaterialTextureDerivativeMultiply = EmitExternalInput(EExternalInput::ViewMaterialTextureDerivativeMultiply);
		Prototype.TexCoordDdx = EmitOperator(BO_Multiply, Prototype.TexCoordDdx, ViewMaterialTextureDerivativeMultiply);
		Prototype.TexCoordDdy = EmitOperator(BO_Multiply, Prototype.TexCoordDdy, ViewMaterialTextureDerivativeMultiply);
	}

	return EmitPrototype(this, Prototype);
}

FValue* FEmitter::EmitInlineHLSL(const FType* Type, FString Code, TConstArrayView<FValue*> InArguments, EValueFlags ValueFlags, EGraphProperties UsedGraphProperties)
{
	MIR::FInlineHLSL Prototype = MakePrototype<MIR::FInlineHLSL>(Type);
	Prototype.Flags = ValueFlags | EValueFlags::HasDynamicHLSLCode;
	Prototype.GraphProperties = UsedGraphProperties;
	Prototype.Code = Module->PushUserString(MoveTemp(Code));

	if (!InArguments.IsEmpty())
	{
		checkf(InArguments.Num() < MIR::FInlineHLSL::MaxNumArguments, TEXT("Number of arguments for inline-HLSL out of bounds: %d was specified, but upper bound is %d"), InArguments.Num(), MIR::FInlineHLSL::MaxNumArguments);
		Prototype.NumArguments = InArguments.Num();
		FMemory::Memcpy(&Prototype.Arguments[0], InArguments.GetData(), sizeof(FValue*) * InArguments.Num());
	}

	return EmitPrototype(this, Prototype);
}

FValue* FEmitter::EmitInlineHLSL(const FMaterialExternalCodeDeclaration* InExternalCodeDeclaration, TConstArrayView<FValue*> InArguments, EValueFlags ValueFlags, EGraphProperties UsedGraphProperties)
{
	check(InExternalCodeDeclaration != nullptr);
	const FType* ReturnType = FType::FromMaterialValueType(InExternalCodeDeclaration->GetReturnTypeValue());

	MIR::FInlineHLSL Prototype = MakePrototype<MIR::FInlineHLSL>(ReturnType);
	Prototype.Flags = ValueFlags;
	Prototype.GraphProperties = UsedGraphProperties;
	Prototype.ExternalCodeDeclaration = InExternalCodeDeclaration;

	if (!InArguments.IsEmpty())
	{
		checkf(InArguments.Num() < MIR::FInlineHLSL::MaxNumArguments, TEXT("Number of arguments for inline-HLSL out of bounds: %d was specified, but upper bound is %d"), InArguments.Num(), MIR::FInlineHLSL::MaxNumArguments);
		Prototype.NumArguments = InArguments.Num();
		FMemory::Memcpy(&Prototype.Arguments[0], InArguments.GetData(), sizeof(FValue*) * InArguments.Num());
	}

	return EmitPrototype(this, Prototype);
}

const FType* FEmitter::TryGetCommonType(const FType* A, const FType* B)
{
	// Trivial case: types are equal
	if (A == B)
	{
		return A;
	}

	const FPrimitiveType* PrimitiveA = A->AsPrimitive();
	const FPrimitiveType* PrimitiveB = B->AsPrimitive();
	if (!PrimitiveA || !PrimitiveB)
	{
		return nullptr;
	}
	
	// If both A and B are matrices, their dimensions must match (equality check above didn't trigger).
	if (PrimitiveA->IsMatrix() || PrimitiveB->IsMatrix())
	{
		return nullptr;
	}

	// Neither A nor B are matrices, but single scalar or vector. Return the largest.
	check(PrimitiveA->NumColumns == 1 && PrimitiveB->NumColumns == 1);
	EScalarKind ScalarKind = FMath::Max(PrimitiveA->ScalarKind, PrimitiveB->ScalarKind);
	int32 NumRows = FMath::Max(PrimitiveA->NumRows, PrimitiveB->NumRows);
	return FPrimitiveType::Get(ScalarKind, NumRows, 1);
}

FValue* FEmitter::EmitPartialDerivative(FValue* Value, EDerivativeAxis Axis)
{
	// Any operation on poison arguments is a poison.
	if (Value->IsPoison())
	{
		return FPoison::Get();
	}

	// Differentiation is only valid on primitive types.
	const MIR::FPrimitiveType* ValuePrimitiveType = Value->Type->AsPrimitive();
	if (!ValuePrimitiveType || !ScalarKindIsAnyFloat(ValuePrimitiveType->ScalarKind))
	{
		Errorf(TEXT("Trying to differentiate a value of type `%s` is invalid. Expected a float type."), Value->Type->GetSpelling().GetData());
		return FPoison::Get();
	}

	// Make the hardware derivative instruction.
	FHardwarePartialDerivative HwDerivativeProto = MakePrototype<FHardwarePartialDerivative>(Value->Type);
	HwDerivativeProto.Arg = Value;
	HwDerivativeProto.Axis = Axis;
	FValue* HwDerivative = EmitPrototype(this, HwDerivativeProto);

	// Compute the analytical derivative for stages that don't support hardware derivatives.
	FValue* AnalyticalDerivative = EmitAnalyticalPartialDerivative(Value, Axis);

	// Emit the stage switch instruction so that hardware derivatives are used on stages
	// that support it and analytical deriatives in the other stages.
	FValue* StageValues[NumStages] = {};
	for (int i = 0; i < NumStages; ++i)
	{
		StageValues[i] = (i == Stage_Pixel) ? HwDerivative : AnalyticalDerivative;
	}
	return EmitStageSwitch(Value->Type, StageValues);
}

static FValue* DifferentiateExternalInput(FEmitter& Emitter, FExternalInput* ExternalInput, EDerivativeAxis Axis)
{
	// Texture coordinate external inputs have their own matching DDX/DDY inputs.
	if (IsExternalInputTexCoord(ExternalInput->Id))
	{
		int32 TexCoordIndex = ExternalInputToTexCoordIndex(ExternalInput->Id);

		EExternalInput PartialDerivativeExternalInput = (Axis == EDerivativeAxis::X) 
			? EExternalInput((int32)EExternalInput::TexCoord0_Ddx + TexCoordIndex)
			: EExternalInput((int32)EExternalInput::TexCoord0_Ddy + TexCoordIndex);

		return Emitter.EmitExternalInput(PartialDerivativeExternalInput);
	}

	// All other inputs are assumed constant.
	const MIR::FPrimitiveType* PrimType = static_cast<const MIR::FPrimitiveType*>(ExternalInput->Type);
	return Emitter.EmitConstruct(PrimType, Emitter.EmitConstantScalarZero(PrimType->ScalarKind));
}

static FValue* EmitDifferentialInlineHLSL(FEmitter& Emitter, const FPrimitiveType* PrimitiveType, FInlineHLSL* InlineHLSL, EDerivativeAxis Axis)
{
	if (InlineHLSL->ExternalCodeDeclaration)
	{
		if (InlineHLSL->ExternalCodeDeclaration->Derivative == EDerivativeStatus::Valid)
		{
			const TConstArrayView<FValue*> InlineHLSLArguments(InlineHLSL->Arguments, InlineHLSL->NumArguments);
			return Emitter.EmitInlineHLSL(InlineHLSL->ExternalCodeDeclaration, InlineHLSLArguments, Axis == EDerivativeAxis::X ? EValueFlags::DerivativeDDX : EValueFlags::DerivativeDDY);
		}
		else if (InlineHLSL->ExternalCodeDeclaration->Derivative == EDerivativeStatus::NotValid)
		{
			Emitter.Errorf(TEXT("External code declaration `%s` does not provide a valid derivative."), *InlineHLSL->ExternalCodeDeclaration->Name.ToString());
			return FPoison::Get();
		}
	}

	// If inline HLSL was dynamically generated and not provided from an external code declaration, simply return constant zero as no derivative is available.
	return Emitter.EmitConstruct(PrimitiveType, Emitter.EmitConstantScalarZero(PrimitiveType->ScalarKind));
}

static FValue* DifferentiateOperator(FEmitter& Emitter, FOperator* Op, EDerivativeAxis Axis)
{
	const MIR::FPrimitiveType* PrimType = static_cast<const MIR::FPrimitiveType*>(Op->Type);

	// Considering an operator acting on f(x), g(x) and h(x) arguments (e.g. "f(x) + g(x)"),
	// calculate base terms and 
	FValue* F = Op->AArg;
	FValue* G = Op->BArg;
	FValue* H = Op->CArg;
	FValue* dF = F && !F->Type->IsBoolean() ? Emitter.EmitAnalyticalPartialDerivative(F, Axis) : nullptr; // Note: select's first argument is a boolean, avoid making the derivative then
	FValue* dG = G ? Emitter.EmitAnalyticalPartialDerivative(G, Axis) : nullptr;
	FValue* dH = H ? Emitter.EmitAnalyticalPartialDerivative(H, Axis) : nullptr;

	// Convenience local functions as multiplications and division operations are common in derivatives.
	auto Zero = [&Emitter, PrimType] () { return Emitter.EmitConstantScalarZero(PrimType->ScalarKind); };
	auto One = [&Emitter, PrimType] () { return Emitter.EmitConstantScalarOne(PrimType->ScalarKind); };
	auto Constant = [&Emitter, PrimType] (TFloat FromFloat) { return Emitter.EmitConstantScalar(PrimType->ScalarKind, FromFloat); };
	auto Neg = [&Emitter] (FValue* A) { return Emitter.EmitOperator(UO_Negate, A); };
	auto Add = [&Emitter] (FValue* A, FValue* B) { return Emitter.EmitOperator(BO_Add, A, B); };
	auto Sub = [&Emitter] (FValue* A, FValue* B) { return Emitter.EmitOperator(BO_Subtract, A, B); };
	auto Mul = [&Emitter] (FValue* A, FValue* B) { return Emitter.EmitOperator(BO_Multiply, A, B); };
	auto Div = [&Emitter] (FValue* A, FValue* B) { return Emitter.EmitOperator(BO_Divide, A, B); };
	auto Sqrt = [&Emitter] (FValue* A) { return Emitter.EmitOperator(UO_Sqrt, A); };
	
	// Some constants
	constexpr TFloat Ln2 = 0.69314718055994530941723212145818;
	constexpr TFloat Ln10 = 2.3025850929940456840179914546844;
	
	switch (Op->Op)
	{
		// d/dx -f(x) = -f'(x)
		case UO_Negate:
			return Neg(dF);

		// d/dx |f(x)| = f(x) f'(x) / |f(x)|
		case UO_Abs:
			return Div(Mul(F, dF), Op);

		// d/dx arccos(f(x)) = -1 / sqrt(1 - f(x)^2) * f'(x)
		case UO_ACos:
			return Neg(Div(dF, Sqrt(Sub(One(), Mul(F, F)))));

		// d/dx arcsin(f(x)) = 1 / sqrt(1 - f(x)^2) * f'(x)
		case UO_ASin:
			return Div(dF, Sqrt(Sub(One(), Mul(F, F))));

		// d/dx arctan(f(x)) = 1 / (1 + f(x)^2) * f'(x)
		case UO_ATan:
			return Div(dF, Add(One(), Mul(F, F)));

		// d/dx cos(f(x)) = -sin(f(x)) * f'(x)
		case UO_Cos:
			return Neg(Mul(Emitter.EmitOperator(UO_Sin, F), dF));

		// d/dx e^f(x) = e^f(x) * f'(x)
		case UO_Exponential:
			return Mul(Op, dF);

		// d/dx 2^f(x) = ln(2) * 2^f(x) * f'(x)
		case UO_Exponential2:
			return Mul(Mul(Constant(Ln2), Op), dF);

		// d/dx frac(f(x)) = f'(x), since frac(x) = x - floor(x)
		case UO_Frac:
			return dF;

		// d/dx |f(x)| (length in vector case) = f(x) f'(x) / |f(x)|
		case UO_Length:
			return Div(Mul(F, dF), Op);

		// d/dx log(f(x)) = 1 / f(x) * f'(x)
		case UO_Logarithm:
			return Div(dF, F);

		// d/dx log2(f(x)) = 1 / (f(x) * ln(2)) * f'(x)
		case UO_Logarithm2:
			return Div(dF, Mul(F, Constant(Ln2)));

		// d/dx log10(f(x)) = 1 / (f(x) * ln(10)) * f'(x)
		case UO_Logarithm10:
			return Div(dF, Mul(F, Constant(Ln10)));

		// d/dx saturate(f(x)) = f'(x) if f(x) is inside (0-1) range, 0 otherwise
		case UO_Saturate:
			return Emitter.EmitOperator(TO_Select,
						Emitter.EmitOperator(BO_And,
							Emitter.EmitOperator(BO_LessThan, Zero(), F), // 0 < f(x)
							Emitter.EmitOperator(BO_LessThan, F, One())), // f(x) < 1
						dF, Zero());

		// d/dx sin(f(x)) = cos(f(x)) * f'(x)
		case UO_Sin:
			return Mul(Emitter.EmitOperator(UO_Cos, F), dF);

		// d/dx sqrt(f(x)) = 1 / (2 * sqrt(f(x))) * f'(x)
		case UO_Sqrt:
			return Div(dF, Mul(Emitter.EmitConstantScalar(PrimType->ScalarKind, 2), Sqrt(F)));

		// d/dx tan(f(x)) = 1 / cos^2(f(x)) * f'(x)
		case UO_Tan:
		{
			FValue* CosVal = Emitter.EmitOperator(UO_Cos, F);
			return Div(dF, Mul(CosVal, CosVal));
		}

		// These functions are piecewise constant, that is mostly constant with some
		// discontinuities. We assume they're always constant, as they're not differentiable
		// at the discontinuities.
		case UO_Ceil:
		case UO_Floor:
		case UO_Round:
		case UO_Truncate:
			return Zero();

		// d/dx (f(x) + g(x)) = f'(x) + g'(x)
		case BO_Add:
			return Add(dF, dG);

		// d/dx (f(x) - g(x)) = f'(x) - g'(x)
		case BO_Subtract:
			return Sub(dF, dG);

		// d/dx (f(x) * g(x)) = f'(x) * g(x) + f(x) * g'(x)
		case BO_Multiply:
			return Add(Mul(dF, G), Mul(F, dG));

		// d/dx (f(x) / g(x)) = (f'(x) * g(x) - f(x) * g'(x)) / g(x)^2
		case BO_Divide:
			return Div(Sub(Mul(dF, G), Mul(F, dG)), Mul(G, G));

		// fmod(f(x), g(x)) = f(x) - g(x) * floor(f(x) / g(x)).
		// Thus:
		//     d/dx fmod(f(x), g(x)) = f'(x) - g(x) * floor(f(x) / g(x))
		// since `floor` is piecewise constant.
		case BO_Fmod:
			return Sub(dF, Mul(dG, Emitter.EmitOperator(UO_Floor, Div(F, G))));

		// d/dx max(f(x), g(x)) = f'(x) if f(x) > g(x), else g'(x)
		case BO_Max:
			return Emitter.EmitOperator(TO_Select,
						Emitter.EmitOperator(BO_GreaterThan, F, G),
						dF,
						dG);

		// d/dx min(f(x), g(x)) = f'(x) if f(x) < g(x), else g'(x)
		case BO_Min:
			return Emitter.EmitOperator(TO_Select,
						Emitter.EmitOperator(BO_LessThan, F, G),
						dF,
						dG);

		// The multiplication rule applies for the dot product too.
		// d/dx (f(x) • g(x)) = f'(x) • g(x) + f(x) • g'(x)
		case BO_Dot:
			return Add(Emitter.EmitOperator(BO_Dot, dF, G), 
					   Emitter.EmitOperator(BO_Dot, F, dG));

		
		// The multiplication rule applies for the cross product too.
		// d/dx (f(x) × g(x)) = f'(x) × g(x) + f(x) × g'(x)
		case BO_Cross:
			return Add(Emitter.EmitOperator(BO_Cross, dF, G), 
					   Emitter.EmitOperator(BO_Cross, F, dG));

		// clamp(x, min, max) (F=x, min=G, max=H)
		// The derivative is defined when x is between min and max (f'(x)). At and outside
		// bounds, the clamp result is constant and thus the derivative is zero.
		case TO_Clamp:
			return Emitter.EmitOperator(TO_Select,
				Emitter.EmitOperator(BO_And,
					Emitter.EmitOperator(BO_LessThan, G, F),
					Emitter.EmitOperator(BO_LessThan, F, H)),
				dF, Zero());


		// lerp(a, b, t) = a + t * (b - a)
		// d/dx lerp(f(x), g(x), h(x)) = f'(x) + d/dx (h(x) * ((g(x) - f(x)))
		// d/dx (h(x) * ((g(x) - f(x))) = h'(x) * ((g(x) - f(x))) + h(x) * (g'(x) - f'(x))
		case TO_Lerp:
			return Add(dF, 
					   Add(Mul(dH, Sub(G, F)), 
						   Mul(H, Sub(dG, dF))));

		// d/dx select(cond, g(x), h(x)) ≈ select(cond, g'(x), h'(x))
		case TO_Select:
			return Emitter.EmitOperator(TO_Select, dG, dH);


		// smoothstep(f(x), g(x), h(x)) = 3 z^2 - 2 z^3  with z = saturate((h - f) / (g - f))
		case TO_Smoothstep:
		{
			FValue* Z  = Emitter.EmitOperator(UO_Saturate, Div(Sub(H, F), Sub(G, F)));
			FValue* dZ = Emitter.EmitAnalyticalPartialDerivative(Z, Axis);
			// d/dx 3 z(x)^2 - 2 z(x)^3 = 6 * z(x) * z'(x) - 6 * z(x)^2 * z'(x) = 6 * (z(x) - z(x)^2) * z'(x)
			return Mul(dZ, Mul(Constant(6), Sub(Z, Mul(Z, Z))));
		}

		default:
			UE_MIR_UNREACHABLE();
	}
}

FValue* FEmitter::EmitAnalyticalPartialDerivative(FValue* Value, EDerivativeAxis Axis)
{
	// Any operation on poison arguments is a poison.
	if (Value->IsPoison())
	{
		return FPoison::Get();
	}

	// Differentiation is only valid on primitive types.
	const MIR::FPrimitiveType* ValuePrimitiveType = Value->Type->AsPrimitive();
	if (!ValuePrimitiveType || !ScalarKindIsAnyFloat(ValuePrimitiveType->ScalarKind))
	{
		Errorf(TEXT("Trying to differentiate a value of type `%s` is invalid. Expected a float type."), Value->Type->GetSpelling().GetData());
		return FPoison::Get();
	}

	switch (Value->Kind)
	{
		case MIR::VK_ExternalInput:
			return DifferentiateExternalInput(*this, static_cast<FExternalInput*>(Value), Axis);

		case MIR::VK_Dimensional:
		{
			TConstArrayView<FValue*> ValueComponents = Value->As<FDimensional>()->GetComponents();
			FDimensional* Derivative = NewDimensionalValue(this, ValuePrimitiveType);
			TArrayView<FValue*> DerivativeComponents = Derivative->GetMutableComponents();
			for (int32 i = 0; i < ValueComponents.Num(); ++i)
			{
				DerivativeComponents[i] = EmitAnalyticalPartialDerivative(ValueComponents[i], Axis);
			}
			return Derivative;
		}

		case MIR::VK_Operator:
			return DifferentiateOperator(*this, static_cast<FOperator*>(Value), Axis);
		
		case MIR::VK_Branch:
		{
			FBranch* Branch = Value->As<FBranch>();
			return EmitBranch(Branch->ConditionArg,
				EmitAnalyticalPartialDerivative(Branch->TrueArg, Axis),
				EmitAnalyticalPartialDerivative(Branch->FalseArg, Axis));
		}

		case MIR::VK_Subscript:
		{
			FSubscript* Subscript = Value->As<FSubscript>();
			return EmitSubscript(EmitAnalyticalPartialDerivative(Subscript->Arg, Axis), Subscript->Index);
		}

		case MIR::VK_Cast:
		{
			FCast* Cast = Value->As<FCast>();
			return EmitConstruct(Cast->Type, EmitAnalyticalPartialDerivative(Cast->Arg, Axis));
		}

		// These values are uniform (constant), thus their value is always zero.
		case MIR::VK_Constant:
		case MIR::VK_UniformParameter:
		case MIR::VK_TextureRead:
			return EmitConstruct(ValuePrimitiveType, EmitConstantScalarZero(ValuePrimitiveType->ScalarKind));

		case MIR::VK_InlineHLSL:
		{
			FInlineHLSL* InlineHLSL = Value->As<FInlineHLSL>();
			return EmitDifferentialInlineHLSL(*this, ValuePrimitiveType, InlineHLSL, Axis);
		}

		default:
			UE_MIR_UNREACHABLE();
	}
}

const FType* FEmitter::GetCommonType(const FType* A, const FType* B)
{
	if (const FType* CommonType = TryGetCommonType(A, B))
	{
		return CommonType;
	}

	Errorf(TEXT("No common type between '%s' and '%s'."), A->GetSpelling().GetData(), B->GetSpelling().GetData());
	return nullptr;
}

void FEmitter::Error(FStringView Message)
{
	FMaterialIRModule::FError Error;
	Error.Expression = Expression;

	// Add the node type to the error message
	const int32 ChopCount = FCString::Strlen(TEXT("MaterialExpression"));
	const FString& ErrorClassName = Expression->GetClass()->GetName();
	
	Error.Message.Appendf(TEXT("(Node %s) %s"), *ErrorClassName + ChopCount, Message.GetData());
	
	Module->Errors.Push(Error);
	bCurrentExpressionHasErrors = true;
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

} // namespace MIR

#endif // #if WITH_EDITOR
