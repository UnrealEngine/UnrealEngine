# Copyright Epic Games, Inc. All Rights Reserved.

FunctionUtils<public> := module:
    Invoke<public><native>(F(:t)<transacts>:u, :t where t:type, u:type)<transacts>:u
    InvokeComputesReads<public><native>(F(:t)<computes><reads>:u, :t where t:type, u:type)<computes><reads>:u
