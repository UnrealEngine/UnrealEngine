/// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Materials/MaterialIRCommon.h"
#include "Shader/ShaderTypes.h"
#include "MaterialValueType.h"
#include "MaterialTypes.h"

#if WITH_EDITOR

namespace UE::MIR
{

enum ETypeKind
{
	TypeKind_Poison,
	TypeKind_Void,
	TypeKind_Primitive,
	TypeKind_Object,
};

enum EObjectKind 
{
	ObjectKind_Texture2D,
};

const TCHAR* TypeKindToString(ETypeKind Kind);

struct FType
{
	/// Identifies what derived type this is.
	ETypeKind Kind;

	/// Returns the type matching specified UE::Shader::FType.
	static FTypePtr FromShaderType(const UE::Shader::FType& InShaderType);
	
	/// Returns the type matching specified EMaterialValueType.
	static FTypePtr FromMaterialValueType(EMaterialValueType Type);

	/// Returns the type matching specified EMaterialParameterType.
	static FTypePtr FromMaterialParameterType(EMaterialParameterType Type);

	/// Returns the `void` type.
	static FTypePtr GetVoid();

	/// Returns the `void` type.
	static FTypePtr GetPoison();

	/// Returns whether this is the poison type.
	bool IsPoison() const;

	/// Returns whether this is a boolean primitive type (of any dimension).
	bool IsBoolean() const;
	
	/// Returns whether this is an integer primitive type (of any dimension).
	bool IsInteger() const;

	/// Returns whether this type is a `bool` scalar.
	bool IsBoolScalar() const;

	/// Returns whether this type is of a specific object kind.
	bool IsObjectOfKind(EObjectKind ObjectKind) const;

	/// Returns whether this type is a texture.
	bool IsTexture() const;

	/// Returns this type upcast this type to PrimitiveType if it is one, otherwise nullptr.
	FPrimitiveTypePtr AsPrimitive() const;

	/// Returns this type upcast this type to PrimitiveType if it's a scalar, otherwise nullptr.
	FPrimitiveTypePtr AsScalar() const;

	/// Returns this type upcast this type to PrimitiveType if it's a vector, otherwise nullptr.
	FPrimitiveTypePtr AsVector() const;

	/// Returns this type upcast this type to PrimitiveType if it's a matrix, otherwise nullptr.
	FPrimitiveTypePtr AsMatrix() const;

	/// Returns the this type name spelling (e.g. float4x4).
	FStringView GetSpelling() const;
	
	/// Returns this type cast as a FObjectPtr if it is one, otherwise nullptr.
	FObjectTypePtr AsObject() const;

	/// Converts this type to a UE::Shader::EValueType.
	UE::Shader::EValueType ToValueType() const;
};

/// Primitive types of a single scalar.
/// Note: These are listed in precision order. Converting one to the other is then simply performed taking the max EScalarKind.
enum EScalarKind
{
	ScalarKind_Bool,
	ScalarKind_Int,
	ScalarKind_Float,
};

/// Returns whether the specified scalar kind supports arithmetic operators (plus, minus, etc).
bool ScalarKindIsArithmetic(EScalarKind Kind);

/// Returns whether the specified scalar kind is a floating point type (float, double, etc).
bool ScalarKindIsAnyFloat(EScalarKind Kind);

/// Returns the string representation of specified scalar kind.
const TCHAR* ScalarKindToString(EScalarKind Kind);

/// Represents the type of scalars, vectors and matrices. It indicates what kind of scalar
/// data type it has and type dimensions (rows and columns).
struct FPrimitiveType : FType
{
	/// String representation of this type (e.g. 'float3', "bool4x2")
	FStringView Spelling;

	/// Scalar data type kind.
	EScalarKind ScalarKind;

	/// Number of rows.
	int NumRows;
	
	/// Number of columns (rows > 1 and columns == 1, this is a vector).
	int NumColumns;

	static FPrimitiveTypePtr GetBool1();
	static FPrimitiveTypePtr GetInt1();
	static FPrimitiveTypePtr GetFloat1();
	static FPrimitiveTypePtr GetFloat2();
	static FPrimitiveTypePtr GetFloat3();
	static FPrimitiveTypePtr GetFloat4();

	static FPrimitiveTypePtr GetScalar(EScalarKind InScalarKind);
	static FPrimitiveTypePtr GetVector(EScalarKind InScalarKind, int NumRows);
	static FPrimitiveTypePtr GetMatrix(EScalarKind InScalarKind, int NumColumns, int NumRows);
	static FPrimitiveTypePtr Get(EScalarKind InScalarKind, int NumRows, int NumColumns);

	int  GetNumComponents() const { return NumRows * NumColumns; }
	bool IsScalar() const { return GetNumComponents() == 1; }
	bool IsVector() const { return NumRows > 1 && NumColumns == 1; }
	bool IsMatrix() const { return NumRows > 1 && NumColumns > 1; }
	FPrimitiveTypePtr ToScalar() const;
};

struct FObjectType : FType
{
	EObjectKind ObjectKind;

	static FTypePtr GetTexture2D();
};

} // namespace UE::MIR

#endif // #if WITH_EDITOR
