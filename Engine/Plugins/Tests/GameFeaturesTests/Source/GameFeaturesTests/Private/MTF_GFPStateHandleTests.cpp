// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MTF_GFPStateHandleTests.h"
#include "ControlFlow.h"
#include "ControlFlowNode.h"
#include "GameFeatureStateHandleReferenceController.h"
#include "GameFeaturesSubsystem.h"
#include "GameFeatureTypes.h"
#include "HAL/FileManager.h"
#include "Interfaces/IPluginManager.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MTF_GFPStateHandleTests)

static const TCHAR* GFixturePluginName = TEXT("ModularTestGFP");
static const TCHAR* GFakeSharedURL = TEXT("file:../../../Engine/Plugins/Tests/NotReal/MTFGFPSHFakeShared/MTFGFPSHFakeShared.uplugin");
static const TCHAR* GFakeSoloURL = TEXT("file:../../../Engine/Plugins/Tests/NotReal/MTFGFPSHFakeSolo/MTFGFPSHFakeSolo.uplugin");
static const TCHAR* GInvariantFakeSoloURL = TEXT("file:../../../Engine/Plugins/Tests/NotReal/MTFGFPSHInvariantSolo/MTFGFPSHInvariantSolo.uplugin");
static const TCHAR* GInvariantFakeOtherURL = TEXT("file:../../../Engine/Plugins/Tests/NotReal/MTFGFPSHInvariantOther/MTFGFPSHInvariantOther.uplugin");

FString UMTFGFPSH_LifecycleTestBase::ResolvePluginFileURL(const FString& PluginName)
{
	TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(PluginName);
	if (!Plugin.IsValid())
	{
		return FString();
	}

	const FString DescriptorFile = IFileManager::Get().ConvertToRelativePath(*Plugin->GetDescriptorFileName());
	return UGameFeaturesSubsystem::GetPluginURL_FileProtocol(DescriptorFile);
}

bool UMTFGFPSH_LifecycleTestBase::IsTestComplete_Implementation()
{
	return !TestFlow || !TestFlow->IsRunning();
}

void UMTFGFPSH_LifecycleTestBase::Teardown_Implementation(UModularTestSuite* Suite)
{
	FGameFeatureStateHandle* Handles[] = { &HandleA, &HandleB };

	for (FGameFeatureStateHandle* Handle : Handles)
	{
		if (Handle->IsValid())
		{
			++PendingTeardownDrops;
			Handle->ReleaseAndUnregister([this](bool)
			{
				--PendingTeardownDrops;
			});
		}
	}
}

bool UMTFGFPSH_LifecycleTestBase::IsTeardownComplete_Implementation()
{
	return PendingTeardownDrops == 0;
}

void UMTFGFPSH_LifecycleTestBase::QueueControllerLoad(FControlFlow& Flow, FGameFeatureStateHandle& Handle, const FString& URL)
{
	Flow.QueueWait(TEXT("ControllerLoad")).BindLambda(
		[this, &Handle, URL](FControlFlowNodeRef Node)
		{
			FGameFeatureStateHandleReferenceController::Get().LoadGameFeaturePlugin(Handle, URL, FGameFeatureProtocolOptions(),
				UGameFeatureStateHandleLoadComplete::CreateLambda([this, Node, URL](const UE::GameFeatures::FResult& Result)
				{
					if (Result.HasError())
					{
						AddError(FString::Printf(TEXT("LoadGameFeaturePlugin failed for %s: %s"), *URL, *Result.GetError()));
					}

					Node->ContinueFlow();
				}));
		});
}

void UMTFGFPSH_LifecycleTestBase::QueueHandleDrop(FControlFlow& Flow, FGameFeatureStateHandle& Handle)
{
	Flow.QueueWait(TEXT("HandleDrop")).BindLambda(
		[&Handle](FControlFlowNodeRef Node)
		{
			Handle.ReleaseAndUnregister([Node](bool)
			{
				Node->ContinueFlow();
			});
		});
}

void UMTFGFPSH_LifecycleTestBase::QueueFixtureTerminate(FControlFlow& Flow, const FString& URL)
{
	Flow.QueueWait(TEXT("FixtureTerminate")).BindLambda(
		[URL](FControlFlowNodeRef Node)
		{
			UGameFeaturesSubsystem::Get().TerminateGameFeaturePlugin(URL,
				FGameFeaturePluginTerminateComplete::CreateLambda([Node](const UE::GameFeatures::FResult&)
				{
					Node->ContinueFlow();
				}));
		});
}

