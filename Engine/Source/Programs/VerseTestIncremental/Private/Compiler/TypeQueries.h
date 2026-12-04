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
// so two uses of a type have one handle. Make a handle with the query of the kind, or with InternType.
struct FType
{
	ETypeKind Kind = ETypeKind::False;

	// Of an Int
	FIntBound IntMin;
	FIntBound IntMax;

	// Of a Float, inclusive. `float` is negative infinity to NaN, as in the legacy compiler.
	double FloatMin = 0.0;
	double FloatMax = 0.0;

	/**
	 * Types it is formed from
	 *  Array: element
	 *  Map: key, value
	 *  TypeType: negative, positive
	 *  Option: value
	 *  Tuple: elements
	 */
	TArray<TQueryHandle<FType>> Parts;

	// TODO: the weak flag of a Map (CMapType::_bWeak)
	// TODO: the constraints of a TypeType (CTypeType::_Constraints)
	// TODO: the first named element of a Tuple (CTupleType::_FirstNamedIndex)
	// TODO: the parts of CGeneratorType, CPointerType, CReferenceType, CFunctionType, CNamedType
	// TODO: the kinds whose identity is a definition's handle (CClass, CModule, CEnumeration, CUnion, CTypeVariable)
};
NESS_REFLECT_STRUCT(, FType, void, Kind, IntMin, IntMax, FloatMin, FloatMax, Parts);

struct FTypeList
{
	/** Types in order */
	TArray<TQueryHandle<FType>> Types;
};
NESS_REFLECT_STRUCT(, FTypeList, void, Types);

// A type that its kind alone says: False, True, Void, Any, Comparable, Logic, Rational, Char8, Char32, Path, Range or Persistable
void BuiltInTypeQuery(IQueryContext& Context, TOutputHandle<FType> OutHandle, ETypeKind Kind);

// The ints from Min to Max. `int` has neither bound.
void IntTypeQuery(IQueryContext& Context, TOutputHandle<FType> OutHandle, FIntBound Min, FIntBound Max);

// The floats from Min to Max. `float` is negative infinity to NaN.
void FloatTypeQuery(IQueryContext& Context, TOutputHandle<FType> OutHandle, double Min, double Max);

void ArrayTypeQuery(IQueryContext& Context, TOutputHandle<FType> OutHandle, TLazyQueryHandle<FType> Element);

void MapTypeQuery(IQueryContext& Context, TOutputHandle<FType> OutHandle, TLazyQueryHandle<FType> Key, TLazyQueryHandle<FType> Value);

// The types from Negative to Positive. `type` is false to any.
void TypeTypeQuery(IQueryContext& Context, TOutputHandle<FType> OutHandle, TLazyQueryHandle<FType> Negative, TLazyQueryHandle<FType> Positive);

void OptionTypeQuery(IQueryContext& Context, TOutputHandle<FType> OutHandle, TLazyQueryHandle<FType> Value);

// The elements come in a struct, as a query argument that is an array cannot be loaded
void TupleTypeQuery(IQueryContext& Context, TOutputHandle<FType> OutHandle, FTypeList Elements);

// `int` and `float`, as values
FType MakeIntType();
FType MakeFloatType();

// The handle of Type, from the query of its kind
TQueryHandle<FType> InternType(IQueryContext& Context, const FType& Type);

// As CTypeBase::AsCode of the legacy compiler: "int", "type{10}"
uLang::CUTF8String AsCode(const FType& Type);
