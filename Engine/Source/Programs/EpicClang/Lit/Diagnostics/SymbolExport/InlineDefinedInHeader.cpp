// Copyright Epic Games, Inc. All Rights Reserved.

// The other half of InlineMethodExport.cpp: when an inline-specified member's
// body is in a header, every consumer of that header has it and the export is
// redundant, so the warning must still fire. The expectations live in the header
// alongside the declarations they describe.

// RUN: clang++ --target=x86_64-pc-windows-msvc -fms-extensions -fsyntax-only -I %S/Inputs -Wunreal-engine-symbol-export -Xclang -verify %s
// RUN: clang++ --target=x86_64-unknown-linux-gnu -fsyntax-only -I %S/Inputs -Wunreal-engine-symbol-export -Xclang -verify %s

#include "InlineInHeader.h"

// Bodies that a consumer of the header never sees, so both keep their export.
void HeaderDefined::DefinedInSource() {}
void HeaderDefined::OutOfLine() {}
