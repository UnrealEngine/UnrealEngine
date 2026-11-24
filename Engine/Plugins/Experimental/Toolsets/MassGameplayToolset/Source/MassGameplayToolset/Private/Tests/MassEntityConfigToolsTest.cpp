// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassEntityConfigToolsTest.h"

#include "Editor.h"
#include "MassAgentComponent.h"
#include "MassAssortedFragmentsTrait.h"
#include "MassEntityConfigAsset.h"
#include "MassEntityConfigTools.h"
#include "MassEntityTraitBase.h"
#include "Misc/AutomationTest.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/UniquePtr.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogMassConfigToolsTest, Log, All);

void UMassConfigToolsTestTraitLogsError::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const
{
	// The trait repository also builds every trait class, outside any config, to find what provides a missing element
	if (GetTypedOuter<UMassEntityConfigAsset>())
	{
		UE_LOGF(LogMassConfigToolsTest, Error, "MassConfigToolsTestTraitLogsError: test build error");
	}
}

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FMassEntityConfigToolsSpec, "AIAssistant.Toolsets.MassGameplayToolset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	TUniquePtr<UE::ToolsetRegistry::FToolCallExceptionHandler> ExceptionHandler;

	// Keeps configs created during a test alive (and reachable) for that test's duration.
	TArray<TStrongObjectPtr<UMassEntityConfigAsset>> LiveConfigs;

	TArray<TStrongObjectPtr<UObject>> LiveObjects;

	// An error the test expects reaches the log devices as Verbose, so a test checking that a logged error is captured
	// as an error lets it through unexpected instead
	bool bLogErrorsAllowed = false;
	virtual bool SuppressLogErrors() override
	{
		return bLogErrorsAllowed || FAutomationSpecBase::SuppressLogErrors();
	}
	bool bLogWarningsAllowed = false;
	virtual bool SuppressLogWarnings() override
	{
		return bLogWarningsAllowed || FAutomationSpecBase::SuppressLogWarnings();
	}

	// A trait of TraitClass that Config owns, built only for Targets (AddTrait finds an existing instance of the class instead)
	UMassEntityTraitBase* AddOwnTrait(UMassEntityConfigAsset& Config, const TSubclassOf<UMassEntityTraitBase> TraitClass, const EProcessorExecutionFlags Targets)
	{
		UMassEntityTraitBase* Trait = NewObject<UMassEntityTraitBase>(&Config, TraitClass);
		Trait->ValidTargetConfig = Targets;
		Config.GetMutableConfig().AddTrait(*Trait);
		return Trait;
	}

	UMassEntityConfigAsset* MakeConfig(const TArray<TSubclassOf<UMassEntityTraitBase>>& TraitClasses);

	// A Mass agent component outside any actor, as a holder of an embedded entity config
	UMassAgentComponent* MakeAgentComponent()
	{
		UMassAgentComponent* Component = NewObject<UMassAgentComponent>(GetTransientPackage());
		LiveObjects.Add(TStrongObjectPtr<UObject>(Component));
		return Component;
	}

	bool HasEditorWorld() const
	{
		return GEditor && GEditor->GetEditorWorldContext().World() != nullptr;
	}

	bool HasMessage(const TArray<FMassConfigValidationMessage>& Messages, const EMassConfigValidationSeverity Severity, const TCHAR* Text) const
	{
		return Messages.ContainsByPredicate([Severity, Text](const FMassConfigValidationMessage& Message)
		{
			return Message.Severity == Severity && Message.Message.Contains(Text);
		});
	}

END_DEFINE_SPEC(FMassEntityConfigToolsSpec)

UMassEntityConfigAsset* FMassEntityConfigToolsSpec::MakeConfig(
	const TArray<TSubclassOf<UMassEntityTraitBase>>& TraitClasses)
{
	UMassEntityConfigAsset* Asset = NewObject<UMassEntityConfigAsset>();
	for (const TSubclassOf<UMassEntityTraitBase>& TraitClass : TraitClasses)
	{
		Asset->AddTrait(TraitClass);
	}
	LiveConfigs.Add(TStrongObjectPtr<UMassEntityConfigAsset>(Asset));
	return Asset;
}

