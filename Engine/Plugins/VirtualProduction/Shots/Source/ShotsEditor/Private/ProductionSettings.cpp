// Copyright Epic Games, Inc. All Rights Reserved.
#include "ProductionSettings.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "LevelSequenceProjectSettings.h"
#include "Misc/ConfigCacheIni.h"
#include "MovieSceneToolsProjectSettings.h"
#include "Sections/MovieSceneSubSection.h"
#include "SourceControlHelpers.h"

#define LOCTEXT_NAMESPACE "ProductionSettings"

DEFINE_LOG_CATEGORY_STATIC(LogProductionSettings, Log, All)

namespace UE::Shots::ProductionSettings::Private
{
	constexpr int32 TopDownHBiasValue = -100;
	constexpr int32 BottomUpHBiasValue = 100;
};

FCinematicProduction::FCinematicProduction()
	: ProductionName(TEXT(""))
	, DefaultDisplayRate(FFrameRate(24, 1))
	, DefaultStartFrame(0)
	, SubsequencePriority(ESubsequencePriority::BottomUp)
{
}

FName UProductionSettings::GetContainerName() const
{
	return TEXT("Project");
}

FName UProductionSettings::GetCategoryName() const
{
	return TEXT("Plugins");
}

FName UProductionSettings::GetSectionName() const
{
	return TEXT("Production Settings");
}

void UProductionSettings::PostInitProperties()
{
	Super::PostInitProperties();

	// Register a callback to detect when a ULevelSequenceProjectSettings property has changed to be notified when the DefaultDisplayRate changes
	ULevelSequenceProjectSettings* LevelSequenceSettings = GetMutableDefault<ULevelSequenceProjectSettings>();
	LevelSequenceSettings->OnSettingChanged().AddUObject(this, &UProductionSettings::OnLevelSequenceSettingChanged);

	const UMovieSceneToolsProjectSettings* const MovieSceneToolsSettings = GetDefault<UMovieSceneToolsProjectSettings>();

	// Cache the original tooltips for these properties to reset if the active production is set to "None"
	FProperty* DefaultDisplayRateProperty = LevelSequenceSettings->GetClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(ULevelSequenceProjectSettings, DefaultDisplayRate));
	OriginalDefaultDisplayRateTooltip = DefaultDisplayRateProperty->GetMetaData(TEXT("ToolTip"));

	FProperty* DefaultStartTimeProperty = MovieSceneToolsSettings->GetClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMovieSceneToolsProjectSettings, DefaultStartTime));
	OriginalDefaultStartTimeTooltip = DefaultStartTimeProperty->GetMetaData(TEXT("ToolTip"));

	// Cache the original config value for the default display rate, so that it can be reset if the user sets their active production to "None"
	DefaultDisplayRateProjectSetting = LevelSequenceSettings->DefaultDisplayRate;

	// Load the serialized active production name from user settings
	const FString ConfigSection = UProductionSettings::StaticClass()->GetPathName();
	const FString PropertyName = GET_MEMBER_NAME_CHECKED(UProductionSettings, ActiveProductionName).ToString();

	FString LoadedProductionName;
	if (GConfig->GetString(*ConfigSection, *PropertyName, LoadedProductionName, GEditorPerProjectIni))
	{
		ActiveProductionName = *LoadedProductionName;
	}
	else
	{
		ActiveProductionName = NAME_None;
	}

	// Initialize the active production based on the serialized active production name
	ActiveProduction = Productions.FindByPredicate([ProductionName = ActiveProductionName](const FCinematicProduction& Other) { return Other.ProductionName == ProductionName; });

	// Apply the initial overrides to existing project settings based on the current active production
	if (ActiveProduction)
	{
		ApplySequencerSettingOverrides();
	}
}

