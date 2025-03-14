// Copyright Epic Games, Inc. All Rights Reserved.
#include "ProductionSettings.h"

#include "AssetToolsModule.h"
#include "Engine/Engine.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "LevelSequenceProjectSettings.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "MovieSceneToolsProjectSettings.h"
#include "NamingTokensEngineSubsystem.h"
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
	: ProductionName()
	, DefaultDisplayRate(FFrameRate(24, 1))
	, DefaultStartFrame(0)
	, SubsequencePriority(ESubsequencePriority::BottomUp)
{
	if (!ProductionID.IsValid())
	{
		ProductionID = FGuid::NewGuid();
	}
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

	CacheProjectDefaults();

	// Cache the original values for these tooltips to reset if the active production is set to "None"
	const ULevelSequenceProjectSettings* const LevelSequenceSettings = GetMutableDefault<ULevelSequenceProjectSettings>();
	FProperty* DefaultDisplayRateProperty = LevelSequenceSettings->GetClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(ULevelSequenceProjectSettings, DefaultDisplayRate));
	OriginalDefaultDisplayRateTooltip = DefaultDisplayRateProperty->GetMetaData(TEXT("ToolTip"));

	const UMovieSceneToolsProjectSettings* const MovieSceneToolsSettings = GetDefault<UMovieSceneToolsProjectSettings>();
	FProperty* DefaultStartTimeProperty = MovieSceneToolsSettings->GetClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UMovieSceneToolsProjectSettings, DefaultStartTime));
	OriginalDefaultStartTimeTooltip = DefaultStartTimeProperty->GetMetaData(TEXT("ToolTip"));

	// Load the serialized active production name from user settings
	const FString ConfigSection = UProductionSettings::StaticClass()->GetPathName();
	const FString PropertyName = GET_MEMBER_NAME_CHECKED(UProductionSettings, ActiveProductionName).ToString();

	FString LoadedProductionName;
	if (GConfig->GetString(*ConfigSection, *PropertyName, LoadedProductionName, GEditorPerProjectIni))
	{
		ActiveProductionName = LoadedProductionName;
	}
	else
	{
		ActiveProductionName = FString(TEXT(""));
	}

	// Initialize the active production based on the serialized active production name
	ActiveProduction = Productions.FindByPredicate([ProductionName = ActiveProductionName](const FCinematicProduction& Other) { return Other.ProductionName == ProductionName; });

	// Apply the initial overrides to existing project settings based on the current active production
	if (ActiveProduction)
	{
		ApplyProjectOverrides();
	}

	// Register a filter with the naming tokens subsystem to apply the active production's namespace deny list when evaluating tokens
	auto RegisterNamespaceFilter = [this]()
		{
			UNamingTokensEngineSubsystem* NamingTokensSubsystem = GEngine->GetEngineSubsystem<UNamingTokensEngineSubsystem>();
			NamingTokensSubsystem->RegisterNamespaceFilter("CinematicProductionSettings", FFilterNamespace::CreateUObject(this, &UProductionSettings::FilterNamingTokenNamespaces));
		};

	FCoreDelegates::OnPostEngineInit.AddLambda(RegisterNamespaceFilter);
}

void UProductionSettings::CacheProjectDefaults()
{
	// Cache the original values for these properties to reset if the active production is set to "None"
	const ULevelSequenceProjectSettings* const LevelSequenceSettings = GetMutableDefault<ULevelSequenceProjectSettings>();
	ProjectDefaultDisplayRate = LevelSequenceSettings->DefaultDisplayRate;

	const UMovieSceneToolsProjectSettings* const MovieSceneToolsSettings = GetDefault<UMovieSceneToolsProjectSettings>();
	ProjectDefaultStartTime = MovieSceneToolsSettings->DefaultStartTime;
}

