// Copyright Epic Games, Inc. All Rights Reserved.

#include "DirectMeshControlStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/SlateTypes.h"
#include "Styling/CoreStyle.h"
#include "SlateOptMacros.h"

TSharedPtr< FSlateStyleSet > FDirectMeshControlStyle::StyleSet = nullptr;

TSharedPtr< class ISlateStyle > FDirectMeshControlStyle::Get()
{
	return StyleSet;
}

FName FDirectMeshControlStyle::GetStyleSetName()
{
	static FName StyleName(TEXT("DirectMeshControlStyle"));
	return StyleName;
}

BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION

void FDirectMeshControlStyle::Initialize()
{
	// Only register once
	if (StyleSet.IsValid())
	{
		return;
	}
	
	StyleSet = MakeShareable(new FSlateStyleSet(GetStyleSetName()));
	StyleSet->SetContentRoot(FPaths::EngineContentDir() / TEXT("Editor/Slate"));
	StyleSet->SetCoreContentRoot(FPaths::EngineContentDir() / TEXT("Slate"));

	FSlateStyleRegistry::RegisterSlateStyle(*StyleSet.Get());
};

END_SLATE_FUNCTION_BUILD_OPTIMIZATION

void FDirectMeshControlStyle::Shutdown()
{
	if (StyleSet.IsValid())
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*StyleSet.Get());
		ensure(StyleSet.IsUnique());
		StyleSet.Reset();
	}
}