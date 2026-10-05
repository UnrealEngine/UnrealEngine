// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleEditorToolboxContext.h"
#include "DoodleEditorToolbox.h"
#include "Framework/Commands/UICommandList.h"
#include "Widgets/SDoodleEditorOverlay.h"

namespace UE::Doodle
{

void UDoodleEditorToolboxContext::Initialize(TSharedRef<const FEditorToolbox> InToolbox, TSharedRef<FUICommandList> InCommandList)
{
	ToolboxWeak = InToolbox;

	CommandList = MakeShared<FUICommandList>();
	InCommandList->Append(CommandList.ToSharedRef());
}

TSharedPtr<const FEditorToolbox> UDoodleEditorToolboxContext::GetToolbox() const
{
	return ToolboxWeak.Pin();
}

UObject* UDoodleEditorToolboxContext::FindOverlayContext(UClass* InContextClass) const
{
	if (TSharedPtr<SEditorOverlay> EditorOverlay = GetEditorOverlay())
	{
		return EditorOverlay->FindContextObject(InContextClass);	
	}
	return nullptr;
}

TSharedPtr<FUICommandList> UDoodleEditorToolboxContext::GetCommandList() const
{
	return CommandList;
}

TSharedPtr<FMode> UDoodleEditorToolboxContext::GetActiveMode() const
{
	if (TSharedPtr<SEditorOverlay> EditorOverlay = GetEditorOverlay())
	{
		return EditorOverlay->GetActiveMode();
	}
	return nullptr;
}

TSharedPtr<SEditorOverlay> UDoodleEditorToolboxContext::GetEditorOverlay() const
{
	if (TSharedPtr<const FEditorToolbox> Toolbox = GetToolbox())
	{
		return Toolbox->GetEditorOverlay();
	}
	return nullptr;
}

} // UE::Doodle
