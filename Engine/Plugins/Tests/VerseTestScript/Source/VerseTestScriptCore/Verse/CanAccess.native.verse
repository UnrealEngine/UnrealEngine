# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# Access-query helper for VersePathRegistry tests. `can_access` reports whether a target Verse path is accessible
# (read/write/construct) from a context Verse path, evaluated against the global VersePathRegistry that compilation
# populated. Intended for use inside the regular `assert{...}` macro, e.g.
#   assert{ can_access(read, "/A/B", "/A/B/Field") = true }
#   assert{ can_access(read, "/A/Other", "/A/B/PrivateField") = false }

access_operation<public><native> := enum:
    Read
    Write
    Construct

# Bare aliases so tests can write `can_access(read, ...)` after `using {/Verse.org/Tests/VerseTestScriptCmd}`.
read<public>:access_operation = access_operation.Read
write<public>:access_operation = access_operation.Write
construct<public>:access_operation = access_operation.Construct

# Returns true if TargetPath is accessible (per Operation) from ContextPath in the VersePathRegistry. Returns false if
# either path is not registered.
can_access<public><native>(Operation:access_operation, ContextPath:string, TargetPath:string)<transacts><decides>:void

# Returns the Verse path that runtime access checks take as the identity of the code calling this function, or "" when
# there is none. Code in a class body reports the class's path, since that's the scope the compiler checks it from.
caller_verse_path<public><native>()<transacts>:string
