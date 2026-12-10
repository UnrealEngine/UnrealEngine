; Copyright Epic Games, Inc. All Rights Reserved.
; Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

; RUN: opt %s -o %t.bc
; RUN: echo // > %t.cpp
; RUN: clang -cc1 -triple x86_64-pc-windows-msvc -fepictsan -emit-llvm -mlink-bitcode-file %t.bc -o - -x c++ %t.cpp | FileCheck %s %filecheck_options

; Instrumentation calls receive a fallback !dbg location when the source
; instruction has no location but its function has debug info.

target datalayout = "e-m:w-p270:32:32-p271:32:32-p272:64:64-i64:64-i128:128-f80:128-n8:16:32:64-S128"
target triple = "x86_64-pc-windows-msvc"

define void @__Instrument_StoreRange(i64 %Addr, i32 %Size) !dbg !10 {
  ret void
}

define void @__Instrument_LoadRange(i64 %Addr, i32 %Size) !dbg !11 {
  ret void
}

define void @__Instrument_AtomicStore_int32(ptr %Addr, i32 %Val, i8 %Order) !dbg !12 {
  ret void
}

define i32 @__Instrument_AtomicCompareExchange_int32(ptr %Addr, ptr %Expected, i32 %Val, i8 %SuccessOrder, i8 %FailureOrder) !dbg !13 {
  ret i32 0
}

define void @MemSetNoDbg(ptr %Dst) !dbg !20 {
; CHECK-LABEL: define void @MemSetNoDbg(
; CHECK: call void @__Instrument_StoreRange(i64 %{{[^,]+}}, i32 16), !dbg !
; CHECK: ret void
  call void @llvm.memset.p0.i64(ptr align 4 %Dst, i8 0, i64 16, i1 false)
  ret void
}

define void @MemCpyNoDbg(ptr %Dst, ptr %Src) !dbg !21 {
; CHECK-LABEL: define void @MemCpyNoDbg(
; CHECK: call void @__Instrument_LoadRange(i64 %{{[^,]+}}, i32 16), !dbg !
; CHECK: call void @__Instrument_StoreRange(i64 %{{[^,]+}}, i32 16), !dbg !
; CHECK: ret void
  call void @llvm.memcpy.p0.p0.i64(ptr align 4 %Dst, ptr align 4 %Src, i64 16, i1 false)
  ret void
}

define void @AtomicStoreNoDbg(ptr %Addr, i32 %Val) !dbg !22 {
; CHECK-LABEL: define void @AtomicStoreNoDbg(
; CHECK: call void @__Instrument_AtomicStore_int32(ptr %Addr, i32 %Val, i8 {{[^)]+}}), !dbg !
; CHECK: ret void
  store atomic i32 %Val, ptr %Addr release, align 4
  ret void
}

define { i32, i1 } @AtomicCmpXchgNoDbg(ptr %Addr, i32 %Expected, i32 %Desired) !dbg !23 {
; CHECK-LABEL: define { i32, i1 } @AtomicCmpXchgNoDbg(
; CHECK: call i32 @__Instrument_AtomicCompareExchange_int32(ptr %Addr, ptr %{{[^,]+}}, i32 %Desired, i8 {{[^,]+}}, i8 {{[^)]+}}), !dbg !
; CHECK: ret { i32, i1 }
  %Result = cmpxchg ptr %Addr, i32 %Expected, i32 %Desired acq_rel acquire
  ret { i32, i1 } %Result
}

declare void @llvm.memset.p0.i64(ptr nocapture writeonly, i8, i64, i1 immarg)
declare void @llvm.memcpy.p0.p0.i64(ptr noalias nocapture writeonly, ptr noalias nocapture readonly, i64, i1 immarg)

!llvm.dbg.cu = !{!0}
!llvm.module.flags = !{!2, !3}

!0 = distinct !DICompileUnit(language: DW_LANG_C_plus_plus_14, file: !1, isOptimized: true, runtimeVersion: 0, emissionKind: FullDebug)
!1 = !DIFile(filename: "DebugLocMissing.ll", directory: ".")
!2 = !{i32 2, !"CodeView", i32 1}
!3 = !{i32 2, !"Debug Info Version", i32 3}
!4 = !DISubroutineType(types: !5)
!5 = !{null}

!10 = distinct !DISubprogram(name: "__Instrument_StoreRange", scope: !1, file: !1, line: 1, type: !4, spFlags: DISPFlagDefinition, unit: !0)
!11 = distinct !DISubprogram(name: "__Instrument_LoadRange", scope: !1, file: !1, line: 2, type: !4, spFlags: DISPFlagDefinition, unit: !0)
!12 = distinct !DISubprogram(name: "__Instrument_AtomicStore_int32", scope: !1, file: !1, line: 3, type: !4, spFlags: DISPFlagDefinition, unit: !0)
!13 = distinct !DISubprogram(name: "__Instrument_AtomicCompareExchange_int32", scope: !1, file: !1, line: 4, type: !4, spFlags: DISPFlagDefinition, unit: !0)

!20 = distinct !DISubprogram(name: "MemSetNoDbg", scope: !1, file: !1, line: 10, type: !4, spFlags: DISPFlagDefinition, unit: !0)
!21 = distinct !DISubprogram(name: "MemCpyNoDbg", scope: !1, file: !1, line: 20, type: !4, spFlags: DISPFlagDefinition, unit: !0)
!22 = distinct !DISubprogram(name: "AtomicStoreNoDbg", scope: !1, file: !1, line: 30, type: !4, spFlags: DISPFlagDefinition, unit: !0)
!23 = distinct !DISubprogram(name: "AtomicCmpXchgNoDbg", scope: !1, file: !1, line: 40, type: !4, spFlags: DISPFlagDefinition, unit: !0)
