; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
;
; Tests that when the closed clone has a call to a known named function from
; inside a WinEH cleanup pad, the __RTFM.$lookup.<name> helper that
; CallClosedFunctionSlow generates does NOT carry a funclet operand bundle on
; its internal autortfm_lookup_function call.
;
; The helper is a freshly-created linkonce_odr function with no funclet
; context, and autortfm_lookup_function is nounwind, so a bundle copied from
; the original call site would reference a cleanuppad token from a different
; function and fail IR verification with:
;   "Referring to an instruction in another function!"
;
; The trailing `verify` pass converts a regression into a hard test failure
; (VerifierPass calls report_fatal_error on a broken module).
;
; RUN: opt -passes='autortfm-instrumentation,verify' -S -o - %s | FileCheck %s %filecheck_options

target triple = "x86_64-pc-windows-msvc"

declare void @MayThrow()
declare void @KnownCallee()
declare i32 @__CxxFrameHandler3(...)


; The closed clone of @Caller has a call to @KnownCallee inside a cleanuppad.
; CallClosedFunctionSlow rewires that call through __RTFM.$lookup.KnownCallee.
; The helper must contain an autortfm_lookup_function call with no funclet
; bundle, regardless of where the original call sat.

; The call site to the helper in the closed clone DOES carry a funclet bundle
; (it is in the same function as the original call's cleanuppad). This
; verifies the fix did not regress that case.
; CHECK-LABEL: define {{.*}} @__RTFM.Caller(
; CHECK:       %[[CP:[a-z0-9.]+]] = cleanuppad within none []
; CHECK:       call {{.*}}ptr @"__RTFM.$lookup.KnownCallee"(){{.*}}[ "funclet"(token %[[CP]]) ]

; Find the lookup helper. Its autortfm_lookup_function call must end with `)`
; and only whitespace -- i.e. no trailing operand bundle. The {{[^[]*$}}
; suffix forbids `[`, which is what would start a `[ "funclet"(...) ]` bundle.
; CHECK-LABEL: define linkonce_odr {{.*}}@"__RTFM.$lookup.KnownCallee"
; CHECK:       call preserve_mostcc ptr @autortfm_lookup_function(ptr @KnownCallee{{[^[]*$}}

define void @Caller() autortfm(0) personality ptr @__CxxFrameHandler3 {
entry:
  invoke void @MayThrow()
    to label %normal unwind label %cleanup

normal:
  ret void

cleanup:
  %cp = cleanuppad within none []
  call void @KnownCallee() [ "funclet"(token %cp) ]
  cleanupret from %cp unwind to caller
}
