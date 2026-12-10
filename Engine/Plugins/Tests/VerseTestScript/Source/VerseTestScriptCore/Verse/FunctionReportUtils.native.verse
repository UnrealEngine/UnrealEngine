# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# Verse function reporting (Verse.LogEpicAPICalls) utility functionality used in VerseTestScriptCmd.
# Calls to these natives are reported too.
FunctionReportUtils<public> := module:
    # Turns Verse.LogEpicAPICalls on, remembering its previous value, and empties the function report.
    BeginFunctionReport<native><public>()<transacts>:void

    # Empties the function report and restores Verse.LogEpicAPICalls to its value before BeginFunctionReport.
    EndFunctionReport<native><public>()<transacts>:void

    # Returns the number of reported calls to functions named `Name` (a report entry matches if its name is `Name`
    # or starts with `Name(`), summed over all qualifiers.
    GetReportedCallCount<native><public>(Name:string)<transacts>:int

    # Same as GetReportedCallCount, but only counts report entries whose qualifier is exactly `Qualifier`.
    GetReportedCallCountInScope<native><public>(Name:string, Qualifier:string)<transacts>:int

    # A native for the tests to call. Returns X + 1.
    ReportedNativeLeaf<native><public>(X:int)<transacts>:int

    # A native with a named (optional) parameter, called through the VerseVM's wrapper procedure. Returns X + Y.
    ReportedNativeNamed<native><public>(X:int, ?Y:int = 10)<transacts>:int

    # A native with a tuple parameter, which the VerseVM also calls through the wrapper. Returns X + A + B.
    ReportedNativeTuple<native><public>(X:int, (A:int, B:int))<transacts>:int

    # A native that fails if X < 0, and otherwise returns X.
    ReportedNativeFails<native><public>(X:int)<transacts><decides>:int

    # Calls F(I) from C++ for I in 0..N-1 and returns how many calls succeeded (N unless F errors).
    InvokeNTimes<native><public>(F(X:int)<transacts>:int, N:int)<transacts>:int

    # Returns the number of reported calls to all functions whose qualifier is `Path` or is under `Path/`.
    GetReportedCallCountUnderPath<native><public>(Path:string)<transacts>:int

    # VerseVM only. Adds NumCalls to the entry for Name/Qualifier, created like codegen does.
    AddTestReportedCalls<native><public>(Name:string, Qualifier:string, NumCalls:int)<transacts>:void
