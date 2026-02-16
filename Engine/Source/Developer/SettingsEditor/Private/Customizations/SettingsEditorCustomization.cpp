// Copyright Epic Games, Inc. All Rights Reserved.

#include "SettingsEditorCustomization.h"

#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "ISettingsEditorModule.h"
#include "HAL/FileManager.h"
#include "Misc/ConfigContext.h"
#include "Modules/ModuleManager.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "SettingsEditorCustomization"

TSharedRef<IDetailCustomization> FSettingsEditorCustomization::MakeInstance()
{
	return MakeShared<FSettingsEditorCustomization>();
}

namespace UE::Editor::Settings::Private
{
bool GetValueFromObject(TSharedPtr<IPropertyHandle> PropertyHandle, UObject* ValueSource, FString& OutValue)
{
	const FProperty* SettingsProperty = PropertyHandle->GetProperty();
	const void* PropertyAddress = PropertyHandle->GetValueBaseAddress((uint8*)ValueSource);

	constexpr uint32 PortFlags = PPF_None;
	if (PropertyHandle->GetArrayIndex() == INDEX_NONE && SettingsProperty->ArrayDim > 1)
	{
		FArrayProperty::ExportTextInnerItem(OutValue, SettingsProperty, PropertyAddress, SettingsProperty->ArrayDim,
			PropertyAddress, SettingsProperty->ArrayDim, nullptr, PortFlags);
	}
	else
	{
		PropertyHandle->GetProperty()->ExportTextItem_Direct(OutValue, PropertyAddress, PropertyAddress, nullptr, PortFlags);
	}

	const UEnum* Enum = nullptr;
	int64 EnumValue = 0;
	if (const FByteProperty* ByteProperty = CastField<FByteProperty>(SettingsProperty))
	{
		if (ByteProperty->Enum != nullptr)
		{
			Enum = ByteProperty->Enum.Get();
			EnumValue = ByteProperty->GetPropertyValue(PropertyAddress);
		}
	}
	else if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(SettingsProperty))
	{
		Enum = EnumProperty->GetEnum();
		EnumValue = EnumProperty->GetUnderlyingProperty()->GetSignedIntPropertyValue(PropertyAddress);
	}

	if (Enum)
	{
		if (Enum->IsValidEnumValue(EnumValue))
		{
			OutValue = Enum->GetDisplayNameTextByValue(EnumValue).ToString();
			if (OutValue.IsEmpty())
			{
				OutValue = Enum->GetNameStringByValue(EnumValue);
			}
		}
		else
		{
			return false;
		}
	}

	return true;
}
}

