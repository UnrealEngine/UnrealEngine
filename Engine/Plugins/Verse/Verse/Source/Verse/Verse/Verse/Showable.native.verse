# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@doc("Implemented by classes whose instances can change visibility to be shown or hidden.")
@cpp_name("verse::showable")
showable<native><public> := interface:
    
    @doc("Set this value to hide or show the class.")
    var Show<public> : logic