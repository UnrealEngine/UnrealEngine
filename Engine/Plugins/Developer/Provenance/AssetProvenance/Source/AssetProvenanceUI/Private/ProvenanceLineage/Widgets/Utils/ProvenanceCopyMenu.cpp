// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ProvenanceLineage/Widgets/Utils/ProvenanceCopyMenu.h"

#include "Framework/Application/MenuStack.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Input/Events.h"
#include "Layout/WidgetPath.h"
#include "Styling/AppStyle.h"
#include "Textures/SlateIcon.h"

namespace UE::AssetProvenanceUI
{
void OpenCopyMenu(const TSharedRef<SWidget>& InParent, const FPointerEvent& InMouseEvent, TConstArrayView<FCopyMenuEntry> InEntries)
{
	if (InEntries.IsEmpty())
	{
		return;
	}

	FMenuBuilder MenuBuilder(/*bInShouldCloseWindowAfterMenuSelection*/ true, nullptr);
	const FSlateIcon CopyIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Copy");
	for (const FCopyMenuEntry& Entry : InEntries)
	{
		MenuBuilder.AddMenuEntry(
			Entry.Label,
			Entry.Tooltip,
			CopyIcon,
			FUIAction(FExecuteAction::CreateLambda([Text = Entry.Text]()
			{
				FPlatformApplicationMisc::ClipboardCopy(*Text);
			}))
			);
	}

	const FWidgetPath OwnerPath = InMouseEvent.GetEventPath() ? *InMouseEvent.GetEventPath() : FWidgetPath();
	FSlateApplication::Get().PushMenu(
		InParent,
		OwnerPath,
		MenuBuilder.MakeWidget(),
		InMouseEvent.GetScreenSpacePosition(),
		FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu)
		);
}
}
