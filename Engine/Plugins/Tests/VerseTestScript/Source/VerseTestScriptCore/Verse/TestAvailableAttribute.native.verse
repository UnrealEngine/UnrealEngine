# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

# Definitions versioned out of reach of user code stay in the program, so they carry Verse bodies instead of native implementations.

# A whole module that is versioned out
@available{MinUploadedAtFNVersion := 4294967295}
MissingAvailableAtModule := module:                                # versioned out
    SomeFunctionThatWillNeverExist<public>():int = 0               # versioned out

TestAvailableAttribute<public> := module:

    # functions
    @available{MinUploadedAtFNVersion := 0}
    AvailableFunctionReturns42<native><public>():int               # exists

    @available{}
    AvailableFunctionReturns43<native><public>():int               # exists

    @available{MinUploadedAtFNVersion := 4294967295}
    NonExistantFunction<public>():int = 0                          # versioned out

    # class types
    @available{MinUploadedAtFNVersion := 4294967295}
    NonExistantNativeClass<public> := class:                       # versioned out
        @available{MinUploadedAtFNVersion := 0}
        Returns42<public>():int = 42                               # versioned out from parent

    @available{MinUploadedAtFNVersion := 0}
    AvailableNativeClass<native><public> := class:                 # exists
        Returns42<native><public>():int                            # exists
        @available{MinUploadedAtFNVersion := 4294967295}
        NonExistantReturns43<public>():int = 43                    # versioned out

    @available{MinUploadedAtFNVersion := 0}
    MaybeAvailableClass<native><public> := class:                  # exists
        Value13<public><native>:int = 13                           # exists
        FuncReturns42<native><public>():int                        # exists
