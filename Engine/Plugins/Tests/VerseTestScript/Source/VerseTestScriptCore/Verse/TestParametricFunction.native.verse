# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

TestParametricFunction<public>(F(:t)<transacts>:u, X:t where t:type, u:type):u = F(X)

TestNestedUniversalQuantifier<public>((X:t where t:type), Y:t):t = X

(X:t).TestParametricExtensionMethod<public>(Y:t where t:type):t = X