void FSettingsEditorCustomization::CustomizeDetails(IDetailLayoutBuilder& InDetailLayoutBuilder)
{
	TArray<TWeakObjectPtr<UObject>> SettingsObjects;
	InDetailLayoutBuilder.GetObjectsBeingCustomized(SettingsObjects);

	static const FTextFormat TokenCombineFormat = INVTEXT("{0} {1}");
	static const FText SearchKeyCVar = LOCTEXT("SearchKeyCVar", "CVar:");
	static const FTextFormat TokenDelimiter = INVTEXT("\"{0}\""); // Use for strict search instead of partial...

	ISettingsEditorModule::FSearchTerm* CVarSearchTerm = nullptr;
	if (ISettingsEditorModule* SettingsEditorModule = FModuleManager::GetModulePtr<ISettingsEditorModule>(TEXT("SettingsEditor")))
	{
		if (const TSharedPtr<IDetailsView> DetailsView = InDetailLayoutBuilder.GetDetailsViewSharedPtr())
		{
			const FName SearchContext = DetailsView->GetIdentifier();
			if (SettingsEditorModule->RegisterSearchTerm(SearchContext, SearchKeyCVar.ToString()))
			{
				CVarSearchTerm = SettingsEditorModule->FindSearchTerm(SearchContext, SearchKeyCVar.ToString());
				CVarSearchTerm->Label = LOCTEXT("SearchKeyCVarLabel", "CVar");
				CVarSearchTerm->Tooltip = LOCTEXT("SearchKeyCVarTooltip", "Filters properties to show those with a Console Variable");
				CVarSearchTerm->IconStyleSetName = "OutputLogStyle";
				CVarSearchTerm->IconStyleName = "DebugConsole.Icon";
				CVarSearchTerm->DisallowedSections.Add(TEXT("InputBindings")); // Keyboard Shortcuts
				CVarSearchTerm->AllowedSections.Add(NAME_None); // All section
				// No need to show filter buttons in Editor settings
				CVarSearchTerm->bShowFilter = !SearchContext.IsEqual("Editor");
			}
		}
	}

	for (const TWeakObjectPtr<UObject>& SettingsObject : SettingsObjects)
	{
		TStrongObjectPtr<UObject> PinnedSettingsObject = SettingsObject.Pin();
		if (!PinnedSettingsObject)
		{
			continue;
		}

		const UClass* SettingsClass = SettingsObject->GetClass();
		for (const FProperty* SettingsProperty = SettingsClass->PropertyLink; SettingsProperty; SettingsProperty = SettingsProperty->PropertyLinkNext)
		{
			if (!SettingsProperty->HasAnyPropertyFlags(CPF_Config | CPF_GlobalConfig))
			{
				continue;
			}

			TSharedRef<IPropertyHandle> PropertyHandle = InDetailLayoutBuilder.GetProperty(SettingsProperty->GetFName(), SettingsClass);
			if (!PropertyHandle->IsValidHandle())
			{
				continue;
			}

			IDetailPropertyRow* PropertyRow = InDetailLayoutBuilder.EditDefaultProperty(PropertyHandle);
			if (!PropertyRow)
			{
				continue;
			}
			
			const FString& CVar = SettingsProperty->GetMetaData(TEXT("ConsoleVariable"));
			if (CVarSearchTerm != nullptr && !CVar.IsEmpty())
			{
				FDetailWidgetRow& Row = PropertyRow->CustomWidget(true);
				Row.NameContent()
				[
					PropertyHandle->CreatePropertyNameWidget()
				];

				Row.ValueContent()
				[
					PropertyHandle->CreatePropertyValueWidget()
				];

				// Override reset to default
                Row.OverrideResetToDefault(FResetToDefaultOverride::Create(
                	FIsResetToDefaultVisible::CreateSP(this, &FSettingsEditorCustomization::IsResetToDefaultVisible),
                	FResetToDefaultHandler::CreateSP(this, &FSettingsEditorCustomization::OnResetToDefault))
                );

				// Allow searching of cvar in settings editor (for i.e. cvar="r.vsync")
				FText FilterText = FText::FormatOrdered(TokenDelimiter, FText::FromString(CVar));

				// Register search key and value for settings editor suggestions
				CVarSearchTerm->Values.Add(CVar);
				
				// Only allow this search term in the section specified by the settings object name
				{
					FString NativeDisplayName = PinnedSettingsObject->GetClass()->GetMetaData("DisplayName");
					if (NativeDisplayName.IsEmpty())
					{
						NativeDisplayName = FName::NameToDisplayString(PinnedSettingsObject->GetClass()->GetName(), false);
					}
					CVarSearchTerm->AllowedSections.Add(FName(NativeDisplayName));
				}

				FilterText = FText::FormatOrdered(TokenCombineFormat, SearchKeyCVar.ToLower(), FilterText);
				Row.FilterString(FilterText);
			}
			else
			{
				PropertyRow->OverrideResetToDefault(FResetToDefaultOverride::Create(
					FIsResetToDefaultVisible::CreateSP(this, &FSettingsEditorCustomization::IsResetToDefaultVisible),
					FResetToDefaultHandler::CreateSP(this, &FSettingsEditorCustomization::OnResetToDefault))
				);
			}
		}
	}
}

void FSettingsEditorCustomization::CustomizeDetails(const TSharedPtr<IDetailLayoutBuilder>& DetailBuilder)
{
	check(DetailBuilder)
	DetailBuilderPtr = DetailBuilder;
	FSettingsEditorCustomization::CustomizeDetails(*DetailBuilder);
}

void FSettingsEditorCustomization::OnResetToDefault(TSharedPtr<IPropertyHandle> InHandle)
{
	const FProperty* SettingsProperty = InHandle->GetProperty();
	if (!SettingsProperty)
	{
		return;
	}

	TArray<UObject*> SettingsOuterObjects;
	InHandle->GetOuterObjects(SettingsOuterObjects);
	if (SettingsOuterObjects.IsEmpty())
	{
		return;
	}

	const FString* DefaultValuePtr = DefaultPropertyValues.Find(InHandle->GetProperty()->GetFName());
	if (!DefaultValuePtr)
	{
		return;
	}

	const FString DefaultValue = *DefaultValuePtr;
	InHandle->SetValueFromFormattedString(DefaultValue);
}

bool FSettingsEditorCustomization::IsResetToDefaultVisible(TSharedPtr<IPropertyHandle> InHandle)
{
	TArray<UObject*> SettingsOuterObjects;
	InHandle->GetOuterObjects(SettingsOuterObjects);
	if (SettingsOuterObjects.IsEmpty())
	{
		return false;
	}

	const FString* DefaultValue = DefaultPropertyValues.Find(InHandle->GetProperty()->GetFName());
	if (!DefaultValue)
	{
		return false;
	}

	FString CurrentValue;
	constexpr EPropertyPortFlags PortFlags = PPF_None;
	if (InHandle->GetValueAsFormattedString(CurrentValue, PortFlags) != FPropertyAccess::Success)
	{
		return false;
	}

	return !CurrentValue.Equals(*DefaultValue, ESearchCase::CaseSensitive);
}

