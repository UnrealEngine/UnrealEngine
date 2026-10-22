// Copyright Epic Games, Inc. All Rights Reserved.

#include "SoundCueTemplateEditorSubsystem.h"

#include "AssetToolsModule.h"
#include "AudioEditorScriptingUtils.h"
#include "Misc/NamePermissionList.h"
#include "SoundCueTemplate.h"
#include "SoundCueTemplateFactory.h"
#include "UObject/UObjectIterator.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SoundCueTemplateEditorSubsystem)

namespace UE::Audio::SoundCueTemplateEditorSubsystem::Private
{
	// Matches the class picker filter in USoundCueTemplateFactory::ConfigureProperties.
	bool IsCreatableTemplateClass(const UClass* TemplateClass)
	{
		return TemplateClass
			&& TemplateClass->IsChildOf(USoundCueTemplate::StaticClass())
			&& !TemplateClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists | CLASS_HideDropDown);
	}

	bool IsCreateAllowed(const UClass* TemplateClass)
	{
		const TSharedRef<FPathPermissionList>& CreatePermissions = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get().GetAssetClassPathPermissionList(EAssetClassAction::CreateAsset);
		return !CreatePermissions->HasFiltering() || CreatePermissions->PassesFilter(TemplateClass->GetClassPathName().ToString());
	}
}

TArray<UClass*> USoundCueTemplateEditorSubsystem::GetSoundCueTemplateClasses()
{
	using namespace UE::Audio::SoundCueTemplateEditorSubsystem::Private;

	TArray<UClass*> DerivedClasses;
	GetDerivedClasses(USoundCueTemplate::StaticClass(), DerivedClasses, true);

	TArray<UClass*> TemplateClasses = DerivedClasses.FilterByPredicate([](const UClass* TemplateClass) { return IsCreatableTemplateClass(TemplateClass) && IsCreateAllowed(TemplateClass); });
	TemplateClasses.Sort([](const UClass& A, const UClass& B) { return A.GetName() < B.GetName(); });
	return TemplateClasses;
}

USoundCueTemplate* USoundCueTemplateEditorSubsystem::CreateSoundCueTemplate(const FString& PackagePath, const FString& AssetName, TSubclassOf<USoundCueTemplate> TemplateClass)
{
	using namespace UE::Audio::EditorScripting;
	using namespace UE::Audio::SoundCueTemplateEditorSubsystem::Private;

	if (!IsCreatableTemplateClass(TemplateClass))
	{
		RaiseError(TEXT("CreateSoundCueTemplate"), FString::Printf(TEXT("'%s' is not a creatable Sound Cue Template class (see GetSoundCueTemplateClasses)"), *GetNameSafe(TemplateClass)));
		return nullptr;
	}

	FString InternalPackagePath;
	if (!CheckCanCreateAssetClass(TEXT("CreateSoundCueTemplate"), TemplateClass) || !CheckCanCreateAsset(TEXT("CreateSoundCueTemplate"), PackagePath, AssetName, InternalPackagePath))
	{
		return nullptr;
	}

	USoundCueTemplateFactory* Factory = NewObject<USoundCueTemplateFactory>();
	Factory->SoundCueTemplateClass = TemplateClass;

	IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
	USoundCueTemplate* Template = Cast<USoundCueTemplate>(AssetTools.CreateAsset(AssetName, InternalPackagePath, TemplateClass, Factory));
	if (!Template)
	{
		RaiseError(TEXT("CreateSoundCueTemplate"), FString::Printf(TEXT("failed to create a %s at '%s'"), *TemplateClass->GetName(), *ToDisplayPath(InternalPackagePath / AssetName)));
	}
	return Template;
}
