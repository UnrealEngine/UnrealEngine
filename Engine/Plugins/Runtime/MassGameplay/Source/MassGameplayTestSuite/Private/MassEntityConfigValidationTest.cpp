// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityConfigValidationTestTypes.h"
#include "AITestsCommon.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Mass/Debugger.h"
#include "MassCommonFragments.h"
#include "MassEntityConfigAsset.h"
#include "MassActorSubsystem.h"
#include "MassEntityTestTypes.h"
#include "MassGameplaySettings.h"
#include "MassLODFragments.h"
#include "MassRepresentationFragments.h"
#include "MassVisualizationTrait.h"
#include "MassWorldUtils.h"
#include "Misc/ScopeExit.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassEntityConfigValidationTestTypes)

UE_DISABLE_OPTIMIZATION_SHIP

//----------------------------------------------------------------------//
// test traits
//----------------------------------------------------------------------//
void UMassTestParamTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const
{
	BuildContext.AddFragment<FTransformFragment>();
	if (bAddMarkerTag)
	{
		BuildContext.AddTag<FTestTag_A>();
	}
	if (bMutableSharedFragment)
	{
		if (bDistinctSharedInstance)
		{
			BuildContext.AddSharedFragment(FSharedStruct::Make<FTestSharedFragment_Float>(Value));
		}
		else
		{
			FMassEntityManager& EntityManager = UE::Mass::Utils::GetEntityManagerChecked(World);
			BuildContext.AddSharedFragment(EntityManager.GetOrCreateSharedFragment(FTestSharedFragment_Float(Value)));
		}
	}
	else if (bDistinctSharedInstance)
	{
		BuildContext.AddConstSharedFragment(FConstSharedStruct::Make<FTestConstSharedFragment_Float>(Value));
	}
	else
	{
		FMassEntityManager& EntityManager = UE::Mass::Utils::GetEntityManagerChecked(World);
		BuildContext.AddConstSharedFragment(EntityManager.GetOrCreateConstSharedFragment(FTestConstSharedFragment_Float(Value)));
	}
}

void UMassTestVisualizationRequirementsTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const
{
	BuildContext.AddFragment<FTransformFragment>();
	BuildContext.AddFragment<FMassActorFragment>();
	BuildContext.AddFragment<FMassViewerInfoFragment>();
}

TArray<UMassTestRecordingTrait::FRecord> UMassTestRecordingTrait::Records;
int32 UMassTestRecordingTrait::RuntimeSideEffects = 0;

void UMassTestRecordingTrait::BuildTemplate(FMassEntityTemplateBuildContext& BuildContext, const UWorld& World) const
{
	BuildContext.AddFragment<FTestFragment_Int>();
	Records.Add({BuildContext.GetTargetNetMode(), BuildContext.GetTargetExecutionFlags(), BuildContext.GetBuildPurpose()});
	if (BuildContext.IsBuildingForRuntime())
	{
		++RuntimeSideEffects;
	}
}

void UMassTestRecordingTrait::Reset()
{
	Records.Reset();
	RuntimeSideEffects = 0;
}

namespace FMassEntityConfigValidationTest
{

/**
 * Runs against the editor world, the world the Validate button and the Python toolset use. Editor-context only: GWorld
 * can be a PIE world mid-session, and a game process has no editor world to validate in.
 */
struct FValidationTestBase : FAITestBase
{
	UWorld* EditorWorld = nullptr;
	bool bSavedValidateStandalone = true;
	bool bSavedValidateDedicatedServer = true;
	bool bSavedValidateClient = true;
	bool bSavedValidateListenServer = false;

	// counts by payload type of the validation events broadcast while a test runs
	int32 DuplicateEvents = 0;
	int32 ConflictEvents = 0;
	TArray<EProcessorExecutionFlags> ConflictTargets;
	FDelegateHandle EventHandle;

	virtual bool SetUp() override
	{
		// captured before anything can fail, since TearDown restores them whatever SetUp returned
		UMassGameplaySettings* Settings = GetMutableDefault<UMassGameplaySettings>();
		bSavedValidateStandalone = Settings->bValidateStandalone;
		bSavedValidateDedicatedServer = Settings->bValidateDedicatedServer;
		bSavedValidateClient = Settings->bValidateClient;
		bSavedValidateListenServer = Settings->bValidateListenServer;

		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			if (Context.WorldType == EWorldType::Editor && Context.World())
			{
				EditorWorld = Context.World();
				break;
			}
		}
		if (EditorWorld == nullptr)
		{
			GetTestRunner().AddError(TEXT("No editor world to validate in; this test needs the editor context."));
			return false;
		}

		SetDefaultTargets();

		UMassTestRecordingTrait::Reset();

#if WITH_MASSENTITY_DEBUG
		EventHandle = FMassDebugger::OnDebugEvent.AddLambda([this](const FName, FConstStructView Payload, EMassDebugMessageSeverity)
			{
				if (!IsInGameThread())
				{
					return;
				}
				if (Payload.GetPtr<const FMassDuplicateElementsMessage>())
				{
					++DuplicateEvents;
				}
				else if (const FMassConflictingSharedFragmentMessage* Conflict = Payload.GetPtr<const FMassConflictingSharedFragmentMessage>())
				{
					++ConflictEvents;
					ConflictTargets.Add(Conflict->TargetFlags);
				}
			});
#endif // WITH_MASSENTITY_DEBUG
		return true;
	}

