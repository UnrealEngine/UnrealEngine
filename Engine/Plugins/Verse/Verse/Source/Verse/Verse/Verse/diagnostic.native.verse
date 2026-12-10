# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@doc("An opaque diagnostic message that only shows up in diagnostic logs. The format of the diagnostic may change at any time without warning and may not be inspected by Verse code.")
@cpp_name("verse::diagnostic")
@predicts_compatible
diagnostic<public><native> := class<epic_internal><computes>(diagnosable):
     String<native><epic_internal>:string
     GetDiagnostic<override>()<reads>:diagnostic=Self

@doc("Concatenates two diagnostic messages.")
operator'+'<public>(Lhs:diagnostic, Rhs:diagnostic)<computes>:diagnostic=
     diagnostic{String:=Lhs.String + Rhs.String}

@doc("Concatenates a diagnostic message with a normal string, yielding a diagnostic message.")
operator'+'<public>(Lhs:diagnostic, Rhs:string)<computes>:diagnostic=
     diagnostic{String:=Lhs.String + Rhs}

@doc("Concatenates a normal string with a diagnostic message, yielding a diagnostic message.")
operator'+'<public>(Lhs:string, Rhs:diagnostic)<computes>:diagnostic=
     diagnostic{String:=Lhs + Rhs.String}

@doc("Converts any Verse value into an opaque diagnostic message.")
ToDiagnostic<public><native>(Value:any)<predicts><reads>:diagnostic

@doc("Provides a hook for class-specific ToDiagnostic behavior; ToDiagnostic will call this interface when provided a class that implements it.")
@cpp_name("verse::diagnosable")
diagnosable<epic_internal><native> := interface<computes>:
     GetDiagnostic<epic_internal><native_callable>()<reads>:diagnostic