void UProductionSettings::ApplyProjectOverrides()
{
	// Modify the property flags and tooltip of these overridden project settings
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
	OverrideDefaultAssetNames();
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
		LevelSequenceSettings->DefaultDisplayRate = ProjectDefaultDisplayRate;
	}

	// Update the default display rate cvar to match
	if (IConsoleVariable* ConsoleVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("LevelSequence.DefaultDisplayRate")))
	{
		ConsoleVariable->Set(*LevelSequenceSettings->DefaultDisplayRate, ECVF_SetByProjectSetting);
	}
}

void UProductionSettings::OverrideDefaultStartTime()
{
	// Update the DefaultStartTime property of the movie scene tools project settings to the value of the active production
	// If there is no active production, the movie scene tools project setting is reset to its default config value
	UMovieSceneToolsProjectSettings* MovieSceneToolsSettings = GetMutableDefault<UMovieSceneToolsProjectSettings>();

	if (ActiveProduction)
	{
		MovieSceneToolsSettings->DefaultStartTime = ActiveProduction->DefaultDisplayRate.AsSeconds(FFrameNumber(ActiveProduction->DefaultStartFrame));
	}
	else
	{
		MovieSceneToolsSettings->DefaultStartTime = ProjectDefaultStartTime;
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
		GConfig->Flush(false, GEditorPerProjectIni);

		// Update the CDO for the MovieScene SubSection so that new objects will use the new value 
		UMovieSceneSubSection* SubSectionCDO = GetMutableDefault<UMovieSceneSubSection>();
		SubSectionCDO->ReloadConfig();
	}
}

