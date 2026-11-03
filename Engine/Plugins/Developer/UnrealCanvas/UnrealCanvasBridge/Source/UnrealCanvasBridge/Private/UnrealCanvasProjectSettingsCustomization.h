// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "IDetailCustomization.h"
#include "Templates/SharedPointer.h"
#include "Widgets/Input/SComboBox.h"

class IPropertyHandle;

// Customizes UUnrealCanvasProjectSettings (Project Settings > Plugins > Unreal Canvas
// Bridge): replaces the free-text ProjectTarget property with a dropdown of
// targets discovered under <ProjectDir>/Config/<SharedFolderName>/. Rescans on every
// page open (CustomizeDetails fires each time the section is shown).
class FUnrealCanvasProjectSettingsCustomization : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance();

	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;

private:
	TSharedPtr<IPropertyHandle> TargetHandle;
	/** "(none)" + discovered folder names. */
	TArray<TSharedPtr<FString>> TargetOptions;
	TSharedPtr<SComboBox<TSharedPtr<FString>>> TargetCombo;
};
