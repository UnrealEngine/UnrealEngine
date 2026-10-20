// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetToolsModule.h"
#include "AudioAssetEditorSubsystem.h"
#include "AudioEditorScriptingUtils.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "Editor.h"
#include "Framework/Docking/TabManager.h"
#include "Factories/SoundSubmixFactory.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/NamePermissionList.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ObjectTools.h"
#include "Sound/AudioSettings.h"
#include "Sound/SoundSubmix.h"
#include "UObject/UnrealType.h"

BEGIN_DEFINE_SPEC(
	FAudioAssetEditorSubsystemSpec,
	TEXT("Audio.Editor.AudioAssetEditorSubsystem"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	UAudioAssetEditorSubsystem* Subsystem = nullptr;
	TArray<TWeakObjectPtr<USoundSubmixBase>> Created;

	template<typename TSubmix, typename TFactory>
	TSubmix* NewSubmix()
	{
		const FString Name = FString::Printf(TEXT("SM_Spec_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short));
		IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
		TSubmix* Submix = Cast<TSubmix>(AssetTools.CreateAsset(Name, TEXT("/Game/AudioAssetEditorSubsystemSpec"), TSubmix::StaticClass(), NewObject<TFactory>()));
		Created.Add(Submix);
		return Submix;
	}

	USoundSubmix* NewSoundSubmix()
	{
		return NewSubmix<USoundSubmix, USoundSubmixFactory>();
	}

	FString ConfigFile;
	int32 OriginalMaximumConcurrentStreams = 0;

	// RaiseScriptError only reports from inside a script frame, which a direct C++ call doesn't have.
	FString CaptureErrors(TFunction<void()>&& Call)
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Call));
		return Capture.GetCapturedMessage();
	}

	FString CallAndCaptureErrors(USoundSubmixBase* Submix, USoundSubmixBase* NewParent)
	{
		return CaptureErrors([this, Submix, NewParent]()
		{
			Subsystem->SetSubmixParent(Submix, NewParent);
		});
	}

	void SaveAudioSettingsTo(const FString& File)
	{
		const FString Raised = CaptureErrors([&File]()
		{
			UE::Audio::EditorScripting::SaveDefaultConfig(TEXT("SaveAudioSettings"), *GetMutableDefault<UAudioSettings>(), File);
		});
		TestEqual(TEXT("Raised error"), Raised, FString());
	}

	void ExpectSavedStreams(int32 Expected)
	{
		FString Text;
		TestTrue(TEXT("Config file loads"), FFileHelper::LoadFileToString(Text, *ConfigFile));
		TestTrue(TEXT("Has the AudioSettings section"), Text.Contains(TEXT("[/Script/Engine.AudioSettings]")));
		const FString Line = FString::Printf(TEXT("MaximumConcurrentStreams=%d"), Expected);
		TestTrue(FString::Printf(TEXT("Has '%s'"), *Line), Text.Contains(Line));
	}

	void SetParent(USoundSubmixBase* Submix, USoundSubmixBase* NewParent)
	{
		TestEqual(TEXT("Raised error"), CallAndCaptureErrors(Submix, NewParent), FString());
	}

	void ExpectRaise(USoundSubmixBase* Submix, USoundSubmixBase* NewParent, const FString& Expected)
	{
		AddExpectedMessagePlain(Expected, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		const FString Raised = CallAndCaptureErrors(Submix, NewParent);
		TestTrue(FString::Printf(TEXT("'%s' contains '%s'"), *Raised, *Expected), Raised.Contains(Expected));
	}

END_DEFINE_SPEC(FAudioAssetEditorSubsystemSpec)

void FAudioAssetEditorSubsystemSpec::Define()
{
	BeforeEach([this]()
	{
		Subsystem = GEditor ? GEditor->GetEditorSubsystem<UAudioAssetEditorSubsystem>() : nullptr;
		TestNotNull(TEXT("Subsystem"), Subsystem);
	});

	AfterEach([this]()
	{
		// Disconnect first so no delete has a reference to fix up.
		TArray<UObject*> ToDelete;
		for (const TWeakObjectPtr<USoundSubmixBase>& Submix : Created)
		{
			if (USoundSubmixWithParentBase* WithParent = Cast<USoundSubmixWithParentBase>(Submix.Get()))
			{
				WithParent->SetParentSubmix(nullptr, false /* bModifyAssets */);
			}
			if (Submix.IsValid())
			{
				ToDelete.Add(Submix.Get());
			}
		}
		ObjectTools::ForceDeleteObjects(ToDelete, false /* bShowConfirmation */);
		Created.Reset();
	});

	Describe(TEXT("SetSubmixParent"), [this]()
	{
		It(TEXT("moves a child between parents"), [this]()
		{
			USoundSubmix* First = NewSoundSubmix();
			USoundSubmix* Second = NewSoundSubmix();
			USoundSubmix* Child = NewSoundSubmix();

			SetParent(Child, First);
			TestEqual(TEXT("Parent"), Child->ParentSubmix.Get(), static_cast<USoundSubmixBase*>(First));
			TestTrue(TEXT("First lists the child"), First->ChildSubmixes.Contains(Child));

			SetParent(Child, Second);
			TestEqual(TEXT("Parent"), Child->ParentSubmix.Get(), static_cast<USoundSubmixBase*>(Second));
			TestTrue(TEXT("Second lists the child"), Second->ChildSubmixes.Contains(Child));
			TestFalse(TEXT("First no longer lists the child"), First->ChildSubmixes.Contains(Child));
		});

		It(TEXT("disconnects when the new parent is null"), [this]()
		{
			USoundSubmix* Root = NewSoundSubmix();
			USoundSubmix* Child = NewSoundSubmix();
			SetParent(Child, Root);
			SetParent(Child, nullptr);
			TestNull(TEXT("Parent"), Child->ParentSubmix.Get());
			TestFalse(TEXT("Root no longer lists the child"), Root->ChildSubmixes.Contains(Child));
		});

		It(TEXT("is a no-op for the current parent"), [this]()
		{
			USoundSubmix* Root = NewSoundSubmix();
			USoundSubmix* Child = NewSoundSubmix();
			SetParent(Child, Root);
			SetParent(Child, Root);
			TestEqual(TEXT("Child count"), Root->ChildSubmixes.Num(), 1);
		});

		It(TEXT("accepts an endpoint submix as the parent"), [this]()
		{
			UEndpointSubmix* Endpoint = NewSubmix<UEndpointSubmix, UEndpointSubmixFactory>();
			USoundSubmix* Child = NewSoundSubmix();
			SetParent(Child, Endpoint);
			TestEqual(TEXT("Parent"), Child->ParentSubmix.Get(), static_cast<USoundSubmixBase*>(Endpoint));
		});

		It(TEXT("can be undone"), [this]()
		{
			USoundSubmix* Root = NewSoundSubmix();
			USoundSubmix* Child = NewSoundSubmix();
			SetParent(Child, Root);
			TestTrue(TEXT("Undo"), GEditor->UndoTransaction());
			TestNull(TEXT("Parent after undo"), Child->ParentSubmix.Get());
			TestFalse(TEXT("Root lists the child after undo"), Root->ChildSubmixes.Contains(Child));
		});

		It(TEXT("rejects a null submix"), [this]()
		{
			ExpectRaise(nullptr, NewSoundSubmix(), TEXT("Submix must not be None"));
		});

		It(TEXT("rejects a submix as its own parent"), [this]()
		{
			USoundSubmix* Submix = NewSoundSubmix();
			ExpectRaise(Submix, Submix, TEXT("cannot be its own parent"));
		});

		It(TEXT("rejects a loop"), [this]()
		{
			USoundSubmix* Root = NewSoundSubmix();
			USoundSubmix* Middle = NewSoundSubmix();
			USoundSubmix* Leaf = NewSoundSubmix();
			SetParent(Middle, Root);
			SetParent(Leaf, Middle);
			ExpectRaise(Root, Leaf, TEXT("would create a loop"));
			TestNull(TEXT("Root parent"), Root->ParentSubmix.Get());
		});

		It(TEXT("rejects an endpoint submix as the child"), [this]()
		{
			ExpectRaise(NewSubmix<UEndpointSubmix, UEndpointSubmixFactory>(), NewSoundSubmix(), TEXT("is an endpoint submix"));
		});

		It(TEXT("rejects a dynamic submix as the child"), [this]()
		{
			USoundSubmix* Dynamic = NewSoundSubmix();
			FBoolProperty* IsDynamic = FindFProperty<FBoolProperty>(USoundSubmixWithParentBase::StaticClass(), TEXT("bIsDynamic"));
			IsDynamic->SetPropertyValue_InContainer(Dynamic, true);
			ExpectRaise(Dynamic, NewSoundSubmix(), TEXT("is dynamic"));
			TestNull(TEXT("Parent"), Dynamic->ParentSubmix.Get());
		});
	});

	// Exercises the save path SaveAudioSettings uses, pointed at a temp file so the project's DefaultEngine.ini is untouched.
	Describe(TEXT("SaveAudioSettings"), [this]()
	{
		BeforeEach([this]()
		{
			ConfigFile = FPaths::CreateTempFilename(*FPaths::AutomationTransientDir(), TEXT("AudioSettingsSpec"), TEXT(".ini"));
			OriginalMaximumConcurrentStreams = GetDefault<UAudioSettings>()->MaximumConcurrentStreams;
		});

		AfterEach([this]()
		{
			GetMutableDefault<UAudioSettings>()->MaximumConcurrentStreams = OriginalMaximumConcurrentStreams;
			FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*ConfigFile, false);
			IFileManager::Get().Delete(*ConfigFile);
		});

		It(TEXT("writes edited settings to a new config file"), [this]()
		{
			GetMutableDefault<UAudioSettings>()->MaximumConcurrentStreams = OriginalMaximumConcurrentStreams + 7;
			SaveAudioSettingsTo(ConfigFile);
			ExpectSavedStreams(OriginalMaximumConcurrentStreams + 7);
		});

		// When the file can't be checked out, it's made writable, as Project Settings does.
		It(TEXT("overwrites a read-only config file"), [this]()
		{
			// The temp file is outside any workspace, so an editor with source control enabled logs a failed checkout first.
			AddExpectedMessagePlain(TEXT("Command: CheckOut"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, -1);
			TestTrue(TEXT("Seed file"), FFileHelper::SaveStringToFile(TEXT("[/Script/Engine.AudioSettings]\nMaximumConcurrentStreams=1\n"), *ConfigFile));
			TestTrue(TEXT("Set read-only"), FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*ConfigFile, true));

			GetMutableDefault<UAudioSettings>()->MaximumConcurrentStreams = OriginalMaximumConcurrentStreams + 3;
			SaveAudioSettingsTo(ConfigFile);
			ExpectSavedStreams(OriginalMaximumConcurrentStreams + 3);
		});

		It(TEXT("refuses where the editor hides Project Settings"), [this]()
		{
			const FName Owner(TEXT("AudioAssetEditorSubsystemSpec"));
			TSharedRef<FNamePermissionList>& TabPermissions = FGlobalTabmanager::Get()->GetTabPermissionList();
			TabPermissions->AddDenyListItem(Owner, FName(TEXT("ProjectSettings")));
			ON_SCOPE_EXIT
			{
				TabPermissions->UnregisterOwner(Owner);
			};

			const FString Expected = TEXT("Project Settings aren't available");
			AddExpectedMessagePlain(Expected, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			const FString Raised = CaptureErrors([this]()
			{
				UE::Audio::EditorScripting::SaveDefaultConfig(TEXT("SaveAudioSettings"), *GetMutableDefault<UAudioSettings>(), ConfigFile);
			});
			TestTrue(FString::Printf(TEXT("'%s' contains '%s'"), *Raised, *Expected), Raised.Contains(Expected));
			TestFalse(TEXT("Config file written"), FPaths::FileExists(ConfigFile));
		});
	});

	Describe(TEXT("Force-deleting a child submix"), [this]()
	{
		It(TEXT("keeps its siblings under the parent"), [this]()
		{
			USoundSubmix* Root = NewSoundSubmix();
			USoundSubmix* Doomed = NewSoundSubmix();
			USoundSubmix* Sibling = NewSoundSubmix();
			SetParent(Doomed, Root);
			SetParent(Sibling, Root);

			TestEqual(TEXT("Deleted"), ObjectTools::ForceDeleteObjects({ Doomed }, false /* bShowConfirmation */), 1);
			TestEqual(TEXT("Sibling parent"), Sibling->ParentSubmix.Get(), static_cast<USoundSubmixBase*>(Root));
			TestTrue(TEXT("Root lists the sibling"), Root->ChildSubmixes.Contains(Sibling));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