/** Refs alone never register the plugin name with the subsystem, so zero-ref downgrades on a never-loaded plugin would dispatch against an empty URL. */
void UMTFGFPSH_LifecycleTestBase::QueueMakeFixtureKnown(FControlFlow& Flow, const FString& URL)
{
	Flow.QueueWait(TEXT("MakeFixtureKnown")).BindLambda(
		[this, URL](FControlFlowNodeRef Node)
		{
			UGameFeaturesSubsystem::Get().InstallGameFeaturePlugin(URL, FGameFeatureProtocolOptions(),
				FGameFeaturePluginInstallComplete::CreateLambda([this, Node, URL](const UE::GameFeatures::FResult& Result)
				{
					if (Result.HasError())
					{
						AddError(FString::Printf(TEXT("InstallGameFeaturePlugin failed for %s: %s"), *URL, *Result.GetError()));
					}

					Node->ContinueFlow();
				}));
		});
}

void UMTFGFPSH_LoadThenDropTerminates::RunTest_Implementation(UModularTestSuite* Suite)
{
	const FString URL = ResolvePluginFileURL(GFixturePluginName);
	TEST_REQUIRE_TRUE(TEXT("ModularTestGFP fixture resolved"), !URL.IsEmpty());

	HandleA.InitAndRegister(TEXT("MTFGFPSH_LoadThenDropTerminates"));

	TestFlow = MakeShared<FControlFlow>(TEXT("LoadThenDropTerminates"));
	QueueControllerLoad(*TestFlow, HandleA, URL);
	TestFlow->QueueWait(TEXT("VerifyLoaded")).BindLambda(
		[this, URL](FControlFlowNodeRef Node)
		{
			TEST_ASSERT_TRUE(TEXT("Fixture loaded"), UGameFeaturesSubsystem::Get().IsGameFeaturePluginLoaded(URL));

			Node->ContinueFlow();
		});
	QueueHandleDrop(*TestFlow, HandleA);
	TestFlow->QueueWait(TEXT("VerifyTerminated")).BindLambda(
		[this, URL](FControlFlowNodeRef Node)
		{
			TEST_ASSERT_FALSE(TEXT("Fixture not loaded after drop"), UGameFeaturesSubsystem::Get().IsGameFeaturePluginLoaded(URL));
			TEST_ASSERT_FALSE(TEXT("Fixture not registered after drop"), UGameFeaturesSubsystem::Get().IsGameFeaturePluginRegistered(URL));

			Node->ContinueFlow();
		});
	TestFlow->ExecuteFlow();
}

void UMTFGFPSH_KeepRegisteredFloor::RunTest_Implementation(UModularTestSuite* Suite)
{
	const FString URL = ResolvePluginFileURL(GFixturePluginName);
	TEST_REQUIRE_TRUE(TEXT("ModularTestGFP fixture resolved"), !URL.IsEmpty());

	HandleA.InitAndRegister(TEXT("MTFGFPSH_KeepRegisteredFloor"), EGameFeatureStateHandleOptions::KeepRegistered);

	TestFlow = MakeShared<FControlFlow>(TEXT("KeepRegisteredFloor"));
	QueueControllerLoad(*TestFlow, HandleA, URL);
	QueueHandleDrop(*TestFlow, HandleA);
	TestFlow->QueueWait(TEXT("VerifyRegisteredFloor")).BindLambda(
		[this, URL](FControlFlowNodeRef Node)
		{
			TEST_ASSERT_TRUE(TEXT("Fixture still registered after drop"), UGameFeaturesSubsystem::Get().IsGameFeaturePluginRegistered(URL));
			TEST_ASSERT_FALSE(TEXT("Fixture not loaded after drop"), UGameFeaturesSubsystem::Get().IsGameFeaturePluginLoaded(URL));

			Node->ContinueFlow();
		});
	QueueFixtureTerminate(*TestFlow, URL);
	TestFlow->ExecuteFlow();
}

