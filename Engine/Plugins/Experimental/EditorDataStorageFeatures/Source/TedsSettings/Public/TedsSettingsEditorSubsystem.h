// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorSubsystem.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"

#include "TedsSettingsEditorSubsystem.generated.h"

class FTedsSettingsManager;

UCLASS()
class TEDSSETTINGS_API UTedsSettingsEditorSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:

	UTedsSettingsEditorSubsystem();

	const bool IsEnabled() const;

	DECLARE_MULTICAST_DELEGATE(FOnEnabledChanged)
	FOnEnabledChanged& OnEnabledChanged();

	// Finds an existing row (may be active or inactive) or adds a new inactive settings section row if no existing row is found.
	UE::Editor::DataStorage::RowHandle FindOrAddSettingsSection(const FName& ContainerName, const FName& CategoryName, const FName& SectionName);

protected: // USubsystem

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

private:

	TSharedPtr<FTedsSettingsManager> SettingsManager;
	FOnEnabledChanged EnabledChangedDelegate;

};
