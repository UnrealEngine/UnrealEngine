// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Compiler/EffectSet.h"
#include "NessCtti.h"
#include "QueryEngine/QueryContext.h"

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Misc/VerseTypeConstraintFlags.h"

#include "uLang/Common/Text/UTF8String.h"

// As ETypeKind of the legacy compiler, in its order. TypeType is its Type, a name the reflection macro cannot take.
// Alias is not one of its kinds: it is of FAliasType, which is not a normal type (CAliasType).
enum class ETypeKind : uint8
{
	Unknown,
	False,
	True,
	Void,
	Any,
	Comparable,
	Logic,
	Int,
	Rational,
	Float,
	Char8,
	Char32,
	Path,
	Range,
	TypeType,
	Class,
	Module,
	Enumeration,
	Array,
	Generator,
	Map,
	Pointer,
	Reference,
	Option,
	Tuple,
	Function,
	Variable,
	Named,
	Persistable,
	Union,
	Object,
	Alias,
};
NESS_REFLECT_ENUM(, ETypeKind, Unknown, False, True, Void, Any, Comparable, Logic, Int, Rational, Float, Char8, Char32, Path, Range, TypeType, Class, Module, Enumeration, Array, Generator, Map, Pointer, Reference, Option, Tuple, Function, Variable, Named, Persistable, Union, Object, Alias);

namespace Verse
{
NESS_REFLECT_ENUM(Verse, ETypeConstraintFlags, None, Castable, Concrete, All);
}

// As ETypeStringFlag of the legacy compiler
enum class ETypeStringFlag : uint8
{
	Simple,
	Qualified,
};

// One end of the range of an int type
struct FIntBound
{
	// If not, there is no bound at this end
	bool bFinite = false;

	// Inclusive. Zero if not finite.
	int64 Value = 0;
};
NESS_REFLECT_STRUCT(, FIntBound, void, bFinite, Value);

// A type: the base of the struct of each kind, and by itself a type that its kind alone says.
// Its handle is its identity, as the pointer is in the legacy compiler. Make one with the query of the kind (DESIGN.md 1.3).
struct FType
{
	ETypeKind Kind = ETypeKind::Unknown;

	template <typename T>
	bool IsA() const { return Kind == T::StaticKind; }

	// Null if it is not a T
	template <typename T>
	const T* As() const { return IsA<T>() ? static_cast<const T*>(this) : nullptr; }
};
NESS_REFLECT_STRUCT(, FType, void, Kind);

struct FTypeList
{
	// Types in order
	TArray<TQueryHandle<FType>> Types;
};
NESS_REFLECT_STRUCT(, FTypeList, void, Types);

// Ness reflection has no base structs, so each derived struct lists Kind with its own members.

// As CIntType of the legacy compiler
struct FIntType : FType
{
	using Super = FType;

	static constexpr ETypeKind StaticKind = ETypeKind::Int;

	FIntType() { Kind = StaticKind; }

	FIntBound Min;
	FIntBound Max;
};
NESS_REFLECT_STRUCT(, FIntType, void, Kind, Min, Max);

// As CFloatType of the legacy compiler
struct FFloatType : FType
{
	using Super = FType;

	static constexpr ETypeKind StaticKind = ETypeKind::Float;

	FFloatType() { Kind = StaticKind; }

	// Inclusive. `float` is negative infinity to NaN, as in the legacy compiler.
	double Min = 0.0;
	double Max = 0.0;
};
NESS_REFLECT_STRUCT(, FFloatType, void, Kind, Min, Max);

// As CTypeType of the legacy compiler: the types from NegativeType to PositiveType that satisfy Constraints
struct FTypeType : FType
{
	using Super = FType;

	static constexpr ETypeKind StaticKind = ETypeKind::TypeType;

	FTypeType() { Kind = StaticKind; }

	TQueryHandle<FType> NegativeType;
	TQueryHandle<FType> PositiveType;
	Verse::ETypeConstraintFlags Constraints = Verse::ETypeConstraintFlags::None;
};
NESS_REFLECT_STRUCT(, FTypeType, void, Kind, NegativeType, PositiveType, Constraints);

// As CArrayType of the legacy compiler
struct FArrayType : FType
{
	using Super = FType;

	static constexpr ETypeKind StaticKind = ETypeKind::Array;

	FArrayType() { Kind = StaticKind; }

	TQueryHandle<FType> InnerType;
};
NESS_REFLECT_STRUCT(, FArrayType, void, Kind, InnerType);

// As CGeneratorType of the legacy compiler
struct FGeneratorType : FType
{
	using Super = FType;

	static constexpr ETypeKind StaticKind = ETypeKind::Generator;

	FGeneratorType() { Kind = StaticKind; }

	TQueryHandle<FType> InnerType;
};
NESS_REFLECT_STRUCT(, FGeneratorType, void, Kind, InnerType);

