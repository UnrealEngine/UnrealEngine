// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Blueprint/ScriptExceptionCapture.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "MetasoundEditorModule.h"
#include "MetasoundEditorNodeClassSearch.h"
#include "MetasoundEditorSubsystem.h"
#include "Modules/ModuleManager.h"
#include "UObject/StrongObjectPtr.h"

BEGIN_DEFINE_SPEC(
	FMetaSoundEditorNodeClassQuerySpec,
	TEXT("Audio.Editor.MetaSoundEditorSubsystem.NodeClasses"),
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	UMetaSoundEditorSubsystem* Subsystem = nullptr;
	bool bWasRestricted = false;

	Metasound::Editor::IMetasoundEditorModule& GetEditorModule() const
	{
		return FModuleManager::GetModuleChecked<Metasound::Editor::IMetasoundEditorModule>(
			Metasound::Editor::IMetasoundEditorModule::ModuleName);
	}

	FString CaptureErrors(TFunction<void()>&& Call)
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Call));
		return Capture.GetCapturedMessage();
	}

	void ExpectRaise(const FString& Expected, TFunction<void()>&& Call)
	{
		AddExpectedMessagePlain(Expected, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		const FString Raised = CaptureErrors(MoveTemp(Call));
		// Expected stays out of the description: the filter above would swallow the failure.
		if (!TestTrue(TEXT("Raised the expected error"), Raised.Contains(Expected)))
		{
			AddInfo(FString::Printf(TEXT("Raised: '%s'"), *Raised));
		}
	}

	// Polls rather than binding OnCompleted, which is a dynamic delegate and needs a UFUNCTION target.
	void WhenComplete(UMetaSoundNodeClassSearchAsyncResult* Result, const FDoneDelegate& Done, TFunction<void(const UMetaSoundNodeClassSearchAsyncResult&)>&& Check)
	{
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[Pending = TStrongObjectPtr<UMetaSoundNodeClassSearchAsyncResult>(Result), Done, Check = MoveTemp(Check)](float) -> bool
			{
				if (!Pending->bIsComplete)
				{
					return true;
				}
				Check(*Pending);
				Done.Execute();
				return false;
			}));
	}

END_DEFINE_SPEC(FMetaSoundEditorNodeClassQuerySpec)

