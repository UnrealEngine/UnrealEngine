// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Compiler/Ast/Expression.h"
#include "Compiler/BuiltInQueries.h"
#include "Compiler/DesugarQueries.h"
#include "Compiler/LookupQueries.h"
#include "Compiler/ModuleQueries.h"
#include "Compiler/TypeQueries.h"
#include "NessCtti.h"
#include "QueryEngine/QueryContext.h"
#include "QueryEngine/QueryRegistry.h"

#include "Containers/Array.h"
#include "HAL/Platform.h"

#include "uLang/Common/Text/UTF8String.h"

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
// So far a plain identifier that means a built-in type alias or a class, struct, interface, enum or type alias of the source,
// and of what is handled: arrays, maps, options, tuples, generators, function types (`t->u`, `type{_(:t)<transacts>:u}`),
// types of types (`subtype(t)`, `castable_subtype(t)`), ranges of numbers (`type{X:int where 0 <= X, X < 256}`),
// and an instance of a parametric type whose type parameters are of `type` (`c(int)`).
void TypeExpressionQuery(IQueryContext& Context, TOutputHandle<FTypeExpression> OutHandle, TQueryHandle<FDesugaredProject> Project, TQueryHandle<FModuleParts> Scope, SAstNodeRef Expression);

// A type variable of a function while the function's signature is analyzed
struct FFunctionTypeVariable
{
	uLang::CUTF8String Name;

	// Of a variable of a `where` it has no content until the variable's type is analyzed (AnalyzeImplicitParam)
	TQueryHandle<FTypeVariableType> Variable;

	// Until then, what has flowed into the bounds, which are flow types (CreateImplicitParamTypeVariable). Null once Variable has them.
	TQueryHandle<FType> NegativeType;
	TQueryHandle<FType> PositiveType;
};

// What a function defines for the type expressions inside it, as the CFunction that is their scope in the legacy compiler.
// Filled in as the function's signature is analyzed.
struct FFunctionScope
{
	// The function this one is a parameter of, or whose `type{..}` it is in
	FFunctionScope* Enclosing = nullptr;

	// The names of the parameters
	TArray<uLang::CUTF8String> DataNames;

	// In the order they are made
	TArray<FFunctionTypeVariable> TypeVariables;
};

// The type variable of the name that Function, or one around it, has. Null if none.
FFunctionTypeVariable* FindTypeVariable(FFunctionScope* Function, const uLang::CUTF8String& Name);

// Whether Function, or one around it, has a parameter of the name
bool DefinesData(const FFunctionScope* Function, const uLang::CUTF8String& Name);

// The type variable Type is whose bounds are not known, as TypeVariableBound of the legacy compiler says. Null if Type is none.
// The handle of such a variable has no content: it is compared, and not read.
FFunctionTypeVariable* FindUnknownBound(FFunctionScope* Function, const TQueryHandle<FType>& Type);

// The type type that the normal type of Type is, null if it is none
const FTypeType* AsTypeType(FFunctionScope* Function, const TQueryHandle<FType>& Type);

// Where a type expression is analyzed
struct FTypeExpressionScope
{
	TQueryHandle<FModuleParts> Module;

	// The node the running query is of, which the expression is under
	SAstNodeRef Root;

	// Null at the top level of the module
	FFunctionScope* Function = nullptr;
};

// The type Node denotes in Scope. TypeExpressionQuery is this for an expression of a module.
// A query that calls it registers with AddTypeExpressionAnalysis.
void AnalyzeTypeExpression(IQueryContext& Context, const TQueryHandle<FDesugaredProject>& Project, const FTypeExpressionScope& Scope, const VerseInc::CExpressionBase& Node, FTypeExpression& Result);

// Adds the version and the data of AnalyzeTypeExpression, and of AnalyzeFunctionSignature, which it calls
void AddTypeExpressionAnalysis(FQueryRegistration& Registration);

// As _Context._Package->_UploadedAtFNVersion of the legacy compiler. False if the packages of Scope do not have one version.
bool GetUploadedAtFNVersion(const FModuleParts& Scope, uint32& OutVersion);

// As IsAttributeHack of the legacy compiler: the attribute is the name of the class, which is not resolved
bool IsAttributeHack(const VerseInc::SAttribute& Attribute, const uLang::CUTF8String& ClassName);

// As GetEffectsFromAttributes of the legacy compiler. False if not handled.
bool GetEffectsFromAttributes(const FModuleParts& Scope, const VerseInc::CExpressionBase& Attributed, const FBuiltInTable& Table, const FEffectSet& DefaultEffects, FEffectSet& OutEffects);

// Adds the names of the parameters that are data definitions of the function, as AddParamDefinitionsFromExpression of the legacy compiler
void AddParamNames(const VerseInc::CExpressionBase& Param, TArray<uLang::CUTF8String>& Names);

// Whether a `type{..}` under Node defines one of Names: the function of `type{_(..):t}`, which is `_`, or the data of `type{X:t where ..}`.
// The legacy compiler makes either in a scope inside the one Node is analyzed in, and checks it against what that one defines.
// Not the parameters of the function of a `type{..}`: one of them changes a type only where its name is used (AnalyzeTypeIdentifier).
bool DefinesInInnerType(const VerseInc::CAstNode& Node, const uLang::CUTF8String& TypeMacro, const TArray<uLang::CUTF8String>& Names);
