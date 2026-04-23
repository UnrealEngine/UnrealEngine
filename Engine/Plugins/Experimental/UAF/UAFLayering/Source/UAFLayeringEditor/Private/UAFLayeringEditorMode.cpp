// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAFLayeringEditorMode.h"

#include "UAFLayeringEditorModeToolkit.h"
#include "Toolkits/ToolkitManager.h"

#define LOCTEXT_NAMESPACE "UAFLayeringEditorMode"

const FEditorModeID UUAFLayeringEditorMode::EM_UAFLayeringMode("UAFLayeringEditorMode");

UUAFLayeringEditorMode::UUAFLayeringEditorMode()
{
	Info = FEditorModeInfo(UUAFLayeringEditorMode::EM_UAFLayeringMode,
	LOCTEXT("UAFLayeringEditorModeName", "UAFLayeringEditorMode"),
	FSlateIcon(),
	false);
}

void UUAFLayeringEditorMode::Exit()
{
	if (Toolkit.IsValid())
	{
		FToolkitManager::Get().CloseToolkit(Toolkit.ToSharedRef());
		Toolkit.Reset();
	}
	
	Super::Exit();
}

void UUAFLayeringEditorMode::CreateToolkit()
{
	Toolkit = MakeShareable(new FUAFLayeringEditorModeToolkit());
}

#undef LOCTEXT_NAMESPACE // "UAFLayeringEditorMode"