// As CMapType of the legacy compiler
struct FMapType : FType
{
	using Super = FType;

	static constexpr ETypeKind StaticKind = ETypeKind::Map;

	FMapType() { Kind = StaticKind; }

	TQueryHandle<FType> KeyType;
	TQueryHandle<FType> ValueType;
	bool bWeak = false;
};
NESS_REFLECT_STRUCT(, FMapType, void, Kind, KeyType, ValueType, bWeak);

// As CPointerType of the legacy compiler: the type of a `var`
struct FPointerType : FType
{
	using Super = FType;

	static constexpr ETypeKind StaticKind = ETypeKind::Pointer;

	FPointerType() { Kind = StaticKind; }

	TQueryHandle<FType> NegativeValueType;
	TQueryHandle<FType> PositiveValueType;
};
NESS_REFLECT_STRUCT(, FPointerType, void, Kind, NegativeValueType, PositiveValueType);

// As CReferenceType of the legacy compiler
struct FReferenceType : FType
{
	using Super = FType;

	static constexpr ETypeKind StaticKind = ETypeKind::Reference;

	FReferenceType() { Kind = StaticKind; }

	TQueryHandle<FType> NegativeValueType;
	TQueryHandle<FType> PositiveValueType;
};
NESS_REFLECT_STRUCT(, FReferenceType, void, Kind, NegativeValueType, PositiveValueType);

// As COptionType of the legacy compiler
struct FOptionType : FType
{
	using Super = FType;

	static constexpr ETypeKind StaticKind = ETypeKind::Option;

	FOptionType() { Kind = StaticKind; }

	TQueryHandle<FType> ValueType;
};
NESS_REFLECT_STRUCT(, FOptionType, void, Kind, ValueType);

// As CTupleType of the legacy compiler
struct FTupleType : FType
{
	using Super = FType;

	static constexpr ETypeKind StaticKind = ETypeKind::Tuple;

	FTupleType() { Kind = StaticKind; }

	TArray<TQueryHandle<FType>> Elements;

	// The elements from here on are named types. The number of elements if none is.
	int32 FirstNamedIndex = 0;
};
NESS_REFLECT_STRUCT(, FTupleType, void, Kind, Elements, FirstNamedIndex);

// As CNamedType of the legacy compiler: a `?Name:t` parameter
struct FNamedType : FType
{
	using Super = FType;

	static constexpr ETypeKind StaticKind = ETypeKind::Named;

	FNamedType() { Kind = StaticKind; }

	uLang::CUTF8String Name;
	TQueryHandle<FType> ValueType;
	bool bHasValue = false;
};
NESS_REFLECT_STRUCT(, FNamedType, void, Kind, Name, ValueType, bHasValue);

// As CTypeVariable of the legacy compiler. It is a definition, so its handle is not of a query of its parts:
// the query of what owns it makes the handle, with a key (IQueryContext::CreateHandle).
struct FTypeVariableType : FType
{
	using Super = FType;

	static constexpr ETypeKind StaticKind = ETypeKind::Variable;

	FTypeVariableType() { Kind = StaticKind; }

	uLang::CUTF8String Name;

	// The bounds. A bound may be of this variable or of another of its owner.
	TQueryHandle<FType> NegativeType;
	TQueryHandle<FType> PositiveType;

	// Of a variable of an explicit type parameter (`t:type`): the variable the parameter is known by, which may be this one
	// (_ExplicitParam->_ImplicitParam). Null if it is of none.
	// TODO: the parameter's data definition itself (_ExplicitParam)
	TQueryHandle<FTypeVariableType> ExplicitParamVariable;

	// As _NegativeTypeVariable. Null if it has none.
	TQueryHandle<FTypeVariableType> NegativeTypeVariable;
};
NESS_REFLECT_STRUCT(, FTypeVariableType, void, Kind, Name, NegativeType, PositiveType, ExplicitParamVariable, NegativeTypeVariable);

struct FTypeVariableList
{
	TArray<TQueryHandle<FTypeVariableType>> Variables;
};
NESS_REFLECT_STRUCT(, FTypeVariableList, void, Variables);

// As CFunctionType of the legacy compiler
struct FFunctionType : FType
{
	using Super = FType;

	static constexpr ETypeKind StaticKind = ETypeKind::Function;

	FFunctionType() { Kind = StaticKind; }

	// Of one parameter its type, else a tuple of them
	TQueryHandle<FType> ParamsType;
	TQueryHandle<FType> ReturnType;
	FEffectSet Effects;
	TArray<TQueryHandle<FTypeVariableType>> TypeVariables;
	bool bImplicitlySpecialized = false;
	bool bClosed = false;
};
NESS_REFLECT_STRUCT(, FFunctionType, void, Kind, ParamsType, ReturnType, Effects, TypeVariables, bImplicitlySpecialized, bClosed);

