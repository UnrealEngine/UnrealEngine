// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntitySkeletalAnimation.h"
#include "PropertyEditorModule.h"
#include "SkeletalAnimationCustomization.h"
#include "SkeletalMeshDefaultModifiersCustomization.h"
#include "PersonaModule.h"
#include "VerseModifierEditorModule.h"
#include "VerseModifierStack.h"
#include "VerseModifierStackEntry.h"
#include "ModifierStack/EntitySkeletonModifierStackImpl.h"
#include "Modules/ModuleManager.h"

class FEntitySkeletalAnimationEditorModule : public IModuleInterface
{
	/** IModuleInterface implementation */
	virtual void StartupModule() override
	{
		// Register the skeletal-animation picker as the modifier picker for skeleton-backed modifier stacks.
		FVerseModifierEditorModule& VerseModifierEditorModule = FModuleManager::LoadModuleChecked<FVerseModifierEditorModule>("VerseModifierEditor");

		VerseModifierEditorModule.RegisterModifierPickerFactory(UEntitySkeletonModifierStackImpl::StaticClass(),
			FOnGetModifierPicker::CreateLambda([](FOnModifierClassPicked OnModifierClassPicked) -> TSharedRef<SWidget>
			{
				return FSkeletalAnimationCustomization::MakeSkeletalAnimationPicker(FOnSkeletalAnimationClassPicked::CreateLambda([OnModifierClassPicked](TSubclassOf<verse::skeletal_animation> InClass)
					{
						OnModifierClassPicked.ExecuteIfBound(InClass);
					}));
			}));

		FPersonaModule& PersonaModule = FModuleManager::LoadModuleChecked<FPersonaModule>("Persona");
		FPersonaModule::FOnCustomizeMeshDetails MeshDetailsDelegate = FPersonaModule::FOnCustomizeMeshDetails::CreateStatic(&FSkeletalMeshDefaultModifiersCustomization::OnCustomizeMeshDetails);
		MeshDetailsDelegateHandle = MeshDetailsDelegate.GetHandle();
		PersonaModule.GetCustomizeMeshDetailsDelegates().Add(MeshDetailsDelegate);
	}

	virtual void ShutdownModule() override
	{
		if (FPersonaModule* PersonaModule = FModuleManager::GetModulePtr<FPersonaModule>("Persona"))
		{
			PersonaModule->GetCustomizeMeshDetailsDelegates().RemoveAll(
				[this](const FPersonaModule::FOnCustomizeMeshDetails& Delegate){ return Delegate.GetHandle() == MeshDetailsDelegateHandle; });
		}

		if (FVerseModifierEditorModule* VerseModifierEditorModule = FModuleManager::GetModulePtr<FVerseModifierEditorModule>("VerseModifierEditor"))
		{
			VerseModifierEditorModule->UnregisterModifierPickerFactory(UEntitySkeletonModifierStackImpl::StaticClass());
		}
	}

	FName ModifierStackClassName;
	FName ModifierStackEntryClassName;
	FName SkeletalAnimationClassName;
	FDelegateHandle MeshDetailsDelegateHandle;
};

IMPLEMENT_MODULE(FEntitySkeletalAnimationEditorModule, EntitySkeletalAnimationEditor);
