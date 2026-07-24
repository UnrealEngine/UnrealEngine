// Copyright Epic Games, Inc. All Rights Reserved.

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
void checkSymbolExport(Sema &S, const CXXRecordDecl *RD);

} // namespace unreal
} // namespace clang

#endif // LLVM_CLANG_DIAGNOSTICS_SYMBOLEXPORT_H