// As STypeVariableSubstitution of the legacy compiler
struct FTypeVariableSubstitution
{
	TQueryHandle<FTypeVariableType> TypeVariable;
	TQueryHandle<FType> NegativeType;
	TQueryHandle<FType> PositiveType;
};
NESS_REFLECT_STRUCT(, FTypeVariableSubstitution, void, TypeVariable, NegativeType, PositiveType);

struct FTypeVariableSubstitutionList
{
	TArray<FTypeVariableSubstitution> Substitutions;
};
NESS_REFLECT_STRUCT(, FTypeVariableSubstitutionList, void, Substitutions);

// A type that its kind alone says: Unknown, False, True, Void, Any, Comparable, Logic, Rational, Char8, Char32, Path, Range, Persistable or Object.
// Unknown is _DefaultUnknownType alone: the CUnknownType the legacy compiler makes per unresolved identifier is not modelled.
void GlobalTypeQuery(IQueryContext& Context, TOutputHandle<FType> OutHandle, ETypeKind Kind);

// The ints from Min to Max. `int` has neither bound.
void IntTypeQuery(IQueryContext& Context, TOutputHandle<FIntType> OutHandle, FIntBound Min, FIntBound Max);

// The floats from Min to Max. `float` is negative infinity to NaN.
// The bounds are as GetFloatTypeBound gives them, so that bounds the legacy compiler ranks the same are one type.
void FloatTypeQuery(IQueryContext& Context, TOutputHandle<FFloatType> OutHandle, double Min, double Max);

// A NaN as the one NaN, and negative zero as zero (CMath::FloatRanking, CMath::Extensionalize)
double GetFloatTypeBound(double Value);

// The types from NegativeType to PositiveType that satisfy Constraints. `type` is false to any.
void TypeTypeQuery(IQueryContext& Context, TOutputHandle<FTypeType> OutHandle, TLazyQueryHandle<FType> NegativeType, TLazyQueryHandle<FType> PositiveType, Verse::ETypeConstraintFlags Constraints);

void ArrayTypeQuery(IQueryContext& Context, TOutputHandle<FArrayType> OutHandle, TLazyQueryHandle<FType> InnerType);

void GeneratorTypeQuery(IQueryContext& Context, TOutputHandle<FGeneratorType> OutHandle, TLazyQueryHandle<FType> InnerType);

void MapTypeQuery(IQueryContext& Context, TOutputHandle<FMapType> OutHandle, TLazyQueryHandle<FType> KeyType, TLazyQueryHandle<FType> ValueType, bool bWeak);

void PointerTypeQuery(IQueryContext& Context, TOutputHandle<FPointerType> OutHandle, TLazyQueryHandle<FType> NegativeValueType, TLazyQueryHandle<FType> PositiveValueType);

void ReferenceTypeQuery(IQueryContext& Context, TOutputHandle<FReferenceType> OutHandle, TLazyQueryHandle<FType> NegativeValueType, TLazyQueryHandle<FType> PositiveValueType);

void OptionTypeQuery(IQueryContext& Context, TOutputHandle<FOptionType> OutHandle, TLazyQueryHandle<FType> ValueType);

// The elements come in a struct, as a query argument that is an array cannot be loaded
void TupleTypeQuery(IQueryContext& Context, TOutputHandle<FTupleType> OutHandle, FTypeList Elements, int32 FirstNamedIndex);

void NamedTypeQuery(IQueryContext& Context, TOutputHandle<FNamedType> OutHandle, uLang::CUTF8String Name, TLazyQueryHandle<FType> ValueType, bool bHasValue);

void FunctionTypeQuery(IQueryContext& Context, TOutputHandle<FFunctionType> OutHandle, TLazyQueryHandle<FType> ParamsType, TLazyQueryHandle<FType> ReturnType, FEffectSet Effects,
	FTypeVariableList TypeVariables, bool bImplicitlySpecialized, bool bClosed);

// As CFunctionType::GetOrCreateParamType: of one parameter its type, else the tuple of them
TQueryHandle<FType> GetOrCreateParamType(IQueryContext& Context, FTypeList ParamTypes);
TQueryHandle<FType> GetOrCreateParamType(IQueryContext& Context, FTypeList ParamTypes, int32 FirstNamedIndex);

// As CTypeBase::GetNormalType of the legacy compiler: the type itself, or what the alias it is names
TQueryHandle<FType> GetNormalType(const TQueryHandle<FType>& Type);

// As CTypeBase::AsCode of the legacy compiler: "int", "type{10}". Makes the types SemanticTypeUtils::AsPositive does.
uLang::CUTF8String AsCode(IQueryContext& Context, const FType& Type, ETypeStringFlag Flag = ETypeStringFlag::Simple);

// Every part of the type that is its identity, which AsCode does not print: "Alias((/Verse.org/Verse:)int, Int(-inf..inf))".
// "null" of a null handle. For comparing with the legacy compiler.
uLang::CUTF8String DumpType(const TQueryHandle<FType>& Type);
