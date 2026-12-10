; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

; RUN: opt -passes='autortfm-instrumentation,verify' -S -o - %s | FileCheck %s %filecheck_options

; Barriers inside one funclet share a context fetch that carries the funclet's
; bundle. When the barriers' common dominator is an EH pad, or the barriers are
; split between the parent function and a funclet, the shared fetch is in the
; entry block with no bundle.

target triple = "x86_64-pc-windows-msvc"

declare void @MayThrow()
declare i32 @__CxxFrameHandler3(...)

; CHECK-LABEL: define void @__RTFM.InFunclet(
; CHECK:         %[[CP:[0-9a-zA-Z_.]+]] = cleanuppad within none []
; CHECK:         %[[CTX:[0-9a-zA-Z_.]+]] = call ptr @autortfm_get_context() [ "funclet"(token %[[CP]]) ]
; CHECK:         call void @autortfm_record_write_4_ctx(ptr %[[CTX]], ptr {{[^%]*}}%P) [ "funclet"(token %[[CP]]) ]
; CHECK:         call void @autortfm_record_write_8_ctx(ptr %[[CTX]], ptr {{[^%]*}}%Q) [ "funclet"(token %[[CP]]) ]
; CHECK-NOT:     autortfm_get_context
; CHECK:         cleanupret
define void @InFunclet(ptr %P, ptr %Q) personality ptr @__CxxFrameHandler3 {
entry:
  invoke void @MayThrow()
    to label %normal unwind label %cleanup

normal:
  ret void

cleanup:
  %cp = cleanuppad within none []
  br label %body

body:
  store i32 1, ptr %P
  store i64 2, ptr %Q
  cleanupret from %cp unwind to caller
}


; CHECK-LABEL: define void @__RTFM.InPad(
; CHECK-NEXT:    entry:
; CHECK-NEXT:    %[[CTX:[0-9a-zA-Z_.]+]] = call ptr @autortfm_get_context(){{$}}
; CHECK:         %[[CP:[0-9a-zA-Z_.]+]] = cleanuppad within none []
; CHECK-NOT:     autortfm_get_context
; CHECK:         call void @autortfm_record_write_4_ctx(ptr %[[CTX]], ptr {{[^%]*}}%P) [ "funclet"(token %[[CP]]) ]
; CHECK:         call void @autortfm_record_write_8_ctx(ptr %[[CTX]], ptr {{[^%]*}}%Q) [ "funclet"(token %[[CP]]) ]
; CHECK:         cleanupret
define void @InPad(ptr %P, ptr %Q) personality ptr @__CxxFrameHandler3 {
entry:
  invoke void @MayThrow()
    to label %normal unwind label %cleanup

normal:
  ret void

cleanup:
  %cp = cleanuppad within none []
  store i32 1, ptr %P
  store i64 2, ptr %Q
  cleanupret from %cp unwind to caller
}


; CHECK-LABEL: define void @__RTFM.AcrossFunclets(
; CHECK-NEXT:    entry:
; CHECK-NEXT:    %[[CTX:[0-9a-zA-Z_.]+]] = call ptr @autortfm_get_context(){{$}}
; CHECK:         call void @autortfm_record_write_4_ctx(ptr %[[CTX]], ptr {{[^%]*}}%P){{$}}
; CHECK:         %[[CP:[0-9a-zA-Z_.]+]] = cleanuppad within none []
; CHECK-NOT:     autortfm_get_context
; CHECK:         call void @autortfm_record_write_8_ctx(ptr %[[CTX]], ptr {{[^%]*}}%Q) [ "funclet"(token %[[CP]]) ]
; CHECK:         cleanupret
define void @AcrossFunclets(ptr %P, ptr %Q) personality ptr @__CxxFrameHandler3 {
entry:
  store i32 1, ptr %P
  invoke void @MayThrow()
    to label %normal unwind label %cleanup

normal:
  ret void

cleanup:
  %cp = cleanuppad within none []
  store i64 2, ptr %Q
  cleanupret from %cp unwind to caller
}
