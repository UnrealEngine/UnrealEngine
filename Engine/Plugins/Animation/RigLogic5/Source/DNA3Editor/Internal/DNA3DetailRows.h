// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Layout/Margin.h"
#include "Templates/SharedPointer.h"

class SWidget;

// The pieces of a details view's look for widgets laid outside one: its category header and its row, each with the
// grid line under it, in the editor style's own brushes, font and sizes.
namespace UE::DNA3Editor
{
	TSharedRef<SWidget> MakeDetailCategory(const FText& Name);
	// A name column's padding, Indent further in.
	FMargin DetailNamePadding(float Indent);
	// Content at DetailNamePadding(Indent). A row of SNullWidget is a background: a grid lays it under
	// the cells of one of its rows.
	TSharedRef<SWidget> MakeDetailRow(const TSharedRef<SWidget>& Content, float Indent);
}
