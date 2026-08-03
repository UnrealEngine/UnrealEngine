// Copyright Epic Games, Inc. All Rights Reserved.

#include "InstanceDataObjectFixupToolStyle.h"

#include "Styling/SlateStyleRegistry.h"

TUniquePtr<FSlateStyleSet> FInstanceDataObjectFixupToolStyle::StyleInstance = nullptr;

void FInstanceDataObjectFixupToolStyle::Initialize()
{
	if (!StyleInstance.IsValid())
	{
		StyleInstance = Create();
		FSlateStyleRegistry::RegisterSlateStyle(*StyleInstance);
	}
}

void FInstanceDataObjectFixupToolStyle::Shutdown()
{
	if (ensure(StyleInstance.IsValid()))
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*StyleInstance);
		StyleInstance.Reset();
	}
}

const ISlateStyle& FInstanceDataObjectFixupToolStyle::Get()
{
	checkf(StyleInstance.IsValid(), TEXT("FInstanceDataObjectFixupToolStyle has not been initialized"));
	return *StyleInstance;
}

TUniquePtr<FSlateStyleSet> FInstanceDataObjectFixupToolStyle::Create()
{
	TUniquePtr<FSlateStyleSet> Style = MakeUnique<FSlateStyleSet>("InstanceDataObjectFixupToolStyle");

	Style->Set("LoosePropertyFixupTool.Padding.None", 0.f);
	Style->Set("LoosePropertyFixupTool.Padding.Small", 4.f);
	Style->Set("LoosePropertyFixupTool.Padding.Normal", 8.f);
	Style->Set("LoosePropertyFixupTool.Padding.Big", 8.f);

	return Style;
}
