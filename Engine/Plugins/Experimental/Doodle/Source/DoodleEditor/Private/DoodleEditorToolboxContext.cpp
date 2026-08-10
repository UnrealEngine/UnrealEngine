// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleEditorToolboxContext.h"
#include "DoodleEditorToolbox.h"
#include "Widgets/SDoodleEditorCanvas.h"

namespace UE::Doodle
{

void UDoodleEditorToolboxContext::Initialize(TSharedRef<const FEditorToolbox> InToolbox)
{
	ToolboxWeak = InToolbox;
}

TSharedPtr<const FEditorToolbox> UDoodleEditorToolboxContext::GetToolbox() const
{
	return ToolboxWeak.Pin();
}

UObject* UDoodleEditorToolboxContext::FindCanvasContext(UClass* InContextClass) const
{
	if (TSharedPtr<SEditorCanvas> EditorCanvas = GetEditorCanvas())
	{
		return EditorCanvas->FindContextObject(InContextClass);	
	}
	return nullptr;
}

TSharedPtr<SSlateCanvas> UDoodleEditorToolboxContext::GetDrawCanvas() const
{
	if (TSharedPtr<SEditorCanvas> EditorCanvas = GetEditorCanvas())
	{
		return EditorCanvas->GetDrawCanvas();	
	}
	return nullptr;
}

TSharedPtr<SEditorCanvas> UDoodleEditorToolboxContext::GetEditorCanvas() const
{
	if (TSharedPtr<const FEditorToolbox> Toolbox = GetToolbox())
	{
		return Toolbox->GetEditorCanvas();
	}
	return nullptr;
}

} // UE::Doodle
