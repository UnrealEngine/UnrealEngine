# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

# Binds to UVerseModularTest in ModularTestVerse module.
# That class overrides GetTestSuite -> UVerseTestSuite (content scope for Verse).
@import_as("/Script/ModularTestVerse.UVerseModularTest")
modular_test_base<native><epic_internal> := class<abstract>:

# Verse-facing test class. Subclass this and override OnRunTest().
verse_modular_test<native><epic_internal> := class<abstract>(modular_test_base):
    # Override to implement test logic. Succeeds = pass, fails = test error.
    # Called by the C++ bridge inside AutoRTFM::Transact.
    # <suspends> so Verse tests can use Sleep, Await, etc.
    # Defaults to false (= fail): an un-overridden or fall-through test errors rather than silently passing.
    OnRunTest<native_callable><epic_internal>()<suspends>:logic = false

    # Verse lifecycle hooks. Override these (not Setup/Teardown directly).
    # Called by the C++ bridge inside AutoRTFM::Transact.
    # <suspends> so Verse tests can use Sleep, Await, etc.
    OnSetup<native_callable><epic_internal>()<suspends>:void = {}
    OnTeardown<native_callable><epic_internal>()<suspends>:void = {}

    # Non-fatal assertions
    AssertTrue<native><epic_internal>(What:string, Condition:logic):void
    AssertFalse<native><epic_internal>(What:string, Condition:logic):void

    # Non-fatal equality assertions.
    AssertEqual_Float<native><epic_internal>(What:string, Actual:float, Expected:float, ?Tolerance:float = 0.000001):void
    AssertEqual_String<native><epic_internal>(What:string, Actual:string, Expected:string):void

    # Fatal assertion - fails the failable context
    RequireTrue<native><epic_internal>(What:string, Condition:logic)<decides>:void

    # Mark this test as expected to fail. Reports as XFAIL instead of FAIL.
    MarkExpectedFailure<native><epic_internal>(Reason:string):void

    # Diagnostics
    AddMessage<native><epic_internal>(Message:string):void
    AddWarning<native><epic_internal>(Message:string):void
