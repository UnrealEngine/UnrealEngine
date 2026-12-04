// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Compiler/BuiltInQueries.h"
#include "Compiler/DeclarationQueries.h"
#include "Compiler/DesugarQueries.h"
#include "Compiler/ModuleQueries.h"
#include "NessCtti.h"
#include "QueryEngine/QueryContext.h"

#include "HAL/Platform.h"

enum class EDefinitionAccessLevelKind : uint8
{
	// A form that is not analyzed yet, or one that is an error. Nothing is reported for either.
	NotHandled,

	HasLevel,
};
NESS_REFLECT_ENUM(, EDefinitionAccessLevelKind, NotHandled, HasLevel);

// Who can access a definition
struct FDefinitionAccessLevel
{
	EDefinitionAccessLevelKind Kind = EDefinitionAccessLevelKind::NotHandled;

	// As CDefinition::DerivedAccessLevel of the legacy compiler
	EAccessLevel Level = EAccessLevel::Internal;

	// An attribute of the definition says the level. If not, it is the default of the scope the definition is in.
	bool bStated = false;

	/** Modules a scoped level allows, as written */
	TArray<TQueryHandle<FModuleParts>> Scopes;
};
NESS_REFLECT_STRUCT(, FDefinitionAccessLevel, void, Kind, Level, bStated, Scopes);

// The access level of Definition, a definition of a module of Project.
// So far only a data definition with at most one attribute, a built-in access level or `scoped{..}` with module paths.
void DefinitionAccessLevelQuery(IQueryContext& Context, TOutputHandle<FDefinitionAccessLevel> OutHandle, TQueryHandle<FDesugaredProject> Project, TQueryHandle<FDeclaration> Definition);
