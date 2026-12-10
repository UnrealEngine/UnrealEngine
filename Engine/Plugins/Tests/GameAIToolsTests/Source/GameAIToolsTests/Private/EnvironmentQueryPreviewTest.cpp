// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "BehaviorTree/BlackboardData.h"
#include "BehaviorTree/Blackboard/BlackboardKeyType_Float.h"
#include "DataProviders/AIDataProvider_QueryParams.h"
#include "Editor.h"
#include "Engine/World.h"
#include "EnvironmentQuery/EnvQuery.h"
#include "EnvironmentQuery/EnvQueryManager.h"
#include "EnvironmentQuery/EnvQueryOption.h"
#include "EnvironmentQuery/EQSRenderingComponent.h"
#include "EnvironmentQuery/EQSTestingPawn.h"
#include "EnvironmentQuery/Generators/EnvQueryGenerator_Composite.h"
#include "EnvironmentQuery/Generators/EnvQueryGenerator_SimpleGrid.h"
#include "EnvironmentQuery/Tests/EnvQueryTest_Distance.h"
#include "GameAIToolsTestHelpers.h"
#include "GameAIToolsTestNodes.h"
#include "GameFramework/Controller.h"
#include "Scripting/EnvironmentQueryDebugSubsystem.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

#if USE_EQS_DEBUGGER

namespace UE::GameAIToolsTests::EnvironmentQueryPreview
{
	/** Grid points farther than this from the pawn fail the Distance test, so a run has passed and discarded items. */
	constexpr float MaxDistance = 250.f;

