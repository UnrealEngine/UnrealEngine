// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

class UClass;
class UObject;
class FName;

namespace UE::UMG::Editor::Private
{

FName MakeWidgetPreviewInstanceName(UObject* Outer, const UClass* WidgetClass);

} // namespace UE::UMG::Editor::Private
