# Copyright Epic Games, Inc. All Rights Reserved.

# Profile related utility functionality used in VerseTestScriptCmd
ProfUtils<public> := module:
    GetNumActiveProfiles<native><public>()<reads>:int
    GetNumStartedProfiles<native><public>()<reads>:int
    GetNumRetiredProfiles<native><public>()<reads>:int
    GetUserTagStr<native><public>()<reads>:string
    GetLastProfileFile<native><public>()<reads>:string
    GetLastProfileRow<native><public>()<reads>:int

    # Busy-waits in native code, giving sampling profiler tests a native call of known length. Returns at once
    # when no sampling profiler exists.
    SpinMicroseconds<native><public>(Microseconds:int)<computes>:void

    # don't call these directly - even from test scenarios
    Register<native>()<transacts>:void
	Unregister<native>()<transacts>:void
    Reset<native>()<transacts>:void;
