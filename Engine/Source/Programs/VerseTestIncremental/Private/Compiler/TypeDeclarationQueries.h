// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Compiler/DeclarationQueries.h"
#include "Compiler/DesugarQueries.h"
#include "Compiler/TypeExpressionQueries.h"
#include "Compiler/TypeQueries.h"
#include "NessCtti.h"
#include "QueryEngine/QueryContext.h"

#include "Containers/Array.h"

// The type a declaration defines
struct FDeclaredType
{
	// NotHandled: a form that is not analyzed yet, or a declaration that defines no type
	ETypeExpressionKind Kind = ETypeExpressionKind::NotHandled;

	// What a use of the name in type position denotes, as the type type of its identifier in the legacy compiler
	// (CClass::GetTypeType, CTypeAlias::GetTypeType). Null unless IsType.
	// Of a class: the negative and the positive class. Of an enum: the enumeration, twice.
	// Of a type alias: its alias types (FAliasType), one if the two types it names are one.
	TQueryHandle<FType> NegativeType;
	TQueryHandle<FType> PositiveType;

	// TODO: the constraints of the type type (TypeLiteralConstraints, CTypeAlias::_Constraints).
};
NESS_REFLECT_STRUCT(, FDeclaredType, void, Kind, NegativeType, PositiveType);

// The type Definition defines, a declaration of a module of Project.
// So far a class, struct, interface or enum that is not parametric, and a type alias.
// It does not read the body of a class or enum, and its output changes only when the type does.
void DeclaredTypeQuery(IQueryContext& Context, TOutputHandle<FDeclaredType> OutHandle, TQueryHandle<FDesugaredProject> Project, TQueryHandle<FDeclaration> Definition);

// Whether a type expression may ask for more of a definition of the kind than its declaration: the signature of a function,
// what a type alias names
bool HasTypeDependencies(EDeclarationKind Kind);

// What the type of a definition depends on
struct FTypeDependencies
{
	// The functions, type definitions and type aliases that the type expressions of the definition name: those of the signature
	// of a function, of what a type alias names. Sorted by identity.
	TArray<TQueryHandle<FDeclaration>> References;

	// The definitions it leads to that lead back to it, itself among them. Empty if none does. Sorted by identity.
	TArray<TQueryHandle<FDeclaration>> Ring;
};
NESS_REFLECT_STRUCT(, FTypeDependencies, void, References, Ring);

struct FDefinitionTypeDependencies
{
	TQueryHandle<FDeclaration> Definition;

	// A handle of ProjectTypeDependenciesQuery, keyed by the definition
	TQueryHandle<FTypeDependencies> Dependencies;
};
NESS_REFLECT_STRUCT(, FDefinitionTypeDependencies, void, Definition, Dependencies);

struct FProjectTypeDependencies
{
	// Of each definition that has a reference, sorted by the definition's identity
	TArray<FDefinitionTypeDependencies> Definitions;
};
NESS_REFLECT_STRUCT(, FProjectTypeDependencies, void, Definitions);

// What the type of each function, type definition and type alias of Project depends on, and the rings among them: the strongly
// connected components of what they name. It resolves names and asks for no type, so it is in no ring itself.
// Its own content changes only when a definition gets its first reference or loses its last.
void ProjectTypeDependenciesQuery(IQueryContext& Context, TOutputHandle<FProjectTypeDependencies> OutHandle, TQueryHandle<FDesugaredProject> Project);

// The entry of Definition in ProjectTypeDependenciesQuery's output, or one with nothing if it has none.
// Its content changes only when what that one definition names, or its ring, does.
void TypeDependenciesQuery(IQueryContext& Context, TOutputHandle<FTypeDependencies> OutHandle, TQueryHandle<FDesugaredProject> Project, TQueryHandle<FDeclaration> Definition);
