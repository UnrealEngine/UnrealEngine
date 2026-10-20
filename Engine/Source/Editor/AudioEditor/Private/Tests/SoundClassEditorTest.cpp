// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetToolsModule.h"
#include "Editor.h"
#include "Factories/SoundClassFactory.h"
#include "Misc/Guid.h"
#include "ObjectTools.h"
#include "Sound/SoundClass.h"
#include "SoundClassEditor.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "TimerManager.h"
#include "UObject/UnrealType.h"

BEGIN_DEFINE_SPEC(
	FSoundClassEditorSpec,
	TEXT("Audio.Editor.SoundClassEditor"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	TArray<TWeakObjectPtr<USoundClass>> Created;

	USoundClass* NewSoundClass()
	{
		const FString Name = FString::Printf(TEXT("SC_Spec_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short));
		IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
		USoundClass* SoundClass = Cast<USoundClass>(AssetTools.CreateAsset(Name, TEXT("/Game/SoundClassEditorSpec"), USoundClass::StaticClass(), NewObject<USoundClassFactory>()));
		Created.Add(SoundClass);
		return SoundClass;
	}

	// The editor is registered against the top class of the tree it shows, not necessarily the class it was opened on.
	FSoundClassEditor* FindEditor(USoundClass* RootSoundClass)
	{
		IAssetEditorInstance* Editor = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->FindEditorForAsset(RootSoundClass, false /* bFocusIfOpen */);
		return Editor && Editor->GetEditorName() == FName("SoundClassEditor") ? static_cast<FSoundClassEditor*>(Editor) : nullptr;
	}

	FSoundClassEditor* OpenEditor(USoundClass* SoundClass, USoundClass* RootSoundClass)
	{
		GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(SoundClass);
		return FindEditor(RootSoundClass);
	}

	// Matches what Python's set_editor_property does. The override is protected on USoundClass, so dispatch through UObject.
	void SetParentAsScriptWould(USoundClass* Child, USoundClass* NewParent)
	{
		Child->Modify();
		Child->SetParentClass(NewParent);
		FPropertyChangedEvent ChangedEvent(FindFProperty<FProperty>(USoundClass::StaticClass(), GET_MEMBER_NAME_CHECKED(USoundClass, ParentClass)));
		static_cast<UObject*>(Child)->PostEditChangeProperty(ChangedEvent);
	}

	// The editor re-roots on the tick after a change. Next-tick timers set in the same frame run in no set order,
	// so check a tick later.
	void AfterEditorRefresh(TFunction<void()>&& Check, const FDoneDelegate& Done)
	{
		GEditor->GetTimerManager()->SetTimerForNextTick(FTimerDelegate::CreateLambda([Check = MoveTemp(Check), Done]() mutable
		{
			GEditor->GetTimerManager()->SetTimerForNextTick(FTimerDelegate::CreateLambda([Check = MoveTemp(Check), Done]()
			{
				Check();
				Done.Execute();
			}));
		}));
	}

END_DEFINE_SPEC(FSoundClassEditorSpec)

void FSoundClassEditorSpec::Define()
{
	AfterEach([this]()
	{
		UAssetEditorSubsystem* AssetEditors = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
		TArray<UObject*> ToDelete;
		for (const TWeakObjectPtr<USoundClass>& SoundClass : Created)
		{
			if (SoundClass.IsValid())
			{
				AssetEditors->CloseAllEditorsForAsset(SoundClass.Get());
				SoundClass->SetParentClass(nullptr);
				SoundClass->ChildClasses.Reset();
				ToDelete.Add(SoundClass.Get());
			}
		}
		ObjectTools::ForceDeleteObjects(ToDelete, false /* bShowConfirmation */);
		Created.Reset();
	});

	Describe(TEXT("DirtyState"), [this]()
	{
		LatentIt(TEXT("leaves classes with an open graph clean when unrelated classes get a parent"), [this](const FDoneDelegate& Done)
		{
			USoundClass* Bystander = NewSoundClass();
			USoundClass* Child = NewSoundClass();
			USoundClass* Parent = NewSoundClass();

			// Opening the editor gives Bystander a graph, which every parent change then refreshes.
			GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(Bystander);
			Bystander->GetPackage()->SetDirtyFlag(false);

			SetParentAsScriptWould(Child, Parent);

			// Check after the editor's own deferred root check too.
			AfterEditorRefresh([this, Bystander, Child]()
			{
				TestFalse(TEXT("Bystander is dirty"), Bystander->GetPackage()->IsDirty());
				TestTrue(TEXT("Child is dirty"), Child->GetPackage()->IsDirty());
			}, Done);
		});
	});

	Describe(TEXT("Delete"), [this]()
	{
		LatentIt(TEXT("deletes the edited class while an editor shows its parent's tree"), [this](const FDoneDelegate& Done)
		{
			USoundClass* Child = NewSoundClass();
			USoundClass* Parent = NewSoundClass();
			SetParentAsScriptWould(Child, Parent);
			TestNotNull(TEXT("Editor"), OpenEditor(Child, Parent));

			// The editor is registered to Parent, but Parent's graph references Child, so the delete closes it.
			TestEqual(TEXT("Deleted"), ObjectTools::ForceDeleteObjects({ Child }, false /* bShowConfirmation */), 1);
			TestNull(TEXT("Editor after delete"), FindEditor(Parent));

			// The delete itself may have queued a root check; neither it nor a later edit may reach the closed editor.
			SetParentAsScriptWould(NewSoundClass(), Parent);
			AfterEditorRefresh([]() {}, Done);
		});
	});

	Describe(TEXT("ReRoot"), [this]()
	{
		LatentIt(TEXT("redraws from the new top class when the edited class gets a parent"), [this](const FDoneDelegate& Done)
		{
			USoundClass* Child = NewSoundClass();
			USoundClass* Parent = NewSoundClass();
			FSoundClassEditor* Editor = OpenEditor(Child, Child);
			if (!TestNotNull(TEXT("Editor"), Editor))
			{
				Done.Execute();
				return;
			}

			SetParentAsScriptWould(Child, Parent);
			AfterEditorRefresh([this, Editor, Child, Parent]()
			{
				TestNull(TEXT("No editor claims the old top class"), FindEditor(Child));
				if (TestTrue(TEXT("The same editor now shows the parent's tree"), FindEditor(Parent) == Editor))
				{
					TestEqual(TEXT("Root"), Editor->GetRootSoundClass(), Parent);
				}
			}, Done);
		});

		LatentIt(TEXT("returns to the original top class when that class loses its new parent"), [this](const FDoneDelegate& Done)
		{
			USoundClass* Child = NewSoundClass();
			USoundClass* Parent = NewSoundClass();
			FSoundClassEditor* Editor = OpenEditor(Child, Child);
			if (!TestNotNull(TEXT("Editor"), Editor))
			{
				Done.Execute();
				return;
			}

			SetParentAsScriptWould(Child, Parent);
			AfterEditorRefresh([this, Editor, Child, Parent, Done]()
			{
				TestEqual(TEXT("Root after parenting"), Editor->GetRootSoundClass(), Parent);

				SetParentAsScriptWould(Child, nullptr);
				AfterEditorRefresh([this, Editor, Child, Parent]()
				{
					TestNull(TEXT("No editor claims the parent"), FindEditor(Parent));
					if (TestTrue(TEXT("The same editor shows the child's tree again"), FindEditor(Child) == Editor))
					{
						TestEqual(TEXT("Root"), Editor->GetRootSoundClass(), Child);
					}
				}, Done);
			}, FDoneDelegate::CreateLambda([]() {}));
		});

		LatentIt(TEXT("stays on its tree when a class inside it loses its parent"), [this](const FDoneDelegate& Done)
		{
			USoundClass* Child = NewSoundClass();
			USoundClass* Parent = NewSoundClass();
			SetParentAsScriptWould(Child, Parent);
			FSoundClassEditor* Editor = OpenEditor(Child, Parent);
			if (!TestNotNull(TEXT("Editor"), Editor))
			{
				Done.Execute();
				return;
			}

			// Removing a node from the graph or breaking its link clears its parent the same way.
			SetParentAsScriptWould(Child, nullptr);
			AfterEditorRefresh([this, Editor, Parent]()
			{
				if (TestTrue(TEXT("The same editor still shows the parent's tree"), FindEditor(Parent) == Editor))
				{
					TestEqual(TEXT("Root"), Editor->GetRootSoundClass(), Parent);
				}
			}, Done);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