	virtual void TearDown() override
	{
#if WITH_MASSENTITY_DEBUG
		FMassDebugger::OnDebugEvent.Remove(EventHandle);
#endif // WITH_MASSENTITY_DEBUG
		SetTargets(bSavedValidateStandalone, bSavedValidateDedicatedServer, bSavedValidateClient, bSavedValidateListenServer);
		UMassTestRecordingTrait::Reset();
		FAITestBase::TearDown();
	}

	void SetDefaultTargets()
	{
		SetTargets(/*bStandalone=*/true, /*bDedicatedServer=*/true, /*bClient=*/true, /*bListenServer=*/false);
	}

	void SetListenServerOnly()
	{
		SetTargets(/*bStandalone=*/false, /*bDedicatedServer=*/false, /*bClient=*/false, /*bListenServer=*/true);
	}

	void SetClientOnly()
	{
		SetTargets(/*bStandalone=*/false, /*bDedicatedServer=*/false, /*bClient=*/true, /*bListenServer=*/false);
	}

	void SetNoTargets()
	{
		SetTargets(/*bStandalone=*/false, /*bDedicatedServer=*/false, /*bClient=*/false, /*bListenServer=*/false);
	}

	/**
	 * A conflict is reported three ways: the LogMass error, the editor message-log entry and the editor notification;
	 * the automation framework counts each as an error.
	 */
	void ExpectConflictReport(const int32 ConflictingRuns = 1) const
	{
		GetTestRunner().AddExpectedError(TEXT("with a different value"), EAutomationExpectedErrorFlags::Contains, ConflictingRuns);
#if WITH_UNREAL_DEVELOPER_TOOLS && WITH_EDITOR && WITH_EDITORONLY_DATA && WITH_MASSENTITY_DEBUG
		GetTestRunner().AddExpectedError(TEXT("with a value different from the one already added by"), EAutomationExpectedErrorFlags::Contains
			, ConflictingRuns);
#endif
#if WITH_UNREAL_DEVELOPER_TOOLS && WITH_EDITOR
		GetTestRunner().AddExpectedError(TEXT("Mass Entity Template validation"), EAutomationExpectedErrorFlags::Contains, ConflictingRuns);
#endif
	}

	UMassEntityConfigAsset& MakeConfig()
	{
		return *NewAutoDestroyObject<UMassEntityConfigAsset>();
	}

	/**
	 * A server-only and a client-only instance of one trait class with different parameter values: per-target validation keeps
	 * them apart, a listen-server build puts them together.
	 */
	UMassEntityConfigAsset& MakeDisjointConfig(const float ServerValue, const float ClientValue, const bool bDistinctClientInstance = false
		, const bool bMutableSharedFragment = false)
	{
		UMassEntityConfigAsset& Config = MakeConfig();
		UMassTestParamTrait* ServerTrait = NewObject<UMassTestParamTrait>(&Config);
		ServerTrait->ValidTargetConfig = EProcessorExecutionFlags::Server;
		ServerTrait->Value = ServerValue;
		ServerTrait->bMutableSharedFragment = bMutableSharedFragment;
		Config.GetMutableConfig().AddTrait(*ServerTrait);
		UMassTestParamTrait* ClientTrait = NewObject<UMassTestParamTrait>(&Config);
		ClientTrait->ValidTargetConfig = EProcessorExecutionFlags::Client;
		ClientTrait->Value = ClientValue;
		ClientTrait->bAddMarkerTag = true;
		ClientTrait->bDistinctSharedInstance = bDistinctClientInstance;
		ClientTrait->bMutableSharedFragment = bMutableSharedFragment;
		Config.GetMutableConfig().AddTrait(*ClientTrait);
		return Config;
	}

	UMassTestRecordingTrait& AddRecordingTrait(UMassEntityConfigAsset& Config
		, const EProcessorExecutionFlags ValidTargetConfig = EProcessorExecutionFlags::AllNetModes)
	{
		UMassTestRecordingTrait* Trait = NewObject<UMassTestRecordingTrait>(&Config);
		Trait->ValidTargetConfig = ValidTargetConfig;
		Config.GetMutableConfig().AddTrait(*Trait);
		return *Trait;
	}

	/** The representation subsystem the template's FMassRepresentationSubsystemSharedFragment is bound to, null when absent or unbound. */
	static const UMassRepresentationSubsystem* BoundRepresentationSubsystem(const FMassEntityTemplateData& Template)
	{
		for (const FSharedStruct& Struct : Template.GetSharedFragmentValues().GetSharedFragments())
		{
			if (const FMassRepresentationSubsystemSharedFragment* Fragment = Struct.GetPtr<const FMassRepresentationSubsystemSharedFragment>())
			{
				return Fragment->GetRepresentationSubsystem();
			}
		}
		return nullptr;
	}

	static const FTestConstSharedFragment_Float* FindFloatParams(const FMassEntityTemplateData& Template)
	{
		for (const FConstSharedStruct& Struct : Template.GetSharedFragmentValues().GetConstSharedFragments())
		{
			if (Struct.GetScriptStruct() == FTestConstSharedFragment_Float::StaticStruct())
			{
				return Struct.GetPtr<const FTestConstSharedFragment_Float>();
			}
		}
		return nullptr;
	}

