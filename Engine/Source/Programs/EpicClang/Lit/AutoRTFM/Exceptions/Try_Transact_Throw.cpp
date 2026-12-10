// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang-cl %windows_options /EHsc -fautortfm /c -Xclang -emit-llvm /Od /Fo%t_win0d.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_win0d.ll -check-prefixes="CHECK,CHECK-NOOPT"

// RUN: clang-cl %windows_options /EHsc -fautortfm /c -Xclang -emit-llvm /O2 /Fo%t_winopt.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_winopt.ll -check-prefixes="CHECK,CHECK-OPT"

#include "AutoRTFM.h"

extern "C" void Event(bool, const char*);

// CHECK: [[ScopeCtor:"\?\?0FScope@@QEAA@PEBD@Z"]]
// CHECK: [[ScopeDtor:"\?\?1FScope@@QEAA@XZ"]]
struct AUTORTFM_OPEN FScope
{
	[[clang::noinline]]	FScope(const char* Name) noexcept : Name{Name}
	{
		Event(true, Name);
	}

	[[clang::noinline]]	~FScope() noexcept
	{
		Event(false, Name);
	}

	char const* const Name;
};
#define SCOPE(INDEX) FScope UE_AUTORTFM_CONCAT(Scope, __COUNTER__){Events, INDEX}

// CHECK: [[OuterStr:[0-9a-zA-Z_.?@$"]+]] = {{((linkonce_odr|dso_local|unnamed_addr|constant) )*}}[6 x i8] c"Outer\00"
// CHECK: [[TryStr:[0-9a-zA-Z_.?@$"]+]] = {{((linkonce_odr|dso_local|unnamed_addr|constant) )*}}[4 x i8] c"Try\00"
// CHECK: [[CatchStr:[0-9a-zA-Z_.?@$"]+]] = {{((linkonce_odr|dso_local|unnamed_addr|constant) )*}}[6 x i8] c"Catch\00"
// CHECK: [[TransactStr:[0-9a-zA-Z_.?@$"]+]] = {{((linkonce_odr|dso_local|unnamed_addr|constant) )*}}[9 x i8] c"Transact\00"

// CHECK-LABEL: define dso_local void @"?Try_Transact_Throw@@YAXXZ"()
// CHECK:   call noundef ptr @[[ScopeCtor]](ptr noundef nonnull align 8 dereferenceable(8) %[[OuterScope:[^ ]+]], ptr noundef {{(nonnull )?}}[[OuterStr]])
// CHECK:   call noundef ptr @[[ScopeCtor]](ptr noundef nonnull align 8 dereferenceable(8) %[[TryScope:[^ ]+]], ptr noundef {{(nonnull )?}}[[TryStr]])
// CHECK:   %[[ClosedLambda:[^ ]+]] = call {{(preserve_mostcc )?}}noundef ptr
// CHECK:   %{{[^ ]+}} = invoke {{(noundef )?}}i32 @autortfm_transact(ptr noundef {{(nonnull )?}}@"{{[^"]+}}", ptr noundef %[[ClosedLambda]]
// CHECK:     to label %[[TransactBody:[^ ]+]] unwind label %[[OuterCleanupPadLabel:[^ ]+]]

// CHECK: [[OuterCleanupPadLabel]]:
// CHECK:   %[[OuterCleanupPad:[^ ]+]] = cleanuppad within none []
// CHECK:   call void @[[ScopeDtor]](ptr noundef nonnull align 8 dereferenceable(8) %[[TryScope]])
// CHECK:      [ "funclet"(token %[[OuterCleanupPad]]) ]
// CHECK:   cleanupret from %[[OuterCleanupPad]] unwind label %[[CleanupSwitchLabel:[^ ]+]]

// CHECK: [[CleanupSwitchLabel]]:
// CHECK:   %[[CatchSwitch:[^ ]+]] = catchswitch within none [label %[[CatchPadLabel:[^ ]+]]] unwind label %{{[^ ]+}}

// CHECK: [[CatchPadLabel]]:
// CHECK:   %[[CatchPad:[^ ]+]] = catchpad within %[[CatchSwitch]]
// CHECK:   call noundef ptr @[[ScopeCtor]](ptr noundef nonnull align 8 dereferenceable(8) %[[CatchScope:[^ ]+]], ptr noundef {{(nonnull )?}}[[CatchStr]])
// CHECK:      [ "funclet"(token %[[CatchPad]]) ]
// CHECK:   call void @[[ScopeDtor]](ptr noundef nonnull align 8 dereferenceable(8) %[[CatchScope]])
// CHECK:      [ "funclet"(token %[[CatchPad]]) ]
// CHECK:   catchret from %[[CatchPad]] to label %{{[^ ]+}}
  
// CHECK-NOOPT-LABEL: define internal void @"__RTFM.??R<lambda_0>@?0??Try_Transact_Throw@@YAXXZ@QEBA?A?<auto>@@XZ"
// CHECK-OPT-LABEL:   define internal void @"__RTFM.??$AutoRTFMFunctorInvoker@V<lambda_0>@?0??Try_Transact_Throw@@YAXXZ@@AutoRTFM@@YAXPEAX@Z"
// CHECK:       personality ptr @__CxxFrameHandler3 
// FScope ctor is always_open; not redirected to __RTFM. variant (call-site markers handle it).
// CHECK:   call noundef ptr @[[ScopeCtor]](ptr noundef nonnull align 8 dereferenceable(8) %[[TransactScope:[^ ]+]], ptr noundef {{(nonnull )?}}[[TransactStr]])
// CHECK:   invoke void @_CxxThrowException
// CHECK:     to label %[[UnreachableLabel:[^ ]+]] unwind label %[[InnerCleanupPadLabel:[^ ]+]]

// CHECK: [[InnerCleanupPadLabel]]:
// CHECK:   %[[InnerCleanupPad:[^ ]+]] = cleanuppad within none []
// CHECK:   call void @[[ScopeDtor]](ptr noundef nonnull align 8 dereferenceable(8) %[[TransactScope]])
// CHECK:      [ "funclet"(token %[[InnerCleanupPad]]) ]
// CHECK:   cleanupret from %[[InnerCleanupPad]] unwind to caller

// CHECK: [[UnreachableLabel]]:
// CHECK:   unreachable

void Try_Transact_Throw()
{
	FScope OuterScope("Outer");
	try
	{
		FScope TryScope("Try");
		(void)AutoRTFM::Transact([&]
		{
			FScope TransactScope("Transact");
			throw(42);
		});
	}
	catch (int I)
	{
		FScope Catch("Catch");
	}
}
