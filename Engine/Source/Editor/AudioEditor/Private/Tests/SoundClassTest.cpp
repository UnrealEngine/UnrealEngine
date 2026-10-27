// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetToolsModule.h"
#include "Editor.h"
#include "Factories/SoundClassFactory.h"
#include "Misc/Guid.h"
#include "ObjectTools.h"
#include "ScopedTransaction.h"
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

	// Python writes the property directly, with no Modify() of its own.
	void SetParentClassAsScriptWould(USoundClass* Child, USoundClass* NewParent)
	{
		FProperty* ParentClassProperty = FindFProperty<FProperty>(USoundClass::StaticClass(), GET_MEMBER_NAME_CHECKED(USoundClass, ParentClass));
		static_cast<UObject*>(Child)->PreEditChange(ParentClassProperty);
		Child->ParentClass = NewParent;
		FPropertyChangedEvent ChangedEvent(ParentClassProperty);
		static_cast<UObject*>(Child)->PostEditChangeProperty(ChangedEvent);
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

	Describe(TEXT("Undo"), [this]()
	{
		It(TEXT("reverts both sides of a scripted parent change"), [this]()
		{
			USoundClass* Child = NewSoundClass();
			USoundClass* Parent = NewSoundClass();
			{
				const FScopedTransaction Transaction(NSLOCTEXT("SoundClassSpec", "SetParent", "Set Parent"));
				SetParentClassAsScriptWould(Child, Parent);
			}
			TestTrue(TEXT("Parent lists the child"), Parent->ChildClasses.Contains(Child));

			TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
			TestNull(TEXT("Child's parent after undo"), Child->ParentClass.Get());
			TestFalse(TEXT("Parent lists the child after undo"), Parent->ChildClasses.Contains(Child));
		});

		It(TEXT("reverts both sides of a scripted child list change"), [this]()
		{
			USoundClass* Child = NewSoundClass();
			USoundClass* Parent = NewSoundClass();
			{
				const FScopedTransaction Transaction(NSLOCTEXT("SoundClassSpec", "SetChildren", "Set Children"));
				SetChildClassesAsScriptWould(Parent, { Child });
			}
			TestEqual(TEXT("Child's parent"), Child->ParentClass.Get(), Parent);

			TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
			TestNull(TEXT("Child's parent after undo"), Child->ParentClass.Get());
			TestFalse(TEXT("Parent lists the child after undo"), Parent->ChildClasses.Contains(Child));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
