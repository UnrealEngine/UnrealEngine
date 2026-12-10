// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: echo enable AutoRTFM %autortfm_public_dir > %t.adm
// RUN: not clang++ -fautortfm -fno-exceptions -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-error=autortfm-undeclared-default-mode %linux_x64_options -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options --check-prefix=BUILD --implicit-check-not=error: --implicit-check-not="are not reported"
// RUN: not clang-cl %windows_options -fautortfm -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-error=autortfm-undeclared-default-mode -fsyntax-only %s 2>&1 | FileCheck %s %filecheck_options --check-prefix=BUILD --implicit-check-not=error: --implicit-check-not="are not reported"
// RUN: %python %S/Inputs/WriteCompileCommands.py %t.clangd %s clang-cl %windows_options -fautortfm -Xclang -autortfm-module-defaults -Xclang %t.adm -Wno-error=autortfm-undeclared-default-mode -fsyntax-only
// RUN: not clangd --check=%s --compile-commands-dir=%t.clangd 2>&1 | FileCheck %s %filecheck_options --check-prefix=CLANGD --implicit-check-not=autortfm_

// A declaration in a file that no declared module owns takes the overall
// default mode in place of one the build system did not publish, and the
// undeclared-mode diagnostic reports the file. A build reports every mode error
// as usual. Clangd does not report the mode errors that rest on that stand-in
// default. A mode written as an attribute is checked either way.

// BUILD: warning: no AutoRTFM module default mode is declared for '{{.*}}UndeclaredDefaultModeErrors.cpp'
// BUILD: note: this file is not part of any known module definition

#include "AutoRTFM.h"

AUTORTFM_DISABLE void Disabled();

void EnabledByUndeclaredDefault()
{
	// BUILD-DAG: UndeclaredDefaultModeErrors.cpp{{[:(]}}[[# @LINE + 1]]{{[:,]}}{{[0-9]+}}{{.?}}: error: call to AutoRTFM-disabled function 'Disabled' from AutoRTFM-enabled function 'EnabledByUndeclaredDefault'
	Disabled();
}

struct BaseEnabledByUndeclaredDefault
{
	virtual void Run();
};

struct DisabledOverride : BaseEnabledByUndeclaredDefault
{
	// BUILD-DAG: UndeclaredDefaultModeErrors.cpp{{[:(]}}[[# @LINE + 1]]{{[:,]}}{{[0-9]+}}{{.?}}: error: function 'Run' has AutoRTFM mode AUTORTFM_DISABLE but overrides function which has mode AUTORTFM_ENABLE
	AUTORTFM_DISABLE void Run() override {}
};

AUTORTFM_ENABLE void ExplicitlyEnabled()
{
	// BUILD-DAG: UndeclaredDefaultModeErrors.cpp{{[:(]}}[[# @LINE + 2]]{{[:,]}}{{[0-9]+}}{{.?}}: error: call to AutoRTFM-disabled function 'Disabled' from AutoRTFM-enabled function 'ExplicitlyEnabled'
	// CLANGD: [autortfm_call_disabled_from_enabled] Line [[# @LINE + 1]]: call to AutoRTFM-disabled function 'Disabled' from AutoRTFM-enabled function 'ExplicitlyEnabled'
	Disabled();
}
