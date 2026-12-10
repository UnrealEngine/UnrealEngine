# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

moduleFunc_default(i:int):int=return(i*i)
moduleFunc_public<public>(i:int):int=return(i)
moduleFunc_internal<internal>(i:int):int=return(-i)

moduleData_default:int=42
moduleData_public<public>:int=1337
moduleData_internal<internal>:int=8675
# Module-scoped pointers are not yet supported.
# var moduleData_mutable<public>:int=309
