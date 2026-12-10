// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Blueprint/WidgetTree.h"
#include "Components/RetainerBox.h"
#include "Containers/Array.h"
#include "Layout/Children.h"
#include "Styling/SlateBrush.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SWidget.h"
#include "../../Animation/Tests/WidgetAnimationTeardownTestWidget.h"

namespace UE::UMG::Private::ComponentTestHelpers
{
	/** Calls Visitor on Widget and every descendant Slate widget. */
	inline void ForEachSlateDescendant(const TSharedRef<SWidget>& Widget, TFunctionRef<void(SWidget&)> Visitor)
	{
		Visitor(Widget.Get());
		FChildren* Children = Widget->GetChildren();
		for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
		{
			ForEachSlateDescendant(Children->GetChildAt(Index), Visitor);
		}
	}

	/** Returns the border images of every SBorder (or SButton, which derives from SBorder) under Widget. */
	inline TArray<const FSlateBrush*> CollectBorderImages(const TSharedRef<SWidget>& Widget)
	{
		TArray<const FSlateBrush*> Result;
		ForEachSlateDescendant(Widget, [&Result](SWidget& Descendant)
		{
			const FName Type = Descendant.GetType();
			if (Type == TEXT("SBorder") || Type == TEXT("SButton"))
			{
				Result.Add(static_cast<SBorder&>(Descendant).GetBorderImage());
			}
		});
		return Result;
	}

	/**
	 * Creates a user widget whose widget tree root is a new WidgetType, and returns that root.
	 * Field notifications only reach listeners for widgets that live in a user widget's widget tree.
	 */
	template<typename WidgetType>
	WidgetType* ConstructInUserWidget(TStrongObjectPtr<UWidgetAnimationTeardownTestWidget>& OutUserWidget)
	{
		OutUserWidget.Reset(NewObject<UWidgetAnimationTeardownTestWidget>(GetTransientPackage()));
		OutUserWidget->WidgetTree = NewObject<UWidgetTree>(OutUserWidget.Get(), TEXT("WidgetTree"));
		WidgetType* Widget = OutUserWidget->WidgetTree->ConstructWidget<WidgetType>(WidgetType::StaticClass());
		OutUserWidget->WidgetTree->RootWidget = Widget;
		return Widget;
	}

	/** Gives the tests access to the protected InitPhase and InitPhaseCount of URetainerBox. */
	struct FRetainerBoxAccess : public URetainerBox
	{
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		static void CallInitPhase(URetainerBox& RetainerBox, int32 InPhase)
		{
			(RetainerBox.*(&FRetainerBoxAccess::InitPhase))(InPhase);
		}

		static void CallInitPhaseCount(URetainerBox& RetainerBox, int32 InPhaseCount)
		{
			(RetainerBox.*(&FRetainerBoxAccess::InitPhaseCount))(InPhaseCount);
		}
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	};
}

#endif // WITH_DEV_AUTOMATION_TESTS
