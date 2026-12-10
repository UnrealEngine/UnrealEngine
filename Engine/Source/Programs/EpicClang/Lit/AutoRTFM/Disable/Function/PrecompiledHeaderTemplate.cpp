// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderTemplate.h -fautortfm -fno-exceptions %linux_x64_options -O2 -fpch-instantiate-templates -Xclang -emit-pch -o %t.x64.pch
// RUN: clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -include-pch -Xclang %t.x64.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s --check-prefix=QUIET --allow-empty %filecheck_options
// RUN: clang++ %s -fautortfm -fno-exceptions %linux_x64_options -O2 -Xclang -include-pch -Xclang %t.x64.pch -Xclang -ast-dump -Xclang -ast-dump-filter -Xclang Dispatch -fsyntax-only 2>&1 | FileCheck %s --check-prefix=DUMP %filecheck_options
// RUN: clang++ -c -x c++-header %S/Inputs/PrecompiledHeaderTemplate.h -fautortfm -fno-exceptions %linux_aarch64_options -O2 -fpch-instantiate-templates -Xclang -emit-pch -o %t.aarch64.pch
// RUN: clang++ %s -fautortfm -fno-exceptions %linux_aarch64_options -O2 -Xclang -include-pch -Xclang %t.aarch64.pch -S -emit-llvm -o /dev/null 2>&1 | FileCheck %s --check-prefix=QUIET --allow-empty %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c /TP %S/Inputs/PrecompiledHeaderTemplate.h /O2 -fpch-instantiate-templates -Xclang -emit-pch -o %t.win.pch
// RUN: clang-cl %windows_options -fautortfm /c %s /O2 -Xclang -include-pch -Xclang %t.win.pch -Xclang -emit-llvm /Fo%t.win.ll 2>&1 | FileCheck %s --check-prefix=QUIET --allow-empty %filecheck_options

// A mode carried in a precompiled header belongs to one specialization of a
// template, not to the template.
//
// The header instantiates Dispatch<FWithDisabled>, which is disabled by its
// callee. This translation unit instantiates Dispatch<FWithEnabled>, whose
// callee is enabled, and the two must come out differently. They would not if
// the mode had landed on the pattern, since clang copies attributes from a
// pattern to every specialization of it.
//
// -fpch-instantiate-templates is needed to build the precompiled header,
// because without it no specialization has a body there and there is nothing
// for it to carry.

extern "C" void Use()
{
	// This instantiation must happen before the assertions below, since it is
	// what would pick up a mode leaked onto the pattern.
	Dispatch<FWithEnabled>();
}

// The specialization the header instantiated. Getting disable back shows the
// answer travelled rather than being worked out again.
static_assert(AUTORTFM_MODE_OF(&Dispatch<FWithDisabled>) == autortfm_mode_disable,
              "the mode must survive into the translation unit");

// The specialization the header never saw. Its callee is enabled, whatever the
// other specialization came out as.
static_assert(AUTORTFM_MODE_OF(&Dispatch<FWithEnabled>) == autortfm_mode_enable,
              "one specialization's mode must not reach another");

// QUIET-NOT: error
// QUIET-NOT: warning

// The pattern carries nothing. A declaration's attributes are dumped after its
// other children, template arguments among them, so a specialization's
// attributes always follow its own TemplateArgument line. The line below is the
// first specialization's, which makes the region above it the pattern's node and
// nothing else.
// DUMP:      FunctionTemplateDecl {{.*}} Dispatch
// DUMP:      FunctionDecl {{.*}} Dispatch 'void ()' inline
// DUMP-NOT:  AutoRTFMResolvedModeAttr
// DUMP-NOT:  AutoRTFMValidatedAttr

// The specialization carries the mode that was inferred for it, disable (1).
// DUMP:      TemplateArgument type 'FWithDisabled'
// DUMP:        AutoRTFMResolvedModeAttr {{.*}} 1
