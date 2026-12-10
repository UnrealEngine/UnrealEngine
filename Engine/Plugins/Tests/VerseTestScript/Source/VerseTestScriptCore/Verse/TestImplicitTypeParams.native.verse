# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

TestImplicitTypeParams<public> := module:
    # Ensure digest for functions with `where` generates correctly
    Identity<public>(X:t where t:type):t = X
    class1<public> := class:
        Property<public>:int
        Method<public>(X:t where t:type):tuple(int, t) = (Property, X)
    AsClass1<public>(X:t where t:subtype(class1)):t = X
