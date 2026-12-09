// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PluginLocalizationTargetValidator.h"

#include "Interfaces/IPluginManager.h"
#include "Logging/TokenizedMessage.h"
#include "Misc/DataValidation.h"
#include "PluginLocalizationToolsSettings.h"
#include "PluginLocalizationUtils.h"
#include "DataValidationFixers.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PluginLocalizationTargetValidator)

#define LOCTEXT_NAMESPACE "PluginLocalizationTools"

namespace UE::PluginLocalizationTargetValidator::Private
{
	bool AddModularLocalizationTarget(TSharedPtr<IPlugin> Plugin)
	{
		FText OutError;
		return UE::PluginLocalizationUtils::AddModularLocalizationTarget(Plugin, OutError, true);
	}
}

bool UPluginLocalizationTargetValidator::IsEnabled() const
{
	return Super::IsEnabled() && GetDefault<UPluginLocalizationToolsSettings>()->bEnableDataValidator && UE::PluginLocalizationUtils::CVarPluginLocalization.GetValueOnAnyThread();
}

void UPluginLocalizationTargetValidator::PostAssetValidation(TArray<TSharedRef<FTokenizedMessage>>& OutMessages)
{
	PluginsTested.Reset();
	PluginMountPointsTested.Reset();
}

bool UPluginLocalizationTargetValidator::CanValidateAsset_Implementation(const FAssetData& InAssetData, UObject* InObject, FDataValidationContext& InContext) const
{
	if (!InObject)
	{
		return false;
	}

	const bool bNotValidated = ExtractValidationState(InContext) == EDataValidationResult::NotValidated;

	const EDataValidationUsecase Usecase = InContext.GetValidationUsecase();
	return bNotValidated && (Usecase == EDataValidationUsecase::Save || Usecase == EDataValidationUsecase::PreSubmit);
}

/**
* Note that Validation only runs for Save and PreSubmit use case, see CanValidateAsset_Implementation()
*/
EDataValidationResult UPluginLocalizationTargetValidator::ValidateLoadedAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& Context)
{
	FName PackageMountPoint = UE::PluginLocalizationUtils::FindPackageMountPointName(InAssetData.PackageName.ToString());
	if (!PackageMountPoint.IsNone())
	{
		/**
		* The PackageMountPoint is added to PluginMountPointsTested only if it has localizable text, and that addition happens inside the testing code block,
		* If the package has localizable text, its containing plugin will be tested (if it wasn't before) and a warning/error message will be generated; 
		* at this point there is no reason to test the same PackageMountPoint again.
		* 
		* Since asset validation only happens when (Usecase == EDataValidationUsecase::Save || Usecase == EDataValidationUsecase::PreSubmit), both paths end the validation with PostAssetValidation
		* PluginMountPointsTested should be cleared in each validation cycle.
		*/
		bool bAlreadyContained = PluginMountPointsTested.Contains(PackageMountPoint);

		/**
		* Validation scope is the Plugin itself, so multiple packages sharing the same mount point name will resolve to the same plugin.
		* We can early out if the package's mount point name was already visited, which would mean the plugin was already tested.
		**/
		if (!bAlreadyContained && UE::PluginLocalizationUtils::PackageHasLocalizableText(InAsset->GetPackage()))
		{
			// Testing any specific asset is just a medium to examine the plugin that contains it,
			// Once that specific plugin related to the PackageMountPoint was tested there is no need to test it again, so any subsequent asset within that plugin can skip this test.
			PluginMountPointsTested.Add(PackageMountPoint);
			const TSharedPtr<IPlugin> Plugin = UE::PluginLocalizationUtils::FindOwningPlugin(PackageMountPoint.ToString());
			bool bShouldValidate = Plugin.IsValid()
				&& UE::PluginLocalizationUtils::ShouldCheckPlugin(*Plugin)
				&& !UE::PluginLocalizationUtils::PluginHasLocalizationTargets(*Plugin);

			if (bShouldValidate)
			{
				FString Name = Plugin->GetName();

				bAlreadyContained = false;
				PluginsTested.Add(Name, &bAlreadyContained);

				if (!bAlreadyContained && UE::PluginLocalizationUtils::IsRequiredLocalizationTarget(*Plugin))
				{
					const EMessageSeverity::Type Severity = GetDefault<UPluginLocalizationToolsSettings>()->bValidationMustFail ? EMessageSeverity::Error : EMessageSeverity::Warning;
					/**
					* AssetMessage adds the message internally, and returns TokenizedMessage so we can add any additional tokens.
					*/
					TSharedRef<FTokenizedMessage> TokenizedMessage = AssetMessage(Severity, UE::PluginLocalizationUtils::MakeMissingTargetsMessage(Name));

					const TSharedRef<UE::DataValidation::IFixer> PluginLocalizationFixer = UE::DataValidation::MakeFix([Plugin]() -> FFixResult
						{
							if (Plugin.IsValid())
							{
								/**
								* In the exceptional event we get more than one 'fix' in the log, we should make sure multiple clicks do not add the same default localization target.
								*/
								if (UE::PluginLocalizationUtils::PluginHasLocalizationTargets(*Plugin))
								{
									return FFixResult::Success(FText::Format(LOCTEXT("Localization.Fixer.Noop", "The plugin already has localization target(s): {0}"), FText::AsCultureInvariant(Plugin->GetFriendlyName())));
								}
								if (UE::PluginLocalizationTargetValidator::Private::AddModularLocalizationTarget(Plugin))
								{
									return FFixResult::Success(FText::Format(LOCTEXT("Localization.Fixer.FixPlugin", "Added default localization target: {0}"), FText::AsCultureInvariant(Plugin->GetFriendlyName())));
								}
								else
								{
									return FFixResult::Failure(FText::Format(LOCTEXT("Localization.Fixer.FailFixPlugin", "Could not update plugin: {0}"), FText::AsCultureInvariant(Plugin->GetFriendlyName())));
								}
							}
							return FFixResult::Failure(LOCTEXT("Localization.Fixer.NullPlugin", "Could not update a null plugin"));
						});
					TokenizedMessage->AddToken(PluginLocalizationFixer->CreateToken(LOCTEXT("Localization.Fixer.SetTarget", "Set localization target")));

					if (Severity == EMessageSeverity::Error)
					{
						AssetFails(InAsset, FText::Format(LOCTEXT("Localization.AssetPluginFail", "Assets in the plugin contain localized text, while the plugin has no valid localization targets.: {0}"), FText::AsCultureInvariant(Plugin->GetFriendlyName())));
						return EDataValidationResult::Invalid;
					}
				}
			}
		}
	}

	/**
	* Since this validation is for the assets plugin, the asset itself should pass in this validation.
	* Unless we declared bValidationMustFail=true, in which case we fave failed above...
	*/
	AssetPasses(InAsset);
	return EDataValidationResult::Valid;
}

#undef LOCTEXT_NAMESPACE