void FSettingsEditorCustomization::ResetDefaultPropertyValues(IDetailLayoutBuilder& InDetailLayoutBuilder, UObject* SettingsObject)
{
	DefaultPropertyValues.Reset();

	UObject* TempDefaultObject = nullptr;
	ON_SCOPE_EXIT
	{
		if (TempDefaultObject)
		{
			TempDefaultObject->ClearFlags(RF_ClassDefaultObject);
			TempDefaultObject->Rename(nullptr, nullptr, REN_DoNotDirty | REN_DontCreateRedirectors | REN_NonTransactional);
			TempDefaultObject->MarkAsGarbage();
			TempDefaultObject = nullptr;
		}
	};

	const UClass* SettingsClass = SettingsObject->GetClass();
	const FString ConfigFilePath = SettingsClass->GetConfigName();
	const FString SectionName = SettingsClass->GetPathName();

	// First assume the current settings already match the defaults
	UObject* ValueSource = SettingsObject;

	// If the section exists in the current config, then defaults may have been overriden
	const FConfigFile* ConfigFile = GConfig->Find(ConfigFilePath);
	if (ConfigFile && ConfigFile->FindSection(SectionName))
	{
		constexpr bool bIncludeDotInExtension = true;
		const FString ConfigDirectory = FPaths::GetPath(ConfigFilePath);
		const FString BaseIniName = FPaths::GetBaseFilename(ConfigFilePath);
		const FString ConfigExtension = FPaths::GetExtension(ConfigFilePath, bIncludeDotInExtension);

		uint32 Counter = 1;
		FString BackupConfigPath = FPaths::Combine(ConfigDirectory, FString::Printf(TEXT("%s_Backup%s"), *BaseIniName, *ConfigExtension));
		while (IFileManager::Get().FileExists(*BackupConfigPath))
		{
			BackupConfigPath = FPaths::Combine(ConfigDirectory, FString::Printf(TEXT("%s_Backup%d%s"), *BaseIniName, Counter++, *ConfigExtension));
		}

		// Backup the current config in case something were to go wrong in this process
		if (IFileManager::Get().Copy(*BackupConfigPath, *ConfigFilePath) != ECopyResult::COPY_OK)
		{
			return;
		}

		// Get rid of the current config values that may be overriding the defaults
		GConfig->EmptySection(*SectionName, ConfigFilePath);
		GConfig->Flush(false, ConfigFilePath);

		// Reload the config, ensuring that we're only looking at default values
		FConfigContext::ForceReloadIntoGConfig().Load(*BaseIniName);

		UClass* ParentClass = SettingsClass->GetSuperClass();
		UObject* ParentDefaultObject = nullptr;
		if (ParentClass)
		{
			UObjectForceRegistration(ParentClass);
			ParentDefaultObject = ParentClass->GetDefaultObject();
			check(GConfig);
			if (GEventDrivenLoaderEnabled && EVENT_DRIVEN_ASYNC_LOAD_ACTIVE_AT_RUNTIME)
			{
				check(ParentDefaultObject && !ParentDefaultObject->HasAnyFlags(RF_NeedLoad));
			}
		}

		// Allocate a new, temporary default object
		TempDefaultObject = StaticAllocateObject(SettingsClass, GetTransientPackage(), NAME_None, RF_ClassDefaultObject);
		check(SettingsClass->GetDefaultObject() != TempDefaultObject); // Ensure we haven't been given the existing default object

		EObjectInitializerOptions InitOptions = EObjectInitializerOptions::None;
		if (!SettingsClass->HasAnyClassFlags(CLASS_Native | CLASS_Intrinsic))
		{
			// Blueprint CDOs have their properties always initialized.
			InitOptions |= EObjectInitializerOptions::InitializeProperties;
		}

		// Initialize the temporary default object, loading the default config values
		(*SettingsClass->ClassConstructor)(FObjectInitializer(TempDefaultObject, ParentDefaultObject, InitOptions));
		ValueSource = TempDefaultObject;

		// Restore the current config values
		if (IFileManager::Get().Copy(*ConfigFilePath, *BackupConfigPath) != ECopyResult::COPY_OK
			|| !FConfigContext::ForceReloadIntoGConfig().Load(*BaseIniName))
		{
			UE_LOG(LogConfig, Warning, TEXT("Failed to restore config %s while caching default values. Click Import in %s and select %s to restore previous values."), *ConfigFilePath, *SectionName, *BackupConfigPath);
			return;
		}

		IFileManager::Get().Delete(*BackupConfigPath);
	}

	for (const FProperty* SettingsProperty = SettingsClass->PropertyLink; SettingsProperty; SettingsProperty = SettingsProperty->PropertyLinkNext)
	{
		if (!SettingsProperty->HasAnyPropertyFlags(CPF_Config | CPF_GlobalConfig))
		{
			continue;
		}

		TSharedRef<IPropertyHandle> PropertyHandle = InDetailLayoutBuilder.GetProperty(SettingsProperty->GetFName(), SettingsClass);
		if (!PropertyHandle->IsValidHandle())
		{
			continue;
		}

		FString DefaultValue;
		if (!UE::Editor::Settings::Private::GetValueFromObject(PropertyHandle, ValueSource, DefaultValue))
		{
			continue;
		}

		DefaultPropertyValues.Add(PropertyHandle->GetProperty()->GetFName(), DefaultValue);
	}
}

#undef LOCTEXT_NAMESPACE
