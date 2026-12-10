# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Concurrency }
using { /Verse.org/Native }

# Utility functionality used in VerseTestScriptCmd
TestUtils<public> := module:

    autortfm_some_class<native><public> := class:
        Const<public><native>:int

    MakeAutoRTFMObject<native><public>()<transacts>:autortfm_some_class

    # Gets the old value of a native static, and replaces it with `i`.
    GetAndSetNativeStatic<native><public>(i:int)<transacts>:int

    # Cause an AutoRTFM AbortedByLanguage failure, or a no-op if AutoRTFM is disabled.
    # This behaves as a Verse runtime error.
    CauseAutoRTFMLanguageAbort<native><public>()<transacts><decides>:void

    # Cause an AutoRTFM AbortedByRequest failure, or a no-op if AutoRTFM is disabled.
    # This behaves as a Verse transactional failure.
    CauseAutoRTFMRuntimeAbort<native><public>()<transacts><decides>:void

    # Cause an AutoRTFM AbortedByCascadingAbort failure, or a no-op if AutoRTFM is disabled.
    # This behaves as a Verse runtime error.
    CauseAutoRTFMCascadingAbort<native><public>()<transacts>:void

    # Cause an AutoRTFM AbortedByCascadingRetry failure, or a no-op if AutoRTFM is disabled.
    # This behaves as a Verse runtime error, with a retry of the top-most transaction.
    CauseAutoRTFMRetryTransaction<native><public>()<transacts><decides>:void

    # Suspend forever, with a native defer that behaves like `CauseAutoRTFMRetryTransaction` when
    # the calling task is canceled.
    SuspendThenRetryOnCancel<native><public>()<suspends>:void

    # Register a native `Await` on `Task` that behaves like `CauseAutoRTFMRetryTransaction` when
    # `Task` completes, or immediately if it has already completed.
    AwaitThenRetry<native><public>(Task:task(t) where t:type)<transacts>:void

    # Invoke a <decides> script function passed into a native function and returns true if it succeeds
    InvokeDecides<native><public>(Decide(Arg:int)<computes><decides>:void, Arg:int):logic

    # Invoke a <transacts><decides> script function passed into a native function.
    # InvokeTransacts does not create a nested transaction, so failures in the
    # callback function will fail the transaction of the caller.
    InvokeTransacts<native><public>(Transacts()<transacts><decides>:void)<transacts><decides>:void

    # Same as `InvokeTransacts` but does create a nested transaction
    InvokeTransactsNested<native><public>(Transacts()<transacts><decides>:void)<transacts><decides>:void

    # Test if two classes are equal
    AreClassesEqual<native><public>(lhs:type, rhs:type)<transacts><decides>:type

    verse_vm_todo{
    
    # Returns the Verse paths of all module scoped instances in the current test script, filtered by compatibility with a desired subtype
    # Note that SubTypeOf applies to the type of the _definition_, _not_ the type of the _value_ 
    GetVersePathsOfModuleScopedInstances<native><public>(subtype_of:type):[]string

    # Returns the Verse paths of all classes in the current test script, filtered by compatibility with a desired subtype
    GetVersePathsOfEditableClasses<native><public>(subtype_of:type):[]string

    # Returns the number of properties declared on a class itself, not inherited from its superclass.
    # Tells you which Verse fields were given storage in the class.
    GetOwnPropertyCount<native><public>(class_type:type):int

    } #verse_vm_todo

    # A native class with a native getter / setter field.
    native_class<native><public> := class<concrete>():
        # Native getter / setter field, which calls NativeGetter / NativeSetter respectively.
        var NativeGetterSetter<public><getter(NativeGetter)><setter(NativeSetter)> : int = external{}
        # Always returns 42.
        NativeGetter<native>(:accessor) : int
        # Does nothing with the value.
        NativeSetter<native>(:accessor, Value:int) : void
