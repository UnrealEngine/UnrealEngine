// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifndef LLVM_CLANG_DIAGNOSTICS_MINIMALAPI_H
#define LLVM_CLANG_DIAGNOSTICS_MINIMALAPI_H

namespace clang {
class CXXRecordDecl;
class Sema;

namespace unreal {

// Installs the preprocessor callback that records which UCLASS, USTRUCT, and
// UINTERFACE reflection macros carry the MinimalAPI specifier. The macro
// discards that specifier before it reaches the AST, so the callback has to
// capture it at expansion time. Sema::Initialize calls this once per
// translation unit. It adds no callback and does nothing unless the
// -Wunreal-engine-minimal-api reflected-type diagnostic is enabled, so normal builds pay no
// cost.
void registerMinimalApiTracker(Sema &S);

// Returns true when RD is an Unreal Engine reflected type, meaning its
// definition is immediately preceded by a UCLASS, USTRUCT, or UINTERFACE macro.
// This relies on the data captured by registerMinimalApiTracker, so it returns
// false when that tracker was not installed.
bool isReflectedType(Sema &S, const CXXRecordDecl *RD);

// Diagnoses an exported reflected type that omits the MinimalAPI specifier
// (warn_reflected_type_needs_minimal_api, -Wunreal-engine-minimal-api). Exporting the whole
// reflected type inflates the module ABI, whereas MinimalAPI exports only the
// reflected interface. Sema::ActOnTagFinishDefinition calls this once per
// completed class or struct.
void checkMinimalApi(Sema &S, const CXXRecordDecl *RD);

} // namespace unreal
} // namespace clang

#endif // LLVM_CLANG_DIAGNOSTICS_MINIMALAPI_H
