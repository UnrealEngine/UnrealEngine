// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanLiveLinkSourceStyle.h"

#include "Styling/SlateStyleMacros.h"
#include "Styling/SlateStyleRegistry.h"



FMetaHumanLiveLinkSourceStyle::FMetaHumanLiveLinkSourceStyle() : FSlateStyleSet(TEXT("MetaHumanLiveLinkSourceStyle"))
{
	SetContentRoot(FPaths::EngineContentDir() / TEXT("Editor/Slate/Icons"));

	Set("Refresh", new IMAGE_BRUSH(TEXT("icon_Refresh_16x"), FVector2D(16, 16)));
}

void FMetaHumanLiveLinkSourceStyle::Register()
{
	FSlateStyleRegistry::RegisterSlateStyle(Get());
}

void FMetaHumanLiveLinkSourceStyle::Unregister()
{
	FSlateStyleRegistry::UnRegisterSlateStyle(Get());
}

FMetaHumanLiveLinkSourceStyle& FMetaHumanLiveLinkSourceStyle::Get()
{
	static FMetaHumanLiveLinkSourceStyle Inst;
	return Inst;
}