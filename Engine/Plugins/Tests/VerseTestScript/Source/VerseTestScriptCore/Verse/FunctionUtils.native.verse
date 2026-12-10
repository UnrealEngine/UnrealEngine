# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

FunctionUtils<public> := module:
    Invoke<public><native>(F(:t)<transacts>:u, :t where t:type, u:type)<transacts>:u
    InvokeComputesReads<public><native>(F(:t)<computes><reads>:u, :t where t:type, u:type)<computes><reads>:u