void UProductionSettings::ApplySequencerSettingOverrides()
{
	// Modify the property flags and tooltip of these overridden sequencer settings
	// They should be read-only when driven by an active production, and writable when the active production is None
	ULevelSequenceProjectSettings* LevelSequenceSettings = GetMutableDefault<ULevelSequenceProjectSettings>();
	FProperty* DefaultDisplayRateProperty = LevelSequenceSettings->GetClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(ULevelSequenceProjectSettings, DefaultDisplayRate));
 
	UMovieSceneToolsProjectSettings* MovieSceneToolsSettings = GetMutableDefault<UMovieSceneToolsProjectSettings>();
 	FProperty* DefaultStartTimeProperty = MovieSceneToolsSettings->GetClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMovieSceneToolsProjectSettings, DefaultStartTime));

	if (ActiveProduction)
	{
		DefaultDisplayRateProperty->SetPropertyFlags(EPropertyFlags::CPF_EditConst);
		DefaultStartTimeProperty->SetPropertyFlags(EPropertyFlags::CPF_EditConst);

		const FText ToolTipAddition = LOCTEXT("ToolTipAddition", "This property is being driven by the active production. To edit this value, change the production settings or set a different active production.");

		DefaultDisplayRateProperty->SetMetaData(TEXT("ToolTip"), *FString::Printf(TEXT("%s\n\n%s"), *OriginalDefaultDisplayRateTooltip, *ToolTipAddition.ToString()));
		DefaultStartTimeProperty->SetMetaData(TEXT("ToolTip"), *FString::Printf(TEXT("%s\n\n%s"), *OriginalDefaultStartTimeTooltip, *ToolTipAddition.ToString()));
	}
	else
	{
		DefaultDisplayRateProperty->ClearPropertyFlags(EPropertyFlags::CPF_EditConst);
		DefaultStartTimeProperty->ClearPropertyFlags(EPropertyFlags::CPF_EditConst);

		DefaultDisplayRateProperty->SetMetaData(TEXT("ToolTip"), *OriginalDefaultDisplayRateTooltip);
		DefaultStartTimeProperty->SetMetaData(TEXT("ToolTip"), *OriginalDefaultStartTimeTooltip);
	}

	OverrideDefaultDisplayRate();
	OverrideDefaultStartTime();
	OverrideSubsequenceHierarchicalBias();
}

void UProductionSettings::OverrideDefaultDisplayRate()
{
	// Update the DefaultDisplayRate property of the level sequence project settings to the value of the active production
	// If there is no active production, the level sequence project setting is reset to its default config value
	ULevelSequenceProjectSettings* LevelSequenceSettings = GetMutableDefault<ULevelSequenceProjectSettings>();

	if (ActiveProduction)
	{
		const FText FrameRateText = ActiveProduction->DefaultDisplayRate.ToPrettyText();
		LevelSequenceSettings->DefaultDisplayRate = FrameRateText.ToString();
	}
	else
	{
		LevelSequenceSettings->DefaultDisplayRate = DefaultDisplayRateProjectSetting;
	}

	// Update the default display rate cvar to match
	if (IConsoleVariable* ConsoleVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("LevelSequence.DefaultDisplayRate")))
	{
		ConsoleVariable->Set(*LevelSequenceSettings->DefaultDisplayRate, ECVF_SetByProjectSetting);
	}
}

void UProductionSettings::OverrideDefaultStartTime()
{
	if (ActiveProduction)
	{
		// Update the DefaultStartTime property of the movie scene tools project settings to the value of the active production
		UMovieSceneToolsProjectSettings* MovieSceneToolsSettings = GetMutableDefault<UMovieSceneToolsProjectSettings>();

		MovieSceneToolsSettings->DefaultStartTime = ActiveProduction->DefaultDisplayRate.AsSeconds(FFrameNumber(ActiveProduction->DefaultStartFrame));
		MovieSceneToolsSettings->SaveConfig();
	}
}

void UProductionSettings::OverrideSubsequenceHierarchicalBias()
{
	if (ActiveProduction)
	{
		using namespace UE::Shots::ProductionSettings::Private;
		const int32 HierarchicalBiasValue = (ActiveProduction->SubsequencePriority == ESubsequencePriority::TopDown) ? TopDownHBiasValue : BottomUpHBiasValue;

		// Write the new HBias value to the MovieScene SubSection section of the editor per project config file
		const FString SubSectionClassPath = UMovieSceneSubSection::StaticClass()->GetPathName();
		const FString ParametersPropertyName = GET_MEMBER_NAME_CHECKED(UMovieSceneSubSection, Parameters).ToString();
		const FString HBiasPropertyName = GET_MEMBER_NAME_CHECKED(FMovieSceneSectionParameters, HierarchicalBias).ToString();

		GConfig->SetString(*SubSectionClassPath, *ParametersPropertyName, *FString::Printf(TEXT("(%s=%d)"), *HBiasPropertyName, HierarchicalBiasValue), GEditorPerProjectIni);

		// Update the CDO for the MovieScene SubSection so that new objects will use the new value 
		UMovieSceneSubSection* SubSectionCDO = GetMutableDefault<UMovieSceneSubSection>();
		SubSectionCDO->ReloadConfig();
	}
}

