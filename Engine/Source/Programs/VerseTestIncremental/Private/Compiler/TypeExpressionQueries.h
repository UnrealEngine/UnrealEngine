// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compiler/DesugarQueries.h"
#include "Compiler/LookupQueries.h"
#include "Compiler/ModuleQueries.h"
#include "Compiler/TypeQueries.h"
#include "NessCtti.h"
#include "QueryEngine/QueryContext.h"

#include "HAL/Platform.h"

enum class ETypeExpressionKind : uint8
{
	// A form that is not analyzed yet, or an expression that is not a type. Nothing is reported for either.
	NotHandled,

	// Not named Type: the reflection macro cannot take that name
	IsType,
};
NESS_REFLECT_ENUM(, ETypeExpressionKind, NotHandled, IsType);

// What an expression in type position denotes
struct FTypeExpression
{
	ETypeExpressionKind Kind = ETypeExpressionKind::NotHandled;

	// As STypeTypes of the legacy compiler: what a value has to be to be taken, and what a value read is. Null unless IsType.
	TQueryHandle<FType> NegativeType;
	TQueryHandle<FType> PositiveType;

	// Of an identifier: the definition it means, as ResolveIdentifierQuery outputs it. Null for any other expression.
	TQueryHandle<FResolvedIdentifier> Resolved;

	// TODO: the effects of a function in type position (STypeTypes::_Effects), and its _Tag and _Constraints.
};
NESS_REFLECT_STRUCT(, FTypeExpression, void, Kind, NegativeType, PositiveType, Resolved);

// The type Expression denotes, an expression in type position in Scope, a module of Project.
// So far a plain identifier that means a built-in type alias, `string`, `type`, and arrays, maps, options and tuples of what is handled.
void TypeExpressionQuery(IQueryContext& Context, TOutputHandle<FTypeExpression> OutHandle, TQueryHandle<FDesugaredProject> Project, TQueryHandle<FModuleParts> Scope, SAstNodeRef Expression);
