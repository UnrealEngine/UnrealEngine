// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntitySkeletalAnimation.h"
#include "PropertyEditorModule.h"
#include "SkeletalAnimationCustomization.h"
#include "SkeletonModifierStackCustomization.h"
#include "SkeletonModifierStackEntryCustomization.h"
#include "SkeletalMeshDefaultModifiersCustomization.h"
#include "PersonaModule.h"
#include "VerseModifierStack.h"
#include "VerseModifierStackEntry.h"
#include "Modules/ModuleManager.h" 

class FEntitySkeletalAnimationEditorModule : public IModuleInterface
{
	/** IModuleInterface implementation */
	virtual void StartupModule() override
	{
		FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

		// Add a temporary details customization to allow choosing implementers of modifier(t).
		// Currently the verse class information does not include implementers of parametric interfaces
		ModifierStackClassName = verse::modifier_stack::StaticClass()->GetFName();
		PropertyModule.RegisterCustomPropertyTypeLayout(ModifierStackClassName,
			FOnGetPropertyTypeCustomizationInstance::CreateLambda([] { return MakeShared<FSkeletonModifierStackCustomization>(); }));
		ModifierStackEntryClassName = verse::modifier_stack_entry::StaticClass()->GetFName();
		PropertyModule.RegisterCustomPropertyTypeLayout(ModifierStackEntryClassName,
			FOnGetPropertyTypeCustomizationInstance::CreateLambda([] { return MakeShared<FSkeletonModifierStackEntryCustomization>(); }));
		SkeletalAnimationClassName = verse::skeletal_animation::StaticClass()->GetFName();
		PropertyModule.RegisterCustomPropertyTypeLayout(SkeletalAnimationClassName,
		FOnGetPropertyTypeCustomizationInstance::CreateLambda([] { return MakeShared<FSkeletalAnimationCustomization>(); }));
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

		if (FPropertyEditorModule* PropertyModule = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"))
		{
			PropertyModule->UnregisterCustomClassLayout(ModifierStackClassName);
			PropertyModule->UnregisterCustomClassLayout(ModifierStackEntryClassName);
			PropertyModule->UnregisterCustomClassLayout(SkeletalAnimationClassName);
		}
	}

	FName ModifierStackClassName;
	FName ModifierStackEntryClassName;
	FName SkeletalAnimationClassName;
	FDelegateHandle MeshDetailsDelegateHandle;
};

IMPLEMENT_MODULE(FEntitySkeletalAnimationEditorModule, EntitySkeletalAnimationEditor);
