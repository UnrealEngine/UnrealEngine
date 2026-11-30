// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassCrowdTestSuiteTypes.h"
#include "AITestsCommon.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "MassActorSubsystem.h"
#include "MassCommonFragments.h"
#include "MassCrowdRepresentationSubsystem.h"
#include "MassCrowdServerRepresentationTrait.h"
#include "MassEntitySubsystem.h"
#include "MassEntityTemplateRegistry.h"
#include "MassLODFragments.h"
#include "MassRepresentationFragments.h"
#include "Tests/AutomationCommon.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassCrowdTestSuiteTypes)

UE_DISABLE_OPTIMIZATION_SHIP

void UMassCrowdTestRepresentationRequirementsTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const
{
	BuildContext.AddFragment<FTransformFragment>();
	BuildContext.AddFragment<FMassActorFragment>();
	BuildContext.AddFragment<FMassViewerInfoFragment>();
}

namespace FMassCrowdServerRepresentationTraitTest
{

/**
 * Builds the trait the way FMassEntityConfig::ValidateEntityTemplate does: a Validation build per execution target, with the
 * trait's required fragments supplied by a neighbor so the only possible validation error is the trait's own.
 */
struct FServerRepresentationTestBase : FAITestBase
{
	/**
	 * Runs a Validation build of UMassCrowdServerRepresentationTrait in World for Target.
	 * @return Whether the build reported no validation errors.
	 */
	bool ValidateFor(const UWorld& World, const EProcessorExecutionFlags Target, FMassEntityTemplateData& OutTemplate)
	{
		UMassEntityTraitBase* Traits[] = {
			NewAutoDestroyObject<UMassCrowdTestRepresentationRequirementsTrait>(),
			NewAutoDestroyObject<UMassCrowdServerRepresentationTrait>()
		};
		FMassEntityTemplateBuildContext BuildContext(OutTemplate);
		BuildContext.SetBuildPurpose(EMassTemplateBuildPurpose::Validation);
		return BuildContext.BuildFromTraits(Traits, World, Target);
	}

	/** Expects the trait's own error and the editor message-log entry a failed trait validation produces. */
	void ExpectMissingSubsystemReport() const
	{
		GetTestRunner().AddExpectedError(TEXT("UMassCrowdRepresentationSubsystem not found in"), EAutomationExpectedErrorFlags::Contains, 1);
#if WITH_UNREAL_DEVELOPER_TOOLS && WITH_EDITOR && WITH_EDITORONLY_DATA && WITH_MASSENTITY_DEBUG
		GetTestRunner().AddExpectedError(TEXT("trait-specific validation failed"), EAutomationExpectedErrorFlags::Contains, 1);
#endif
	}
};

/**
 * Provides a game world without UMassCrowdRepresentationSubsystem but with the entity manager BuildTemplate needs.
 * mass.RuntimeSubsystemsEnabled is off while the world is created, so UMassSubsystemBase::ShouldCreateSubsystem keeps the subsystem out,
 * and FScopedAllowCreationForWorld forces UMassEntitySubsystem in.
 * A game world rather than an inactive one: the Mass debugger ensures on an entity manager whose world type it does not list.
 */
struct FWorldWithoutSubsystemTestBase : FServerRepresentationTestBase
{
	FTestWorldWrapper WorldWrapper;
	UWorld* TestWorld = nullptr;

