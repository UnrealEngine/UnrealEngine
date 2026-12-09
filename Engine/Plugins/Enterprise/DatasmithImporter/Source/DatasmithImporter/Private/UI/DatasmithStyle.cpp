// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UI/DatasmithStyle.h"

#include "Framework/Application/SlateApplication.h"
#include "Styling/SlateStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateStyleMacros.h"
#include "Styling/SlateStyleRegistry.h"

TUniquePtr< FSlateStyleSet > FDatasmithStyle::DatasmithStyleInstance = NULL;

void FDatasmithStyle::Initialize()
{
	if (!DatasmithStyleInstance.IsValid())
	{
		DatasmithStyleInstance = Create();
		FSlateStyleRegistry::RegisterSlateStyle(*DatasmithStyleInstance);
	}
}

void FDatasmithStyle::Shutdown()
{
	if (DatasmithStyleInstance.IsValid())
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*DatasmithStyleInstance);
		DatasmithStyleInstance.Reset();
	}
}

FName FDatasmithStyle::GetStyleSetName()
{
	static FName StyleSetName(TEXT("DatasmithStyle"));
	return StyleSetName;
}

FName FDatasmithStyle::GetContextName()
{
	static FName ContextName(TEXT("Datasmith"));
	return ContextName;
}

#define RootToContentDir Style->RootToContentDir

TUniquePtr< FSlateStyleSet > FDatasmithStyle::Create()
{
	TUniquePtr< FSlateStyleSet > Style = MakeUnique<FSlateStyleSet>(GetStyleSetName());
	Style->SetContentRoot(FPaths::EnginePluginsDir() / TEXT("Enterprise"));
	return Style;
}

void FDatasmithStyle::SetIcon(const FString& StyleName, const FString& ResourcePath)
{
	FSlateStyleSet* Style = DatasmithStyleInstance.Get();

	FString Name(GetContextName().ToString());
	Name = Name + "." + StyleName;
	Style->Set(*Name, new IMAGE_BRUSH(ResourcePath, CoreStyleConstants::Icon40x40));

	Name += ".Small";
	Style->Set(*Name, new IMAGE_BRUSH(ResourcePath, CoreStyleConstants::Icon20x20));

	FSlateApplication::Get().GetRenderer()->ReloadTextureResources();
}

#undef RootToContentDir

const ISlateStyle& FDatasmithStyle::Get()
{
	check(DatasmithStyleInstance);
	return *DatasmithStyleInstance;
}