void UMTFGFPSH_ClaimBeforeDropInvariant::RunTest_Implementation(UModularTestSuite* Suite)
{
	const FString URL = ResolvePluginFileURL(GFixturePluginName);
	TEST_REQUIRE_TRUE(TEXT("ModularTestGFP fixture resolved"), !URL.IsEmpty());

	HandleA.InitAndRegister(TEXT("MTFGFPSH_ClaimBeforeDropInvariant_A"));
	HandleB.InitAndRegister(TEXT("MTFGFPSH_ClaimBeforeDropInvariant_B"));

	TestFlow = MakeShared<FControlFlow>(TEXT("ClaimBeforeDropInvariant"));
	QueueControllerLoad(*TestFlow, HandleA, URL);
	TestFlow->QueueWait(TEXT("ClaimOnB")).BindLambda(
		[this, URL](FControlFlowNodeRef Node)
		{
			const bool bCollectDepends = false;
			FGameFeatureStateHandleReferenceController::Get().AddOrUpdateReference(HandleB, URL, EGameFeaturePluginState::Loaded, bCollectDepends);

			Node->ContinueFlow();
		});
	QueueHandleDrop(*TestFlow, HandleA);
	TestFlow->QueueWait(TEXT("VerifyUntouched")).BindLambda(
		[this, URL](FControlFlowNodeRef Node)
		{
			TEST_ASSERT_TRUE(TEXT("Fixture still loaded while B holds it"), UGameFeaturesSubsystem::Get().IsGameFeaturePluginLoaded(URL));

			Node->ContinueFlow();
		});
	QueueHandleDrop(*TestFlow, HandleB);
	TestFlow->QueueWait(TEXT("VerifyTerminated")).BindLambda(
		[this, URL](FControlFlowNodeRef Node)
		{
			TEST_ASSERT_FALSE(TEXT("Fixture not registered after final drop"), UGameFeaturesSubsystem::Get().IsGameFeaturePluginRegistered(URL));

			Node->ContinueFlow();
		});
	TestFlow->ExecuteFlow();
}

void UMTFGFPSH_DowngradeToNextHighest::RunTest_Implementation(UModularTestSuite* Suite)
{
	const FString URL = ResolvePluginFileURL(GFixturePluginName);
	TEST_REQUIRE_TRUE(TEXT("ModularTestGFP fixture resolved"), !URL.IsEmpty());

	HandleA.InitAndRegister(TEXT("MTFGFPSH_DowngradeToNextHighest_A"));
	HandleB.InitAndRegister(TEXT("MTFGFPSH_DowngradeToNextHighest_B"));

	TestFlow = MakeShared<FControlFlow>(TEXT("DowngradeToNextHighest"));
	QueueControllerLoad(*TestFlow, HandleA, URL);
	TestFlow->QueueWait(TEXT("RegisteredRefOnB")).BindLambda(
		[this, URL](FControlFlowNodeRef Node)
		{
			const bool bCollectDepends = false;
			FGameFeatureStateHandleReferenceController::Get().AddOrUpdateReference(HandleB, URL, EGameFeaturePluginState::Registered, bCollectDepends);

			Node->ContinueFlow();
		});
	QueueHandleDrop(*TestFlow, HandleA);
	TestFlow->QueueWait(TEXT("VerifyDowngradedToRegistered")).BindLambda(
		[this, URL](FControlFlowNodeRef Node)
		{
			TEST_ASSERT_TRUE(TEXT("Fixture registered after downgrade"), UGameFeaturesSubsystem::Get().IsGameFeaturePluginRegistered(URL));
			TEST_ASSERT_FALSE(TEXT("Fixture not loaded after downgrade"), UGameFeaturesSubsystem::Get().IsGameFeaturePluginLoaded(URL));

			Node->ContinueFlow();
		});
	QueueHandleDrop(*TestFlow, HandleB);
	TestFlow->QueueWait(TEXT("VerifyTerminated")).BindLambda(
		[this, URL](FControlFlowNodeRef Node)
		{
			TEST_ASSERT_FALSE(TEXT("Fixture not registered after final drop"), UGameFeaturesSubsystem::Get().IsGameFeaturePluginRegistered(URL));

			Node->ContinueFlow();
		});
	TestFlow->ExecuteFlow();
}