void FMassEntityConfigToolsSpec::Define()
{
	BeforeEach([this]()
	{
		ExceptionHandler = MakeUnique<UE::ToolsetRegistry::FToolCallExceptionHandler>();
	});

	AfterEach([this]()
	{
		ExceptionHandler.Reset();
		LiveConfigs.Reset();
		LiveObjects.Reset();
		bLogErrorsAllowed = false;
		bLogWarningsAllowed = false;
	});

	Describe(TEXT("GetTraits"), [this]()
	{
		It(TEXT("Returns the config's own traits in declaration order"), [this]()
		{
			UMassEntityConfigAsset* Config = MakeConfig(
				{ UMassConfigToolsTestTraitB::StaticClass(), UMassConfigToolsTestTraitA::StaticClass() });

			const TArray<UMassEntityTraitBase*> Traits = UMassEntityConfigTools::GetTraits(Config);

			if (TestEqual(TEXT("trait count"), Traits.Num(), 2))
			{
				TestEqual(TEXT("first trait class"), Traits[0]->GetClass(),
					UMassConfigToolsTestTraitB::StaticClass());
				TestEqual(TEXT("second trait class"), Traits[1]->GetClass(),
					UMassConfigToolsTestTraitA::StaticClass());
			}
		});

		It(TEXT("Excludes traits inherited from a parent config"), [this]()
		{
			UMassEntityConfigAsset* Parent = MakeConfig({ UMassConfigToolsTestTraitA::StaticClass() });
			UMassEntityConfigAsset* Child = MakeConfig({ UMassConfigToolsTestTraitB::StaticClass() });
			Child->GetMutableConfig().SetParentAsset(*Parent);

			const TArray<UMassEntityTraitBase*> Traits = UMassEntityConfigTools::GetTraits(Child);

			TestEqual(TEXT("only the child's own trait is returned"), Traits.Num(), 1);
			TestEqual(TEXT("child trait class"), Traits[0]->GetClass(),
				UMassConfigToolsTestTraitB::StaticClass());
		});

		It(TEXT("Returns an empty array for a config with no traits"), [this]()
		{
			UMassEntityConfigAsset* Config = MakeConfig({});
			TestEqual(TEXT("no traits"), UMassEntityConfigTools::GetTraits(Config).Num(), 0);
		});

		It(TEXT("Null config raises a script error"), [this]()
		{
			AddExpectedMessagePlain(TEXT("GetTraits: Config is null"), ELogVerbosity::Warning);
			ExceptionHandler->CaptureErrorsIn([]()
			{
				UMassEntityConfigTools::GetTraits(nullptr);
			});
			TestTrue(TEXT("error names the function"),
				ExceptionHandler->GetException().Contains(TEXT("GetTraits")));
		});
	});

	Describe(TEXT("GetCombinedTraits"), [this]()
	{
		It(TEXT("Flattens the parent chain into the resolved set, pairing each trait with its owner"), [this]()
		{
			UMassEntityConfigAsset* Parent = MakeConfig({ UMassConfigToolsTestTraitA::StaticClass() });
			UMassEntityConfigAsset* Child = MakeConfig({ UMassConfigToolsTestTraitB::StaticClass() });
			Child->GetMutableConfig().SetParentAsset(*Parent);

			const TArray<FMassConfigTraitRef> Combined = UMassEntityConfigTools::GetCombinedTraits(Child);

			TestEqual(TEXT("combined holds parent + child traits"), Combined.Num(), 2);

			const FMassConfigTraitRef* ParentEntry = Combined.FindByPredicate([](const FMassConfigTraitRef& Ref)
			{
				return Ref.Trait && Ref.Trait->GetClass() == UMassConfigToolsTestTraitA::StaticClass();
			});
			const FMassConfigTraitRef* ChildEntry = Combined.FindByPredicate([](const FMassConfigTraitRef& Ref)
			{
				return Ref.Trait && Ref.Trait->GetClass() == UMassConfigToolsTestTraitB::StaticClass();
			});

			if (TestNotNull(TEXT("combined includes the parent-only trait class"), ParentEntry))
			{
				TestEqual(TEXT("inherited trait is owned by the parent config"), ParentEntry->OwningConfig.Get(), Parent);
			}
			if (TestNotNull(TEXT("combined includes the child's trait class"), ChildEntry))
			{
				TestEqual(TEXT("own trait is owned by the child config"), ChildEntry->OwningConfig.Get(), Child);
			}
		});

		It(TEXT("De-duplicates a class declared on both parent and child, child overriding"), [this]()
		{
			AddExpectedMessagePlain(TEXT("trait with another instance"), ELogVerbosity::Warning);
			UMassEntityConfigAsset* Parent = MakeConfig({ UMassConfigToolsTestTraitA::StaticClass() });
			UMassEntityConfigAsset* Child = MakeConfig(
				{ UMassConfigToolsTestTraitA::StaticClass(), UMassConfigToolsTestTraitB::StaticClass() });
			Child->GetMutableConfig().SetParentAsset(*Parent);

			UMassEntityTraitBase* const ChildTraitA =
				Child->GetMutableConfig().FindMutableTrait(UMassConfigToolsTestTraitA::StaticClass(), /*bExactMatch=*/true);

			const TArray<FMassConfigTraitRef> Combined = UMassEntityConfigTools::GetCombinedTraits(Child);

			TestEqual(TEXT("unique trait classes only"), Combined.Num(), 2);

			int32 TraitACount = 0;
			for (const FMassConfigTraitRef& Ref : Combined)
			{
				if (Ref.Trait && Ref.Trait->GetClass() == UMassConfigToolsTestTraitA::StaticClass())
				{
					++TraitACount;
				}
			}
			TestEqual(TEXT("shared class appears once"), TraitACount, 1);

			const FMassConfigTraitRef* ResolvedTraitA = Combined.FindByPredicate([](const FMassConfigTraitRef& Ref)
			{
				return Ref.Trait && Ref.Trait->GetClass() == UMassConfigToolsTestTraitA::StaticClass();
			});
			if (TestNotNull(TEXT("resolved TraitA entry exists"), ResolvedTraitA))
			{
				TestEqual(TEXT("child instance overrides the parent's"), ResolvedTraitA->Trait.Get(), ChildTraitA);
				TestEqual(TEXT("resolved trait is owned by the child config"), ResolvedTraitA->OwningConfig.Get(), Child);
			}
		});

		It(TEXT("Null config raises a script error"), [this]()
		{
			AddExpectedMessagePlain(TEXT("GetCombinedTraits: Config is null"), ELogVerbosity::Warning);
			ExceptionHandler->CaptureErrorsIn([]()
			{
				UMassEntityConfigTools::GetCombinedTraits(nullptr);
			});
			TestTrue(TEXT("error names the function"),
				ExceptionHandler->GetException().Contains(TEXT("GetCombinedTraits")));
		});
	});

	Describe(TEXT("AddTrait"), [this]()
	{
		It(TEXT("Adds a trait and returns the instance"), [this]()
		{
			UMassEntityConfigAsset* Config = MakeConfig({});
			UMassEntityTraitBase* Trait =
				UMassEntityConfigTools::AddTrait(Config, UMassConfigToolsTestTraitA::StaticClass());

			if (TestNotNull(TEXT("returned trait"), Trait))
			{
				TestEqual(TEXT("trait is of the requested class"), Trait->GetClass(),
					UMassConfigToolsTestTraitA::StaticClass());
			}
			TestEqual(TEXT("config now holds one trait"),
				UMassEntityConfigTools::GetTraits(Config).Num(), 1);
		});

		It(TEXT("Is idempotent per class"), [this]()
		{
			UMassEntityConfigAsset* Config = MakeConfig({});
			UMassEntityTraitBase* First =
				UMassEntityConfigTools::AddTrait(Config, UMassConfigToolsTestTraitA::StaticClass());
			UMassEntityTraitBase* Second =
				UMassEntityConfigTools::AddTrait(Config, UMassConfigToolsTestTraitA::StaticClass());

			TestEqual(TEXT("same instance returned"), First, Second);
			TestEqual(TEXT("no duplicate added"),
				UMassEntityConfigTools::GetTraits(Config).Num(), 1);
		});

		It(TEXT("Null config raises"), [this]()
		{
			AddExpectedMessagePlain(TEXT("AddTrait: Config is null"), ELogVerbosity::Warning);
			ExceptionHandler->CaptureErrorsIn([]()
			{
				UMassEntityConfigTools::AddTrait(nullptr, UMassConfigToolsTestTraitA::StaticClass());
			});
			TestTrue(TEXT("error names the function"),
				ExceptionHandler->GetException().Contains(TEXT("AddTrait")));
		});

		It(TEXT("Null trait class raises"), [this]()
		{
			UMassEntityConfigAsset* Config = MakeConfig({});
			AddExpectedMessagePlain(TEXT("AddTrait: TraitClass is null"), ELogVerbosity::Warning);
			ExceptionHandler->CaptureErrorsIn([Config]()
			{
				UMassEntityConfigTools::AddTrait(Config, nullptr);
			});
			TestTrue(TEXT("error mentions TraitClass"),
				ExceptionHandler->GetException().Contains(TEXT("TraitClass")));
		});

		It(TEXT("Abstract trait class raises"), [this]()
		{
			UMassEntityConfigAsset* Config = MakeConfig({});
			AddExpectedMessagePlain(TEXT("AddTrait: TraitClass 'MassConfigToolsTestTraitAbstract' is abstract"),
				ELogVerbosity::Warning);
			ExceptionHandler->CaptureErrorsIn([Config]()
			{
				UMassEntityConfigTools::AddTrait(Config, UMassConfigToolsTestTraitAbstract::StaticClass());
			});
			TestTrue(TEXT("error mentions abstract"),
				ExceptionHandler->GetException().Contains(TEXT("abstract")));
			TestEqual(TEXT("nothing added"), UMassEntityConfigTools::GetTraits(Config).Num(), 0);
		});
	});

	Describe(TEXT("RemoveTrait"), [this]()
	{
		It(TEXT("Removes an own trait and reports success"), [this]()
		{
			UMassEntityConfigAsset* Config = MakeConfig(
				{ UMassConfigToolsTestTraitA::StaticClass(), UMassConfigToolsTestTraitB::StaticClass() });

			TestTrue(TEXT("removal reported"),
				UMassEntityConfigTools::RemoveTrait(Config, UMassConfigToolsTestTraitA::StaticClass()));

			const TArray<UMassEntityTraitBase*> Traits = UMassEntityConfigTools::GetTraits(Config);
			TestEqual(TEXT("one trait remains"), Traits.Num(), 1);
			if (Traits.Num() == 1)
			{
				TestEqual(TEXT("the other trait remains"), Traits[0]->GetClass(),
					UMassConfigToolsTestTraitB::StaticClass());
			}
		});

		It(TEXT("Returns false for an absent class"), [this]()
		{
			UMassEntityConfigAsset* Config = MakeConfig({ UMassConfigToolsTestTraitB::StaticClass() });
			TestFalse(TEXT("nothing removed"),
				UMassEntityConfigTools::RemoveTrait(Config, UMassConfigToolsTestTraitA::StaticClass()));
		});

		It(TEXT("Does not remove an inherited trait"), [this]()
		{
			UMassEntityConfigAsset* Parent = MakeConfig({ UMassConfigToolsTestTraitA::StaticClass() });
			UMassEntityConfigAsset* Child = MakeConfig({ UMassConfigToolsTestTraitB::StaticClass() });
			Child->GetMutableConfig().SetParentAsset(*Parent);

			TestFalse(TEXT("inherited trait not removed from child"),
				UMassEntityConfigTools::RemoveTrait(Child, UMassConfigToolsTestTraitA::StaticClass()));
			TestEqual(TEXT("parent keeps its trait"),
				UMassEntityConfigTools::GetTraits(Parent).Num(), 1);
		});

		It(TEXT("Null config raises"), [this]()
		{
			AddExpectedMessagePlain(TEXT("RemoveTrait: Config is null"), ELogVerbosity::Warning);
			ExceptionHandler->CaptureErrorsIn([]()
			{
				UMassEntityConfigTools::RemoveTrait(nullptr, UMassConfigToolsTestTraitA::StaticClass());
			});
			TestTrue(TEXT("error names the function"),
				ExceptionHandler->GetException().Contains(TEXT("RemoveTrait")));
		});

		It(TEXT("Null trait class raises"), [this]()
		{
			UMassEntityConfigAsset* Config = MakeConfig({ UMassConfigToolsTestTraitA::StaticClass() });
			AddExpectedMessagePlain(TEXT("RemoveTrait: TraitClass is null"), ELogVerbosity::Warning);
			ExceptionHandler->CaptureErrorsIn([Config]()
			{
				UMassEntityConfigTools::RemoveTrait(Config, nullptr);
			});
			TestTrue(TEXT("error mentions TraitClass"),
				ExceptionHandler->GetException().Contains(TEXT("TraitClass")));
		});

		It(TEXT("Abstract trait class raises"), [this]()
		{
			UMassEntityConfigAsset* Config = MakeConfig({ UMassConfigToolsTestTraitA::StaticClass() });
			AddExpectedMessagePlain(TEXT("RemoveTrait: TraitClass 'MassConfigToolsTestTraitAbstract' is abstract"),
				ELogVerbosity::Warning);
			ExceptionHandler->CaptureErrorsIn([Config]()
			{
				UMassEntityConfigTools::RemoveTrait(Config, UMassConfigToolsTestTraitAbstract::StaticClass());
			});
			TestTrue(TEXT("error mentions abstract"),
				ExceptionHandler->GetException().Contains(TEXT("abstract")));
		});
	});

	Describe(TEXT("SetParentConfig"), [this]()
	{
		It(TEXT("Assigns the parent so its traits resolve into the child"), [this]()
		{
			UMassEntityConfigAsset* Parent = MakeConfig({ UMassConfigToolsTestTraitA::StaticClass() });
			UMassEntityConfigAsset* Child = MakeConfig({ UMassConfigToolsTestTraitB::StaticClass() });

			UMassEntityConfigTools::SetParentConfig(Child, Parent);

			TestTrue(TEXT("parent assigned"), Child->GetConfig().GetParent() == Parent);
			TestEqual(TEXT("combined now includes parent + child"),
				UMassEntityConfigTools::GetCombinedTraits(Child).Num(), 2);
		});

		It(TEXT("Rejects a cycle and leaves the parent unchanged"), [this]()
		{
			UMassEntityConfigAsset* A = MakeConfig({});
			UMassEntityConfigAsset* B = MakeConfig({});
			UMassEntityConfigTools::SetParentConfig(B, A); // B inherits from A

			AddExpectedMessagePlain(TEXT("would form a cycle"), ELogVerbosity::Warning);
			ExceptionHandler->CaptureErrorsIn([A, B]()
			{
				UMassEntityConfigTools::SetParentConfig(A, B); // A->B->A would cycle
			});
			TestTrue(TEXT("cycle reported"),
				ExceptionHandler->GetException().Contains(TEXT("cycle")));
			TestNull(TEXT("parent unchanged after rejected cycle"), A->GetConfig().GetParent());
		});

		It(TEXT("Clears the parent when given none"), [this]()
		{
			UMassEntityConfigAsset* Parent = MakeConfig({ UMassConfigToolsTestTraitA::StaticClass() });
			UMassEntityConfigAsset* Child = MakeConfig({ UMassConfigToolsTestTraitB::StaticClass() });
			UMassEntityConfigTools::SetParentConfig(Child, Parent);

			ExceptionHandler->CaptureErrorsIn([Child]()
			{
				UMassEntityConfigTools::SetParentConfig(Child, nullptr);
			});
			TestTrue(TEXT("no error"), ExceptionHandler->GetException().IsEmpty());
			TestNull(TEXT("parent cleared"), Child->GetConfig().GetParent());
			TestEqual(TEXT("only the child's own trait resolves"), UMassEntityConfigTools::GetCombinedTraits(Child).Num(), 1);

			UMassEntityConfigTools::SetParentConfig(Child, Parent);
			UMassEntityConfigTools::SetParentConfig(Child);
			TestNull(TEXT("parent cleared by the default"), Child->GetConfig().GetParent());
		});
	});

	Describe(TEXT("ValidateConfig"), [this]()
	{
		It(TEXT("Returns no problems for a buildable config"), [this]()
		{
			if (!GEditor || GEditor->GetEditorWorldContext().World() == nullptr)
			{
				AddInfo(TEXT("Skipped: no editor world available to build the template in."));
				return;
			}
			UMassEntityConfigAsset* Config = MakeConfig({ UMassConfigToolsTestTraitA::StaticClass() });
			TestEqual(TEXT("no validation problems"),
				UMassEntityConfigTools::ValidateConfig(Config).Num(), 0);
		});

		It(TEXT("Null config raises"), [this]()
		{
			AddExpectedMessagePlain(TEXT("ValidateConfig: Config is null"), ELogVerbosity::Warning);
			ExceptionHandler->CaptureErrorsIn([]()
			{
				UMassEntityConfigTools::ValidateConfig(nullptr);
			});
			TestTrue(TEXT("error names the function"),
				ExceptionHandler->GetException().Contains(TEXT("ValidateConfig")));
		});
	});

	Describe(TEXT("OverrideTrait"), [this]()
	{
		It(TEXT("Gives the child its own copy of an inherited trait, leaving the parent's"), [this]()
		{
			UMassEntityConfigAsset* Parent = MakeConfig({ UMassConfigToolsTestTraitA::StaticClass() });
			UMassEntityTraitBase* ParentTrait = UMassEntityConfigTools::GetTraits(Parent)[0];
			ParentTrait->ValidTargetConfig = EProcessorExecutionFlags::Server;
			UMassEntityConfigAsset* Child = MakeConfig({});
			UMassEntityConfigTools::SetParentConfig(Child, Parent);
			AddExpectedMessagePlain(TEXT("trait with another instance"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);

			UMassEntityTraitBase* Override = UMassEntityConfigTools::OverrideTrait(Child, UMassConfigToolsTestTraitA::StaticClass());

			if (TestNotNull(TEXT("override returned"), Override))
			{
				TestTrue(TEXT("override is a new instance"), Override != ParentTrait);
				TestTrue(TEXT("override belongs to the child"), Override->GetOuter() == Child);
				TestEqual(TEXT("override keeps the inherited values"), Override->ValidTargetConfig, EProcessorExecutionFlags::Server);
			}
			TestEqual(TEXT("child now has its own trait"), UMassEntityConfigTools::GetTraits(Child).Num(), 1);
			TestEqual(TEXT("parent keeps its trait"), UMassEntityConfigTools::GetTraits(Parent).Num(), 1);
			const TArray<FMassConfigTraitRef> Combined = UMassEntityConfigTools::GetCombinedTraits(Child);
			if (TestEqual(TEXT("one resolved trait"), Combined.Num(), 1))
			{
				TestTrue(TEXT("the child's instance wins"), Combined[0].Trait == Override && Combined[0].OwningConfig == Child);
			}
		});

		It(TEXT("Overrides each inherited per-target instance the child doesn't override yet"), [this]()
		{
			UMassEntityConfigAsset* Parent = MakeConfig({});
			AddOwnTrait(*Parent, UMassConfigToolsTestTraitA::StaticClass(), EProcessorExecutionFlags::Server);
			UMassEntityTraitBase* ParentClientTrait = AddOwnTrait(*Parent, UMassConfigToolsTestTraitA::StaticClass(), EProcessorExecutionFlags::Client);
			UMassEntityConfigAsset* Child = MakeConfig({});
			UMassEntityConfigTools::SetParentConfig(Child, Parent);
			AddOwnTrait(*Child, UMassConfigToolsTestTraitA::StaticClass(), EProcessorExecutionFlags::Server);
			AddExpectedMessagePlain(TEXT("trait with another instance"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);

			UMassEntityTraitBase* Override = UMassEntityConfigTools::OverrideTrait(Child, UMassConfigToolsTestTraitA::StaticClass());

			if (TestNotNull(TEXT("override returned"), Override))
			{
				TestTrue(TEXT("a new copy of the inherited client instance"), Override != ParentClientTrait && Override->GetOuter() == Child);
				TestEqual(TEXT("for clients"), Override->ValidTargetConfig, EProcessorExecutionFlags::Client);
			}
			TestEqual(TEXT("child owns both targets"), UMassEntityConfigTools::GetTraits(Child).Num(), 2);
			TestTrue(TEXT("nothing inherited any more"), !UMassEntityConfigTools::GetCombinedTraits(Child).ContainsByPredicate([Parent](const FMassConfigTraitRef& Ref)
			{
				return Ref.OwningConfig == Parent;
			}));
		});

		It(TEXT("Copies no inherited instance an own instance already covers"), [this]()
		{
			UMassEntityConfigAsset* Parent = MakeConfig({});
			AddOwnTrait(*Parent, UMassConfigToolsTestTraitA::StaticClass(), EProcessorExecutionFlags::Server);
			AddOwnTrait(*Parent, UMassConfigToolsTestTraitA::StaticClass(), EProcessorExecutionFlags::Client);
			UMassEntityConfigAsset* Child = MakeConfig({});
			UMassEntityConfigTools::SetParentConfig(Child, Parent);
			UMassEntityTraitBase* ChildTrait = AddOwnTrait(*Child, UMassConfigToolsTestTraitA::StaticClass(), EProcessorExecutionFlags::Server | EProcessorExecutionFlags::Client);
			AddExpectedMessagePlain(TEXT("trait with another instance"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);

			// A client-only copy would replace the child's server and client instance and drop the server target
			TestTrue(TEXT("the child's own instance returned"),
				UMassEntityConfigTools::OverrideTrait(Child, UMassConfigToolsTestTraitA::StaticClass()) == ChildTrait);
			TestEqual(TEXT("nothing added"), UMassEntityConfigTools::GetTraits(Child).Num(), 1);
		});

		It(TEXT("Raises for an inherited instance built for no target"), [this]()
		{
			UMassEntityConfigAsset* Parent = MakeConfig({});
			AddOwnTrait(*Parent, UMassConfigToolsTestTraitA::StaticClass(), EProcessorExecutionFlags::None);
			UMassEntityConfigAsset* Child = MakeConfig({});
			UMassEntityConfigTools::SetParentConfig(Child, Parent);
			AddExpectedMessagePlain(TEXT("built for any target"), ELogVerbosity::Warning);

			ExceptionHandler->CaptureErrorsIn([Child]()
			{
				UMassEntityConfigTools::OverrideTrait(Child, UMassConfigToolsTestTraitA::StaticClass());
			});
			// A copy built for no target would never replace the inherited instance, so each call would add another
			TestTrue(TEXT("raises"), ExceptionHandler->GetException().Contains(TEXT("OverrideTrait")));
			TestEqual(TEXT("nothing added"), UMassEntityConfigTools::GetTraits(Child).Num(), 0);
		});

		It(TEXT("Returns the config's own instance when it already has one"), [this]()
		{
			UMassEntityConfigAsset* Config = MakeConfig({ UMassConfigToolsTestTraitB::StaticClass() });
			UMassEntityTraitBase* OwnTrait = UMassEntityConfigTools::GetTraits(Config)[0];
			TestTrue(TEXT("own instance returned"),
				UMassEntityConfigTools::OverrideTrait(Config, UMassConfigToolsTestTraitB::StaticClass()) == OwnTrait);
			TestEqual(TEXT("nothing added"), UMassEntityConfigTools::GetTraits(Config).Num(), 1);
		});

		It(TEXT("Raises when the config does not inherit the trait"), [this]()
		{
			UMassEntityConfigAsset* Config = MakeConfig({});
			AddExpectedMessagePlain(TEXT("does not inherit a MassConfigToolsTestTraitA trait"), ELogVerbosity::Warning);
			ExceptionHandler->CaptureErrorsIn([Config]()
			{
				UMassEntityConfigTools::OverrideTrait(Config, UMassConfigToolsTestTraitA::StaticClass());
			});
			TestTrue(TEXT("error points to AddTrait"), ExceptionHandler->GetException().Contains(TEXT("AddTrait")));
		});

		It(TEXT("Null config raises"), [this]()
		{
			AddExpectedMessagePlain(TEXT("OverrideTrait: Config is null"), ELogVerbosity::Warning);
			ExceptionHandler->CaptureErrorsIn([]()
			{
				UMassEntityConfigTools::OverrideTrait(nullptr, UMassConfigToolsTestTraitA::StaticClass());
			});
			TestTrue(TEXT("error names the function"), ExceptionHandler->GetException().Contains(TEXT("OverrideTrait")));
		});
	});

	Describe(TEXT("GetConfigValidationMessages"), [this]()
	{
		It(TEXT("Returns the success message for a buildable config"), [this]()
		{
			if (!HasEditorWorld())
			{
				AddInfo(TEXT("Skipped: no editor world available to build the template in."));
				return;
			}
			UMassEntityConfigAsset* Config = MakeConfig({ UMassConfigToolsTestTraitA::StaticClass() });
			const TArray<FMassConfigValidationMessage> Messages = UMassEntityConfigTools::GetConfigValidationMessages(Config);
			if (TestEqual(TEXT("one message"), Messages.Num(), 1))
			{
				TestEqual(TEXT("an info message"), Messages[0].Severity, EMassConfigValidationSeverity::Info);
				TestTrue(TEXT("the success message"), Messages[0].Message.Contains(TEXT("no errors detected")));
			}
		});

		It(TEXT("Reports a missing required element as an error, with no success message"), [this]()
		{
			if (!HasEditorWorld())
			{
				AddInfo(TEXT("Skipped: no editor world available to build the template in."));
				return;
			}
			UMassEntityConfigAsset* Config = MakeConfig({ UMassConfigToolsTestTraitRequiresTransform::StaticClass() });
			AddExpectedErrorPlain(TEXT("Missing required element of type TransformFragment"), EAutomationExpectedErrorFlags::Contains, 0);
#if WITH_MASSENTITY_DEBUG
			// The editor's message log, fed by the debug events
			AddExpectedErrorPlain(TEXT("has unsatisfied dependency of TransformFragment"), EAutomationExpectedErrorFlags::Contains, 0);
			AddExpectedErrorPlain(TEXT("Mass Entity Template validation:"), EAutomationExpectedErrorFlags::Contains, 0);
#endif

			const TArray<FMassConfigValidationMessage> Messages = UMassEntityConfigTools::GetConfigValidationMessages(Config);
			TestFalse(TEXT("no success message"), HasMessage(Messages, EMassConfigValidationSeverity::Info, TEXT("no errors detected")));
#if WITH_MASSENTITY_DEBUG
			TestTrue(TEXT("missing element reported as an error"),
				HasMessage(Messages, EMassConfigValidationSeverity::Error, TEXT("missing required element TransformFragment")));
			const FMassConfigValidationMessage* Missing = Messages.FindByPredicate([](const FMassConfigValidationMessage& Message)
			{
				return Message.Message.Contains(TEXT("missing required element"));
			});
			TestTrue(TEXT("the error names its trait"), Missing && Missing->Trait == UMassEntityConfigTools::GetTraits(Config)[0]);
#else
			TestTrue(TEXT("an error reported"), Messages.ContainsByPredicate([](const FMassConfigValidationMessage& Message)
			{
				return Message.Severity == EMassConfigValidationSeverity::Error;
			}));
#endif
		});

		It(TEXT("Reports an overridden trait, which ValidateConfig leaves out"), [this]()
		{
			if (!HasEditorWorld())
			{
				AddInfo(TEXT("Skipped: no editor world available to build the template in."));
				return;
			}
			UMassEntityConfigAsset* Parent = MakeConfig({ UMassConfigToolsTestTraitA::StaticClass() });
			UMassEntityConfigAsset* Child = MakeConfig({ UMassConfigToolsTestTraitA::StaticClass() });
			UMassEntityConfigTools::SetParentConfig(Child, Parent);
			AddExpectedMessagePlain(TEXT("trait with another instance"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);

			const TArray<FMassConfigValidationMessage> Messages = UMassEntityConfigTools::GetConfigValidationMessages(Child);
#if WITH_MASSENTITY_DEBUG
			TestTrue(TEXT("override reported"), HasMessage(Messages, EMassConfigValidationSeverity::Info, TEXT("was overridden by another instance")));
#endif
			TestTrue(TEXT("success message still reported"), HasMessage(Messages, EMassConfigValidationSeverity::Info, TEXT("no errors detected")));
			TestEqual(TEXT("ValidateConfig reports no problems"), UMassEntityConfigTools::ValidateConfig(Child).Num(), 0);
		});

		It(TEXT("Reports an error a trait logs while building the template"), [this]()
		{
			if (!HasEditorWorld())
			{
				AddInfo(TEXT("Skipped: no editor world available to build the template in."));
				return;
			}
			UMassEntityConfigAsset* Config = MakeConfig({});
			UMassAssortedFragmentsTrait* Trait = NewObject<UMassAssortedFragmentsTrait>(Config);
			FindFProperty<FArrayProperty>(UMassAssortedFragmentsTrait::StaticClass(), TEXT("Fragments"))
				->ContainerPtrToValuePtr<TArray<FInstancedStruct>>(Trait)->Emplace_GetRef().InitializeAs(TBaseStructure<FVector>::Get());
			Config->GetMutableConfig().AddTrait(*Trait);
			bLogErrorsAllowed = true;

			const TArray<FMassConfigValidationMessage> Messages = UMassEntityConfigTools::GetConfigValidationMessages(Config);
			TestTrue(TEXT("logged build error reported"),
				HasMessage(Messages, EMassConfigValidationSeverity::Error, TEXT("is not a child of FMassFragment")));
			TestEqual(TEXT("no other error"), Messages.FilterByPredicate([](const FMassConfigValidationMessage& Message)
			{
				return Message.Severity == EMassConfigValidationSeverity::Error;
			}).Num(), 1);
			TestFalse(TEXT("no success message next to the error"), HasMessage(Messages, EMassConfigValidationSeverity::Info, TEXT("no errors detected")));
		});

		It(TEXT("Reports a parent's override of a grandparent trait, which is only logged"), [this]()
		{
			if (!HasEditorWorld())
			{
				AddInfo(TEXT("Skipped: no editor world available to build the template in."));
				return;
			}
			UMassEntityConfigAsset* Grandparent = MakeConfig({ UMassConfigToolsTestTraitA::StaticClass() });
			UMassEntityConfigAsset* Parent = MakeConfig({ UMassConfigToolsTestTraitA::StaticClass() });
			UMassEntityConfigTools::SetParentConfig(Parent, Grandparent);
			UMassEntityConfigAsset* Child = MakeConfig({ UMassConfigToolsTestTraitA::StaticClass() });
			UMassEntityConfigTools::SetParentConfig(Child, Parent);
			const UMassEntityTraitBase* ParentTrait = UMassEntityConfigTools::GetTraits(Parent)[0];
			TestEqual(TEXT("the child's trait has the parent's trait's name"), UMassEntityConfigTools::GetTraits(Child)[0]->GetName(), ParentTrait->GetName());
			// A warning the test expects reaches the log devices as Verbose
			bLogWarningsAllowed = true;

			const TArray<FMassConfigValidationMessage> Messages = UMassEntityConfigTools::GetConfigValidationMessages(Child);
			// Without the debug events, every override line is kept as the warning it was logged as
			const EMassConfigValidationSeverity ExpectedSeverity = WITH_MASSENTITY_DEBUG ? EMassConfigValidationSeverity::Info : EMassConfigValidationSeverity::Warning;
			TestTrue(TEXT("the parent's override is reported"), HasMessage(Messages, ExpectedSeverity,
				*FString::Printf(TEXT("%s: Overriding %s trait with another instance"), *Parent->GetName(), *ParentTrait->GetName())));
			// Resolving the parent chain logs it before the build reports anything, and the success message comes last
			TestTrue(TEXT("reported where it was logged"), Messages.Num() > 1 && Messages[0].Message.Contains(Parent->GetName())
				&& Messages.Last().Message.Contains(TEXT("no errors detected")));
		});

		It(TEXT("Reports an error a trait logs to another Mass log category"), [this]()
		{
			if (!HasEditorWorld())
			{
				AddInfo(TEXT("Skipped: no editor world available to build the template in."));
				return;
			}
			UMassEntityConfigAsset* Config = MakeConfig({ UMassConfigToolsTestTraitLogsError::StaticClass() });
			bLogErrorsAllowed = true;

			const TArray<FMassConfigValidationMessage> Messages = UMassEntityConfigTools::GetConfigValidationMessages(Config);
			TestTrue(TEXT("logged error reported"), HasMessage(Messages, EMassConfigValidationSeverity::Error, TEXT("test build error")));
			TestEqual(TEXT("no other error"), Messages.FilterByPredicate([](const FMassConfigValidationMessage& Message)
			{
				return Message.Severity == EMassConfigValidationSeverity::Error;
			}).Num(), 1);
		});

		It(TEXT("Null config raises"), [this]()
		{
			AddExpectedMessagePlain(TEXT("GetConfigValidationMessages: Config is null"), ELogVerbosity::Warning);
			ExceptionHandler->CaptureErrorsIn([]()
			{
				UMassEntityConfigTools::GetConfigValidationMessages(nullptr);
			});
			TestTrue(TEXT("error names the function"), ExceptionHandler->GetException().Contains(TEXT("GetConfigValidationMessages")));
		});
	});

	Describe(TEXT("TraitValidTargetConfig"), [this]()
	{
		It(TEXT("Reads the default as every net mode"), [this]()
		{
			UMassEntityConfigAsset* Config = MakeConfig({ UMassConfigToolsTestTraitA::StaticClass() });
			const TArray<EProcessorExecutionFlags> Targets = UMassEntityConfigTools::GetTraitValidTargetConfig(UMassEntityConfigTools::GetTraits(Config)[0]);
			TestEqual(TEXT("default targets"), Targets, TArray<EProcessorExecutionFlags>(
				{ EProcessorExecutionFlags::Standalone, EProcessorExecutionFlags::Server, EProcessorExecutionFlags::Client }));
		});

		It(TEXT("Sets the targets, including none"), [this]()
		{
			UMassEntityConfigAsset* Config = MakeConfig({ UMassConfigToolsTestTraitA::StaticClass() });
			UMassEntityTraitBase* Trait = UMassEntityConfigTools::GetTraits(Config)[0];

			UMassEntityConfigTools::SetTraitValidTargetConfig(Trait, { EProcessorExecutionFlags::Server, EProcessorExecutionFlags::EditorWorld });
			TestEqual(TEXT("targets set"), Trait->ValidTargetConfig, EProcessorExecutionFlags::Server | EProcessorExecutionFlags::EditorWorld);
			TestEqual(TEXT("targets read back"), UMassEntityConfigTools::GetTraitValidTargetConfig(Trait),
				TArray<EProcessorExecutionFlags>({ EProcessorExecutionFlags::Server, EProcessorExecutionFlags::EditorWorld }));

			UMassEntityConfigTools::SetTraitValidTargetConfig(Trait, {});
			TestEqual(TEXT("no targets"), Trait->ValidTargetConfig, EProcessorExecutionFlags::None);
		});

		It(TEXT("Raises for a value that is not a single target"), [this]()
		{
			UMassEntityConfigAsset* Config = MakeConfig({ UMassConfigToolsTestTraitA::StaticClass() });
			UMassEntityTraitBase* Trait = UMassEntityConfigTools::GetTraits(Config)[0];
			AddExpectedMessagePlain(TEXT("is not a trait target"), ELogVerbosity::Warning);
			ExceptionHandler->CaptureErrorsIn([Trait]()
			{
				UMassEntityConfigTools::SetTraitValidTargetConfig(Trait, { EProcessorExecutionFlags::AllNetModes });
			});
			TestTrue(TEXT("error lists the targets"), ExceptionHandler->GetException().Contains(TEXT("Standalone, Server, Client")));
			TestEqual(TEXT("targets unchanged"), Trait->ValidTargetConfig, EProcessorExecutionFlags::AllNetModes);
		});

		It(TEXT("Null trait raises"), [this]()
		{
			AddExpectedMessagePlain(TEXT("GetTraitValidTargetConfig: Trait is null"), ELogVerbosity::Warning);
			AddExpectedMessagePlain(TEXT("SetTraitValidTargetConfig: Trait is null"), ELogVerbosity::Warning);
			ExceptionHandler->CaptureErrorsIn([]()
			{
				UMassEntityConfigTools::GetTraitValidTargetConfig(nullptr);
			});
			TestTrue(TEXT("get raises"), ExceptionHandler->GetException().Contains(TEXT("GetTraitValidTargetConfig")));
			ExceptionHandler->CaptureErrorsIn([]()
			{
				UMassEntityConfigTools::SetTraitValidTargetConfig(nullptr, { EProcessorExecutionFlags::Server });
			});
			TestTrue(TEXT("set raises"), ExceptionHandler->GetException().Contains(TEXT("SetTraitValidTargetConfig")));
		});
	});

	Describe(TEXT("MassAgentComponent"), [this]()
	{
		It(TEXT("Edits the entity config the component embeds"), [this]()
		{
			UMassAgentComponent* Component = MakeAgentComponent();
			UMassEntityConfigAsset* Parent = MakeConfig({ UMassConfigToolsTestTraitA::StaticClass() });

			UMassEntityTraitBase* Added = UMassEntityConfigTools::AddTrait(Component, UMassConfigToolsTestTraitB::StaticClass());
			TestTrue(TEXT("added trait belongs to the component"), Added && Added->GetOuter() == Component);
			TestEqual(TEXT("component config holds it"), Component->GetEntityConfig().GetTraits().Num(), 1);

			UMassEntityConfigTools::SetParentConfig(Component, Parent);
			TestTrue(TEXT("parent set"), Component->GetEntityConfig().GetParent() == Parent);
			TestEqual(TEXT("parent trait resolves"), UMassEntityConfigTools::GetCombinedTraits(Component).Num(), 2);

			UMassEntityTraitBase* Override = UMassEntityConfigTools::OverrideTrait(Component, UMassConfigToolsTestTraitA::StaticClass());
			TestTrue(TEXT("override belongs to the component"), Override && Override->GetOuter() == Component);

			TestTrue(TEXT("own trait removed"), UMassEntityConfigTools::RemoveTrait(Component, UMassConfigToolsTestTraitB::StaticClass()));
			TestEqual(TEXT("override remains"), UMassEntityConfigTools::GetTraits(Component).Num(), 1);

			UMassEntityConfigTools::SetParentConfig(Component, nullptr);
			TestNull(TEXT("parent cleared"), Component->GetEntityConfig().GetParent());
			if (HasEditorWorld())
			{
				TestEqual(TEXT("component config validates"), UMassEntityConfigTools::ValidateConfig(Component).Num(), 0);
			}
		});

		It(TEXT("Gives the component's config a new template identity on each edit"), [this]()
		{
			UMassAgentComponent* Component = MakeAgentComponent();
			const FGuid InitialGuid = Component->GetEntityConfig().GetGuid();

			UMassEntityTraitBase* Trait = UMassEntityConfigTools::AddTrait(Component, UMassConfigToolsTestTraitA::StaticClass());
			const FGuid AfterAddGuid = Component->GetEntityConfig().GetGuid();
			TestNotEqual(TEXT("adding a trait changes the identity"), AfterAddGuid, InitialGuid);

			UMassEntityConfigTools::SetTraitValidTargetConfig(Trait, { EProcessorExecutionFlags::Server });
			TestNotEqual(TEXT("changing a trait's targets changes the identity"), Component->GetEntityConfig().GetGuid(), AfterAddGuid);
		});

		It(TEXT("Raises for an object that holds no entity config"), [this]()
		{
			UMassEntityConfigAsset* Config = MakeConfig({ UMassConfigToolsTestTraitA::StaticClass() });
			UMassEntityTraitBase* Trait = UMassEntityConfigTools::GetTraits(Config)[0];
			AddExpectedMessagePlain(TEXT("is not a Mass entity config asset or a Mass agent component"), ELogVerbosity::Warning);
			ExceptionHandler->CaptureErrorsIn([Trait]()
			{
				UMassEntityConfigTools::GetTraits(Trait);
			});
			TestTrue(TEXT("error names the accepted types"), ExceptionHandler->GetException().Contains(TEXT("Mass agent component")));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