void UProductionSettings::OverrideDefaultAssetNames()
{
	if (ActiveProduction)
	{
		IAssetTools& AssetTools = FModuleManager::GetModuleChecked<FAssetToolsModule>("AssetTools").Get();

		// Register all of the active production's default asset names with the asset tools
		for (const TPair<TObjectPtr<const UClass>, FString>& Naming : ActiveProduction->DefaultAssetNames)
		{
			if (Naming.Key)
			{
				// Before registering a new default name with AssetTools, cache the existing value (if it exists) so we can reset it later
				TOptional<FString> ExistingDefaultName = AssetTools.GetDefaultAssetNameForClass(Naming.Key);
				if (ExistingDefaultName.IsSet() && !ProjectDefaultAssetNames.Contains(Naming.Key))
				{
					ProjectDefaultAssetNames.Add(Naming.Key, ExistingDefaultName.GetValue());
				}

				AssetTools.RegisterDefaultAssetNameForClass(Naming.Key, Naming.Value);
			}
		}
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
			Productions[ArrayIndex].ProductionName = GetUniqueProductionName();

			// Reset the active production pointer, in case the array was reallocated
			ActiveProduction = Productions.FindByPredicate([this](const FCinematicProduction& Other) { return Other.ProductionName == ActiveProductionName; });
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

		ProductionListChangedDelegate.Broadcast();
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

void UProductionSettings::AddProduction()
{
	const int32 ArrayIndex = Productions.Add(FCinematicProduction());

	// Reset the active production pointer, in case the array was reallocated
	ActiveProduction = Productions.FindByPredicate([this](const FCinematicProduction& Other) { return Other.ProductionName == ActiveProductionName; });

	TryUpdateDefaultConfigFile();

	ProductionListChangedDelegate.Broadcast();
}

void UProductionSettings::AddProduction(const FCinematicProduction& ProductionToAdd)
{
	Productions.Add(ProductionToAdd);

	// Reset the active production pointer, in case the array was reallocated
	ActiveProduction = Productions.FindByPredicate([this](const FCinematicProduction& Other) { return Other.ProductionName == ActiveProductionName; });

	TryUpdateDefaultConfigFile();

	ProductionListChangedDelegate.Broadcast();
}

void UProductionSettings::DuplicateProduction(FGuid ProductionID)
{
	const FCinematicProduction* ProductionToCopy = Productions.FindByPredicate([ProductionID](const FCinematicProduction& Other) { return Other.ProductionID == ProductionID; });
	if (ProductionToCopy)
	{
		FCinematicProduction DuplicateProduction = *ProductionToCopy;

		// Give the duplicate production its own GUID and a unique name
		DuplicateProduction.ProductionID = FGuid::NewGuid();
		DuplicateProduction.ProductionName = GetUniqueProductionName(ProductionToCopy->ProductionName);

		Productions.Add(DuplicateProduction);

		// Reset the active production pointer, in case the array was reallocated
		ActiveProduction = Productions.FindByPredicate([this](const FCinematicProduction& Other) { return Other.ProductionName == ActiveProductionName; });

		TryUpdateDefaultConfigFile();

		ProductionListChangedDelegate.Broadcast();
	}
}

void UProductionSettings::DeleteProduction(FGuid ProductionID)
{
	if (!ProductionID.IsValid())
	{
		return;
	}

	int32 IndexToDelete = Productions.IndexOfByPredicate([ProductionID](const FCinematicProduction& Other) { return Other.ProductionID == ProductionID; });

	if (IndexToDelete != INDEX_NONE)
	{
		// Determine whether this was the active production before removing it
		const bool bIsActiveProduction = IsActiveProduction(ProductionID);

		Productions.RemoveAt(IndexToDelete);

		if (bIsActiveProduction)
		{
			SetActiveProduction(ProductionID);
		}

		TryUpdateDefaultConfigFile();

		ProductionListChangedDelegate.Broadcast();
	}
}

void UProductionSettings::RenameProduction(FGuid ProductionID, FString NewName)
{
	FCinematicProduction* Production = Productions.FindByPredicate([ProductionID](const FCinematicProduction& Other) { return Other.ProductionID == ProductionID; });
	if (Production)
	{
		Production->ProductionName = NewName;
		SetActiveProductionName();
		TryUpdateDefaultConfigFile();
	}
}

const FCinematicProduction* UProductionSettings::GetProduction(FGuid ProductionID) const
{
	if (!ProductionID.IsValid())
	{
		return nullptr;
	}

	return Productions.FindByPredicate([ProductionID](const FCinematicProduction& Other) { return Other.ProductionID == ProductionID; });
}

FCinematicProduction* UProductionSettings::GetActiveProduction() const
{
	return ActiveProduction;
}

void UProductionSettings::SetActiveProduction(FGuid ProductionID)
{
	// If the active production is currently None, before setting it and applying the project overrides, cache some project defaults to restore later if the active production is set to None again
	if (!ActiveProduction)
	{
		CacheProjectDefaults();
	}

	if (ActiveProduction)
	{
		// Unregister any default asset names that the previously active production had set
		// Then, restore the corresponding project default asset names
		IAssetTools& AssetTools = FModuleManager::GetModuleChecked<FAssetToolsModule>("AssetTools").Get();

		for (const TPair<TObjectPtr<const UClass>, FString>& Naming : ActiveProduction->DefaultAssetNames)
		{
			AssetTools.UnregisterDefaultAssetNameForClass(Naming.Key);

			if (ProjectDefaultAssetNames.Contains(Naming.Key))
			{
				AssetTools.RegisterDefaultAssetNameForClass(Naming.Key, ProjectDefaultAssetNames[Naming.Key]);
			}
		}
	}

	ActiveProduction = Productions.FindByPredicate([ProductionID](const FCinematicProduction& Other) { return Other.ProductionID == ProductionID; });
	SetActiveProductionName();

	// Apply the overrides based on the new active production (even if it is None, because some properties will be reset to default)
	ApplyProjectOverrides();

	ActiveProductionChangedDelegate.Broadcast();
}

bool UProductionSettings::IsActiveProduction(FGuid ProductionID) const
{
	if (ActiveProduction && ProductionID.IsValid())
	{
		return (ProductionID == ActiveProduction->ProductionID);
	}
	return false;
}

FFrameRate UProductionSettings::GetActiveDisplayRate() const
{
	if (ActiveProduction)
	{
		return ActiveProduction->DefaultDisplayRate;
	}

	// If there is no active production, return the current level sequence project setting instead
	const ULevelSequenceProjectSettings* const LevelSequenceSettings = GetDefault<ULevelSequenceProjectSettings>();

	FFrameRate DefaultSetting;
	TryParseString(DefaultSetting, *LevelSequenceSettings->DefaultDisplayRate);

	return DefaultSetting;
}

int32 UProductionSettings::GetActiveStartFrame() const
{
	if (ActiveProduction)
	{
		return ActiveProduction->DefaultStartFrame;
	}

	// If there is no active production, compute the equivalent frame number from the current movie scene tools project setting instead
	const UMovieSceneToolsProjectSettings* const MovieSceneToolsSettings = GetDefault<UMovieSceneToolsProjectSettings>();
	const double StartTimeInSeconds = MovieSceneToolsSettings->DefaultStartTime;

	FFrameRate DefaultFrameRate = GetActiveDisplayRate();
	return DefaultFrameRate.AsFrameNumber(StartTimeInSeconds).Value;
}

ESubsequencePriority UProductionSettings::GetActiveSubsequencePriority() const
{
	using namespace UE::Shots::ProductionSettings::Private;

	if (ActiveProduction)
	{
		return ActiveProduction->SubsequencePriority;
	}

	// If there is no active production, return the value based on the current movie scene subsection setting
	const UMovieSceneSubSection* const SubSectionCDO = GetDefault<UMovieSceneSubSection>();

	if (SubSectionCDO->Parameters.HierarchicalBias == TopDownHBiasValue)
	{
		return ESubsequencePriority::TopDown;
	}
	return ESubsequencePriority::BottomUp;
}

void UProductionSettings::SetDisplayRate(FGuid ProductionID, FFrameRate DisplayRate)
{
	FCinematicProduction* Production = Productions.FindByPredicate([ProductionID](const FCinematicProduction& Other) { return Other.ProductionID == ProductionID; });
	if (Production)
	{
		Production->DefaultDisplayRate = DisplayRate;

		if (IsActiveProduction(ProductionID))
		{
			OverrideDefaultDisplayRate();
			OverrideDefaultStartTime();
		}

		TryUpdateDefaultConfigFile();
	}
}

void UProductionSettings::SetStartFrame(FGuid ProductionID, int32 StartFrame)
{
	FCinematicProduction* Production = Productions.FindByPredicate([ProductionID](const FCinematicProduction& Other) { return Other.ProductionID == ProductionID; });
	if (Production)
	{
		Production->DefaultStartFrame = StartFrame;

		if (IsActiveProduction(ProductionID))
		{
			OverrideDefaultStartTime();
		}

		TryUpdateDefaultConfigFile();
	}
}

void UProductionSettings::SetSubsequencePriority(FGuid ProductionID, ESubsequencePriority Priority)
{
	FCinematicProduction* Production = Productions.FindByPredicate([ProductionID](const FCinematicProduction& Other) { return Other.ProductionID == ProductionID; });
	if (Production)
	{
		Production->SubsequencePriority = Priority;

		if (IsActiveProduction(ProductionID))
		{
			OverrideSubsequenceHierarchicalBias();
		}

		TryUpdateDefaultConfigFile();
	}
}

void UProductionSettings::AddNamespaceToDenyList(FGuid ProductionID, const FString& Namespace)
{
	FCinematicProduction* Production = Productions.FindByPredicate([ProductionID](const FCinematicProduction& Other) { return Other.ProductionID == ProductionID; });
	if (Production)
	{
		Production->NamingTokenNamespaceDenyList.Add(Namespace);
		TryUpdateDefaultConfigFile();
	}
}

void UProductionSettings::RemoveNamespaceFromDenyList(FGuid ProductionID, const FString& Namespace)
{
	FCinematicProduction* Production = Productions.FindByPredicate([ProductionID](const FCinematicProduction& Other) { return Other.ProductionID == ProductionID; });
	if (Production)
	{
		Production->NamingTokenNamespaceDenyList.Remove(Namespace);
		TryUpdateDefaultConfigFile();
	}
}

void UProductionSettings::FilterNamingTokenNamespaces(TSet<FString>& Namespaces)
{
	if (ActiveProduction)
	{
		for (const FString& Namespace : ActiveProduction->NamingTokenNamespaceDenyList)
		{
			Namespaces.Remove(Namespace);
		}
	}
}

void UProductionSettings::AddAssetNaming(FGuid ProductionID, const UClass* AssetClass, const FString& DefaultName)
{
	if (!AssetClass)
	{
		return;
	}

	FCinematicProduction* Production = Productions.FindByPredicate([ProductionID](const FCinematicProduction& Other) { return Other.ProductionID == ProductionID; });
	if (Production)
	{
		Production->DefaultAssetNames.Add(AssetClass, DefaultName);

		if (IsActiveProduction(ProductionID))
		{
			IAssetTools& AssetTools = FModuleManager::GetModuleChecked<FAssetToolsModule>("AssetTools").Get();

			// If there is an existing name registered with AssetTools for this class, cache it before overriding it
			TOptional<FString> ExistingDefaultName = AssetTools.GetDefaultAssetNameForClass(AssetClass);
			if (ExistingDefaultName.IsSet() && !ProjectDefaultAssetNames.Contains(AssetClass))
			{
				ProjectDefaultAssetNames.Add(AssetClass, ExistingDefaultName.GetValue());
			}

			// Register the new default asset name with AssetTools
			AssetTools.RegisterDefaultAssetNameForClass(AssetClass, DefaultName);
		}

		TryUpdateDefaultConfigFile();
	}
}

void UProductionSettings::RemoveAssetNaming(FGuid ProductionID, const UClass* AssetClass)
{
	if (!AssetClass)
	{
		return;
	}

	FCinematicProduction* Production = Productions.FindByPredicate([ProductionID](const FCinematicProduction& Other) { return Other.ProductionID == ProductionID; });
	if (Production)
	{
		Production->DefaultAssetNames.Remove(AssetClass);

		if (IsActiveProduction(ProductionID))
		{
			IAssetTools& AssetTools = FModuleManager::GetModuleChecked<FAssetToolsModule>("AssetTools").Get();

			// Unregister the asset naming from AssetTools
			AssetTools.UnregisterDefaultAssetNameForClass(AssetClass);

			// If we had previously cached a default name (before this production overrode it) restore that name now
			if (ProjectDefaultAssetNames.Contains(AssetClass))
			{
				AssetTools.RegisterDefaultAssetNameForClass(AssetClass, ProjectDefaultAssetNames[AssetClass]);
			}
		}

		TryUpdateDefaultConfigFile();
	}
}

void UProductionSettings::AddTemplateFolder(FGuid ProductionID, const FString& Path, bool bCreateIfMissing)
{
	FCinematicProduction* Production = Productions.FindByPredicate([ProductionID](const FCinematicProduction& Other) { return Other.ProductionID == ProductionID; });
	if (Production)
	{
		FFolderTemplate NewTemplate;
		NewTemplate.InternalPath = Path;
		NewTemplate.bCreateIfMissing = bCreateIfMissing;

		Production->TemplateFolders.Add(MoveTemp(NewTemplate));
		TryUpdateDefaultConfigFile();
	}
}

void UProductionSettings::RemoveTemplateFolder(FGuid ProductionID, const FString& Path)
{
	FCinematicProduction* Production = Productions.FindByPredicate([ProductionID](const FCinematicProduction& Other) { return Other.ProductionID == ProductionID; });
	if (Production)
	{
		int32 IndexToDelete = Production->TemplateFolders.IndexOfByPredicate([Path](const FFolderTemplate& Other) { return Other.InternalPath == Path; });
		if (Production->TemplateFolders.IsValidIndex(IndexToDelete))
		{
			Production->TemplateFolders.RemoveAt(IndexToDelete);
		}

		TryUpdateDefaultConfigFile();
	}
}

void UProductionSettings::SetTemplateFolderHierarchy(FGuid ProductionID, const TArray<FFolderTemplate>& TemplateHierarchy)
{
	FCinematicProduction* Production = Productions.FindByPredicate([ProductionID](const FCinematicProduction& Other) { return Other.ProductionID == ProductionID; });
	if (Production)
	{
		Production->TemplateFolders = TemplateHierarchy;

		TryUpdateDefaultConfigFile();
	}
}

void UProductionSettings::SetActiveDisplayRate(FFrameRate DisplayRate)
{
	if (ActiveProduction)
	{
		SetDisplayRate(ActiveProduction->ProductionID, DisplayRate);
	}
}

void UProductionSettings::SetActiveStartFrame(int32 StartFrame)
{
	if (ActiveProduction)
	{
		SetStartFrame(ActiveProduction->ProductionID, StartFrame);
	}
}

void UProductionSettings::SetActiveSubsequencePriority(ESubsequencePriority Priority)
{
	if (ActiveProduction)
	{
		SetSubsequencePriority(ActiveProduction->ProductionID, Priority);
	}
}

void UProductionSettings::SetActiveProductionName()
{
	ActiveProductionName = ActiveProduction ? ActiveProduction->ProductionName : FString(TEXT(""));

	const FString ConfigSection = UProductionSettings::StaticClass()->GetPathName();
	const FString PropertyName = GET_MEMBER_NAME_CHECKED(UProductionSettings, ActiveProductionName).ToString();

	GConfig->SetString(*ConfigSection, *PropertyName, *ActiveProductionName, GEditorPerProjectIni);
	GConfig->Flush(false, GEditorPerProjectIni);
}

FString UProductionSettings::GetUniqueProductionName() const
{
	const FText BaseName = LOCTEXT("NewProductionBaseName", "NewProduction");
	return GetUniqueProductionName(BaseName.ToString());
}

FString UProductionSettings::GetUniqueProductionName(const FString& BaseName) const
{
	// This implementation is based on a similar utility in AssetTools for creating a unique asset name.
	// If the input BaseName does not end in a numeric character, then a 1 will be appended to it.
	// If it already ends in a numeric character, then that number will get incremented.
	// Ex: NewProduction -> NewProduction1
	// Ex: NewProduction1 -> NewProduction2

	// Find the index in the string of the last non-numeric character
	int32 CharIndex = BaseName.Len() - 1;
	while (CharIndex >= 0 && BaseName[CharIndex] >= TEXT('0') && BaseName[CharIndex] <= TEXT('9'))
	{
		--CharIndex;
	}

	// Trim the numeric characters off the end of the BaseName string, but remember the integer that was trimmed off to increment and append to the output
	int32 IntSuffix = 1;
	FString TrimmedBaseName = BaseName;
	if (CharIndex >= 0 && CharIndex < BaseName.Len() - 1)
	{
		TrimmedBaseName = BaseName.Left(CharIndex + 1);

		const FString TrailingInteger = BaseName.RightChop(CharIndex + 1);
		IntSuffix = FCString::Atoi(*TrailingInteger) + 1;
	}

	FString WorkingName = TrimmedBaseName;
	while (Productions.ContainsByPredicate([WorkingName](const FCinematicProduction& Other) { return Other.ProductionName == WorkingName; }))
	{
		WorkingName = FString::Printf(TEXT("%s%d"), *TrimmedBaseName, IntSuffix);
		IntSuffix++;
	}

	return WorkingName;
}

#undef LOCTEXT_NAMESPACE
