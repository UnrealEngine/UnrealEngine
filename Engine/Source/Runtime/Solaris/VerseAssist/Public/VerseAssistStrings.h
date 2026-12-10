// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

namespace uLang
{
namespace VerseAssistStrings
{
// TODO: (yiliang.siew) This is overly simplistic and probably needs something to account for localization, but will suffice for now.
constexpr char CompletionDetailTextReturn[] = "Terminates the current function and returns control to the caller.";
constexpr char CompletionDetailTextIf[] = "Conditional: evaluates the first argument block and the clause within it if block succeeds.";
constexpr char CompletionDetailTextIfElse[] = "Conditional: evaluates the first argument block and the clause within it if block succeeds, if not, evaluates the other block instead.";
constexpr char CompletionDetailTextClass[] = "Defines a new class.";
constexpr char CompletionDetailTextModule[] = "Defines a new module.";
constexpr char CompletionDetailTextEnumeration[] = "Defines a new enumeration.";
constexpr char CompletionDetailTextFunction[] = "Defines a new function.";
constexpr char CompletionDetailTextUsing[] = "Brings in a new module.";
constexpr char CompletionDetailTextVar[] = "Defines a new mutable variable.";
constexpr char CompletionDetailTextAssignVar[] = "Assigns a new value to a previously defined mutable variable.";
constexpr char CompletionDetailTextAlias[] = "I aliases J.";
constexpr char CompletionDetailTextAliasRef[] = "I aliases J by means of initializing through a pointer.";
constexpr char CompletionDetailTextArray[] = "Defines a new array.";

};    // namespace VerseAssistStrings
};    // namespace uLang
