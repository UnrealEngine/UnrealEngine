# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

ExternalNestedTupleParameters<public> := module:
    F<public>(A:int, (B:int, C:int), D:int):int =
        A + B + C + D