	virtual bool SetUp() override
	{
		AITEST_NOT_NULL("mass.RuntimeSubsystemsEnabled exists",
			IConsoleManager::Get().FindConsoleVariable(TEXT("mass.RuntimeSubsystemsEnabled")));
		bool bCreated = false;
		{
			// the cvar is only read at subsystem creation, so it is restored as soon as the world exists
			UMassEntitySubsystem::FScopedAllowCreationForWorld AllowEntitySubsystem;
			FTestConsoleVariable RuntimeSubsystemsEnabled(TEXT("mass.RuntimeSubsystemsEnabled"));
			RuntimeSubsystemsEnabled.Set(TEXT("0"));
			bCreated = WorldWrapper.CreateTestWorld(EWorldType::Game);
		}
		WorldWrapper.ForwardErrorMessages(&GetTestRunner());
		AITEST_TRUE("Test world created", bCreated);
		TestWorld = WorldWrapper.GetTestWorld();
		AITEST_NOT_NULL("Test world exists", TestWorld);
		AITEST_NOT_NULL("Test world has an entity subsystem", TestWorld->GetSubsystem<UMassEntitySubsystem>());
		AITEST_NULL("Test world has no crowd representation subsystem", TestWorld->GetSubsystem<UMassCrowdRepresentationSubsystem>());
		return true;
	}

	virtual void TearDown() override
	{
		TestWorld = nullptr;
		WorldWrapper.DestroyTestWorld(/*bForceGarbageCollect=*/false);
		FServerRepresentationTestBase::TearDown();
	}
};

struct FDedicatedServerWithoutSubsystemFails : FWorldWithoutSubsystemTestBase
{
	virtual bool InstantTest() override
	{
		FMassEntityTemplateData Template;
		ExpectMissingSubsystemReport();
		AITEST_FALSE("A dedicated server target needs the crowd representation subsystem"
			, ValidateFor(*TestWorld, EProcessorExecutionFlags::Server, Template));
		AITEST_TRUE("The validation build still adds the representation composition"
			, Template.GetCompositionDescriptor().Contains<FMassRepresentationFragment>());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FDedicatedServerWithoutSubsystemFails
	, "System.Mass.Crowd.ServerRepresentationTrait.DedicatedServerWithoutSubsystemFails"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

struct FNonServerTargetsIgnoreSubsystem : FWorldWithoutSubsystemTestBase
{
	virtual bool InstantTest() override
	{
		const EProcessorExecutionFlags Targets[] = { EProcessorExecutionFlags::Standalone, EProcessorExecutionFlags::Client };
		for (const EProcessorExecutionFlags Target : Targets)
		{
			FMassEntityTemplateData Template;
			AITEST_TRUE("A target other than dedicated server validates without the subsystem", ValidateFor(*TestWorld, Target, Template));
			AITEST_FALSE("The trait adds nothing outside a dedicated server target"
				, Template.GetCompositionDescriptor().Contains<FMassRepresentationFragment>());
		}
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FNonServerTargetsIgnoreSubsystem
	, "System.Mass.Crowd.ServerRepresentationTrait.NonServerTargetsIgnoreSubsystem"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

/** Runs against the editor world, which supports UMassCrowdRepresentationSubsystem and is the world the Validate button uses. */
struct FDedicatedServerWithSubsystemValidates : FServerRepresentationTestBase
{
	UWorld* EditorWorld = nullptr;

	virtual bool SetUp() override
	{
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			if (Context.WorldType == EWorldType::Editor && Context.World())
			{
				EditorWorld = Context.World();
				break;
			}
		}
		AITEST_NOT_NULL("Editor world to validate in; this test needs the editor context", EditorWorld);
		AITEST_NOT_NULL("Editor world has the crowd representation subsystem", EditorWorld->GetSubsystem<UMassCrowdRepresentationSubsystem>());
		return true;
	}

	virtual bool InstantTest() override
	{
		FMassEntityTemplateData Template;
		AITEST_TRUE("A dedicated server target validates when the world has the subsystem"
			, ValidateFor(*EditorWorld, EProcessorExecutionFlags::Server, Template));
		AITEST_TRUE("The validation build adds the representation composition"
			, Template.GetCompositionDescriptor().Contains<FMassRepresentationFragment>());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FDedicatedServerWithSubsystemValidates
	, "System.Mass.Crowd.ServerRepresentationTrait.DedicatedServerWithSubsystemValidates"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

} // namespace FMassCrowdServerRepresentationTraitTest

UE_ENABLE_OPTIMIZATION_SHIP