	UEnvQuery* MakeQuery(TSubclassOf<UEnvQueryGenerator> GeneratorClass, bool bWithDistanceFilter)
	{
		UEnvQuery* Query = NewObject<UEnvQuery>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UEnvQuery::StaticClass(), TEXT("EQSPreviewTest")), RF_Transient);
		UEnvQueryOption* Option = NewObject<UEnvQueryOption>(Query);
		if (GeneratorClass)
		{
			Option->Generator = NewObject<UEnvQueryGenerator>(Option, GeneratorClass);
		}
		if (UEnvQueryGenerator_SimpleGrid* Grid = Cast<UEnvQueryGenerator_SimpleGrid>(Option->Generator))
		{
			Grid->ProjectionData.TraceMode = EEnvQueryTrace::None;
		}
		if (bWithDistanceFilter)
		{
			UEnvQueryTest_Distance* Distance = NewObject<UEnvQueryTest_Distance>(Option);
			Distance->FilterType = EEnvTestFilterType::Maximum;
			Distance->FloatValueMax.DefaultValue = MaxDistance;
			Option->Tests.Add(Distance);
		}
		Query->GetOptionsMutable().Add(Option);
		return Query;
	}

	/** A transient testing pawn in World, destroyed with the controller its first run spawns. */
	struct FScopedTestingPawn
	{
		AEQSTestingPawn* Pawn = nullptr;

		explicit FScopedTestingPawn(UWorld* World)
		{
			if (World)
			{
				FActorSpawnParameters SpawnParameters;
				SpawnParameters.ObjectFlags = RF_Transient;
				SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
				Pawn = World->SpawnActor<AEQSTestingPawn>(SpawnParameters);
			}
			if (Pawn)
			{
				Pawn->QueryingMode = EEnvQueryRunMode::AllMatching;
			}
		}

		~FScopedTestingPawn()
		{
			Destroy();
		}

		void Destroy()
		{
			if (Pawn)
			{
				if (AController* Controller = Pawn->GetController())
				{
					Controller->Destroy();
				}
				Pawn->Destroy();
				Pawn = nullptr;
			}
		}
	};

	UWorld* GetEditorWorld()
	{
		return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	}

	/** Sets the pawn's QueryTemplate as set_editor_property does: the write, then PostEditChangeProperty. */
	void SetQueryTemplate(AEQSTestingPawn& Pawn, UEnvQuery* Query)
	{
		FProperty* Property = FindFProperty<FProperty>(AEQSTestingPawn::StaticClass(), GET_MEMBER_NAME_CHECKED(AEQSTestingPawn, QueryTemplate));
		Pawn.QueryTemplate = Query;
		FPropertyChangedEvent Event(Property);
		Pawn.PostEditChangeProperty(Event);
	}

	int32 CountItems(const FEnvQueryPreviewStep& Step, bool bPassed)
	{
		int32 Count = 0;
		for (const FEnvQueryPreviewItem& Item : Step.Items)
		{
			Count += Item.bPassed == bPassed ? 1 : 0;
		}
		return Count;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnvironmentQueryPreviewStepsTest, "AI.EQS.EditorTools.Preview.Steps",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FEnvironmentQueryPreviewStepsTest::RunTest(const FString& Parameters)
{
	using namespace UE::GameAIToolsTests::EnvironmentQueryPreview;

	FScopedTestingPawn Scoped(GetEditorWorld());
	AEQSTestingPawn* Pawn = Scoped.Pawn;
	if (!TestNotNull(TEXT("A testing pawn spawns in the editor world"), Pawn))
	{
		return false;
	}
	TStrongObjectPtr<UEnvQuery> Query(MakeQuery(UEnvQueryGenerator_SimpleGrid::StaticClass(), /*bWithDistanceFilter*/true));
	Pawn->QueryTemplate = Query.Get();

	// default time limit: one step for the generator, one for the test
	TestTrue(TEXT("The default time limit is not positive"), Pawn->TimeLimitPerStep <= 0.f);
	UEnvironmentQueryDebugSubsystem::RunQueryPreview(Pawn);
	TestEqual(TEXT("One step per generator and test"), UEnvironmentQueryDebugSubsystem::GetQueryPreviewStepCount(Pawn), 2);
	const TWeakObjectPtr<AController> SpawnedController = Pawn->GetController();
	TestTrue(TEXT("The run spawned the pawn's default controller"), SpawnedController.IsValid());

	const FEnvQueryPreviewStep Last = UEnvironmentQueryDebugSubsystem::GetQueryPreviewStep(Pawn);
	TestEqual(TEXT("StepIndex -1 reads the last step"), Last.StepIndex, 1);
	TestTrue(TEXT("The last step finished the query"), Last.Status == EEnvQueryStatus::Success);
	TestEqual(TEXT("The last step ran option 0"), Last.OptionIndex, 0);
	TestEqual(TEXT("One test was performed"), Last.PerformedTestNames.Num(), 1);
	TestFalse(TEXT("A small grid is not truncated"), Last.bTruncated);
	const FEnvQueryPreviewStep First = UEnvironmentQueryDebugSubsystem::GetQueryPreviewStep(Pawn, 0);
	TestEqual(TEXT("Step 0 is the generator step"), First.StepIndex, 0);
	TestTrue(TEXT("The generator step is still Processing"), First.Status == EEnvQueryStatus::Processing);
	TestEqual(TEXT("No test was performed at step 0"), First.PerformedTestNames.Num(), 0);

	// reads leave the step the viewport shows alone
	Pawn->StepToDebugDraw = 0;
	UEnvironmentQueryDebugSubsystem::GetQueryPreviewStep(Pawn, -1);
	UEnvironmentQueryDebugSubsystem::GetQueryPreviewStep(Pawn, 1);
	TestEqual(TEXT("Reads do not change StepToDebugDraw"), Pawn->StepToDebugDraw, 0);

	// a second run replaces the first
	UEnvironmentQueryDebugSubsystem::RunQueryPreview(Pawn);
	TestEqual(TEXT("A second run replaces the first run's steps"), UEnvironmentQueryDebugSubsystem::GetQueryPreviewStepCount(Pawn), 2);

	// a positive limit records one time slice; the generator completes in it and the test is left for later ticks, which a spawned pawn never gets
	Pawn->TimeLimitPerStep = 0.001f;
	UEnvironmentQueryDebugSubsystem::RunQueryPreview(Pawn);
	TestEqual(TEXT("A positive time limit records one step"), UEnvironmentQueryDebugSubsystem::GetQueryPreviewStepCount(Pawn), 1);
	TestTrue(TEXT("and leaves the run Processing"), UEnvironmentQueryDebugSubsystem::GetQueryPreviewStep(Pawn).Status == EEnvQueryStatus::Processing);
	Pawn->TimeLimitPerStep = -1.f;

	// clearing the template through a property change clears the preview, as it does in the editor
	SetQueryTemplate(*Pawn, nullptr);
	TestEqual(TEXT("Clearing QueryTemplate leaves no step"), UEnvironmentQueryDebugSubsystem::GetQueryPreviewStepCount(Pawn), 0);

	Scoped.Destroy();
	TestFalse(TEXT("The controller the run spawned is destroyed with the pawn"), SpawnedController.IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnvironmentQueryPreviewItemsTest, "AI.EQS.EditorTools.Preview.Items",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FEnvironmentQueryPreviewItemsTest::RunTest(const FString& Parameters)
{
	using namespace UE::GameAIToolsTests::EnvironmentQueryPreview;

	FScopedTestingPawn Scoped(GetEditorWorld());
	AEQSTestingPawn* Pawn = Scoped.Pawn;
	if (!TestNotNull(TEXT("A testing pawn spawns in the editor world"), Pawn))
	{
		return false;
	}
	TStrongObjectPtr<UEnvQuery> Query(MakeQuery(UEnvQueryGenerator_SimpleGrid::StaticClass(), /*bWithDistanceFilter*/true));
	Pawn->QueryTemplate = Query.Get();
	UEnvironmentQueryDebugSubsystem::RunQueryPreview(Pawn);
	const FEnvQueryPreviewStep Step = UEnvironmentQueryDebugSubsystem::GetQueryPreviewStep(Pawn);
	if (!TestTrue(TEXT("The run recorded steps"), Pawn->GetStepResults().Num() > 0))
	{
		return false;
	}

	// the items are those the viewport draws, failed ones included
	const FEnvQueryInstance& Instance = Pawn->GetStepResults().Last();
	TArray<FDebugRenderSceneProxy::FSphere> Spheres;
	TArray<FDebugRenderSceneProxy::FText3d> Texts;
	TArray<EQSDebug::FDebugHelper> Helpers;
	FEQSSceneProxy::CollectEQSData(&Instance, &Instance, 1.f, /*ShouldDrawFailedItems*/true, Spheres, Texts, Helpers);
	if (TestEqual(TEXT("As many items as the viewport draws"), Step.Items.Num(), Helpers.Num()))
	{
		for (int32 Index = 0; Index < Helpers.Num(); ++Index)
		{
			TestTrue(FString::Printf(TEXT("Item %d is where the viewport draws it"), Index), Step.Items[Index].Location.Equals(Helpers[Index].Location));
		}
	}
	const int32 NumPassed = CountItems(Step, true);
	const int32 NumDiscarded = CountItems(Step, false);
	TestTrue(TEXT("Some items pass the Distance test"), NumPassed > 0);
	TestTrue(TEXT("Some items fail it"), NumDiscarded > 0);

	bool bSeenDiscarded = false;
	for (const FEnvQueryPreviewItem& Item : Step.Items)
	{
		bSeenDiscarded |= !Item.bPassed;
		TestFalse(TEXT("Passed items come before discarded ones"), Item.bPassed && bSeenDiscarded);
		if (Item.bPassed)
		{
			TestTrue(TEXT("A passed item is within the Distance filter"), FVector::Dist(Item.Location, Pawn->GetActorLocation()) <= MaxDistance + KINDA_SMALL_NUMBER);
			TestEqual(TEXT("A passed item's label is the viewport's"), Item.Label, FString::Printf(TEXT("[%d] %.2f"), Item.RawId, Item.Score));
			TestEqual(TEXT("A passed item has no failing test"), Item.FailedTestIndex, static_cast<int32>(INDEX_NONE));
		}
		else
		{
			TestEqual(TEXT("A discarded item failed the Distance test, index 0"), Item.FailedTestIndex, 0);
			TestEqual(TEXT("and carries its name"), Item.FailedTestName, Step.PerformedTestNames.IsValidIndex(0) ? Step.PerformedTestNames[0] : FString());
			TestEqual(TEXT("and the debugger's failure score"), Item.FailedTestValue, -1.f);
			TestEqual(TEXT("A discarded item's label is the viewport's"), Item.Label, FString::Printf(TEXT("%s(0)"), *Item.FailedTestName));
			TestEqual(TEXT("A discarded item has no score"), Item.Score, 0.f);
		}
		if (Item.FailedTestIndex == INDEX_NONE)
		{
			// in this query only passed items have no failing test; a filter always names the test that discarded an item
			TestEqual(TEXT("FailedTestValue is 0 without a failing test"), Item.FailedTestValue, 0.f);
		}
	}

	// the read does not depend on the highlight mode, which only changes sphere size
	Pawn->HighlightMode = EEnvQueryHightlightMode::Best5Pct;
	const FEnvQueryPreviewStep Highlighted = UEnvironmentQueryDebugSubsystem::GetQueryPreviewStep(Pawn);
	if (TestEqual(TEXT("Best 5% reads the same items"), Highlighted.Items.Num(), Step.Items.Num()))
	{
		for (int32 Index = 0; Index < Step.Items.Num(); ++Index)
		{
			TestEqual(FString::Printf(TEXT("Item %d keeps its id with Best 5%%"), Index), Highlighted.Items[Index].RawId, Step.Items[Index].RawId);
		}
	}

	// at step 0 no test has run: items carry no score and no label
	const FEnvQueryPreviewStep Generated = UEnvironmentQueryDebugSubsystem::GetQueryPreviewStep(Pawn, 0);
	TestEqual(TEXT("Every generated item is listed at step 0"), Generated.Items.Num(), NumPassed + NumDiscarded);
	for (const FEnvQueryPreviewItem& Item : Generated.Items)
	{
		TestTrue(TEXT("A generated item passed"), Item.bPassed);
		TestEqual(TEXT("and has no score yet"), Item.Score, 0.f);
		TestTrue(TEXT("and no label"), Item.Label.IsEmpty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnvironmentQueryPreviewAsyncTest, "AI.EQS.EditorTools.Preview.Async",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FEnvironmentQueryPreviewAsyncTest::RunTest(const FString& Parameters)
{
	using namespace UE::GameAIToolsTests::EnvironmentQueryPreview;

	FScopedTestingPawn Scoped(GetEditorWorld());
	AEQSTestingPawn* Pawn = Scoped.Pawn;
	if (!TestNotNull(TEXT("A testing pawn spawns in the editor world"), Pawn))
	{
		return false;
	}
	TStrongObjectPtr<UEnvQuery> Query(MakeQuery(UGameAIToolsTests_AsyncEnvQueryGenerator::StaticClass(), /*bWithDistanceFilter*/false));
	Pawn->QueryTemplate = Query.Get();

	// the pawn's run returns after the step in which the generator went async
	for (const TCHAR* Run : { TEXT("first"), TEXT("second") })
	{
		UGameAIToolsTests_AsyncEnvQueryGenerator::NumGenerateCalls = 0;
		UEnvironmentQueryDebugSubsystem::RunQueryPreview(Pawn);
		TestEqual(FString::Printf(TEXT("The %s run called the generator once"), Run), UGameAIToolsTests_AsyncEnvQueryGenerator::NumGenerateCalls, 1);
		TestEqual(FString::Printf(TEXT("The %s run recorded one step"), Run), UEnvironmentQueryDebugSubsystem::GetQueryPreviewStepCount(Pawn), 1);
		const FEnvQueryPreviewStep Step = UEnvironmentQueryDebugSubsystem::GetQueryPreviewStep(Pawn);
		TestTrue(FString::Printf(TEXT("The %s run is in flight"), Run), Step.Status == EEnvQueryStatus::Processing);
		TestEqual(FString::Printf(TEXT("The %s run's step has no items"), Run), Step.Items.Num(), 0);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnvironmentQueryPreviewRaisesTest, "AI.EQS.EditorTools.Preview.Raises",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FEnvironmentQueryPreviewRaisesTest::RunTest(const FString& Parameters)
{
	using namespace UE::GameAIToolsTests;
	using namespace UE::GameAIToolsTests::EnvironmentQueryPreview;

	TestRaises(*this, TEXT("RunQueryPreview(None)"), TEXT("not None"), [] { UEnvironmentQueryDebugSubsystem::RunQueryPreview(nullptr); });
	TestRaises(*this, TEXT("GetQueryPreviewStepCount(None)"), TEXT("not None"), [] { UEnvironmentQueryDebugSubsystem::GetQueryPreviewStepCount(nullptr); });
	TestRaises(*this, TEXT("GetQueryPreviewStep(None)"), TEXT("not None"), [] { UEnvironmentQueryDebugSubsystem::GetQueryPreviewStep(nullptr); });
	AEQSTestingPawn* DefaultPawn = GetMutableDefault<AEQSTestingPawn>();
	TestRaises(*this, TEXT("RunQueryPreview(CDO)"), TEXT("placed in a level"), [DefaultPawn] { UEnvironmentQueryDebugSubsystem::RunQueryPreview(DefaultPawn); });
	TestRaises(*this, TEXT("GetQueryPreviewStepCount(CDO)"), TEXT("placed in a level"), [DefaultPawn] { UEnvironmentQueryDebugSubsystem::GetQueryPreviewStepCount(DefaultPawn); });
	TestRaises(*this, TEXT("GetQueryPreviewStep(CDO)"), TEXT("placed in a level"), [DefaultPawn] { UEnvironmentQueryDebugSubsystem::GetQueryPreviewStep(DefaultPawn); });

	FScopedTestingPawn Scoped(GetEditorWorld());
	AEQSTestingPawn* Pawn = Scoped.Pawn;
	if (!TestNotNull(TEXT("A testing pawn spawns in the editor world"), Pawn))
	{
		return false;
	}
	TestRaises(*this, TEXT("RunQueryPreview without a template"), TEXT("no QueryTemplate"), [Pawn] { UEnvironmentQueryDebugSubsystem::RunQueryPreview(Pawn); });
	TestEqual(TEXT("No step before a run"), UEnvironmentQueryDebugSubsystem::GetQueryPreviewStepCount(Pawn), 0);
	TestRaises(*this, TEXT("GetQueryPreviewStep before a run"), TEXT("run the preview first"), [Pawn] { UEnvironmentQueryDebugSubsystem::GetQueryPreviewStep(Pawn); });

	// a parameter read from a blackboard key: the key resolved against a blackboard asset of its own
	TStrongObjectPtr<UEnvQuery> BoundQuery(MakeQuery(UEnvQueryGenerator_SimpleGrid::StaticClass(), /*bWithDistanceFilter*/true));
	{
		UEnvQueryTest* Distance = BoundQuery->GetOptions()[0]->Tests[0];
		UAIDataProvider_QueryParams* Provider = NewObject<UAIDataProvider_QueryParams>(Distance);
		Provider->ParamName = TEXT("MaxDistance");
		Distance->FloatValueMax.DataBinding = Provider;
	}
	TStrongObjectPtr<UBlackboardData> Blackboard(NewObject<UBlackboardData>(GetTransientPackage(), NAME_None, RF_Transient));
	Blackboard->UpdatePersistentKey<UBlackboardKeyType_Float>(TEXT("Distance"));
	FAIDynamicParam BoundParam;
	BoundParam.ParamName = TEXT("MaxDistance");
	BoundParam.ParamType = EAIParamType::Float;
	BoundParam.BBKey.SelectedKeyName = TEXT("Distance");
	BoundParam.BBKey.ResolveSelectedKey(*Blackboard);
	TestTrue(TEXT("The blackboard key resolves"), BoundParam.BBKey.IsSet());
	Pawn->QueryTemplate = BoundQuery.Get();
	Pawn->QueryConfig = { BoundParam };
	TestRaises(*this, TEXT("RunQueryPreview with a blackboard key and no blackboard component"), TEXT("no blackboard component"), [Pawn] { UEnvironmentQueryDebugSubsystem::RunQueryPreview(Pawn); });
	Pawn->QueryConfig[0].bAllowBBKey = false;
	TestRaises(*this, TEXT("RunQueryPreview with a blackboard key on a parameter that allows none"), TEXT("does not allow one"), [Pawn] { UEnvironmentQueryDebugSubsystem::RunQueryPreview(Pawn); });
	Pawn->QueryConfig.Reset();

	// a Composite with an async child, directly and nested; Generators is set directly, since VerifyItemTypes asserts on an async child
	TStrongObjectPtr<UEnvQuery> CompositeQuery(MakeQuery(UEnvQueryGenerator_Composite::StaticClass(), /*bWithDistanceFilter*/false));
	UEnvQueryGenerator_Composite* Composite = CastChecked<UEnvQueryGenerator_Composite>(CompositeQuery->GetOptions()[0]->Generator);
	UEnvQueryGenerator_Composite* NestedComposite = NewObject<UEnvQueryGenerator_Composite>(Composite);
	NestedComposite->Generators.Add(NewObject<UGameAIToolsTests_AsyncEnvQueryGenerator>(NestedComposite));
	Pawn->QueryTemplate = CompositeQuery.Get();
	for (const float TimeLimit : { -1.f, 0.001f })
	{
		Pawn->TimeLimitPerStep = TimeLimit;
		Composite->Generators = { NewObject<UGameAIToolsTests_AsyncEnvQueryGenerator>(Composite) };
		TestRaises(*this, *FString::Printf(TEXT("RunQueryPreview with an async child of a Composite, time limit %.3f"), TimeLimit), TEXT("runs async"), [Pawn] { UEnvironmentQueryDebugSubsystem::RunQueryPreview(Pawn); });
		Composite->Generators = { NestedComposite };
		TestRaises(*this, *FString::Printf(TEXT("RunQueryPreview with an async child of a nested Composite, time limit %.3f"), TimeLimit), TEXT("runs async"), [Pawn] { UEnvironmentQueryDebugSubsystem::RunQueryPreview(Pawn); });
	}
	Pawn->TimeLimitPerStep = -1.f;

	// an empty option entry, which CollectQueryParams would dereference
	TStrongObjectPtr<UEnvQuery> EmptyOptionQuery(MakeQuery(UEnvQueryGenerator_SimpleGrid::StaticClass(), /*bWithDistanceFilter*/false));
	EmptyOptionQuery->GetOptionsMutable().Add(nullptr);
	Pawn->QueryTemplate = EmptyOptionQuery.Get();
	TestRaises(*this, TEXT("RunQueryPreview with an empty option"), TEXT("has an empty option"), [Pawn] { UEnvironmentQueryDebugSubsystem::RunQueryPreview(Pawn); });

	// a template that cannot be instanced records no step
	TStrongObjectPtr<UEnvQuery> NoGeneratorQuery(MakeQuery(nullptr, /*bWithDistanceFilter*/false));
	Pawn->QueryTemplate = NoGeneratorQuery.Get();
	AddExpectedError(TEXT("broken Template"), EAutomationExpectedErrorFlags::Contains, 1);
	TestRaises(*this, TEXT("RunQueryPreview with an option without a generator"), TEXT("could not be instanced"), [Pawn] { UEnvironmentQueryDebugSubsystem::RunQueryPreview(Pawn); });

	// step index range
	TStrongObjectPtr<UEnvQuery> Query(MakeQuery(UEnvQueryGenerator_SimpleGrid::StaticClass(), /*bWithDistanceFilter*/true));
	Pawn->QueryTemplate = Query.Get();
	UEnvironmentQueryDebugSubsystem::RunQueryPreview(Pawn);
	TestRaises(*this, TEXT("GetQueryPreviewStep(-2)"), TEXT("outside 0..1"), [Pawn] { UEnvironmentQueryDebugSubsystem::GetQueryPreviewStep(Pawn, -2); });
	TestRaises(*this, TEXT("GetQueryPreviewStep(2)"), TEXT("outside 0..1"), [Pawn] { UEnvironmentQueryDebugSubsystem::GetQueryPreviewStep(Pawn, 2); });

	// a world without an AI system has no EQS manager
	const UWorld::InitializationValues IVS = UWorld::InitializationValues()
		.CreatePhysicsScene(false).ShouldSimulatePhysics(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* BareWorld = UWorld::CreateWorld(EWorldType::Editor, /*bInformEngineOfWorld*/false
		, MakeUniqueObjectName(nullptr, UWorld::StaticClass(), TEXT("EQSPreviewTestWorld"), EUniqueObjectNameOptions::GloballyUnique)
		, GetTransientPackage(), /*bAddToRoot*/true, SP_NumPlatforms, &IVS);
	if (TestNotNull(TEXT("A world without an AI system"), BareWorld))
	{
		// DestroyActor warns in an editor world without a world context
		GEngine->CreateNewWorldContext(EWorldType::Editor).SetCurrentWorld(BareWorld);
		{
			FScopedTestingPawn BarePawn(BareWorld);
			if (TestNotNull(TEXT("A testing pawn spawns in it"), BarePawn.Pawn))
			{
				BarePawn.Pawn->QueryTemplate = Query.Get();
				AEQSTestingPawn* RawPawn = BarePawn.Pawn;
				TestRaises(*this, TEXT("RunQueryPreview without an EQS manager"), TEXT("no EQS manager"), [RawPawn] { UEnvironmentQueryDebugSubsystem::RunQueryPreview(RawPawn); });
			}
		}
		BareWorld->DestroyWorld(/*bInformEngineOfWorld*/false);
		GEngine->DestroyWorldContext(BareWorld);
		BareWorld->RemoveFromRoot();
	}
	return true;
}

#endif // USE_EQS_DEBUGGER

#endif // WITH_DEV_AUTOMATION_TESTS