void FMetaSoundEditorNodeClassQuerySpec::Define()
{
	BeforeEach([this]()
	{
		Subsystem = GEditor ? GEditor->GetEditorSubsystem<UMetaSoundEditorSubsystem>() : nullptr;
		TestNotNull(TEXT("Subsystem"), Subsystem);
		bWasRestricted = GetEditorModule().IsRestrictedMode();
		GetEditorModule().SetRestrictedMode(false);
	});

	AfterEach([this]()
	{
		GetEditorModule().SetRestrictedMode(bWasRestricted);
	});

	Describe(TEXT("FindNodeClasses"), [this]()
	{
		LatentIt(TEXT("ranks the node a query names first"), [this](const FDoneDelegate& Done)
		{
			WhenComplete(Subsystem->FindNodeClasses(TEXT("Wave Player"), {}, {}), Done, [this](const UMetaSoundNodeClassSearchAsyncResult& Result)
			{
				TestEqual(TEXT("Error"), Result.Error, FString());
				if (TestFalse(TEXT("Has results"), Result.Value.Results.IsEmpty()))
				{
					const FMetaSoundNodeClassGroup& Best = Result.Value.Results[0];
					TestEqual(TEXT("Best match"), Best.Name, FString(TEXT("Wave Player")));
					if (!TestFalse(TEXT("Has variants"), Best.Variants.IsEmpty()))
					{
						return;
					}

					const TOptional<FMetasoundFrontendClass> Highest = Subsystem->FindOrRegisterHighestClass(
						FMetasoundFrontendClassName(*Best.Namespace, *Best.Name, *Best.Variants[0]));
					if (TestTrue(TEXT("Best variant resolves"), Highest.IsSet()))
					{
						TestEqual(TEXT("MajorVersion"), Best.MajorVersion, Highest->Metadata.GetVersion().Major);
						TestEqual(TEXT("MinorVersion"), Best.MinorVersion, Highest->Metadata.GetVersion().Minor);
					}
				}
			});
		});

		LatentIt(TEXT("lists one class name per variant"), [this](const FDoneDelegate& Done)
		{
			WhenComplete(Subsystem->FindNodeClasses(TEXT("Wave Player"), {}, {}), Done, [this](const UMetaSoundNodeClassSearchAsyncResult& Result)
			{
				if (!TestFalse(TEXT("Has results"), Result.Value.Results.IsEmpty()))
				{
					return;
				}
				const FMetaSoundNodeClassGroup& Best = Result.Value.Results[0];
				if (!TestEqual(TEXT("One class name per variant"), Best.ClassNames.Num(), Best.Variants.Num()))
				{
					return;
				}
				for (int32 Index = 0; Index < Best.ClassNames.Num(); ++Index)
				{
					const FMetasoundFrontendClassName& ClassName = Best.ClassNames[Index];
					TestEqual(TEXT("Name"), ClassName.Name.ToString(), Best.Name);
					TestEqual(TEXT("Variant"), Metasound::Editor::NodeClass::SegmentName(ClassName.Variant), Best.Variants[Index]);
				}
			});
		});

		LatentIt(TEXT("lists class names a suffix group's classes resolve by"), [this](const FDoneDelegate& Done)
		{
			WhenComplete(Subsystem->FindNodeClasses(TEXT("Audio Mixer"), {}, {}, false, 0, 0, 0), Done, [this](const UMetaSoundNodeClassSearchAsyncResult& Result)
			{
				const FMetaSoundNodeClassGroup* Mixers = Result.Value.Results.FindByPredicate([](const FMetaSoundNodeClassGroup& Group)
				{
					return Group.Namespace == TEXT("AudioMixer") && Group.Name == TEXT("Audio Mixer");
				});
				if (!TestNotNull(TEXT("Audio Mixer group"), Mixers)
					|| !TestEqual(TEXT("One class name per suffix"), Mixers->ClassNames.Num(), Mixers->Suffixes.Num())
					|| !TestTrue(TEXT("Lists the mono and stereo mixers"), Mixers->ClassNames.Num() > 1))
				{
					return;
				}
				for (int32 Index = 0; Index < Mixers->ClassNames.Num(); ++Index)
				{
					const FMetasoundFrontendClassName& ClassName = Mixers->ClassNames[Index];
					TestEqual(TEXT("Name is prefix and suffix"), ClassName.Name.ToString(), FString::Printf(TEXT("Audio Mixer %s"), *Mixers->Suffixes[Index]));

					FMetaSoundNodeClassPins Pins;
					const FString Raised = CaptureErrors([this, &Pins, &ClassName]() { Pins = Subsystem->DescribeNodeClass(ClassName); });
					TestEqual(*FString::Printf(TEXT("'%s' describes without raising"), *ClassName.ToString()), Raised, FString());
					TestFalse(*FString::Printf(TEXT("'%s' has inputs"), *ClassName.ToString()), Pins.Inputs.IsEmpty());
				}
			});
		});

		LatentIt(TEXT("reports the category a class declares"), [this](const FDoneDelegate& Done)
		{
			WhenComplete(Subsystem->FindNodeClasses(TEXT("Noise"), {}, {}), Done, [this](const UMetaSoundNodeClassSearchAsyncResult& Result)
			{
				if (TestFalse(TEXT("Has results"), Result.Value.Results.IsEmpty()))
				{
					const FMetaSoundNodeClassGroup& Best = Result.Value.Results[0];
					TestEqual(TEXT("Best match"), Best.Name, FString(TEXT("Noise")));
					TestEqual(TEXT("Category"), FString::Join(Best.Category, TEXT("|")), FString(TEXT("Generators")));
				}
			});
		});

		LatentIt(TEXT("pages without overlap"), [this](const FDoneDelegate& Done)
		{
			WhenComplete(Subsystem->FindNodeClasses(FString(), {}, {}, false, 1, 1), Done, [this](const UMetaSoundNodeClassSearchAsyncResult& Result)
			{
				TestEqual(TEXT("Error"), Result.Error, FString());
				TestEqual(TEXT("FirstResult"), Result.Value.FirstResult, 1);
				TestEqual(TEXT("Slice size"), Result.Value.Results.Num(), 1);
				TestTrue(TEXT("TotalMatches counts past the slice"), Result.Value.TotalMatches > 1);
			});
		});

		LatentIt(TEXT("completes on return once the listing is ready"), [this](const FDoneDelegate& Done)
		{
			WhenComplete(Subsystem->FindNodeClasses(FString(), {}, {}), Done, [this](const UMetaSoundNodeClassSearchAsyncResult&)
			{
				const UMetaSoundNodeClassSearchAsyncResult* Result = Subsystem->FindNodeClasses(TEXT("Wave Player"), {}, {});
				if (TestTrue(TEXT("Complete on return"), Result->bIsComplete))
				{
					TestFalse(TEXT("Has results"), Result->Value.Results.IsEmpty());
				}
			});
		});

		It(TEXT("fails in restricted mode"), [this]()
		{
			GetEditorModule().SetRestrictedMode(true);
			const UMetaSoundNodeClassSearchAsyncResult* Result = Subsystem->FindNodeClasses(FString(), {}, {});
			TestTrue(TEXT("Complete"), Result->bIsComplete);
			TestTrue(TEXT("Error names restricted mode"), Result->Error.Contains(TEXT("restricted")));
		});
	});

	Describe(TEXT("DescribeNodeClass"), [this]()
	{
		It(TEXT("returns pins with the descriptions that tell same-typed inputs apart"), [this]()
		{
			FMetaSoundNodeClassPins Pins;
			const FString Raised = CaptureErrors([this, &Pins]() { Pins = Subsystem->DescribeNodeClass(FMetasoundFrontendClassName(TEXT("UE"), TEXT("Divide"), TEXT("Float"))); });
			TestEqual(TEXT("Raised"), Raised, FString());
			if (TestTrue(TEXT("At least two inputs"), Pins.Inputs.Num() >= 2))
			{
				for (const FMetaSoundNodeClassPin& Pin : Pins.Inputs)
				{
					TestEqual(*FString::Printf(TEXT("'%s' type"), *Pin.Name.ToString()), Pin.TypeName, FName(TEXT("Float")));
					TestFalse(*FString::Printf(TEXT("'%s' has a description"), *Pin.Name.ToString()), Pin.Description.IsEmpty());
				}
			}
			TestFalse(TEXT("Has outputs"), Pins.Outputs.IsEmpty());
		});

		It(TEXT("rejects an unregistered class"), [this]()
		{
			ExpectRaise(TEXT("DescribeNodeClass: No registered MetaSound class 'UE.NoSuchNode.'. FindNodeClasses lists each group's classes in ClassNames."), [this]() { Subsystem->DescribeNodeClass(FMetasoundFrontendClassName(TEXT("UE"), TEXT("NoSuchNode"))); });
		});

		It(TEXT("rejects a suffix group's name"), [this]()
		{
			ExpectRaise(TEXT("DescribeNodeClass: No registered MetaSound class 'AudioMixer.Audio Mixer.'. FindNodeClasses lists each group's classes in ClassNames."), [this]() { Subsystem->DescribeNodeClass(FMetasoundFrontendClassName(TEXT("AudioMixer"), TEXT("Audio Mixer"))); });
		});

		It(TEXT("rejects a call in restricted mode"), [this]()
		{
			GetEditorModule().SetRestrictedMode(true);
			ExpectRaise(TEXT("DescribeNodeClass: Node classes are unavailable in restricted"), [this]() { Subsystem->DescribeNodeClass(FMetasoundFrontendClassName(TEXT("UE"), TEXT("Divide"), TEXT("Float"))); });
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
