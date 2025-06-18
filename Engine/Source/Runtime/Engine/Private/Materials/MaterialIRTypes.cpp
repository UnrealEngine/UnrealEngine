// Copyright Epic Games, Inc. All Rights Reserved.

#include "Materials/MaterialIRTypes.h"
#include "Materials/MaterialAggregate.h"

#if WITH_EDITOR

namespace MIR
{

const TCHAR* TypeKindToString(ETypeKind Kind)
{
	switch (Kind)
	{
		case ETypeKind::Poison: return TEXT("Poison");
		case ETypeKind::Void: return TEXT("Void");
		case ETypeKind::Primitive: return TEXT("Primitive");
		case ETypeKind::Aggregate: return TEXT("Aggregate");
		case ETypeKind::ParameterCollection: return TEXT("ParameterCollection");
		case ETypeKind::Texture2D: return TEXT("Texture2D");
		case ETypeKind::SubstrateData: return TEXT("SubstrateData");
		case ETypeKind::VTPageTableResult: return TEXT("VTPageTableResult");
		default: UE_MIR_UNREACHABLE();
	}
}

bool ScalarKindIsArithmetic(EScalarKind Kind)
{
	return Kind != EScalarKind::Bool;
}

bool ScalarKindIsAnyFloat(EScalarKind Kind)
{
	return Kind == EScalarKind::Float || Kind == EScalarKind::Double;
}

const TCHAR* ScalarKindToString(EScalarKind Kind)
{
	switch (Kind)
	{
		case EScalarKind::Bool: return TEXT("bool");
		case EScalarKind::Int: return TEXT("int");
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
			return FType::MakeVector(EScalarKind::Float, (int)InShaderType.ValueType - (int)UE::Shader::EValueType::Float1 + 1);

		case UE::Shader::EValueType::Int1:
		case UE::Shader::EValueType::Int2:
		case UE::Shader::EValueType::Int3:
		case UE::Shader::EValueType::Int4:
			return FType::MakeVector(EScalarKind::Int, (int)InShaderType.ValueType - (int)UE::Shader::EValueType::Int1 + 1);

		case UE::Shader::EValueType::Bool1:
		case UE::Shader::EValueType::Bool2:
		case UE::Shader::EValueType::Bool3:
		case UE::Shader::EValueType::Bool4:
			return FType::MakeVector(EScalarKind::Bool, (int)InShaderType.ValueType - (int)UE::Shader::EValueType::Bool1 + 1);

		case UE::Shader::EValueType::Double1:
		case UE::Shader::EValueType::Double2:
		case UE::Shader::EValueType::Double3:
		case UE::Shader::EValueType::Double4:
			return FType::MakeVector(EScalarKind::Double, (int)InShaderType.ValueType - (int)UE::Shader::EValueType::Double1 + 1);

		default:
			UE_MIR_UNREACHABLE();
	}
}

FType FType::FromMaterialValueType(EMaterialValueType Type)
{
	switch (Type)
	{
		case MCT_VoidStatement:
			return FType::MakeVoid();

		case MCT_Float1:
			return FType::MakeVector(EScalarKind::Float, 1);
		case MCT_Float2:
			return FType::MakeVector(EScalarKind::Float, 2);
		case MCT_Float3:
			return FType::MakeVector(EScalarKind::Float, 3);
		case MCT_Float4:
			return FType::MakeVector(EScalarKind::Float, 4);

		case MCT_Float:
			return FType::MakeVector(EScalarKind::Float, 4);

		case MCT_Texture2D:
			return FType::MakeTexture2D();

		case MCT_StaticBool:
			return FType::MakeVector(EScalarKind::Bool, 1);

		case MCT_UInt1:
			return FType::MakeVector(EScalarKind::Int, 1);
		case MCT_UInt2:
			return FType::MakeVector(EScalarKind::Int, 2);
		case MCT_UInt3:
			return FType::MakeVector(EScalarKind::Int, 3);
		case MCT_UInt4:
			return FType::MakeVector(EScalarKind::Int, 4);

		case MCT_Bool:
			return FType::MakeVector(EScalarKind::Bool, 1);

		case MCT_LWCScalar:
			return FType::MakeVector(EScalarKind::Double, 1);
		case MCT_LWCVector2:
			return FType::MakeVector(EScalarKind::Double, 2);
		case MCT_LWCVector3:
			return FType::MakeVector(EScalarKind::Double, 3);
		case MCT_LWCVector4:
			return FType::MakeVector(EScalarKind::Double, 4);

		default:
			UE_MIR_UNREACHABLE();
	}
}

FType FType::FromMaterialParameterType(EMaterialParameterType Type)
{
	switch (Type)
	{
		case EMaterialParameterType::Scalar: return FType::MakeFloat();
		case EMaterialParameterType::Vector: return FType::MakeFloat(4);
		case EMaterialParameterType::DoubleVector: UE_MIR_TODO();
		case EMaterialParameterType::Texture: return FType::MakeTexture2D();
		case EMaterialParameterType::TextureCollection: UE_MIR_TODO();
		case EMaterialParameterType::ParameterCollection: UE_MIR_TODO();
		case EMaterialParameterType::Font: UE_MIR_TODO();
		case EMaterialParameterType::RuntimeVirtualTexture: UE_MIR_TODO();
		case EMaterialParameterType::SparseVolumeTexture: UE_MIR_TODO();
		case EMaterialParameterType::StaticSwitch: return FType::MakeBool();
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

FType FType::MakeBool(int NumRows, int NumColumns)
{
	return MakePrimitive(EScalarKind::Bool, NumRows, NumColumns);
}

FType FType::MakeInt(int NumRows, int NumColumns)
{
	return MakePrimitive(EScalarKind::Int, NumRows, NumColumns);
}

FType FType::MakeFloat(int NumRows, int NumColumns)
{
	return MakePrimitive(EScalarKind::Float, NumRows, NumColumns);
}

FType FType::MakeDouble(int NumRows, int NumColumns)
{
	return MakePrimitive(EScalarKind::Double, NumRows, NumColumns);
}

FType FType::MakeScalar(EScalarKind InScalarKind)
{
	return MakePrimitive(InScalarKind, 1, 1);
}

FType FType::MakeVector(EScalarKind InScalarKind, int NumRows)
{
	return MakePrimitive(InScalarKind, NumRows, 1);
}

FType FType::MakePrimitive(EScalarKind InScalarKind, int NumRows, int NumColumns, bool bIsLWCInverseMatrix)
{
	check(NumRows >= 1 && NumRows <= 4);
	check(NumColumns >= 1 && NumColumns <= 4);

	// LWC inverse matrix flag only supported for EScalarKind::LWC and 4x4 dimensions.
	check(!bIsLWCInverseMatrix || (InScalarKind == EScalarKind::Double && NumRows == 4 && NumColumns == 4));
	
	FType Type{};
	Type.Kind = ETypeKind::Primitive;
	Type.Primitive.ScalarKind = InScalarKind;
	Type.Primitive.NumRows = NumRows;
	Type.Primitive.NumColumns = NumColumns;
	Type.Primitive.bIsLWCInverseMatrix = bIsLWCInverseMatrix;
	return Type;
}

FType FType::MakeAggregate(const UMaterialAggregate* InAggregate)
{
	FType Type{};
	Type.Kind = ETypeKind::Aggregate;
	Type.Aggregate = InAggregate;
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

FType FType::MakeSubstrateData()
{
	FType Type{};
	Type.Kind = ETypeKind::SubstrateData;
	return Type;
}

FType FType::MakeVTPageTableResult()
{
	FType Type{};
	Type.Kind = ETypeKind::VTPageTableResult;
	return Type;}

FString FType::GetSpelling() const
{
	if (AsPrimitive())
	{
		FString Spelling;
		switch (Primitive.ScalarKind)
		{
			case EScalarKind::Bool:Spelling.Append(TEXT("bool")); break;
			case EScalarKind::Int: Spelling.Append(TEXT("int")); break;
			case EScalarKind::Float: Spelling.Append(TEXT("float")); break;
			case EScalarKind::Double:
				if (Primitive.IsScalar())
				{
					Spelling.Append(TEXT("FWSScalar"));
				}
				else if (Primitive.IsVector())
				{
					Spelling.Appendf(TEXT("FWSVector%d"), Primitive.NumRows);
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
		else if (Primitive.IsVector())
		{
			Spelling.Appendf(TEXT("%d"), Primitive.NumRows);
		}
		else
		{
			Spelling.Appendf(TEXT("%dx%d"), Primitive.NumRows, Primitive.NumColumns);
		}
		return Spelling;
	}
	else if (const UMaterialAggregate* MatAggregate = AsAggregate())
	{
		return MatAggregate->GetName();
	}

	return TypeKindToString(Kind);
}

FType FPrimitive::ToScalarKind(EScalarKind InScalarKind) const
{
	return FType::MakePrimitive(InScalarKind, NumRows, NumColumns);
}

FType FPrimitive::ToScalar() const
{
	return FType::MakeScalar(ScalarKind);
}

FType FPrimitive::ToVector(int InNumRows) const
{
	return FType::MakeVector(ScalarKind, InNumRows);
}

UE::Shader::EValueType FType::ToValueType() const
{
	using namespace UE::Shader;

	if (AsPrimitive())
	{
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

		check(Primitive.NumColumns == 1 && Primitive.NumRows <= 4);

		switch (Primitive.ScalarKind)
		{
			case EScalarKind::Bool: return (EValueType)((int)EValueType::Bool1 + Primitive.NumRows - 1);
			case EScalarKind::Int: 	return (EValueType)((int)EValueType::Int1 + Primitive.NumRows - 1);
			case EScalarKind::Float: return (EValueType)((int)EValueType::Float1 + Primitive.NumRows - 1);
			case EScalarKind::Double:	return (EValueType)((int)EValueType::Double1 + Primitive.NumRows - 1);
			default: UE_MIR_UNREACHABLE();
		}
	}
	else if (Is(ETypeKind::Aggregate))
	{
		return EValueType::Struct;
	}
	else
	{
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
		case ETypeKind::Primitive: return Primitive == Other.Primitive;
		case ETypeKind::Aggregate: return Aggregate == Other.Aggregate;
		default: return true;
	}
}

} // namespace MIR

#endif // #if WITH_EDITOR
