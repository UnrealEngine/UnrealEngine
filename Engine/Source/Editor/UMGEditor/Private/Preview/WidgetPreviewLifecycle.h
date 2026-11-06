// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

class UClass;
class UObject;
class FName;

namespace UE::UMG::Editor::Private
{

FName MakeWidgetPreviewInstanceName(UObject* Outer, const UClass* WidgetClass);

} // namespace UE::UMG::Editor::Private
