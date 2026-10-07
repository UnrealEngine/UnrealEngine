// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassEntityConfigToolsTest.h"

#include "Editor.h"
#include "MassEntityConfigAsset.h"
#include "MassEntityConfigTools.h"
#include "MassEntityTraitBase.h"
#include "Misc/AutomationTest.h"
#include "Templates/UniquePtr.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FMassEntityConfigToolsSpec, "AIAssistant.Toolsets.MassGameplayToolset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	TUniquePtr<UE::ToolsetRegistry::FToolCallExceptionHandler> ExceptionHandler;

	// Keeps configs created during a test alive (and reachable) for that test's duration.
	TArray<TStrongObjectPtr<UMassEntityConfigAsset>> LiveConfigs;

	UMassEntityConfigAsset* MakeConfig(const TArray<TSubclassOf<UMassEntityTraitBase>>& TraitClasses);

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

		It(TEXT("Null parent raises"), [this]()
		{
			UMassEntityConfigAsset* Config = MakeConfig({});
			AddExpectedMessagePlain(TEXT("SetParentConfig: Parent is null"), ELogVerbosity::Warning);
			ExceptionHandler->CaptureErrorsIn([Config]()
			{
				UMassEntityConfigTools::SetParentConfig(Config, nullptr);
			});
			TestTrue(TEXT("error mentions the parent"),
				ExceptionHandler->GetException().Contains(TEXT("Parent")));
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
}

#endif // WITH_DEV_AUTOMATION_TESTS