	static const FTestSharedFragment_Float* FindMutableFloatParams(const FMassEntityTemplateData& Template)
	{
		for (const FSharedStruct& Struct : Template.GetSharedFragmentValues().GetSharedFragments())
		{
			if (Struct.GetScriptStruct() == FTestSharedFragment_Float::StaticStruct())
			{
				return Struct.GetPtr<const FTestSharedFragment_Float>();
			}
		}
		return nullptr;
	}

private:
	void SetTargets(const bool bStandalone, const bool bDedicatedServer, const bool bClient, const bool bListenServer)
	{
		UMassGameplaySettings* Settings = GetMutableDefault<UMassGameplaySettings>();
		Settings->bValidateStandalone = bStandalone;
		Settings->bValidateDedicatedServer = bDedicatedServer;
		Settings->bValidateClient = bClient;
		Settings->bValidateListenServer = bListenServer;
	}
};

struct FDisjointInstancesValidate : FValidationTestBase
{
	virtual bool InstantTest() override
	{
		UMassEntityConfigAsset& Config = MakeDisjointConfig(300.f, 150.f);
		AddRecordingTrait(Config);

		const bool bValid = Config.GetMutableConfig().ValidateEntityTemplate(*EditorWorld);
		AITEST_EQUAL("Three default targets, three builds", UMassTestRecordingTrait::Records.Num(), 3);
		AITEST_TRUE("Server-only and client-only instances of one trait validate once per target, so they never meet", bValid);
#if WITH_MASSENTITY_DEBUG
		AITEST_EQUAL("No element is reported as added twice", DuplicateEvents, 0);
		AITEST_EQUAL("No const shared fragment conflict is reported", ConflictEvents, 0);
#endif // WITH_MASSENTITY_DEBUG
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FDisjointInstancesValidate, "System.Mass.EntityConfig.Validation.DisjointInstancesValidate"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

struct FListenServerConflictIsError : FValidationTestBase
{
	virtual bool InstantTest() override
	{
		SetListenServerOnly();
		{
			UMassEntityConfigAsset& Config = MakeDisjointConfig(300.f, 150.f);
			ExpectConflictReport();
			const bool bValid = Config.GetMutableConfig().ValidateEntityTemplate(*EditorWorld);
			AITEST_FALSE("A listen server builds both instances; differing parameter values are a validation error", bValid);
#if WITH_MASSENTITY_DEBUG
			AITEST_EQUAL("One conflict event", ConflictEvents, 1);
			AITEST_TRUE("The conflict names the listen-server target", ConflictTargets.Num() == 1
				&& ConflictTargets[0] == (EProcessorExecutionFlags::Client | EProcessorExecutionFlags::Server));
#endif // WITH_MASSENTITY_DEBUG
		}
		{
			ConflictEvents = 0;
			UMassEntityConfigAsset& Config = MakeDisjointConfig(200.f, 200.f);
			const bool bValid = Config.GetMutableConfig().ValidateEntityTemplate(*EditorWorld);
			AITEST_TRUE("Equal parameter values on a listen server are not a conflict", bValid);
#if WITH_MASSENTITY_DEBUG
			AITEST_EQUAL("No conflict event for equal values", ConflictEvents, 0);
#endif // WITH_MASSENTITY_DEBUG
		}
		{
			// distinct shared instances with equal contents: identity differs, values match, so no conflict
			ConflictEvents = 0;
			UMassEntityConfigAsset& Config = MakeDisjointConfig(200.f, 200.f, /*bDistinctClientInstance=*/true);
			const bool bValid = Config.GetMutableConfig().ValidateEntityTemplate(*EditorWorld);
			AITEST_TRUE("Equal values in distinct shared instances are not a conflict", bValid);
#if WITH_MASSENTITY_DEBUG
			AITEST_EQUAL("No conflict event for equal values in distinct instances", ConflictEvents, 0);
#endif // WITH_MASSENTITY_DEBUG
		}
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FListenServerConflictIsError, "System.Mass.EntityConfig.Validation.ListenServerConflictIsError"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

struct FEachSelectedModeBuildsOnce : FValidationTestBase
{
	virtual bool InstantTest() override
	{
		UMassEntityConfigAsset& Config = MakeConfig();
		AddRecordingTrait(Config);

		AITEST_TRUE("A single trait validates", Config.GetMutableConfig().ValidateEntityTemplate(*EditorWorld));
		const TArray<UMassTestRecordingTrait::FRecord>& Records = UMassTestRecordingTrait::Records;
		AITEST_EQUAL("Three default targets, three builds", Records.Num(), 3);
		AITEST_TRUE("Standalone run", Records[0].NetMode == NM_Standalone);
		AITEST_TRUE("Standalone flags", Records[0].ExecutionFlags == EProcessorExecutionFlags::Standalone);
		AITEST_TRUE("Dedicated server run", Records[1].NetMode == NM_DedicatedServer);
		AITEST_TRUE("Server flags", Records[1].ExecutionFlags == EProcessorExecutionFlags::Server);
		AITEST_TRUE("Client run", Records[2].NetMode == NM_Client);
		AITEST_TRUE("Client flags", Records[2].ExecutionFlags == EProcessorExecutionFlags::Client);
		for (const UMassTestRecordingTrait::FRecord& Record : Records)
		{
			AITEST_TRUE("Every run is a Validation build", Record.Purpose == EMassTemplateBuildPurpose::Validation);
		}

		UMassTestRecordingTrait::Reset();
		SetClientOnly();
		AITEST_TRUE("Client-only validation validates", Config.GetMutableConfig().ValidateEntityTemplate(*EditorWorld));
		AITEST_EQUAL("One selected target, one build", UMassTestRecordingTrait::Records.Num(), 1);
		AITEST_TRUE("That build targets the client", UMassTestRecordingTrait::Records[0].NetMode == NM_Client);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FEachSelectedModeBuildsOnce, "System.Mass.EntityConfig.Validation.EachSelectedModeBuildsOnce"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

struct FNoRuntimeSideEffectsDuringValidation : FValidationTestBase
{
	virtual bool InstantTest() override
	{
		UMassEntityConfigAsset& Config = MakeConfig();
		UMassTestRecordingTrait& Trait = AddRecordingTrait(Config);

		Config.GetMutableConfig().ValidateEntityTemplate(*EditorWorld);
		AITEST_EQUAL("Three default targets, three validation builds", UMassTestRecordingTrait::Records.Num(), 3);
		AITEST_EQUAL("Validation never lets a trait mutate the world", UMassTestRecordingTrait::RuntimeSideEffects, 0);

		// a Runtime build on the editor world reports the editor world's own net mode and execution flags
		UMassTestRecordingTrait::Reset();
		FMassEntityTemplateData Template;
		FMassEntityTemplateBuildContext BuildContext(Template);
		UMassEntityTraitBase* Traits[] = { &Trait };
		AITEST_TRUE("Runtime build on the editor world succeeds", BuildContext.BuildFromTraits(Traits, *EditorWorld));
		AITEST_EQUAL("Runtime build performs the side effect", UMassTestRecordingTrait::RuntimeSideEffects, 1);
		AITEST_EQUAL("One record", UMassTestRecordingTrait::Records.Num(), 1);
		const UMassTestRecordingTrait::FRecord& Record = UMassTestRecordingTrait::Records[0];
		AITEST_TRUE("Runtime purpose", Record.Purpose == EMassTemplateBuildPurpose::Runtime);
		AITEST_TRUE("Editor world's net mode", Record.NetMode == EditorWorld->GetNetMode());
		AITEST_TRUE("Editor world's execution flags", Record.ExecutionFlags == UE::Mass::Utils::DetermineProcessorExecutionFlags(EditorWorld));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FNoRuntimeSideEffectsDuringValidation, "System.Mass.EntityConfig.Validation.NoRuntimeSideEffectsDuringValidation"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

struct FSameTraitInstanceTwiceBuildsOnce : FValidationTestBase
{
	virtual bool InstantTest() override
	{
		UMassEntityConfigAsset& Config = MakeConfig();
		UMassTestRecordingTrait& Trait = AddRecordingTrait(Config);

		// the LogMass warning, the trait-ignored message-log entry and the editor notification
		GetTestRunner().AddExpectedMessage(TEXT("while this trait instance has already been added"), ELogVerbosity::Warning
			, EAutomationExpectedMessageFlags::Contains, 1);
#if WITH_UNREAL_DEVELOPER_TOOLS && WITH_EDITOR && WITH_EDITORONLY_DATA && WITH_MASSENTITY_DEBUG
		GetTestRunner().AddExpectedMessage(TEXT("trait was ignored"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
#endif
#if WITH_UNREAL_DEVELOPER_TOOLS && WITH_EDITOR
		GetTestRunner().AddExpectedMessage(TEXT("Mass Entity Template validation"), ELogVerbosity::Warning
			, EAutomationExpectedMessageFlags::Contains, 1);
#endif

		FMassEntityTemplateData Template;
		FMassEntityTemplateBuildContext BuildContext(Template);
		UMassEntityTraitBase* Traits[] = { &Trait, &Trait };
		FMassEntityTemplateBuildContext::FValidationCounts Counts;
		AITEST_TRUE("An ignored duplicate is a warning, not an error", BuildContext.BuildFromTraits(Traits, *EditorWorld
			, EProcessorExecutionFlags::None, &Counts));
		AITEST_EQUAL("The second listing of the instance is not built", UMassTestRecordingTrait::Records.Num(), 1);
		AITEST_EQUAL("The ignored trait is the one warning", Counts.Warnings, 1);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FSameTraitInstanceTwiceBuildsOnce, "System.Mass.EntityConfig.Validation.SameTraitInstanceTwiceBuildsOnce"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

struct FListenServerRuntimeBuild : FValidationTestBase
{
	virtual bool InstantTest() override
	{
		UMassEntityConfigAsset& Config = MakeDisjointConfig(300.f, 150.f);
		TArray<UMassEntityTraitBase*> Traits(Config.GetConfig().GetTraits());

		FMassEntityTemplateData Template;
		FMassEntityTemplateBuildContext BuildContext(Template);
		ExpectConflictReport();
		const bool bValid = BuildContext.BuildFromTraits(Traits, *EditorWorld, EProcessorExecutionFlags::Client | EProcessorExecutionFlags::Server);
		AITEST_FALSE("A listen-server runtime build of both instances reports the conflict", bValid);

		const FTestConstSharedFragment_Float* Params = FindFloatParams(Template);
		AITEST_NOT_NULL("The template holds the const shared fragment", Params);
		AITEST_EQUAL("The first instance's value is kept", Params->Value, 300.f);
		AITEST_TRUE("The second instance's elements are in the composition too"
			, Template.GetCompositionDescriptor().GetElementsBitSet().Contains<FTestTag_A>());
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FListenServerRuntimeBuild, "System.Mass.EntityConfig.Validation.ListenServerRuntimeBuild"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

/** FListenServerConflictIsError for a mutable shared fragment, added through AddSharedFragment and compared by instance. */
struct FListenServerMutableSharedFragmentConflictIsError : FValidationTestBase
{
	virtual bool InstantTest() override
	{
		SetListenServerOnly();
		// the differing values and the distinct instances with equal values
		ExpectConflictReport(/*ConflictingRuns=*/2);
		{
			UMassEntityConfigAsset& Config = MakeDisjointConfig(300.f, 150.f, /*bDistinctClientInstance=*/false, /*bMutableSharedFragment=*/true);
			const bool bValid = Config.GetMutableConfig().ValidateEntityTemplate(*EditorWorld);
			AITEST_FALSE("A listen server builds both instances; differing shared fragment instances are a validation error", bValid);
#if WITH_MASSENTITY_DEBUG
			AITEST_EQUAL("One conflict event", ConflictEvents, 1);
			AITEST_TRUE("The conflict names the listen-server target", ConflictTargets.Num() == 1
				&& ConflictTargets[0] == (EProcessorExecutionFlags::Client | EProcessorExecutionFlags::Server));
#endif // WITH_MASSENTITY_DEBUG
		}
		{
			ConflictEvents = 0;
			UMassEntityConfigAsset& Config = MakeDisjointConfig(200.f, 200.f, /*bDistinctClientInstance=*/false, /*bMutableSharedFragment=*/true);
			const bool bValid = Config.GetMutableConfig().ValidateEntityTemplate(*EditorWorld);
			AITEST_TRUE("Equal values deduplicated into one instance are not a conflict", bValid);
#if WITH_MASSENTITY_DEBUG
			AITEST_EQUAL("No conflict event for equal values", ConflictEvents, 0);
#endif // WITH_MASSENTITY_DEBUG
		}
		{
			// equal reflected values do not prove equal state: a mutable shared fragment can hold state CompareStructValues misses
			ConflictEvents = 0;
			UMassEntityConfigAsset& Config = MakeDisjointConfig(200.f, 200.f, /*bDistinctClientInstance=*/true, /*bMutableSharedFragment=*/true);
			const bool bValid = Config.GetMutableConfig().ValidateEntityTemplate(*EditorWorld);
			AITEST_FALSE("Distinct mutable shared instances are a conflict even with equal values", bValid);
#if WITH_MASSENTITY_DEBUG
			AITEST_EQUAL("One conflict event for distinct instances", ConflictEvents, 1);
#endif // WITH_MASSENTITY_DEBUG
		}
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FListenServerMutableSharedFragmentConflictIsError
	, "System.Mass.EntityConfig.Validation.ListenServerMutableSharedFragmentConflictIsError"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

/** FListenServerRuntimeBuild for a mutable shared fragment: the template keeps the first value. */
struct FListenServerMutableSharedFragmentRuntimeBuild : FValidationTestBase
{
	virtual bool InstantTest() override
	{
		UMassEntityConfigAsset& Config = MakeDisjointConfig(300.f, 150.f, /*bDistinctClientInstance=*/false, /*bMutableSharedFragment=*/true);
		TArray<UMassEntityTraitBase*> Traits(Config.GetConfig().GetTraits());

		FMassEntityTemplateData Template;
		FMassEntityTemplateBuildContext BuildContext(Template);
		ExpectConflictReport();
		const bool bValid = BuildContext.BuildFromTraits(Traits, *EditorWorld, EProcessorExecutionFlags::Client | EProcessorExecutionFlags::Server);
		AITEST_FALSE("A listen-server runtime build of both instances reports the conflict", bValid);

		const FTestSharedFragment_Float* Params = FindMutableFloatParams(Template);
		AITEST_NOT_NULL("The template holds the shared fragment", Params);
		AITEST_EQUAL("The first instance's value is kept", Params->Value, 300.f);
		AITEST_EQUAL("The template holds one shared fragment", Template.GetSharedFragmentValues().GetSharedFragments().Num(), 1);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FListenServerMutableSharedFragmentRuntimeBuild
	, "System.Mass.EntityConfig.Validation.ListenServerMutableSharedFragmentRuntimeBuild"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

struct FNoTargetsFallsBackToUnfilteredRun : FValidationTestBase
{
	virtual bool InstantTest() override
	{
		SetNoTargets();
		UMassEntityConfigAsset& Config = MakeConfig();
		AddRecordingTrait(Config, EProcessorExecutionFlags::Server);

		// one per ValidateEntityTemplate call; expected messages are keyed by pattern, so a second registration would replace this one
		GetTestRunner().AddExpectedError(TEXT("no entity config validation target is selected"), EAutomationExpectedErrorFlags::Contains, 2);
		AITEST_TRUE("The unfiltered run validates", Config.GetMutableConfig().ValidateEntityTemplate(*EditorWorld));
		AITEST_EQUAL("One build, every trait included", UMassTestRecordingTrait::Records.Num(), 1);
		const UMassTestRecordingTrait::FRecord& Record = UMassTestRecordingTrait::Records[0];
		AITEST_TRUE("Validation purpose", Record.Purpose == EMassTemplateBuildPurpose::Validation);
		AITEST_TRUE("Editor world's net mode", Record.NetMode == EditorWorld->GetNetMode());
		AITEST_TRUE("Editor world's execution flags", Record.ExecutionFlags == UE::Mass::Utils::DetermineProcessorExecutionFlags(EditorWorld));

		// the unfiltered run builds both disjoint instances together; its diagnostics carry no target
		UMassEntityConfigAsset& ConflictingConfig = MakeDisjointConfig(300.f, 150.f);
		ExpectConflictReport();
		AITEST_FALSE("The unfiltered run reports the conflict", ConflictingConfig.GetMutableConfig().ValidateEntityTemplate(*EditorWorld));
#if WITH_MASSENTITY_DEBUG
		AITEST_EQUAL("One conflict event", ConflictEvents, 1);
		AITEST_TRUE("The unfiltered run's event carries no target"
			, ConflictTargets.Num() == 1 && ConflictTargets[0] == EProcessorExecutionFlags::None);
#endif // WITH_MASSENTITY_DEBUG
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FNoTargetsFallsBackToUnfilteredRun, "System.Mass.EntityConfig.Validation.NoTargetsFallsBackToUnfilteredRun"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

/** A visualization trait validated per target: the dedicated-server run builds nothing without server-side visualization and still validates. */
struct FVisualizationTraitPerTarget : FValidationTestBase
{
	static int16 TemplateActorIndex(const FMassEntityTemplateData& Template)
	{
		for (const FInstancedStruct& Fragment : Template.GetInitialFragmentValues())
		{
			if (const FMassRepresentationFragment* Representation = Fragment.GetPtr<const FMassRepresentationFragment>())
			{
				return Representation->HighResTemplateActorIndex;
			}
		}
		return INDEX_NONE;
	}

	virtual bool InstantTest() override
	{
		UMassEntityConfigAsset& Config = MakeConfig();
		UMassVisualizationTrait* Visualization = NewObject<UMassVisualizationTrait>(&Config);
#if WITH_EDITORONLY_DATA
		Visualization->bRequireValidStaticMeshInstanceDesc = false;
#endif // WITH_EDITORONLY_DATA
		// a Runtime build would register this class with the subsystem; a Validation build must not
		Visualization->HighResTemplateActor = AActor::StaticClass();
		// released again if the Runtime build below registered it
		bool bRuntimeBuilt = false;
		ON_SCOPE_EXIT
		{
			if (bRuntimeBuilt)
			{
				// DestroyTemplate is protected on UMassVisualizationTrait and public on the base
				static_cast<UMassEntityTraitBase*>(Visualization)->DestroyTemplate(*EditorWorld);
			}
		};
		Config.GetMutableConfig().AddTrait(*Visualization);
		Config.GetMutableConfig().AddTrait(*NewObject<UMassTestVisualizationRequirementsTrait>(&Config));
		TArray<UMassEntityTraitBase*> Traits(Config.GetConfig().GetTraits());

		{
			FMassEntityTemplateData Template;
			FMassEntityTemplateBuildContext BuildContext(Template);
			BuildContext.SetBuildPurpose(EMassTemplateBuildPurpose::Validation);
			AITEST_TRUE("Client validation of a visualization trait passes in the editor world"
				, BuildContext.BuildFromTraits(Traits, *EditorWorld, EProcessorExecutionFlags::Client));
			AITEST_TRUE("The client build holds the representation fragment"
				, Template.GetCompositionDescriptor().GetElementsBitSet().Contains<FMassRepresentationFragment>());
			AITEST_EQUAL("A validation build registers no template actor", TemplateActorIndex(Template), static_cast<int16>(INDEX_NONE));
		}
		{
			FMassEntityTemplateData Template;
			FMassEntityTemplateBuildContext BuildContext(Template);
			const bool bValid = BuildContext.BuildFromTraits(Traits, *EditorWorld, EProcessorExecutionFlags::Client);
			bRuntimeBuilt = TemplateActorIndex(Template) != INDEX_NONE;
			AITEST_TRUE("A runtime build on the editor world passes", bValid);
			AITEST_NOT_EQUAL("A runtime build registers the template actor", TemplateActorIndex(Template), static_cast<int16>(INDEX_NONE));
			AITEST_TRUE("A runtime build binds the template to the editor world's representation subsystem"
				, BoundRepresentationSubsystem(Template) == EditorWorld->GetSubsystem<UMassRepresentationSubsystem>());
		}
		{
			FMassEntityTemplateData Template;
			FMassEntityTemplateBuildContext BuildContext(Template);
			BuildContext.SetBuildPurpose(EMassTemplateBuildPurpose::Validation);
			AITEST_TRUE("Dedicated-server validation passes without server-side visualization"
				, BuildContext.BuildFromTraits(Traits, *EditorWorld, EProcessorExecutionFlags::Server));
			AITEST_FALSE("The dedicated-server build holds no representation fragment"
				, Template.GetCompositionDescriptor().GetElementsBitSet().Contains<FMassRepresentationFragment>());
		}
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FVisualizationTraitPerTarget, "System.Mass.EntityConfig.Validation.VisualizationTraitPerTarget"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

#if WITH_EDITOR
/** ValidateParams runs only for a target that builds the visualization: an empty static mesh desc fails Client and Standalone, not the server. */
struct FVisualizationTraitParamsPerTarget : FValidationTestBase
{
	bool ValidateForTarget(const TArray<UMassEntityTraitBase*>& Traits, const EProcessorExecutionFlags Target) const
	{
		FMassEntityTemplateData Template;
		FMassEntityTemplateBuildContext BuildContext(Template);
		BuildContext.SetBuildPurpose(EMassTemplateBuildPurpose::Validation);
		return BuildContext.BuildFromTraits(Traits, *EditorWorld, Target);
	}

	virtual bool InstantTest() override
	{
		UMassEntityConfigAsset& Config = MakeConfig();
		UMassVisualizationTrait* Visualization = NewObject<UMassVisualizationTrait>(&Config);
		Visualization->bRequireValidStaticMeshInstanceDesc = true;
		// the default StaticMeshInstanceDesc has no meshes; exactly one LOD asks for it
		Visualization->Params.LODRepresentation[EMassLOD::High] = EMassRepresentationType::HighResSpawnedActor;
		Visualization->Params.LODRepresentation[EMassLOD::Medium] = EMassRepresentationType::LowResSpawnedActor;
		Visualization->Params.LODRepresentation[EMassLOD::Low] = EMassRepresentationType::StaticMeshInstance;
		Visualization->Params.LODRepresentation[EMassLOD::Off] = EMassRepresentationType::None;
		Config.GetMutableConfig().AddTrait(*Visualization);
		Config.GetMutableConfig().AddTrait(*NewObject<UMassTestVisualizationRequirementsTrait>(&Config));
		TArray<UMassEntityTraitBase*> Traits(Config.GetConfig().GetTraits());

		// per failing run: the ValidateParams error for the one StaticMeshInstance LOD and the failed-validation message-log entry
		GetTestRunner().AddExpectedError(TEXT("is using StaticMeshInstance representation type"), EAutomationExpectedErrorFlags::Contains, 2);
#if WITH_UNREAL_DEVELOPER_TOOLS && WITH_EDITOR && WITH_EDITORONLY_DATA && WITH_MASSENTITY_DEBUG
		GetTestRunner().AddExpectedError(TEXT("trait-specific validation failed"), EAutomationExpectedErrorFlags::Contains, 2);
#endif

		AITEST_TRUE("Dedicated-server validation skips the params of a visualization the server does not build"
			, ValidateForTarget(Traits, EProcessorExecutionFlags::Server));
		AITEST_FALSE("Client validation reports the invalid static mesh desc", ValidateForTarget(Traits, EProcessorExecutionFlags::Client));
		AITEST_FALSE("Standalone validation reports the invalid static mesh desc", ValidateForTarget(Traits, EProcessorExecutionFlags::Standalone));
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FVisualizationTraitParamsPerTarget, "System.Mass.EntityConfig.Validation.VisualizationTraitParamsPerTarget"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);
#endif // WITH_EDITOR

/**
 * A visualization trait whose subsystem class is absent from the world, or unset: validation fails, a runtime build falls back
 * to the base subsystem with an error. One derived test per trait class that implements the subsystem check: UMassVisualizationTrait
 * and UMassDistanceVisualizationTrait; their subclasses inherit it and have no test of their own.
 */
struct FAbsentSubsystemClassTestBase : FValidationTestBase
{
	/** The trait under test, outered to Config, with SubsystemClass as its representation subsystem class. */
	virtual UMassEntityTraitBase& MakeMisconfiguredTrait(UMassEntityConfigAsset& Config
		, TSubclassOf<UMassRepresentationSubsystem> SubsystemClass) = 0;

	bool CheckMisconfiguredClass(const TSubclassOf<UMassRepresentationSubsystem> SubsystemClass)
	{
		UMassEntityConfigAsset& Config = MakeConfig();
		Config.GetMutableConfig().AddTrait(MakeMisconfiguredTrait(Config, SubsystemClass));
		Config.GetMutableConfig().AddTrait(*NewObject<UMassTestVisualizationRequirementsTrait>(&Config));
		TArray<UMassEntityTraitBase*> Traits(Config.GetConfig().GetTraits());

		{
			FMassEntityTemplateData Template;
			FMassEntityTemplateBuildContext BuildContext(Template);
			BuildContext.SetBuildPurpose(EMassTemplateBuildPurpose::Validation);
			// the editor world need not create a target-specific class, so validation fails only an unset one
			AITEST_EQUAL("Client validation fails only for an unset subsystem class"
				, BuildContext.BuildFromTraits(Traits, *EditorWorld, EProcessorExecutionFlags::Client), SubsystemClass != nullptr);
		}
		{
			FMassEntityTemplateData Template;
			FMassEntityTemplateBuildContext BuildContext(Template);
			AITEST_FALSE("A runtime build reports the misconfiguration too"
				, BuildContext.BuildFromTraits(Traits, *EditorWorld, EProcessorExecutionFlags::Client));
			AITEST_TRUE("The runtime build still holds the representation fragment"
				, Template.GetCompositionDescriptor().GetElementsBitSet().Contains<FMassRepresentationFragment>());
			AITEST_TRUE("The runtime build falls back to the base representation subsystem"
				, BoundRepresentationSubsystem(Template) == EditorWorld->GetSubsystem<UMassRepresentationSubsystem>());
		}
		return true;
	}

	virtual bool InstantTest() override
	{
		// per misconfigured class: ValidateTemplate fails the Runtime build, and the validation build only for the unset class;
		// the Runtime build also logs BuildTemplate's fallback and shows the notification
		GetTestRunner().AddExpectedError(TEXT("falling back to UMassRepresentationSubsystem"), EAutomationExpectedErrorFlags::Contains, 2);
		GetTestRunner().AddExpectedError(TEXT(": representation subsystem class"), EAutomationExpectedErrorFlags::Contains, 3);
#if WITH_UNREAL_DEVELOPER_TOOLS && WITH_EDITOR && WITH_EDITORONLY_DATA && WITH_MASSENTITY_DEBUG
		GetTestRunner().AddExpectedError(TEXT("trait-specific validation failed"), EAutomationExpectedErrorFlags::Contains, 3);
#endif
#if WITH_UNREAL_DEVELOPER_TOOLS && WITH_EDITOR
		GetTestRunner().AddExpectedError(TEXT("Mass Entity Template validation"), EAutomationExpectedErrorFlags::Contains, 2);
#endif
		return CheckMisconfiguredClass(UMassTestAbsentRepresentationSubsystem::StaticClass())
			&& CheckMisconfiguredClass(nullptr);
	}
};

struct FVisualizationTraitAbsentSubsystemClass : FAbsentSubsystemClassTestBase
{
	virtual UMassEntityTraitBase& MakeMisconfiguredTrait(UMassEntityConfigAsset& Config
		, const TSubclassOf<UMassRepresentationSubsystem> SubsystemClass) override
	{
		UMassVisualizationTrait* Visualization = NewObject<UMassVisualizationTrait>(&Config);
#if WITH_EDITORONLY_DATA
		// ValidateParams would fail the empty desc for the default StaticMeshInstance LOD; only the subsystem check is under test
		Visualization->bRequireValidStaticMeshInstanceDesc = false;
#endif // WITH_EDITORONLY_DATA
		Visualization->RepresentationSubsystemClass = SubsystemClass;
		return *Visualization;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FVisualizationTraitAbsentSubsystemClass
	, "System.Mass.EntityConfig.Validation.VisualizationTraitAbsentSubsystemClass"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

struct FDistanceVisualizationTraitAbsentSubsystemClass : FAbsentSubsystemClassTestBase
{
	virtual UMassEntityTraitBase& MakeMisconfiguredTrait(UMassEntityConfigAsset& Config
		, const TSubclassOf<UMassRepresentationSubsystem> SubsystemClass) override
	{
		// the test subclass only turns the static mesh desc registration off; ValidateTemplate is the distance trait's own
		UMassTestDistanceVisualizationTrait* Visualization = NewObject<UMassTestDistanceVisualizationTrait>(&Config);
		Visualization->RepresentationSubsystemClass = SubsystemClass;
		return *Visualization;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FDistanceVisualizationTraitAbsentSubsystemClass
	, "System.Mass.EntityConfig.Validation.DistanceVisualizationTraitAbsentSubsystemClass"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);

#if WITH_EDITORONLY_DATA
/** The trait repository's pattern: data-investigation mode, BuildTemplate called directly, no BuildFromTraits. */
struct FInspectionTestContext : FMassEntityTemplateBuildContext
{
	explicit FInspectionTestContext(FMassEntityTemplateData& InTemplate)
		: FMassEntityTemplateBuildContext(InTemplate)
	{
		EnableDataInvestigationMode();
	}

	void SetTrait(const UMassEntityTraitBase& Trait)
	{
		SetTraitBeingProcessed(&Trait);
	}
};

struct FInspectionDefaults : FValidationTestBase
{
	virtual bool InstantTest() override
	{
		UMassEntityConfigAsset& Config = MakeConfig();
		UMassTestRecordingTrait& Trait = AddRecordingTrait(Config);

		FMassEntityTemplateData Template;
		FInspectionTestContext Context(Template);
		Context.SetTrait(Trait);
		Trait.BuildTemplate(Context, *EditorWorld);

		AITEST_EQUAL("One record", UMassTestRecordingTrait::Records.Num(), 1);
		const UMassTestRecordingTrait::FRecord& Record = UMassTestRecordingTrait::Records[0];
		AITEST_TRUE("Inspection purpose", Record.Purpose == EMassTemplateBuildPurpose::Inspection);
		AITEST_TRUE("IsInspectingData is the Inspection purpose", Context.IsInspectingData());
		AITEST_TRUE("Inspection answers standalone, what the investigation world answers", Record.NetMode == NM_Standalone);
		AITEST_TRUE("Inspection answers Standalone flags", Record.ExecutionFlags == EProcessorExecutionFlags::Standalone);
		AITEST_EQUAL("Inspection is not a runtime build", UMassTestRecordingTrait::RuntimeSideEffects, 0);
		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST_WITH_FLAGS(FInspectionDefaults, "System.Mass.EntityConfig.Validation.InspectionDefaults"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter);
#endif // WITH_EDITORONLY_DATA

} // namespace FMassEntityConfigValidationTest

UE_ENABLE_OPTIMIZATION_SHIP
