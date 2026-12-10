// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Subsystems/LocalizationSubsystem.h"

#include "Internationalization/TextLocalizationManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LocalizationSubsystem)

void ULocalizationSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	TextRevisionChangedHandle = FTextLocalizationManager::Get().OnTextRevisionChangedEvent.AddUObject(
		this, &ULocalizationSubsystem::HandleTextRevisionChanged);
}

void ULocalizationSubsystem::Deinitialize()
{
	FTextLocalizationManager::Get().OnTextRevisionChangedEvent.Remove(TextRevisionChangedHandle);
	TextRevisionChangedHandle.Reset();

	Super::Deinitialize();
}

void ULocalizationSubsystem::HandleTextRevisionChanged()
{
	OnLocalizationDataChanged.Broadcast();
}
