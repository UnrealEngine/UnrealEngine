// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UI/TimecodeSynchronizerEditorStyle.h"

#include "Brushes/SlateImageBrush.h"
#include "Misc/Paths.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleMacros.h"
#include "Styling/SlateStyleRegistry.h"

namespace TimecodeSynchronizerStyle
{
	const FName NAME_StyleName(TEXT("TimecodeSynchronizerStyle"));
	const FName NAME_ContextName(TEXT("TimecodeSynchronizer"));

	static TUniquePtr<FSlateStyleSet> StyleInstance;
}

#define RootToContentDir TimecodeSynchronizerStyle::StyleInstance->RootToContentDir

void FTimecodeSynchronizerEditorStyle::Register()
{
	TimecodeSynchronizerStyle::StyleInstance = MakeUnique<FSlateStyleSet>(TimecodeSynchronizerStyle::NAME_StyleName);
	TimecodeSynchronizerStyle::StyleInstance->SetContentRoot(FPaths::EnginePluginsDir() / TEXT("Media/TimecodeSynchronizer/Content/Editor/Icons"));

	TimecodeSynchronizerStyle::StyleInstance->Set("ClassThumbnail.TimecodeSynchronizer", new IMAGE_BRUSH("TimecodeSynchronizer_64x", CoreStyleConstants::Icon64x64));
	TimecodeSynchronizerStyle::StyleInstance->Set("ClassIcon.TimecodeSynchronizer", new IMAGE_BRUSH("TimecodeSynchronizer_20x", CoreStyleConstants::Icon20x20));

	TimecodeSynchronizerStyle::StyleInstance->Set("Console", new IMAGE_BRUSH("Icon_TimecodeSynchronizer_40x", CoreStyleConstants::Icon40x40));
	TimecodeSynchronizerStyle::StyleInstance->Set("Console.Small", new IMAGE_BRUSH("Icon_TimecodeSynchronizer_20x", CoreStyleConstants::Icon20x20));
	TimecodeSynchronizerStyle::StyleInstance->Set("Synchronized", new IMAGE_BRUSH("Icon_Synchronized_40x", CoreStyleConstants::Icon40x40));
	TimecodeSynchronizerStyle::StyleInstance->Set("Synchronized.Small", new IMAGE_BRUSH("Icon_Synchronized_40x", CoreStyleConstants::Icon20x20));
	TimecodeSynchronizerStyle::StyleInstance->Set("Stop", new IMAGE_BRUSH("Icon_Stop_40x", CoreStyleConstants::Icon40x40));
	TimecodeSynchronizerStyle::StyleInstance->Set("Stop.Small", new IMAGE_BRUSH("Icon_Stop_40x", CoreStyleConstants::Icon20x20));
	TimecodeSynchronizerStyle::StyleInstance->Set("SynchronizationWidget.Small", new IMAGE_BRUSH("Icon_SynchronizationWidget_20x", CoreStyleConstants::Icon20x20));

	FSlateStyleRegistry::RegisterSlateStyle(*TimecodeSynchronizerStyle::StyleInstance.Get());
}

void FTimecodeSynchronizerEditorStyle::Unregister()
{
	FSlateStyleRegistry::UnRegisterSlateStyle(*TimecodeSynchronizerStyle::StyleInstance.Get());
	TimecodeSynchronizerStyle::StyleInstance.Reset();
}

FName FTimecodeSynchronizerEditorStyle::GetStyleSetName()
{
	return TimecodeSynchronizerStyle::NAME_StyleName;
}

const ISlateStyle& FTimecodeSynchronizerEditorStyle::Get()
{
	check(TimecodeSynchronizerStyle::StyleInstance.IsValid());
	return *TimecodeSynchronizerStyle::StyleInstance.Get();
}

#undef RootToContentDir
