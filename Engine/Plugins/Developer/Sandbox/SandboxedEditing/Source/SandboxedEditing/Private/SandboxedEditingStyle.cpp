// Copyright Epic Games, Inc. All Rights Reserved.

#include "SandboxedEditingStyle.h"

#include "Styling/SlateStyleRegistry.h"

namespace UE::SandboxedEditing
{
FSandboxedEditingStyle& FSandboxedEditingStyle::Get()
{
	static FSandboxedEditingStyle Style;
	return Style;
}
	
FSandboxedEditingStyle::FSandboxedEditingStyle()
	: FSlateStyleSet("SandboxedEditingStyle")
{
	const FString PluginContentDir = FPaths::EnginePluginsDir() / TEXT("Developer") / TEXT("Sandbox") / TEXT("SandboxedEditing") / TEXT("Resources");
	const FString EngineEditorSlateDir = FPaths::EngineContentDir() / TEXT("Editor") / TEXT("Slate");
	SetContentRoot(PluginContentDir);
	SetCoreContentRoot(EngineEditorSlateDir);
	
	Set("SandboxedEditing.Icons.CreateNewSandbox", new FSlateColorBrush(FLinearColor::Red));
	
	FSlateStyleRegistry::RegisterSlateStyle(*this);
}

FSandboxedEditingStyle::~FSandboxedEditingStyle()
{
	FSlateStyleRegistry::UnRegisterSlateStyle(*this);
}
}
