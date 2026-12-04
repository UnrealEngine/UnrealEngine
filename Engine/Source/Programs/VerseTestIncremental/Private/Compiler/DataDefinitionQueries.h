// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compiler/DeclarationQueries.h"
#include "Compiler/DesugarQueries.h"
#include "Compiler/TypeExpressionQueries.h"
#include "Compiler/TypeQueries.h"
#include "NessCtti.h"
#include "QueryEngine/QueryContext.h"

#include "HAL/Platform.h"

enum class EDataDefinitionTypeKind : uint8
{
	// A form that is not analyzed yet, or a definition whose type is an error. Nothing is reported for either.
	NotHandled,

	HasType,
};
NESS_REFLECT_ENUM(, EDataDefinitionTypeKind, NotHandled, HasType);

// The type of a data definition
struct FDataDefinitionType
{
	EDataDefinitionTypeKind Kind = EDataDefinitionTypeKind::NotHandled;

	// As CDataDefinition::_NegativeType and GetType of the legacy compiler. Null unless HasType.
	// The positive type is also the result type of the definition and of its element.
	TQueryHandle<FType> NegativeType;
	TQueryHandle<FType> PositiveType;

	// What the value domain denotes, as TypeExpressionQuery outputs it. Null if there is no value domain.
	TQueryHandle<FTypeExpression> ValueDomain;

	// TODO: the effects of the value domain (CDataDefinition::SetValueDomainEffects).
};
NESS_REFLECT_STRUCT(, FDataDefinitionType, void, Kind, NegativeType, PositiveType, ValueDomain);

// The type of Definition, a data definition of a module of Project.
// So far only one with a value domain that is not `var` or `live`.
void DataDefinitionTypeQuery(IQueryContext& Context, TOutputHandle<FDataDefinitionType> OutHandle, TQueryHandle<FDesugaredProject> Project, TQueryHandle<FDeclaration> Definition);
