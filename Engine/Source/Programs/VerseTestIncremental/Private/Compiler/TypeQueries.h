// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessCtti.h"
#include "QueryEngine/QueryContext.h"

#include "Containers/Array.h"
#include "HAL/Platform.h"

#include "uLang/Common/Text/UTF8String.h"

// As ETypeKind of the legacy compiler, without Unknown and Object. TypeType is its Type, a name the reflection macro cannot take.
enum class ETypeKind : uint8
{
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
};
NESS_REFLECT_ENUM(, ETypeKind, False, True, Void, Any, Comparable, Logic, Int, Rational, Float, Char8, Char32, Path, Range, TypeType, Class, Module, Enumeration, Array, Generator, Map, Pointer, Reference, Option, Tuple, Function, Variable, Named, Persistable, Union);

// One end of the range of an int type
struct FIntBound
{
	// If not, there is no bound at this end
	bool bFinite = false;

	// Inclusive. Zero if not finite.
	int64 Value = 0;
};
NESS_REFLECT_STRUCT(, FIntBound, void, bFinite, Value);

// A type. The handle of one is its identity: it is the output of the query whose arguments are the type's kind and parts,
// so two uses of a type have one handle. Make a handle with the query of the kind.
// The base of the struct of each kind, which Kind says. No virtual functions: a value is saved as plain data.
// By itself, a type that its kind alone says.
struct FType
{
	ETypeKind Kind = ETypeKind::False;

	template <typename T>
	bool IsA() const { return Kind == T::StaticKind; }

	// Null if it is not a T
	template <typename T>
	const T* As() const { return IsA<T>() ? static_cast<const T*>(this) : nullptr; }

	// TODO: structs for CGeneratorType, CPointerType, CReferenceType, CFunctionType, CNamedType
	// TODO: the kinds whose identity is a definition's handle (CClass, CModule, CEnumeration, CUnion, CTypeVariable)
};
NESS_REFLECT_STRUCT(, FType, void, Kind);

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

// As CArrayType of the legacy compiler
struct FArrayType : FType
{
	using Super = FType;

	static constexpr ETypeKind StaticKind = ETypeKind::Array;

	FArrayType() { Kind = StaticKind; }

	TQueryHandle<FType> InnerType;
};
NESS_REFLECT_STRUCT(, FArrayType, void, Kind, InnerType);

// As CMapType of the legacy compiler
struct FMapType : FType
{
	using Super = FType;

	static constexpr ETypeKind StaticKind = ETypeKind::Map;

	FMapType() { Kind = StaticKind; }

	TQueryHandle<FType> KeyType;
	TQueryHandle<FType> ValueType;

	// TODO: the weak flag (CMapType::_bWeak)
};
NESS_REFLECT_STRUCT(, FMapType, void, Kind, KeyType, ValueType);

// As CTypeType of the legacy compiler: the types from NegativeType to PositiveType
struct FTypeType : FType
{
	using Super = FType;

	static constexpr ETypeKind StaticKind = ETypeKind::TypeType;

	FTypeType() { Kind = StaticKind; }

	TQueryHandle<FType> NegativeType;
	TQueryHandle<FType> PositiveType;

	// TODO: the constraints (CTypeType::_Constraints)
};
NESS_REFLECT_STRUCT(, FTypeType, void, Kind, NegativeType, PositiveType);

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

	// TODO: the first named element (CTupleType::_FirstNamedIndex)
};
NESS_REFLECT_STRUCT(, FTupleType, void, Kind, Elements);

struct FTypeList
{
	/** Types in order */
	TArray<TQueryHandle<FType>> Types;
};
NESS_REFLECT_STRUCT(, FTypeList, void, Types);

// A type that its kind alone says: False, True, Void, Any, Comparable, Logic, Rational, Char8, Char32, Path, Range or Persistable
void GlobalTypeQuery(IQueryContext& Context, TOutputHandle<FType> OutHandle, ETypeKind Kind);

// The ints from Min to Max. `int` has neither bound.
void IntTypeQuery(IQueryContext& Context, TOutputHandle<FIntType> OutHandle, FIntBound Min, FIntBound Max);

// The floats from Min to Max. `float` is negative infinity to NaN.
void FloatTypeQuery(IQueryContext& Context, TOutputHandle<FFloatType> OutHandle, double Min, double Max);

void ArrayTypeQuery(IQueryContext& Context, TOutputHandle<FArrayType> OutHandle, TLazyQueryHandle<FType> InnerType);

void MapTypeQuery(IQueryContext& Context, TOutputHandle<FMapType> OutHandle, TLazyQueryHandle<FType> KeyType, TLazyQueryHandle<FType> ValueType);

// The types from NegativeType to PositiveType. `type` is false to any.
void TypeTypeQuery(IQueryContext& Context, TOutputHandle<FTypeType> OutHandle, TLazyQueryHandle<FType> NegativeType, TLazyQueryHandle<FType> PositiveType);

void OptionTypeQuery(IQueryContext& Context, TOutputHandle<FOptionType> OutHandle, TLazyQueryHandle<FType> ValueType);

// The elements come in a struct, as a query argument that is an array cannot be loaded
void TupleTypeQuery(IQueryContext& Context, TOutputHandle<FTupleType> OutHandle, FTypeList Elements);

// As CTypeBase::AsCode of the legacy compiler: "int", "type{10}"
uLang::CUTF8String AsCode(const FType& Type);
