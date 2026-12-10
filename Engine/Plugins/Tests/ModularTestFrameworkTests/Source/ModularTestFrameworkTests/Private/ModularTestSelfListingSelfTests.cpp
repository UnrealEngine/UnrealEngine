// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ModularTestSelfListingSelfTests.h"

#include "Interfaces/IPluginManager.h"
#include "ModularTestConfig.h"
#include "ModularTestConfigRegistry.h"
#include "ModularTestRegistry.h"
#include "MTFPluginMount.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ModularTestSelfListingSelfTests)

namespace
{
	FModularTestConfig MakeConfigNaming(const TCHAR* TestPlugin)
	{
		FModularTestConfigEntry Entry;
		Entry.TestPlugin = FModularTestUnresolvedPluginRef(TestPlugin);

		FModularTestConfig Config;
		Config.Entries.Add(MoveTemp(Entry));
		return Config;
	}

	FString ResolveByName(const FModularTestUnresolvedPluginRef& Ref)
	{
		return Ref.ToString();
	}
}

void USelfTest_SelfListingAdmission_Spec::Define()
{
	Describe(TEXT("Self-listing detection"), [this]()
	{
		It(TEXT("is true when the parent's own TestConfig names the parent"), [this]()
		{
			const FModularTestConfig Config = MakeConfigNaming(TEXT("ProductionPlugin"));

			TEST_ASSERT_TRUE(TEXT("Parent names itself"), UE::MTF::DoesConfigNameParentAsTestPlugin(Config, TEXT("ProductionPlugin"), &ResolveByName));
		});

		It(TEXT("is false when the TestConfig names a separate companion"), [this]()
		{
			const FModularTestConfig Config = MakeConfigNaming(TEXT("ProductionPluginTests"));

			TEST_ASSERT_FALSE(TEXT("Companion is not the parent"), UE::MTF::DoesConfigNameParentAsTestPlugin(Config, TEXT("ProductionPlugin"), &ResolveByName));
		});

		It(TEXT("resolves a Verse-path entry through the caller's resolver"), [this]()
		{
			const FModularTestConfig Config = MakeConfigNaming(TEXT("/Some.Domain/ProductionPath"));

			const bool bNamesItself = UE::MTF::DoesConfigNameParentAsTestPlugin(Config, TEXT("ProductionPlugin"), [](const FModularTestUnresolvedPluginRef& Ref)
			{
				return Ref.ToString() == TEXT("/Some.Domain/ProductionPath") ? FString(TEXT("ProductionPlugin")) : FString();
			});

			TEST_ASSERT_TRUE(TEXT("Verse path resolves to the parent"), bNamesItself);
		});

#if WITH_MODULAR_TEST_RUNNER
		It(TEXT("reads two checked-in descriptors: ProjectsModuleTests names itself, ModularTestFramework names itself and a companion"), [this]()
		{
			const TSharedPtr<IPlugin> SelfListing = IPluginManager::Get().FindPlugin(TEXT("ProjectsModuleTests"));
			const TSharedPtr<IPlugin> Framework = IPluginManager::Get().FindPlugin(TEXT("ModularTestFramework"));

			TEST_REQUIRE_TRUE(TEXT("Both plugins are discovered by this host"), SelfListing.IsValid() && Framework.IsValid());

			FModularTestConfigRegistry& Registry = FModularTestConfigRegistry::Get();
			Registry.EnsureBuilt();

			const FModularTestConfig* SelfListingConfig = Registry.FindByParentPlugin(TEXT("ProjectsModuleTests"));
			const FModularTestConfig* FrameworkConfig = Registry.FindByParentPlugin(TEXT("ModularTestFramework"));

			TEST_REQUIRE_TRUE(TEXT("Both descriptors carry a TestConfig"), SelfListingConfig != nullptr && FrameworkConfig != nullptr);

			TEST_ASSERT_TRUE(TEXT("ProjectsModuleTests names itself"), UE::MTF::IsSelfListedTestPlugin(*SelfListing, *SelfListingConfig));
			TEST_ASSERT_TRUE(TEXT("ModularTestFramework names itself"), UE::MTF::IsSelfListedTestPlugin(*Framework, *FrameworkConfig));
			TEST_ASSERT_TRUE(TEXT("ModularTestFramework still names its companion"), FrameworkConfig->FindMatchingEntry(FModularTestUnresolvedPluginRef(TEXT("ModularTestFrameworkTests"))) != nullptr);
		});
#endif
	});

	Describe(TEXT("Admission"), [this]()
	{
		It(TEXT("admits an enabled production plugin that lists itself without mounting it"), [this]()
		{
			const UE::MTF::EMTFCompanionAdmission Admission = UE::MTF::ClassifyCompanionAdmission(/*bExplicitlyLoaded*/ false, /*bNamesItselfAsTestPlugin*/ true, /*bEnabledAndMounted*/ true);

			TEST_ASSERT_TRUE(TEXT("Self-listed"), Admission == UE::MTF::EMTFCompanionAdmission::SelfListed);
		});

		It(TEXT("skips a self-listing production plugin that is not enabled in this process"), [this]()
		{
			const UE::MTF::EMTFCompanionAdmission Admission = UE::MTF::ClassifyCompanionAdmission(/*bExplicitlyLoaded*/ false, /*bNamesItselfAsTestPlugin*/ true, /*bEnabledAndMounted*/ false);

			TEST_ASSERT_TRUE(TEXT("Self-listed but not enabled"), Admission == UE::MTF::EMTFCompanionAdmission::SelfListedNotEnabled);
		});

		It(TEXT("still flags a companion that forgot ExplicitlyLoaded"), [this]()
		{
			TEST_ASSERT_TRUE(TEXT("Not enabled"), UE::MTF::ClassifyCompanionAdmission(false, false, false) == UE::MTF::EMTFCompanionAdmission::MissingExplicitlyLoaded);
			TEST_ASSERT_TRUE(TEXT("Already enabled"), UE::MTF::ClassifyCompanionAdmission(false, false, true) == UE::MTF::EMTFCompanionAdmission::MissingExplicitlyLoaded);
		});

		It(TEXT("treats an ExplicitlyLoaded plugin as a companion whether or not it names itself"), [this]()
		{
			TEST_ASSERT_TRUE(TEXT("Plain companion"), UE::MTF::ClassifyCompanionAdmission(true, false, false) == UE::MTF::EMTFCompanionAdmission::Companion);
			TEST_ASSERT_TRUE(TEXT("Self-referencing companion"), UE::MTF::ClassifyCompanionAdmission(true, true, true) == UE::MTF::EMTFCompanionAdmission::Companion);
		});
	});

#if WITH_MODULAR_TEST_RUNNER && WITH_TESTS
	// The framework lists both itself and this companion, so a parent-name run of this suite exercises the two-entry configuration.
	// The nested spec it looks for exists only where WITH_TESTS does.
	Describe(TEXT("Framework dogfood"), [this]()
	{
		It(TEXT("registers the framework's nested spec through the self entry beside this companion's tests"), [this]()
		{
			const TMap<FString, FModularTestRegistration>& Registrations = FModularTestRegistry::Get().GetAllRegistrations();
			const FModularTestRegistration* Registration = Registrations.Find(TEXT("ModularTestFramework"));

			// A companion-name launch registers the companion as its own parent and never reads the framework's TestConfig.
			if (Registration == nullptr && Registrations.Contains(TEXT("ModularTestFrameworkTests")))
			{
				MarkSkipped(TEXT("Launched by companion name, so the framework's own TestConfig was never consulted"));
				return;
			}

			TEST_REQUIRE_TRUE(TEXT("The framework is a registered parent"), Registration != nullptr);

			TSet<FString> Companions;
			FString NestedSpecCompanion;
			for (const FRegisteredTestClass& Registered : Registration->TestClasses)
			{
				Companions.Add(Registered.TestCompanion);

				if (Registered.TestClass.IsValid() && Registered.TestClass->GetName() == TEXT("ModularSpecScopeCoverage_Spec"))
				{
					NestedSpecCompanion = Registered.TestCompanion;
				}
			}

			TEST_ASSERT_TRUE(TEXT("This companion contributed tests"), Companions.Contains(TEXT("ModularTestFrameworkTests")));
			TEST_ASSERT_TRUE(TEXT("The framework contributed its own tests"), Companions.Contains(TEXT("ModularTestFramework")));
			TEST_ASSERT_EQUAL_STRING(TEXT("The nested spec came through the self entry"), NestedSpecCompanion, TEXT("ModularTestFramework"));
		});
	});
#endif
}