void UMTFGFPSH_RefCountBasics::RunTest_Implementation(UModularTestSuite* Suite)
{
	FGameFeatureStateHandleReferenceController& Controller = FGameFeatureStateHandleReferenceController::Get();
	FGameFeatureStateHandle HandleOne;
	FGameFeatureStateHandle HandleTwo;
	HandleOne.InitAndRegister(TEXT("MTFGFPSH_RefCountBasics_A"));
	HandleTwo.InitAndRegister(TEXT("MTFGFPSH_RefCountBasics_B"));

	const bool bCollectDepends = false;
	Controller.AddOrUpdateReference(HandleOne, GFakeSharedURL, EGameFeaturePluginState::Installed, bCollectDepends);
	Controller.AddOrUpdateReference(HandleTwo, GFakeSharedURL, EGameFeaturePluginState::Installed, bCollectDepends);

	EGameFeaturePluginState MinState = EGameFeaturePluginState::Uninitialized;
	TEST_ASSERT_TRUE(TEXT("Shared plugin has refs"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(GFakeSharedURL, MinState));
	TEST_ASSERT_EQUAL_INT(TEXT("Shared plugin highest state is Installed"), static_cast<int32>(MinState), static_cast<int32>(EGameFeaturePluginState::Installed));

	HandleOne.ReleaseAndUnregister();

	TEST_ASSERT_TRUE(TEXT("Shared plugin still reffed after first drop"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(GFakeSharedURL, MinState));

	HandleTwo.ReleaseAndUnregister();

	TEST_ASSERT_FALSE(TEXT("Shared plugin has no refs after both drops"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(GFakeSharedURL, MinState));
}

void UMTFGFPSH_MergeRekey::RunTest_Implementation(UModularTestSuite* Suite)
{
	FGameFeatureStateHandleReferenceController& Controller = FGameFeatureStateHandleReferenceController::Get();
	FGameFeatureStateHandle From;
	FGameFeatureStateHandle To;
	From.InitAndRegister(TEXT("MTFGFPSH_MergeRekey_From"));
	To.InitAndRegister(TEXT("MTFGFPSH_MergeRekey_To"));

	const bool bCollectDepends = false;
	Controller.AddOrUpdateReference(From, GFakeSharedURL, EGameFeaturePluginState::Installed, bCollectDepends);
	Controller.AddOrUpdateReference(From, GFakeSoloURL, EGameFeaturePluginState::Installed, bCollectDepends);
	Controller.AddOrUpdateReference(To, GFakeSharedURL, EGameFeaturePluginState::Installed, bCollectDepends);

	To.TakeOwnership(MoveTemp(From));

	EGameFeaturePluginState MinState = EGameFeaturePluginState::Uninitialized;
	TEST_ASSERT_TRUE(TEXT("Shared plugin reffed after merge"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(GFakeSharedURL, MinState));
	TEST_ASSERT_TRUE(TEXT("Solo plugin reffed after merge"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(GFakeSoloURL, MinState));

	From.ReleaseAndUnregister();

	TEST_ASSERT_TRUE(TEXT("Shared plugin survives source husk drop"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(GFakeSharedURL, MinState));
	TEST_ASSERT_TRUE(TEXT("Solo plugin survives source husk drop"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(GFakeSoloURL, MinState));

	To.ReleaseAndUnregister();

	TEST_ASSERT_FALSE(TEXT("Shared plugin refs cleared by destination drop"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(GFakeSharedURL, MinState));
	TEST_ASSERT_FALSE(TEXT("Solo plugin refs cleared by destination drop"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(GFakeSoloURL, MinState));
}

void UMTFGFPSH_MergeAdoptInvalid::RunTest_Implementation(UModularTestSuite* Suite)
{
	FGameFeatureStateHandleReferenceController& Controller = FGameFeatureStateHandleReferenceController::Get();
	FGameFeatureStateHandle Source;
	Source.InitAndRegister(TEXT("MTFGFPSH_MergeAdoptInvalid_Source"));

	const bool bCollectDepends = false;
	Controller.AddOrUpdateReference(Source, GFakeSoloURL, EGameFeaturePluginState::Installed, bCollectDepends);

	FGameFeatureStateHandle Receiver;
	Receiver.TakeOwnership(MoveTemp(Source));

	TEST_ASSERT_TRUE(TEXT("Receiver adopted the source handle"), Receiver.IsValid());
	TEST_ASSERT_FALSE(TEXT("Source invalidated by adoption"), Source.IsValid());

	EGameFeaturePluginState MinState = EGameFeaturePluginState::Uninitialized;
	TEST_ASSERT_TRUE(TEXT("Refs survive adoption"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(GFakeSoloURL, MinState));

	Receiver.ReleaseAndUnregister();

	TEST_ASSERT_FALSE(TEXT("Refs cleared by receiver drop"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(GFakeSoloURL, MinState));
}

void UMTFGFPSH_MergeDifferentStatesMaxMerge::RunTest_Implementation(UModularTestSuite* Suite)
{
	const FString SharedURL = ResolvePluginFileURL(GFixturePluginName);
	TEST_REQUIRE_TRUE(TEXT("ModularTestGFP fixture resolved"), !SharedURL.IsEmpty());

	TestFlow = MakeShared<FControlFlow>(TEXT("MergeDifferentStatesMaxMerge"));
	QueueMakeFixtureKnown(*TestFlow, SharedURL);
	TestFlow->QueueWait(TEXT("SetupMergeAndAssert")).BindLambda(
		[this, SharedURL](FControlFlowNodeRef Node)
		{
			FGameFeatureStateHandleReferenceController& Controller = FGameFeatureStateHandleReferenceController::Get();
			HandleA.InitAndRegister(TEXT("MTFGFPSH_MergeDifferentStates_From"));
			HandleB.InitAndRegister(TEXT("MTFGFPSH_MergeDifferentStates_To"));

			const bool bCollectDepends = false;
			Controller.AddOrUpdateReference(HandleA, SharedURL, EGameFeaturePluginState::Loaded, bCollectDepends);
			Controller.AddOrUpdateReference(HandleA, GInvariantFakeSoloURL, EGameFeaturePluginState::Installed, bCollectDepends);
			Controller.AddOrUpdateReference(HandleB, SharedURL, EGameFeaturePluginState::Registered, bCollectDepends);

			HandleB.TakeOwnership(MoveTemp(HandleA));

			EGameFeaturePluginState MinState = EGameFeaturePluginState::Uninitialized;
			TEST_ASSERT_TRUE(TEXT("Shared plugin reffed after merge"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(SharedURL, MinState));
			TEST_ASSERT_EQUAL_INT(TEXT("Shared plugin kept the higher state"), static_cast<int32>(MinState), static_cast<int32>(EGameFeaturePluginState::Loaded));
			TEST_ASSERT_TRUE(TEXT("Solo plugin reffed after merge"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(GInvariantFakeSoloURL, MinState));

			HandleA.ReleaseAndUnregister();

			TEST_ASSERT_TRUE(TEXT("Shared plugin survives source husk drop"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(SharedURL, MinState));

			Node->ContinueFlow();
		});
	QueueHandleDrop(*TestFlow, HandleB);
	TestFlow->QueueWait(TEXT("VerifyCleared")).BindLambda(
		[this, SharedURL](FControlFlowNodeRef Node)
		{
			FGameFeatureStateHandleReferenceController& Controller = FGameFeatureStateHandleReferenceController::Get();
			EGameFeaturePluginState MinState = EGameFeaturePluginState::Uninitialized;

			TEST_ASSERT_FALSE(TEXT("Shared plugin refs cleared by destination drop"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(SharedURL, MinState));
			TEST_ASSERT_FALSE(TEXT("Solo plugin refs cleared by destination drop"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(GInvariantFakeSoloURL, MinState));

			Node->ContinueFlow();
		});
	TestFlow->ExecuteFlow();
}

void UMTFGFPSH_RatchetNeverLowers::RunTest_Implementation(UModularTestSuite* Suite)
{
	const FString URL = ResolvePluginFileURL(GFixturePluginName);
	TEST_REQUIRE_TRUE(TEXT("ModularTestGFP fixture resolved"), !URL.IsEmpty());

	TestFlow = MakeShared<FControlFlow>(TEXT("RatchetNeverLowers"));
	QueueMakeFixtureKnown(*TestFlow, URL);
	TestFlow->QueueWait(TEXT("Asserts")).BindLambda(
		[this, URL](FControlFlowNodeRef Node)
		{
			FGameFeatureStateHandleReferenceController& Controller = FGameFeatureStateHandleReferenceController::Get();
			HandleA.InitAndRegister(TEXT("MTFGFPSH_RatchetNeverLowers"));

			const bool bCollectDepends = false;
			Controller.AddOrUpdateReference(HandleA, URL, EGameFeaturePluginState::Loaded, bCollectDepends);
			Controller.AddOrUpdateReference(HandleA, URL, EGameFeaturePluginState::Registered, bCollectDepends);

			EGameFeaturePluginState MinState = EGameFeaturePluginState::Uninitialized;
			TEST_ASSERT_TRUE(TEXT("Plugin still reffed"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(URL, MinState));
			TEST_ASSERT_EQUAL_INT(TEXT("Lower re-add did not lower the requirement"), static_cast<int32>(MinState), static_cast<int32>(EGameFeaturePluginState::Loaded));

			Controller.AddOrUpdateReference(HandleA, URL, EGameFeaturePluginState::Loaded, bCollectDepends);

			TEST_ASSERT_TRUE(TEXT("Plugin still reffed after same-state re-add"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(URL, MinState));
			TEST_ASSERT_EQUAL_INT(TEXT("Same-state re-add is a no-op"), static_cast<int32>(MinState), static_cast<int32>(EGameFeaturePluginState::Loaded));

			Node->ContinueFlow();
		});
	TestFlow->ExecuteFlow();
}

void UMTFGFPSH_ActiveRefSurvivesPeerDrop::RunTest_Implementation(UModularTestSuite* Suite)
{
	const FString URL = ResolvePluginFileURL(GFixturePluginName);
	TEST_REQUIRE_TRUE(TEXT("ModularTestGFP fixture resolved"), !URL.IsEmpty());

	TestFlow = MakeShared<FControlFlow>(TEXT("ActiveRefSurvivesPeerDrop"));
	QueueMakeFixtureKnown(*TestFlow, URL);
	TestFlow->QueueWait(TEXT("Asserts")).BindLambda(
		[this, URL](FControlFlowNodeRef Node)
		{
			FGameFeatureStateHandleReferenceController& Controller = FGameFeatureStateHandleReferenceController::Get();
			HandleA.InitAndRegister(TEXT("MTFGFPSH_ActiveRefSurvivesPeerDrop_A"));
			HandleB.InitAndRegister(TEXT("MTFGFPSH_ActiveRefSurvivesPeerDrop_B"));

			const bool bCollectDepends = false;
			Controller.AddOrUpdateReference(HandleA, URL, EGameFeaturePluginState::Active, bCollectDepends);
			Controller.AddOrUpdateReference(HandleB, URL, EGameFeaturePluginState::Active, bCollectDepends);

			HandleA.ReleaseAndUnregister();

			EGameFeaturePluginState MinState = EGameFeaturePluginState::Uninitialized;
			TEST_ASSERT_TRUE(TEXT("Plugin still reffed after peer drop"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(URL, MinState));
			TEST_ASSERT_EQUAL_INT(TEXT("Requirement still Active after peer drop"), static_cast<int32>(MinState), static_cast<int32>(EGameFeaturePluginState::Active));

			Node->ContinueFlow();
		});
	TestFlow->ExecuteFlow();
}

void UMTFGFPSH_RemoveNonHighestKeepsState::RunTest_Implementation(UModularTestSuite* Suite)
{
	const FString URL = ResolvePluginFileURL(GFixturePluginName);
	TEST_REQUIRE_TRUE(TEXT("ModularTestGFP fixture resolved"), !URL.IsEmpty());

	TestFlow = MakeShared<FControlFlow>(TEXT("RemoveNonHighestKeepsState"));
	QueueMakeFixtureKnown(*TestFlow, URL);
	TestFlow->QueueWait(TEXT("Asserts")).BindLambda(
		[this, URL](FControlFlowNodeRef Node)
		{
			FGameFeatureStateHandleReferenceController& Controller = FGameFeatureStateHandleReferenceController::Get();
			HandleA.InitAndRegister(TEXT("MTFGFPSH_RemoveNonHighest_A"));
			HandleB.InitAndRegister(TEXT("MTFGFPSH_RemoveNonHighest_B"));

			const bool bCollectDepends = false;
			Controller.AddOrUpdateReference(HandleA, URL, EGameFeaturePluginState::Loaded, bCollectDepends);
			Controller.AddOrUpdateReference(HandleB, URL, EGameFeaturePluginState::Registered, bCollectDepends);

			HandleB.ReleaseAndUnregister();

			EGameFeaturePluginState MinState = EGameFeaturePluginState::Uninitialized;
			TEST_ASSERT_TRUE(TEXT("Plugin still reffed after non-highest drop"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(URL, MinState));
			TEST_ASSERT_EQUAL_INT(TEXT("Requirement still Loaded after non-highest drop"), static_cast<int32>(MinState), static_cast<int32>(EGameFeaturePluginState::Loaded));

			Node->ContinueFlow();
		});
	TestFlow->ExecuteFlow();
}

void UMTFGFPSH_MoveAssignReleasesPriorRefs::RunTest_Implementation(UModularTestSuite* Suite)
{
	FGameFeatureStateHandleReferenceController& Controller = FGameFeatureStateHandleReferenceController::Get();
	FGameFeatureStateHandle HandleOne;
	FGameFeatureStateHandle HandleTwo;
	HandleOne.InitAndRegister(TEXT("MTFGFPSH_MoveAssign_One"));
	HandleTwo.InitAndRegister(TEXT("MTFGFPSH_MoveAssign_Two"));

	const bool bCollectDepends = false;
	Controller.AddOrUpdateReference(HandleOne, GInvariantFakeSoloURL, EGameFeaturePluginState::Installed, bCollectDepends);
	Controller.AddOrUpdateReference(HandleTwo, GInvariantFakeOtherURL, EGameFeaturePluginState::Installed, bCollectDepends);

	HandleOne = MoveTemp(HandleTwo);

	EGameFeaturePluginState MinState = EGameFeaturePluginState::Uninitialized;
	TEST_ASSERT_FALSE(TEXT("Prior refs released by move-assignment"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(GInvariantFakeSoloURL, MinState));
	TEST_ASSERT_TRUE(TEXT("Adopted refs survive move-assignment"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(GInvariantFakeOtherURL, MinState));
	TEST_ASSERT_FALSE(TEXT("Source invalidated by move-assignment"), HandleTwo.IsValid());

	HandleOne.ReleaseAndUnregister();

	TEST_ASSERT_FALSE(TEXT("Adopted refs cleared by final drop"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(GInvariantFakeOtherURL, MinState));
}

void UMTFGFPSH_MergeGuards::RunTest_Implementation(UModularTestSuite* Suite)
{
	FGameFeatureStateHandleReferenceController& Controller = FGameFeatureStateHandleReferenceController::Get();
	FGameFeatureStateHandle Handle;
	Handle.InitAndRegister(TEXT("MTFGFPSH_MergeGuards"));

	const bool bCollectDepends = false;
	Controller.AddOrUpdateReference(Handle, GInvariantFakeSoloURL, EGameFeaturePluginState::Installed, bCollectDepends);

	Controller.MergeGameFeatureStateHandle(Handle, Handle);

	EGameFeaturePluginState MinState = EGameFeaturePluginState::Uninitialized;
	TEST_ASSERT_TRUE(TEXT("Self-merge leaves refs intact"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(GInvariantFakeSoloURL, MinState));
	TEST_ASSERT_TRUE(TEXT("Self-merge leaves handle valid"), Handle.IsValid());

	FGameFeatureStateHandle InvalidSource;
	Controller.MergeGameFeatureStateHandle(InvalidSource, Handle);

	TEST_ASSERT_TRUE(TEXT("Invalid-source merge leaves refs intact"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(GInvariantFakeSoloURL, MinState));

	AddExpectedError(TEXT("State Handle was not found valid"), 1);
	Controller.AddOrUpdateReference(InvalidSource, GInvariantFakeOtherURL, EGameFeaturePluginState::Installed, bCollectDepends);

	TEST_ASSERT_FALSE(TEXT("Invalid handle added no refs"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(GInvariantFakeOtherURL, MinState));

	Handle.ReleaseAndUnregister();

	TEST_ASSERT_FALSE(TEXT("Refs cleared by final drop"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(GInvariantFakeSoloURL, MinState));
}

void UMTFGFPSH_ClaimedNeverLoadedDropIsQuiet::RunTest_Implementation(UModularTestSuite* Suite)
{
	const FString URL = ResolvePluginFileURL(GFixturePluginName);
	TEST_REQUIRE_TRUE(TEXT("ModularTestGFP fixture resolved"), !URL.IsEmpty());

	FString KnownURL;
	TEST_REQUIRE_FALSE(TEXT("Fixture must be unknown to the subsystem for this test"), UGameFeaturesSubsystem::Get().GetPluginURLByName(GFixturePluginName, KnownURL));

	FGameFeatureStateHandleReferenceController& Controller = FGameFeatureStateHandleReferenceController::Get();
	HandleA.InitAndRegister(TEXT("MTFGFPSH_ClaimedNeverLoadedDrop"));

	const bool bCollectDepends = false;
	Controller.AddOrUpdateReference(HandleA, URL, EGameFeaturePluginState::Loaded, bCollectDepends);

	TSharedRef<bool> DropCompleted = MakeShared<bool>(false);
	HandleA.ReleaseAndUnregister([DropCompleted](bool)
	{
		*DropCompleted = true;
	});

	TEST_ASSERT_TRUE(TEXT("Drop completed synchronously without a transition"), *DropCompleted);

	EGameFeaturePluginState MinState = EGameFeaturePluginState::Uninitialized;
	TEST_ASSERT_FALSE(TEXT("Refs cleared after claimed-only drop"), Controller.GetMinimumRequiredStateForGameFeaturePlugin(URL, MinState));
}

void UMTFGFPSH_PerHandleReferenceQuery::RunTest_Implementation(UModularTestSuite* Suite)
{
	FGameFeatureStateHandleReferenceController& Controller = FGameFeatureStateHandleReferenceController::Get();
	FGameFeatureStateHandle Incoming;
	FGameFeatureStateHandle Current;
	FGameFeatureStateHandle Unrelated;
	Incoming.InitAndRegister(TEXT("MTFGFPSH_PerHandleQuery_Incoming"));
	Current.InitAndRegister(TEXT("MTFGFPSH_PerHandleQuery_Current"));
	Unrelated.InitAndRegister(TEXT("MTFGFPSH_PerHandleQuery_Unrelated"));

	const bool bCollectDepends = false;
	Controller.AddOrUpdateReference(Incoming, GFakeSoloURL, EGameFeaturePluginState::Installed, bCollectDepends);
	Controller.AddOrUpdateReference(Current, GFakeSharedURL, EGameFeaturePluginState::Installed, bCollectDepends);
	Controller.AddOrUpdateReference(Unrelated, GFakeSharedURL, EGameFeaturePluginState::Installed, bCollectDepends);

	const FString SoloURLWithOptions = FString(GFakeSoloURL) + TEXT("?Bundles=MTFGFPSHFakeBundle");

	TEST_ASSERT_TRUE(TEXT("Incoming holds its own plugin"), Controller.IsPluginReferencedByStateHandle(Incoming, GFakeSoloURL));
	TEST_ASSERT_TRUE(TEXT("URL options do not affect the match"), Controller.IsPluginReferencedByStateHandle(Incoming, SoloURLWithOptions));
	TEST_ASSERT_FALSE(TEXT("Current does not hold Incoming's plugin"), Controller.IsPluginReferencedByStateHandle(Current, GFakeSoloURL));
	TEST_ASSERT_FALSE(TEXT("Incoming does not hold a plugin only other handles hold"), Controller.IsPluginReferencedByStateHandle(Incoming, GFakeSharedURL));

	Current.TakeOwnership(MoveTemp(Incoming));

	TEST_ASSERT_TRUE(TEXT("Merged plugin is held by the receiving handle"), Controller.IsPluginReferencedByStateHandle(Current, SoloURLWithOptions));
	TEST_ASSERT_TRUE(TEXT("Receiving handle keeps its own plugin"), Controller.IsPluginReferencedByStateHandle(Current, GFakeSharedURL));
	TEST_ASSERT_FALSE(TEXT("Merged-from handle no longer holds the plugin"), Controller.IsPluginReferencedByStateHandle(Incoming, GFakeSoloURL));

	Current.ReleaseAndUnregister();

	TEST_ASSERT_FALSE(TEXT("Released handle holds nothing"), Controller.IsPluginReferencedByStateHandle(Current, GFakeSharedURL));
	TEST_ASSERT_TRUE(TEXT("Other handle keeps its reference after a peer release"), Controller.IsPluginReferencedByStateHandle(Unrelated, GFakeSharedURL));

	Unrelated.ReleaseAndUnregister();
	Incoming.ReleaseAndUnregister();

	TEST_ASSERT_FALSE(TEXT("Invalid handle holds nothing"), Controller.IsPluginReferencedByStateHandle(Unrelated, GFakeSharedURL));
}
