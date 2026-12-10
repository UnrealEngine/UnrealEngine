# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# In the folder Geometry, so in the submodule /incremental.test/B/Core/Geometry.

RectangleArea<public>(Width:float, Height:float)<computes>:float = Width * Height

# Overloads: told apart by their parameter types.
Perimeter<public>(Side:float)<computes>:float = 4.0 * Side

Perimeter<public>(Width:float, Height:float)<computes>:float = 2.0 * (Width + Height)
