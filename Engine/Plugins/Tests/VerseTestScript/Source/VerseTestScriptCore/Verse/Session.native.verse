# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

session_key<public><native> := class<module_scoped_var_weak_map_key><unique><computes><allocates> {}

Session<public> := module:
    Reset<public><native>():void
    GetOrCreateKey<public><native>(:int)<allocates>:session_key
