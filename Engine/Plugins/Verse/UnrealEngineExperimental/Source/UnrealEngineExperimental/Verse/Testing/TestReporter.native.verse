# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /UnrealEngine.com/Temporary/Diagnostics }

<#
TestReporter example:
    using { /UnrealEngine.com/Temporary/Testing }
    
    foo := class():
        # Can have two (or more) loggers tied to the same log_channel
        TestReporterFoo<private>:test_reporter = test_reporter{Name := "Foo", DefaultLevel := log_level.Verbose}
    
        DoFooTests():void=
            # Report tests results and print a summary.
            TestStartTime := GetSimulationElapsedTime()
            TestReporterFoo.Log("Starting tests...")
            TestReporterFoo.ReportTestPassed("Test 1 message", ?Category:="FooTests", ?SubCategory:="Test 1", TestStartTime, GetSimulationElapsedTime())
            TestReporterFoo.ReportTestFailed("Test 2 message", ?Category:="FooTests", ?SubCategory:="Test 2", TestStartTime, GetSimulationElapsedTime())
            TestReporterFoo.ReportTestSkipped("Test 3 message", ?Category:="FooTests", ?SubCategory:="Test 3", TestStartTime, GetSimulationElapsedTime())
            TestReporterFoo.ReportTestBlocked("Test 4 message", ?Category:="FooTests", ?SubCategory:="Test 4", TestStartTime, GetSimulationElapsedTime())
            TestReporterFoo.ReportTestResult("Test 5 message", test_result.Passed, ?Category:="FooTests", ?SubCategory:="Test 5", TestStartTime, GetSimulationElapsedTime())
            TestReporterFoo.Log("Finished tests.")
            TestReporterFoo.PrintSummary()
#>

@doc("test result outcomes")
test_result<native><epic_internal> := enum:
    Passed
    Failed
    Skipped
    Blocked

@doc("test_reporter is a test result aggregator that writes test results to a log stream and can {
     }compile and print a summary of test results.")
test_reporter<native><epic_internal> := class:

    @doc("The name of this `test_reporter`. Used when displaying results summary.")
    Name<native><epic_internal>:string = ""

    @doc("Sets the default log level of the displayed message. See log_level enum for more info {
         }on log levels. Defaults to log_level.Normal.")
    DefaultLevel<native><epic_internal>:log_level = log_level.Normal

    @doc("Resets test results.")
    Reset<native><epic_internal>():void

    @doc("Logs `Message` to the `test_reporter` log stream. This allows users to add context {
         }for results to the summary.")
    Log<native><epic_internal>(Message:string, ?Level:log_level = DefaultLevel):void
    
    @doc("Report a test result of `Passed`. `Category` and `SubCategory` are used to calculate {
         }test result stats as part of printing the summary.")
    ReportTestPassed<native><epic_internal>(Message:string, ?Category:string = "", ?SubCategory:string = "", ?StartTimeSec:float = 0.0, ?DurationSec:float = 0.0):void

    @doc("Report a test result of `Failed`. `Category` and `SubCategory` are used to calculate {
         }test result stats as part of printing the summary.")
    ReportTestFailed<native><epic_internal>(Message:string, ?Category:string = "", ?SubCategory:string = "", ?StartTimeSec:float = 0.0, ?DurationSec:float = 0.0):void

    @doc("Report a test result of `Skipped`. `Category` and `SubCategory` are used to calculate {
         }test result stats as part of printing the summary.")
    ReportTestSkipped<native><epic_internal>(Message:string, ?Category:string = "", ?SubCategory:string = "", ?StartTimeSec:float = 0.0, ?DurationSec:float = 0.0):void

    @doc("Report a test result of `Blocked`. `Category` and `SubCategory` are used to calculate {
         }test result stats as part of printing the summary.")
    ReportTestBlocked<native><epic_internal>(Message:string, ?Category:string = "", ?SubCategory:string = "", ?StartTimeSec:float = 0.0, ?DurationSec:float = 0.0):void

    @doc("Report a test result of `Result`. `Category` and `SubCategory` are used to calculate {
         }test result stats as part of printing the summary.")
    ReportTestResult<native><epic_internal>(Message:string, Result:test_result, ?Category:string = "", ?SubCategory:string = "", ?StartTimeSec:float = 0.0, ?DurationSec:float = 0.0):void

    @doc("Prints a summary of test results to the log stream.")
    PrintSummary<native><epic_internal>(?Level:log_level = DefaultLevel):void

    @doc("Prints a json summary of test results to the log stream.")
    PrintSummaryJson<native><epic_internal>():void
	
    @doc("Returns a string of the test results summary.")
    GetSummaryStrings<native><epic_internal>(?Level:log_level = DefaultLevel):[]string
    