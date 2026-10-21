// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetToolsModule.h"
#include "Factories/SoundClassFactory.h"
#include "Misc/Guid.h"
#include "ObjectTools.h"
#include "Sound/SoundClass.h"
#include "UObject/UnrealType.h"

BEGIN_DEFINE_SPEC(
	FSoundClassSpec,
	TEXT("Audio.Editor.SoundClass"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	TArray<TWeakObjectPtr<USoundClass>> Created;

	USoundClass* NewSoundClass()
	{
		const FString Name = FString::Printf(TEXT("SC_Spec_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short));
		IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
		USoundClass* SoundClass = Cast<USoundClass>(AssetTools.CreateAsset(Name, TEXT("/Game/SoundClassSpec"), USoundClass::StaticClass(), NewObject<USoundClassFactory>()));
		Created.Add(SoundClass);
		return SoundClass;
	}

	// Matches what Python's set_editor_property or a details panel array edit does. The overrides are protected on
	// USoundClass, so dispatch through UObject.
	void SetChildClassesAsScriptWould(USoundClass* Parent, const TArray<USoundClass*>& NewChildClasses)
	{
		FProperty* ChildClassesProperty = FindFProperty<FProperty>(USoundClass::StaticClass(), GET_MEMBER_NAME_CHECKED(USoundClass, ChildClasses));
		static_cast<UObject*>(Parent)->PreEditChange(ChildClassesProperty);
		Parent->ChildClasses = NewChildClasses;
		FPropertyChangedEvent ChangedEvent(ChildClassesProperty);
		static_cast<UObject*>(Parent)->PostEditChangeProperty(ChangedEvent);
	}

END_DEFINE_SPEC(FSoundClassSpec)

void FSoundClassSpec::Define()
{
	AfterEach([this]()
	{
		TArray<UObject*> ToDelete;
		for (const TWeakObjectPtr<USoundClass>& SoundClass : Created)
		{
			if (SoundClass.IsValid())
			{
				SoundClass->SetParentClass(nullptr);
				SoundClass->ChildClasses.Reset();
				ToDelete.Add(SoundClass.Get());
			}
		}
		ObjectTools::ForceDeleteObjects(ToDelete, false /* bShowConfirmation */);
		Created.Reset();
	});

	Describe(TEXT("ChildClasses"), [this]()
	{
		It(TEXT("parents every child added in one edit"), [this]()
		{
			USoundClass* Parent = NewSoundClass();
			USoundClass* First = NewSoundClass();
			USoundClass* Second = NewSoundClass();

			SetChildClassesAsScriptWould(Parent, { First, Second });

			TestEqual(TEXT("First's parent"), First->ParentClass.Get(), Parent);
			TestEqual(TEXT("Second's parent"), Second->ParentClass.Get(), Parent);
		});

		It(TEXT("takes added children from their old parent"), [this]()
		{
			USoundClass* OldParent = NewSoundClass();
			USoundClass* NewParent = NewSoundClass();
			USoundClass* First = NewSoundClass();
			USoundClass* Second = NewSoundClass();
			SetChildClassesAsScriptWould(OldParent, { First, Second });

			SetChildClassesAsScriptWould(NewParent, { First, Second });

			TestEqual(TEXT("First's parent"), First->ParentClass.Get(), NewParent);
			TestEqual(TEXT("Second's parent"), Second->ParentClass.Get(), NewParent);
			TestEqual(TEXT("Old parent's child count"), OldParent->ChildClasses.Num(), 0);
		});

		It(TEXT("rejects the whole edit when any added child would make a loop"), [this]()
		{
			USoundClass* Grandparent = NewSoundClass();
			USoundClass* Parent = NewSoundClass();
			USoundClass* Unrelated = NewSoundClass();
			SetChildClassesAsScriptWould(Grandparent, { Parent });

			SetChildClassesAsScriptWould(Parent, { Unrelated, Grandparent });

			TestEqual(TEXT("Parent's child count"), Parent->ChildClasses.Num(), 0);
			TestNull(TEXT("Unrelated's parent"), Unrelated->ParentClass.Get());
			TestNull(TEXT("Grandparent's parent"), Grandparent->ParentClass.Get());
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
