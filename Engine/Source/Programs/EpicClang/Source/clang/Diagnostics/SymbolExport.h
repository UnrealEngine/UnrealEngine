// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#ifndef LLVM_CLANG_DIAGNOSTICS_SYMBOLEXPORT_H
#define LLVM_CLANG_DIAGNOSTICS_SYMBOLEXPORT_H

namespace clang {
class CXXRecordDecl;
class Sema;

namespace unreal {

// Diagnoses declarations that do not follow the symbol-export convention for
// code shared across module (DLL or shared library) boundaries. All of these
// diagnostics are emitted under the -Wunreal-engine-symbol-export group. warn_export_entire_type
// fires when a class or struct is exported as a whole instead of exporting the
// individual members that need it. warn_export_unneeded_member fires when a
// member function carries an export annotation it does not need, such as an
// inline, pure virtual, or template function. Sema::ActOnTagFinishDefinition
// calls this once per completed class or struct, and it does nothing unless a
// -Wunreal-engine-symbol-export diagnostic is enabled.
//
// One question cannot be answered here: an inline-specified member declared
// without a body in the class may be defined in a header, where every consumer
// has the body and the export is redundant, or in a source file, where the
// export is the only thing that lets a consumer link. Those members are held and
// reported by finishSymbolExportChecks instead.
void checkSymbolExport(Sema &S, const CXXRecordDecl *RD);

// Installs the per-translation-unit state that checkSymbolExport uses to hold
// the members it cannot judge yet. Called from Sema::Initialize.
void registerSymbolExportTracker(Sema &S);

// Reports the held members, now that the location of every definition in the
// translation unit is known. Called from Sema::ActOnEndOfTranslationUnit.
void finishSymbolExportChecks(Sema &S);

} // namespace unreal
} // namespace clang

#endif // LLVM_CLANG_DIAGNOSTICS_SYMBOLEXPORT_H
