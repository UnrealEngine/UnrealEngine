// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm -Xclang -disable-llvm-passes /Od /Fo%t_frontend.ll %s
// RUN: FileCheck %s %filecheck_options --check-prefix=STAMP --input-file=%t_frontend.ll
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s
// RUN: FileCheck %s %filecheck_options --check-prefix=CLONE --input-file=%t_winOd.ll
// RUN: FileCheck %s %filecheck_options --check-prefix=NOCLONE --input-file=%t_winOd.ll

// Checks the AutoRTFM attributes of the functions emitted for an SEH __except
// filter expression and a __finally block. Such a function is stamped disable
// when the function containing the __try has any mode other than enable, and
// then has no closed variant. Within an enabled function it keeps the enable
// default and has a closed variant. It takes the no-sanitize property of the
// function containing the __try in either case.
//
// Only /Od is exercised, so that each __finally block stays a separate function.

#include "AutoRTFM.h"

extern "C" void Work();
extern "C" void Cleanup();
extern "C" int FilterValue();
extern "C" AUTORTFM_DISABLE int DisabledFilterValue();

// STAMP-LABEL: define {{.*}}@DisabledExcept()
// STAMP:       ; Function Attrs:{{.*}}autortfm(1)
// STAMP-NEXT:  define internal {{.*}}@"?filt$0@0@DisabledExcept@@"(
// NOCLONE-NOT: __RTFM.{{.*}}DisabledExcept
extern "C" AUTORTFM_DISABLE void DisabledExcept()
{
	__try
	{
		Work();
	}
	__except (DisabledFilterValue())
	{
	}
}

// STAMP-LABEL: define {{.*}}@DisabledFinally()
// STAMP:       ; Function Attrs:{{.*}}autortfm(1)
// STAMP-NEXT:  define internal {{.*}}@"?fin$0@0@DisabledFinally@@"(
// NOCLONE-NOT: __RTFM.{{.*}}DisabledFinally
extern "C" AUTORTFM_DISABLE void DisabledFinally()
{
	__try
	{
		Work();
	}
	__finally
	{
		Cleanup();
	}
}

// STAMP-LABEL: define {{.*}}@OpenExcept()
// STAMP:       ; Function Attrs:{{.*}}autortfm(1)
// STAMP-NEXT:  define internal {{.*}}@"?filt$0@0@OpenExcept@@"(
// NOCLONE-NOT: __RTFM.{{.*}}filt${{.*}}OpenExcept
extern "C" AUTORTFM_OPEN void OpenExcept()
{
	__try
	{
		Work();
	}
	__except (FilterValue())
	{
	}
}

// STAMP-LABEL: define {{.*}}@NoSanitizeFinally()
// STAMP:       ; Function Attrs:{{.*}}autortfm_no_sanitize
// STAMP-NEXT:  define internal {{.*}}@"?fin$0@0@NoSanitizeFinally@@"(
extern "C" AUTORTFM_NO_SANITIZE void NoSanitizeFinally()
{
	__try
	{
		Work();
	}
	__finally
	{
		Cleanup();
	}
}

// CLONE: define {{.*}}@"__RTFM.?fin$0@0@EnabledFinally@@"(
extern "C" void EnabledFinally()
{
	__try
	{
		Work();
	}
	__finally
	{
		Cleanup();
	}
}