void UProductionSettings::PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FName PropertyName = PropertyChangedEvent.GetPropertyName();

	if (PropertyName == GET_MEMBER_NAME_CHECKED(UProductionSettings, Productions))
	{
		if (PropertyChangedEvent.ChangeType == EPropertyChangeType::ArrayAdd)
		{
			// Make sure the production name is unique
			const int32 ArrayIndex = PropertyChangedEvent.GetArrayIndex(PropertyChangedEvent.MemberProperty->GetFName().ToString());
			FCinematicProduction& NewProduction = Productions[ArrayIndex];

			const FName NameTemplate = TEXT("New Production");
			FName WorkingName = NameTemplate;
			int32 Suffix = 1;

			while (Productions.ContainsByPredicate([WorkingName](const FCinematicProduction& Other) { return Other.ProductionName == WorkingName; }))
			{
				WorkingName = *(FString::Printf(TEXT("%s %d"), *NameTemplate.ToString(), Suffix));
				Suffix++;
			}

			NewProduction.ProductionName = WorkingName;
		}
		else
		{
			// It is possible that a production was just deleted. If it was the active production, then that needs to be updated.
			// This attempts to reacquire the pointer to the active production, and if it no longer exists, it will be reset to nullptr.
			ActiveProduction = Productions.FindByPredicate([this](const FCinematicProduction& Other) { return Other.ProductionName == ActiveProductionName; });
			SetActiveProductionName();

			if (!ActiveProduction)
			{
				OverrideDefaultDisplayRate();
			}
		}
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(FCinematicProduction, ProductionName))
	{
		// If the active production's name property just changed, we need to update the serialized ActiveProductionName to match.
		// Note: We don't know if the edited property belonged to the active production, but if it did not, the ActiveProductionName will remain unchanged.
		SetActiveProductionName();
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(FCinematicProduction, DefaultDisplayRate))
	{
		OverrideDefaultDisplayRate();
		OverrideDefaultStartTime();
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(FCinematicProduction, DefaultStartFrame))
	{
		OverrideDefaultStartTime();
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(FCinematicProduction, SubsequencePriority))
	{
		OverrideSubsequenceHierarchicalBias();
	}
}

void UProductionSettings::OnLevelSequenceSettingChanged(UObject* Object, struct FPropertyChangedEvent& PropertyChangedEvent)
{
	if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(ULevelSequenceProjectSettings, DefaultDisplayRate))
	{
		const ULevelSequenceProjectSettings* const LevelSequenceSettings = GetDefault<ULevelSequenceProjectSettings>();
		DefaultDisplayRateProjectSetting = LevelSequenceSettings->DefaultDisplayRate;
	}
}

void UProductionSettings::SetActiveProduction(FName ProductionName)
{
	// Find and set the active production based on the input production name
	ActiveProduction = Productions.FindByPredicate([ProductionName](const FCinematicProduction& Other) { return Other.ProductionName == ProductionName; });
	SetActiveProductionName();

	// Apply the overrides based on the new active production (even if it is None, because some properties will be reset to default)
	ApplySequencerSettingOverrides();
}

void UProductionSettings::SetActiveProductionName()
{
	ActiveProductionName = ActiveProduction ? ActiveProduction->ProductionName : NAME_None;

	const FString ConfigSection = UProductionSettings::StaticClass()->GetPathName();
	const FString PropertyName = GET_MEMBER_NAME_CHECKED(UProductionSettings, ActiveProductionName).ToString();

	GConfig->SetString(*ConfigSection, *PropertyName, *ActiveProductionName.ToString(), GEditorPerProjectIni);
	GConfig->Flush(false, GEditorPerProjectIni);
}

#undef LOCTEXT_NAMESPACE