# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using {/Verse.org/Native}

io_error<native><public> := class{}
access_error<native> := class(io_error){}
not_found_error<native> := class(io_error){}

# File I/O
@available{MinUploadedAtFNVersion := 3800}
LoadTextFile<native><public>(Filename:string)<suspends>:result(string, io_error)
@available{MinUploadedAtFNVersion := 3800}
SaveTextFile<native><public>(Filename:string, Contents:string)<suspends>:result(void, io_error)

# Console I/O
Print<public><native>(:string)<suspends>:void
InputLine<native><public>()<suspends>:?string

# Process control
Yield<public><native>()<suspends>:void
Exit<native><public>(ExitCode:int)<suspends>:false
Exit<public>()<suspends>:false = Exit(0)
