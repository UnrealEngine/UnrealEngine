// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MIR/MIRTypes.h"

#if WITH_EDITOR

namespace MIR
{

const TCHAR* TypeKindToString(ETypeKind Kind)
{
    #define CASE(Name) case ETypeKind::Name: return TEXT(#Name); 
    
	switch (Kind)
	{
		CASE(Poison)
		CASE(Void)
		CASE(Primitive)
		CASE(Aggregate)
		CASE(Tuple)
		CASE(UserType)
		CASE(Texture2D)
		CASE(TextureCube)
		CASE(Texture2DArray)
		CASE(TextureCubeArray)
		CASE(Texture3D)
		CASE(TextureExternal)
		CASE(SparseVolumeTexture)
		CASE(TextureCollection)
		CASE(ParameterCollection)
		CASE(SubstrateData)
		CASE(ToonProfileId)
		default: UE_MIR_UNREACHABLE();
	}
	
	#undef CASE
}

bool ScalarKindIsArithmetic(EScalarKind Kind)
{
	return Kind != EScalarKind::Boolean;
}

bool ScalarKindIsAnyFloat(EScalarKind Kind)
{
	return Kind == EScalarKind::Float || Kind == EScalarKind::Double;
}

const TCHAR* ScalarKindToString(EScalarKind Kind)
{
	switch (Kind)
	{
		case EScalarKind::Boolean: return TEXT("bool");
		case EScalarKind::Integer: return TEXT("int");
		case EScalarKind::Float: return TEXT("MaterialFloat");
		case EScalarKind::Double: return TEXT("FLWCScalar");
		default: UE_MIR_UNREACHABLE();
	}
}

FType FType::FromShaderType(const UE::Shader::FType& InShaderType)
{
	check(!InShaderType.IsStruct());
	check(!InShaderType.IsObject());

	switch (InShaderType.ValueType)
	{
		case UE::Shader::EValueType::Void:
			return FType::MakeVoid();

		case UE::Shader::EValueType::Float1:
		case UE::Shader::EValueType::Float2:
		case UE::Shader::EValueType::Float3:
		case UE::Shader::EValueType::Float4:
			return FType::MakeFloatVector((int)InShaderType.ValueType - (int)UE::Shader::EValueType::Float1 + 1);

		case UE::Shader::EValueType::Int1:
		case UE::Shader::EValueType::Int2:
		case UE::Shader::EValueType::Int3:
		case UE::Shader::EValueType::Int4:
			return FType::MakeIntVector((int)InShaderType.ValueType - (int)UE::Shader::EValueType::Int1 + 1);

		case UE::Shader::EValueType::Bool1:
		case UE::Shader::EValueType::Bool2:
		case UE::Shader::EValueType::Bool3:
		case UE::Shader::EValueType::Bool4:
			return FType::MakeBoolVector((int)InShaderType.ValueType - (int)UE::Shader::EValueType::Bool1 + 1);

		case UE::Shader::EValueType::Double1:
		case UE::Shader::EValueType::Double2:
		case UE::Shader::EValueType::Double3:
		case UE::Shader::EValueType::Double4:
			return FType::MakeDoubleVector((int)InShaderType.ValueType - (int)UE::Shader::EValueType::Double1 + 1);

		default:
			UE_MIR_UNREACHABLE();
	}
}

FType FType::FromMaterialParameterType(EMaterialParameterType Type)
{
	switch (Type)
	{
		case EMaterialParameterType::Scalar: return FType::MakeFloatScalar();
		case EMaterialParameterType::Vector: return FType::MakeFloatVector(4);
		case EMaterialParameterType::DoubleVector: return FType::MakeDoubleVector(4);
		case EMaterialParameterType::Texture: return FType::MakeTexture2D();
		case EMaterialParameterType::TextureCollection: return FType::MakeTextureCollection();
		case EMaterialParameterType::ParameterCollection: UE_MIR_TODO();
		case EMaterialParameterType::Font: UE_MIR_TODO();
		case EMaterialParameterType::SparseVolumeTexture: return FType::MakeSparseVolumeTexture();
		case EMaterialParameterType::StaticSwitch: return FType::MakeBoolScalar();
		case EMaterialParameterType::ToonProfile: return FType::MakeSubstrateToonProfileId();
		default: UE_MIR_UNREACHABLE();
	}
}

FType FType::MakePoison()
{
	return {};
}

FType FType::MakeVoid()
{
	FType Type{};
	Type.Kind = ETypeKind::Void;
	return Type;
}

FType FType::MakePrimitive(EScalarKind InScalarKind, int NumRows, int NumColumns, bool bIsDoubleInverseMatrix)
{
	check(NumRows >= 1 && NumRows <= 4);
	check(NumColumns >= 1 && NumColumns <= 4);
	check(!bIsDoubleInverseMatrix || (InScalarKind == EScalarKind::Double && NumRows == 4 && NumColumns == 4));
	
	FType Type{};
	Type.Kind = ETypeKind::Primitive;
	Type.Primitive.ScalarKind = InScalarKind;
	Type.Primitive.NumRows = NumRows;
	Type.Primitive.NumColumns = NumColumns;
	Type.Primitive.bIsLWCInverseMatrix = bIsDoubleInverseMatrix;

	return Type;
}

FType FType::MakeAggregate(const FAggregate* InAggregate)
{
	checkf(InAggregate && InAggregate->NumLeafComponents >= InAggregate->Attributes.Num(), TEXT("Aggregates must be made with FAggregate::Declare()."));

	FType Type{};
	Type.Kind = ETypeKind::Aggregate;
	Type.Aggregate = InAggregate;
	return Type;
}

FType FType::MakeTuple(const FTupleType* InTupleType)
{
	check(InTupleType);

	FType Type{};
	Type.Kind = ETypeKind::Tuple;
	Type.Tuple = InTupleType;
	return Type;
}

FType FType::MakeUserType(const FUserType* InUserType)
{
	check(InUserType);

	FType Type{};
	Type.Kind = ETypeKind::UserType;
	Type.UserType = InUserType;
	return Type;
}

FType FType::MakeParameterCollection()
{
	FType Type{};
	Type.Kind = ETypeKind::ParameterCollection;
	return Type;
}

FType FType::MakeTexture2D()
{
	FType Type{};
	Type.Kind = ETypeKind::Texture2D;
	return Type;
}

FType FType::MakeTextureCube()
{
	FType Type{};
	Type.Kind = ETypeKind::TextureCube;
	return Type;
}

FType FType::MakeTexture2DArray()
{
	FType Type{};
	Type.Kind = ETypeKind::Texture2DArray;
	return Type;
}

FType FType::MakeTextureCubeArray()
{
	FType Type{};
	Type.Kind = ETypeKind::TextureCubeArray;
	return Type;
}

FType FType::MakeTexture3D()
{
	FType Type{};
	Type.Kind = ETypeKind::Texture3D;
	return Type;
}

FType FType::MakeTextureExternal()
{
	FType Type{};
	Type.Kind = ETypeKind::TextureExternal;
	return Type;
}

FType FType::MakeSparseVolumeTexture()
{
	FType Type{};
	Type.Kind = ETypeKind::SparseVolumeTexture;
	return Type;
}

FType FType::MakeTextureCollection()
{
	FType Type{};
	Type.Kind = ETypeKind::TextureCollection;
	return Type;
}

FType FType::MakeSubstrateToonProfileId()
{
	FType Type{};
	Type.Kind = ETypeKind::ToonProfileId;
	Type.Primitive.ScalarKind = EScalarKind::Float;
	Type.Primitive.NumColumns = 1;
	Type.Primitive.NumRows = 1;
	return Type;
}

FType FType::MakeSubstrateData()
{
	FType Type{};
	Type.Kind = ETypeKind::SubstrateData;
	return Type;
}

FString FType::GetSpelling() const
{
	if (AsPrimitive())
	{
		FString Spelling;
		switch (Primitive.ScalarKind)
		{
			case EScalarKind::Boolean:Spelling.Append(TEXT("bool")); break;
			case EScalarKind::Integer: Spelling.Append(TEXT("int")); break;
			case EScalarKind::Float: Spelling.Append(TEXT("float")); break;
			case EScalarKind::Double:
				if (Primitive.IsScalar())
				{
					Spelling.Append(TEXT("FWSScalar"));
				}
				else if (Primitive.IsRowVector())
				{
					Spelling.Appendf(TEXT("FWSVector%d"), Primitive.NumColumns);
				}
				else if (Primitive.bIsLWCInverseMatrix)
				{
					Spelling.Append(TEXT("FWSInverseMatrix"));
				}
				else
				{
					Spelling.Append(TEXT("FWSMatrix"));
				}
				return Spelling;
			default: UE_MIR_UNREACHABLE();
		}
		if (Primitive.IsScalar())
		{
			// append nothing
		}
		else if (Primitive.IsRowVector())
		{
			Spelling.Appendf(TEXT("%d"), Primitive.NumColumns);
		}
		else
		{
			Spelling.Appendf(TEXT("%dx%d"), Primitive.NumRows, Primitive.NumColumns);
		}
		return Spelling;
	}
	else if (const FAggregate* TypeAggregate = AsAggregate())
	{
		return TypeAggregate->Name.ToString();
	}
	else if (const FTupleType* TupleType = AsTuple())
	{
		FString Spelling = TEXT("tuple<");
		for (int32 Index = 0; Index < TupleType->Elements.Num(); ++Index)
		{
			if (Index > 0)
			{
				Spelling.Append(TEXT(", "));
			}
			Spelling.Append(TupleType->Elements[Index].GetSpelling());
		}
		Spelling.AppendChar(TEXT('>'));
		return Spelling;
	}
	else if (const FUserType* UserTypeDescriptor = AsUserType())
	{
		return UserTypeDescriptor->GetSpelling();
	}

	return TypeKindToString(Kind);
}

int32 FType::GetNumComponents() const
{
	if (IsPrimitive())
	{
		return Primitive.NumComponents();
	}
	else if (const FAggregate* TypeAggregate = AsAggregate())
	{
		return TypeAggregate->Attributes.Num();
	}
	else if (const FTupleType* TupleType = AsTuple())
	{
		return TupleType->Elements.Num();
	}
	return 0;
}

// Returns the number of leaf components a component of the given type contributes to the aggregate or tuple holding it:
// its own leaf components if it is an aggregate or a tuple itself, and one otherwise.
static int32 GetNumLeafComponentsInComponent(FType ComponentType)
{
	return ComponentType.IsCompound() ? ComponentType.GetNumLeafComponents() : 1;
}

int32 FType::GetNumLeafComponents() const
{
	if (const FAggregate* TypeAggregate = AsAggregate())
	{
		return FMath::Max(TypeAggregate->NumLeafComponents, 1);
	}
	if (const FTupleType* TupleType = AsTuple())
	{
		return FMath::Max(TupleType->NumLeafComponents, 1);
	}
	return FMath::Max(GetNumComponents(), 1);
}

FType FType::GetComponentType(int32 ComponentIndex) const
{
	if (const FAggregate* TypeAggregate = AsAggregate())
	{
		return TypeAggregate->Attributes[ComponentIndex].Type;
	}
	const FTupleType* TupleType = AsTuple();
	check(TupleType);
	return TupleType->Elements[ComponentIndex];
}

int32 FType::GetFirstLeafComponentIn(int32 ComponentIndex) const
{
	if (const FAggregate* TypeAggregate = AsAggregate())
	{
		return TypeAggregate->GetAttributeFirstLeafComponent(ComponentIndex);
	}
	if (const FTupleType* TupleType = AsTuple())
	{
		return TupleType->GetElementFirstLeafComponent(ComponentIndex);
	}
	return ComponentIndex;
}

int32 FType::GetNumLeafComponentsIn(int32 ComponentIndex) const
{
	if (const FAggregate* TypeAggregate = AsAggregate())
	{
		return TypeAggregate->GetAttributeNumLeafComponents(ComponentIndex);
	}
	if (const FTupleType* TupleType = AsTuple())
	{
		return TupleType->GetElementNumLeafComponents(ComponentIndex);
	}
	return 1;
}

FType FPrimitive::ToScalarKind(EScalarKind InScalarKind) const
{
	return FType::MakePrimitive(InScalarKind, NumRows, NumColumns);
}

FType FPrimitive::ToScalar() const
{
	return FType::MakeScalar(ScalarKind);
}

FType FPrimitive::ToVector(int InNumColumns) const
{
	return FType::MakeVector(ScalarKind, InNumColumns);
}

UE::Shader::EValueType FType::ToValueType() const
{
	using namespace UE::Shader;

	switch (Kind)
	{
		case ETypeKind::ToonProfileId: // ToonProfileId is a scalar float primitive.
		case ETypeKind::Primitive:
			if (Primitive.IsMatrix())
			{
				if (Primitive.NumRows == 4 && Primitive.NumColumns == 4)
				{
					if (Primitive.ScalarKind == EScalarKind::Float)
					{
						return EValueType::Float4x4;
					}
					else if (Primitive.ScalarKind == EScalarKind::Double)
					{
						return Primitive.bIsLWCInverseMatrix ? EValueType::DoubleInverse4x4 : EValueType::Double4x4;
					}
					else
					{
						return EValueType::Numeric4x4;
					}
				}

				return EValueType::Any;
			}

			check(Primitive.NumRows < 4 && Primitive.NumColumns <= 4);

			switch (Primitive.ScalarKind)
			{
				case EScalarKind::Boolean: return (EValueType)((int)EValueType::Bool1 + Primitive.NumColumns - 1);
				case EScalarKind::Integer: 	return (EValueType)((int)EValueType::Int1 + Primitive.NumColumns - 1);
				case EScalarKind::Float: return (EValueType)((int)EValueType::Float1 + Primitive.NumColumns - 1);
				case EScalarKind::Double:	return (EValueType)((int)EValueType::Double1 + Primitive.NumColumns - 1);
				default: UE_MIR_UNREACHABLE();
			}

		case ETypeKind::Aggregate:
		case ETypeKind::Tuple:
			return EValueType::Struct;

		default:
			return EValueType::Object;
	}
}

bool FType::operator==(FType Other) const
{
	if (Kind != Other.Kind)
	{
		return false;
	}
	switch (Kind)
	{
		case ETypeKind::ToonProfileId: // ToonProfileId is a scalar float primitive.
		case ETypeKind::Primitive: 
			return Primitive == Other.Primitive;
		case ETypeKind::Aggregate: 
			return Aggregate == Other.Aggregate;
		case ETypeKind::Tuple:
			return Tuple == Other.Tuple;
		case ETypeKind::UserType:
			return UserType == Other.UserType;
		default: return true;
	}
}

uint32 GetTypeHash(const FType& T)
{
	uint32 Hash = ::GetTypeHash((uint32)T.Kind);
	if (T.Kind == ETypeKind::Primitive || T.Kind == ETypeKind::ToonProfileId) // ToonProfileId is a scalar float primitive.
	{
		static_assert(sizeof(FPrimitive) == sizeof(uint32));
		union
		{
			FPrimitive Primitive;
			uint32     Uint;
		} Test;
		Test.Primitive = T.Primitive;
		Hash = HashCombine(Hash,::GetTypeHash(Test.Uint));
	}
	else if (T.Kind == ETypeKind::Aggregate)
	{
		Hash = HashCombine(Hash, ::GetTypeHash(T.Aggregate));
	}
	else if (T.Kind == ETypeKind::Tuple)
	{
		Hash = HashCombine(Hash, ::GetTypeHash(T.Tuple));
	}
	else if (T.Kind == ETypeKind::UserType)
	{
		Hash = HashCombine(Hash, ::GetTypeHash(T.UserType));
	}
	return Hash;
}

FAggregate FAggregate::Declare(FName Name, TArrayView<FAggregateAttribute> Attributes, FAggregateConstructor Constructor)
{
	FAggregate Aggregate{ .Name = Name, .Attributes = Attributes, .Constructor = Constructor };
	Aggregate.Validate();

	for (int32 AttributeIndex = 0; AttributeIndex < Attributes.Num(); ++AttributeIndex)
	{
		Attributes[AttributeIndex].FirstLeafComponent = Aggregate.NumLeafComponents;
		// Saturates rather than overflowing: an aggregate this large can't be used anyway (see MaxLeafComponentsPerValue).
		Aggregate.NumLeafComponents = int32(FMath::Min<int64>(int64(Aggregate.NumLeafComponents) + Aggregate.GetAttributeNumLeafComponents(AttributeIndex), MAX_int32));
	}
	return Aggregate;
}

int32 FAggregate::GetAttributeNumLeafComponents(int32 AttributeIndex) const
{
	return GetNumLeafComponentsInComponent(Attributes[AttributeIndex].Type);
}

int32 FTupleType::GetElementNumLeafComponents(int32 ElementIndex) const
{
	return GetNumLeafComponentsInComponent(Elements[ElementIndex]);
}

void FAggregate::Validate() const
{
	for (const FAggregateAttribute& Attribute : Attributes)
	{
		checkf(Attribute.Type.IsPrimitive() || Attribute.Type.IsSubstrateData() || Attribute.Type.AsAggregate(),
			TEXT("Attribute '%s' of aggregate '%s' has unsupported type '%s'."), *Attribute.Name.ToString(), *Name.ToString(), *Attribute.Type.GetSpelling());
		checkf(!EnumHasAllFlags(Attribute.Flags, EAggregateAttributeFlags::HalfPrecision | EAggregateAttributeFlags::FullPrecision),
			TEXT("Attribute '%s' of aggregate '%s' cannot be both half and full precision."), *Attribute.Name.ToString(), *Name.ToString());
	}
}

int32 FAggregate::FindAttributeIndex(FName AttributeName) const
{
	return Attributes.IndexOfByPredicate([AttributeName](const FAggregateAttribute& Attribute)
	{
		return Attribute.Name.IsEqual(AttributeName, ENameCase::CaseSensitive);
	});
}

} // namespace MIR

#endif // #if WITH_EDITOR
