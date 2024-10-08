// Copyright Epic Games, Inc. All Rights Reserved.

#include "SoundBaseDetails.h"

#include "IAudioPropertiesDetailsInjector.h"
#include "DetailLayoutBuilder.h"
#include "IPropertyUtilities.h"
#include "Modules/ModuleManager.h"
#include "PropertyHandle.h"
#include "Sound/AudioSettings.h"
#include "Sound/SoundBase.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"

TSharedRef<IDetailCustomization> FSoundBaseDetails::MakeInstance()
{
	return MakeShareable(new FSoundBaseDetails);
}

FSoundBaseDetails::~FSoundBaseDetails()
{
}

void FSoundBaseDetails::PendingDelete()
{
	if (AudioPropertiesInjector.IsValid())
	{
		AudioPropertiesInjector->UnbindFromPropertySheetChanges();
	}
}

void FSoundBaseDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	if (!FModuleManager::Get().IsModuleLoaded("AudioProperties") || !FModuleManager::Get().IsModuleLoaded("AudioPropertiesEditor"))
	{
		DetailBuilder.HideCategory("AudioProperties");
	}
	else
	{
		InjectPropertySheetView(DetailBuilder);
	}
}

void FSoundBaseDetails::InjectPropertySheetView(IDetailLayoutBuilder& DetailBuilder)
{
	check(FModuleManager::Get().IsModuleLoaded("AudioPropertiesEditor"))

	FString ModuleFileName = "UnrealEditor-AudioPropertiesEditor.dll";

#if !IS_MONOLITHIC
	ModuleFileName = FModuleManager::Get().GetModuleFilename("AudioPropertiesEditor");
#endif

	void* AudioPropertiesEditorModuleDllHandle = FPlatformProcess::GetDllHandle(*ModuleFileName);

	if (!AudioPropertiesEditorModuleDllHandle)
	{
		return;
	}

	typedef IAudioPropertiesDetailsInjector* (*CreateInjectorFunc)();
	CreateInjectorFunc CreateInjector = (CreateInjectorFunc)FPlatformProcess::GetDllExport(AudioPropertiesEditorModuleDllHandle, TEXT("CreateAudioPropertiesDetailsInjectorExtern"));

	if (!CreateInjector)
	{
		return;
	}

	IAudioPropertiesDetailsInjector* RawInjector = CreateInjector();
	if (RawInjector != nullptr)
	{
		AudioPropertiesInjector = TSharedPtr<IAudioPropertiesDetailsInjector>(RawInjector);
	}
	

	if (!AudioPropertiesInjector.IsValid())
	{
		return;
	}

	TSharedRef<IPropertyHandle> PropertySheetHandle = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(USoundBase, AudioPropertiesSheet));

	if (!PropertySheetHandle->IsValidHandle())
	{
		UE_LOG(LogInit, Log, TEXT("Invalid Property Sheet Handle found when customizing SoundBase details, property sheet view will not be injected"))
		return;
	}

	AudioPropertiesInjector->CustomizeInjectedPropertiesDetails(DetailBuilder, PropertySheetHandle);
	AudioPropertiesInjector->BindDetailCustomizationToPropertySheetChanges(DetailBuilder, PropertySheetHandle);
}