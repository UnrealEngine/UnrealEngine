// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Misc/NotNull.h"
#include "Widgets/SCompoundWidget.h"

class FProperty;
class IDetailTreeNode;
class IPropertyHandle;
class IPropertyRowGenerator;
class UUAFLayer;

namespace UE::UAF::Layering
{
// Object-roots the layer so a bindable function picker can resolve the owning asset and its private functions.
TSharedRef<IPropertyRowGenerator> MakeLayerRowGenerator(UUAFLayer* Layer);

// Displays a single member of the layer, sourced from a shared row generator that it co-owns for the row's lifetime.
class SLayerMemberView : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SLayerMemberView)
		: _Property(nullptr)
		, _bShowName(false)
		{}
		SLATE_ARGUMENT(TSharedPtr<IPropertyRowGenerator>, RowGenerator)
		// The reflected property to display, for example from UStruct::FindPropertyByName.
		SLATE_ARGUMENT(const FProperty*, Property)
		SLATE_ARGUMENT(bool, bShowName)
		SLATE_ARGUMENT(FText, NameOverride)
		SLATE_ARGUMENT(FText, ToolTip)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	// Returns the first handle to Property, searching the nodes depth first, or null if none has it.
	static TSharedPtr<IPropertyHandle> FindPropertyInNodes(const TArray<TSharedRef<IDetailTreeNode>>& Nodes, TNotNull<const FProperty*> Property);

private:
	void RebuildContent();

	FArguments Args;
};
}
