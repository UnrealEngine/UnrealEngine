// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "Misc/AutomationTest.h"

#include "EnvironmentQuery/EnvQuery.h"
#include "EnvironmentQuery/EnvQueryGenerator.h"
#include "EnvironmentQuery/EnvQueryOption.h"
#include "EnvironmentQuery/EnvQueryTest.h"
#include "EnvironmentQuery/Generators/EnvQueryGenerator_ActorsOfClass.h"
#include "EnvironmentQuery/Generators/EnvQueryGenerator_SimpleGrid.h"
#include "EnvironmentQuery/Tests/EnvQueryTest_Distance.h"
#include "EnvironmentQuery/Tests/EnvQueryTest_Random.h"

#include "EdGraph/EdGraphPin.h"
#include "EnvironmentQueryFactory.h"
#include "EnvironmentQueryGraph.h"
#include "EnvironmentQueryGraphNode.h"
#include "EnvironmentQueryToolset.h"
#include "Misc/FeedbackContext.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "ToolsetRegistry/Tests/TestAssetSandbox.h"
#include "ToolsetRegistry/ToolCallExceptionHandler.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace EnvironmentQueryToolsetTest
{
	// The shared sandbox plus a creator for the queries these tests make. Names are GUID-unique, so
	// every test can share one sandbox.
	class FAssetSandbox : public FTestAssetSandbox
	{
	public:
		FAssetSandbox() : FTestAssetSandbox(TEXT("EQSToolsetTest")) {}

		UEnvQuery* CreateQuery() const
		{
			FDirectoryPath Dir;
			Dir.Path = Folder();
			return UEnvironmentQueryToolset::CreateEnvironmentQuery(Dir, UniqueName(TEXT("EQS")));
		}
	};

	// A query as UEnvironmentQueryFactory makes it, with no editor graph until it is opened in the EQS editor.
	UEnvQuery* CreateGraphlessQuery()
	{
		UEnvironmentQueryFactory* Factory = NewObject<UEnvironmentQueryFactory>();
		const FName Name = MakeUniqueObjectName(GetTransientPackage(), UEnvQuery::StaticClass(), TEXT("EQSGraphless"));
		return Cast<UEnvQuery>(Factory->FactoryCreateNew(UEnvQuery::StaticClass(), GetTransientPackage(), Name, RF_Transient | RF_Transactional, nullptr, GWarn));
	}

	FString CaptureRaise(TFunction<void()> Call)
	{
		UE::ToolsetRegistry::FToolCallExceptionHandler ExceptionHandler;
		ExceptionHandler.CaptureErrorsIn(MoveTemp(Call));
		return ExceptionHandler.GetException();
	}
}

BEGIN_DEFINE_SPEC(FEnvironmentQueryToolsetSpec, "AIAssistant.Toolsets.AIModuleToolset.EnvironmentQueryToolset",
	EAutomationTestFlags::EditorContext
	| EAutomationTestFlags::ProductFilter
	| EAutomationTestFlags::CriticalPriority)
	TUniquePtr<EnvironmentQueryToolsetTest::FAssetSandbox> Sandbox;
END_DEFINE_SPEC(FEnvironmentQueryToolsetSpec)

void FEnvironmentQueryToolsetSpec::Define()
{
	using namespace EnvironmentQueryToolsetTest;

	BeforeAll([this]()
	{
		Sandbox = MakeUnique<FAssetSandbox>();
	});

	AfterAll([this]()
	{
		Sandbox.Reset();
	});
	using namespace UE::ToolsetRegistry;

	Describe(TEXT("Edit"), [this]()
	{
		It(TEXT("Creates a query with a root graph node and no options yet"), [this]()
		{
			UEnvQuery* Query = Sandbox->CreateQuery();
			TestNotNull(TEXT("Query created"), Query);
			TestNotNull(TEXT("Has root graph node"), UEnvironmentQueryToolset::GetRootGraphNode(Query));
			TestEqual(TEXT("No options yet"), UEnvironmentQueryToolset::GetOptionGraphNodes(Query).Num(), 0);
		});

		It(TEXT("Rejects an abstract generator class with a raised error"), [this]()
		{
			UEnvQuery* Query = Sandbox->CreateQuery();

			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([Query]() -> void
			{
				UEnvironmentQueryToolset::AddOption(Query, UEnvQueryGenerator::StaticClass());
			});
			TestTrue(TEXT("AddOption with abstract class raises 'placeable'"),
				ExceptionHandler.GetException().Contains(TEXT("placeable")));
		});

		It(TEXT("Adds an option wrapping the requested generator"), [this]()
		{
			UEnvQuery* Query = Sandbox->CreateQuery();

			UEnvironmentQueryGraphNode* Option = UEnvironmentQueryToolset::AddOption(Query, UEnvQueryGenerator_SimpleGrid::StaticClass());
			TestNotNull(TEXT("Option added"), Option);
			TestEqual(TEXT("Query has one option node"), UEnvironmentQueryToolset::GetOptionGraphNodes(Query).Num(), 1);

			UEnvQueryGenerator* Generator = UEnvironmentQueryToolset::GetGenerator(Option);
			TestTrue(TEXT("Option wraps a SimpleGrid generator"),
				Generator != nullptr && Generator->IsA(UEnvQueryGenerator_SimpleGrid::StaticClass()));

			// The built query rebuilds its Options array from the graph.
			if (TestEqual(TEXT("Built query has one option"), Query->GetOptions().Num(), 1))
			{
				TestTrue(TEXT("Built option holds the SimpleGrid generator"),
					Query->GetOptions()[0]->Generator != nullptr
					&& Query->GetOptions()[0]->Generator->IsA(UEnvQueryGenerator_SimpleGrid::StaticClass()));
			}
		});

		It(TEXT("Adds options in append order by default and prepends on index 0"), [this]()
		{
			UEnvQuery* Query = Sandbox->CreateQuery();

			UEnvironmentQueryGraphNode* First = UEnvironmentQueryToolset::AddOption(Query, UEnvQueryGenerator_SimpleGrid::StaticClass());
			UEnvironmentQueryGraphNode* Second = UEnvironmentQueryToolset::AddOption(Query, UEnvQueryGenerator_ActorsOfClass::StaticClass());
			TestEqual(TEXT("Default index appends to the end"),
				UEnvironmentQueryToolset::GetOptionGraphNodes(Query), TArray<UEnvironmentQueryGraphNode*>({ First, Second }));

			UEnvironmentQueryGraphNode* Front = UEnvironmentQueryToolset::AddOption(Query, UEnvQueryGenerator_SimpleGrid::StaticClass(), /*Index=*/0);
			TestEqual(TEXT("Index 0 prepends"),
				UEnvironmentQueryToolset::GetOptionGraphNodes(Query), TArray<UEnvironmentQueryGraphNode*>({ Front, First, Second }));
		});

		It(TEXT("Rejects an abstract test class with a raised error"), [this]()
		{
			UEnvQuery* Query = Sandbox->CreateQuery();
			UEnvironmentQueryGraphNode* Option = UEnvironmentQueryToolset::AddOption(Query, UEnvQueryGenerator_SimpleGrid::StaticClass());

			FToolCallExceptionHandler ExceptionHandler;
			ExceptionHandler.CaptureErrorsIn([Option]() -> void
			{
				UEnvironmentQueryToolset::AddTest(Option, UEnvQueryTest::StaticClass());
			});
			TestTrue(TEXT("AddTest with abstract class raises 'placeable'"),
				ExceptionHandler.GetException().Contains(TEXT("placeable")));
		});

		It(TEXT("Adds tests in order and reflects them in the built option"), [this]()
		{
			UEnvQuery* Query = Sandbox->CreateQuery();
			UEnvironmentQueryGraphNode* Option = UEnvironmentQueryToolset::AddOption(Query, UEnvQueryGenerator_SimpleGrid::StaticClass());

			// Default index (-1) must append, not prepend.
			UEnvironmentQueryGraphNode* Distance = UEnvironmentQueryToolset::AddTest(Option, UEnvQueryTest_Distance::StaticClass());
			UEnvironmentQueryGraphNode* Random = UEnvironmentQueryToolset::AddTest(Option, UEnvQueryTest_Random::StaticClass());
			TestEqual(TEXT("Default index appends"),
				UEnvironmentQueryToolset::GetTestGraphNodes(Option), TArray<UEnvironmentQueryGraphNode*>({ Distance, Random }));

			// Explicit index 0 prepends.
			UEnvironmentQueryGraphNode* FrontTest = UEnvironmentQueryToolset::AddTest(Option, UEnvQueryTest_Random::StaticClass(), /*Index=*/0);
			TestEqual(TEXT("Index 0 prepends"),
				UEnvironmentQueryToolset::GetTestGraphNodes(Option), TArray<UEnvironmentQueryGraphNode*>({ FrontTest, Distance, Random }));

			UEnvQueryOption* OptionInstance = UEnvironmentQueryToolset::GetOptionInstance(Option);
			if (OptionInstance && TestEqual(TEXT("Built option has three tests"), OptionInstance->Tests.Num(), 3))
			{
				TestEqual(TEXT("First test's TestOrder is 0"), OptionInstance->Tests[0]->TestOrder, 0);
				TestEqual(TEXT("Last test's TestOrder is 2"), OptionInstance->Tests[2]->TestOrder, 2);
			}
		});

		It(TEXT("Moves an existing test in place, preserving the test instance"), [this]()
		{
			UEnvQuery* Query = Sandbox->CreateQuery();
			UEnvironmentQueryGraphNode* Option = UEnvironmentQueryToolset::AddOption(Query, UEnvQueryGenerator_SimpleGrid::StaticClass());

			UEnvironmentQueryGraphNode* First = UEnvironmentQueryToolset::AddTest(Option, UEnvQueryTest_Distance::StaticClass());
			UEnvironmentQueryGraphNode* Second = UEnvironmentQueryToolset::AddTest(Option, UEnvQueryTest_Random::StaticClass());
			UEnvQueryTest* SecondInstance = UEnvironmentQueryToolset::GetTestInstance(Second);

			UEnvironmentQueryToolset::MoveTest(Option, Second, 0);
			TestEqual(TEXT("Second is now first"),
				UEnvironmentQueryToolset::GetTestGraphNodes(Option), TArray<UEnvironmentQueryGraphNode*>({ Second, First }));

			UEnvironmentQueryToolset::MoveTest(Option, Second, 1);
			TestEqual(TEXT("Second moved back to the end"),
				UEnvironmentQueryToolset::GetTestGraphNodes(Option), TArray<UEnvironmentQueryGraphNode*>({ First, Second }));

			TestTrue(TEXT("Moved test keeps its instance (config not lost)"),
				UEnvironmentQueryToolset::GetTestInstance(Second) == SecondInstance);
		});

		It(TEXT("Excludes a disabled test from the built option"), [this]()
		{
			UEnvQuery* Query = Sandbox->CreateQuery();
			UEnvironmentQueryGraphNode* Option = UEnvironmentQueryToolset::AddOption(Query, UEnvQueryGenerator_SimpleGrid::StaticClass());
			UEnvironmentQueryToolset::AddTest(Option, UEnvQueryTest_Distance::StaticClass());
			UEnvironmentQueryGraphNode* Random = UEnvironmentQueryToolset::AddTest(Option, UEnvQueryTest_Random::StaticClass());

			UEnvQueryOption* OptionInstance = UEnvironmentQueryToolset::GetOptionInstance(Option);
			TestTrue(TEXT("Both tests present while enabled"), OptionInstance && OptionInstance->Tests.Num() == 2);

			UEnvironmentQueryToolset::SetTestEnabled(Random, false);
			TestTrue(TEXT("Disabled test excluded from built option"), OptionInstance && OptionInstance->Tests.Num() == 1);
			// The graph node is kept even though the built option drops it.
			TestEqual(TEXT("Test node still on the option"),
				UEnvironmentQueryToolset::GetTestGraphNodes(Option).Num(), 2);
		});

		It(TEXT("Removes a test and an option"), [this]()
		{
			UEnvQuery* Query = Sandbox->CreateQuery();
			UEnvironmentQueryGraphNode* Option = UEnvironmentQueryToolset::AddOption(Query, UEnvQueryGenerator_SimpleGrid::StaticClass());
			UEnvironmentQueryGraphNode* Test = UEnvironmentQueryToolset::AddTest(Option, UEnvQueryTest_Distance::StaticClass());
			TestEqual(TEXT("One test before removal"), UEnvironmentQueryToolset::GetTestGraphNodes(Option).Num(), 1);

			UEnvironmentQueryToolset::RemoveTest(Option, Test);
			TestEqual(TEXT("No tests after removal"), UEnvironmentQueryToolset::GetTestGraphNodes(Option).Num(), 0);

			UEnvironmentQueryToolset::RemoveOption(Option);
			TestEqual(TEXT("No options after removal"), UEnvironmentQueryToolset::GetOptionGraphNodes(Query).Num(), 0);
		});
	});

	Describe(TEXT("Query without an editor graph"), [this]()
	{
		It(TEXT("Raises on reads and creates no graph"), [this]()
		{
			TStrongObjectPtr<UEnvQuery> Query(CreateGraphlessQuery());
			if (!TestTrue(TEXT("The factory makes a query without an editor graph"), Query.IsValid() && Query->EdGraph == nullptr))
			{
				return;
			}
			UEnvQuery* RawQuery = Query.Get();
			TestTrue(TEXT("GetRootGraphNode raises 'no editor graph'"),
				CaptureRaise([RawQuery]() { UEnvironmentQueryToolset::GetRootGraphNode(RawQuery); }).Contains(TEXT("has no editor graph yet")));
			TestTrue(TEXT("GetOptionGraphNodes raises 'no editor graph'"),
				CaptureRaise([RawQuery]() { UEnvironmentQueryToolset::GetOptionGraphNodes(RawQuery); }).Contains(TEXT("has no editor graph yet")));
			TestNull(TEXT("The reads create no graph"), Query->EdGraph.Get());
			TestTrue(TEXT("GetRootGraphNode raises on a null query"),
				CaptureRaise([]() { UEnvironmentQueryToolset::GetRootGraphNode(nullptr); }).Contains(TEXT("Query is null")));
			TestTrue(TEXT("GetOptionGraphNodes raises on a null query"),
				CaptureRaise([]() { UEnvironmentQueryToolset::GetOptionGraphNodes(nullptr); }).Contains(TEXT("Query is null")));
		});

		It(TEXT("Raises on reads of a graph without a root node"), [this]()
		{
			UEnvQuery* Query = Sandbox->CreateQuery();
			UEnvironmentQueryGraphNode* Root = UEnvironmentQueryToolset::GetRootGraphNode(Query);
			UEnvironmentQueryGraph* Graph = Query ? Cast<UEnvironmentQueryGraph>(Query->EdGraph) : nullptr;
			if (!TestTrue(TEXT("A created query has a graph with a root node"), Graph && Root))
			{
				return;
			}
			Graph->RemoveNode(Root);
			TestTrue(TEXT("GetRootGraphNode raises 'no root node'"),
				CaptureRaise([Query]() { UEnvironmentQueryToolset::GetRootGraphNode(Query); }).Contains(TEXT("has no root node")));
			TestTrue(TEXT("GetOptionGraphNodes raises 'no root node'"),
				CaptureRaise([Query]() { UEnvironmentQueryToolset::GetOptionGraphNodes(Query); }).Contains(TEXT("has no root node")));
			TestTrue(TEXT("AddOption raises 'no root node'"),
				CaptureRaise([Query]() { UEnvironmentQueryToolset::AddOption(Query, UEnvQueryGenerator_SimpleGrid::StaticClass()); }).Contains(TEXT("has no root node")));
		});

		It(TEXT("Raises on AddOption to a root node without an output pin"), [this]()
		{
			UEnvQuery* Query = Sandbox->CreateQuery();
			UEnvironmentQueryGraphNode* Root = UEnvironmentQueryToolset::GetRootGraphNode(Query);
			if (!TestNotNull(TEXT("A created query has a root node"), Root))
			{
				return;
			}
			for (UEdGraphPin* Pin : TArray<UEdGraphPin*>(Root->Pins))
			{
				if (Pin->Direction == EGPD_Output)
				{
					Root->RemovePin(Pin);
				}
			}
			TestTrue(TEXT("AddOption raises 'no output pin'"),
				CaptureRaise([Query]() { UEnvironmentQueryToolset::AddOption(Query, UEnvQueryGenerator_SimpleGrid::StaticClass()); }).Contains(TEXT("has no output pin")));
		});

		It(TEXT("Builds the graph on AddOption"), [this]()
		{
			TStrongObjectPtr<UEnvQuery> Query(CreateGraphlessQuery());
			UEnvironmentQueryGraphNode* Option = UEnvironmentQueryToolset::AddOption(Query.Get(), UEnvQueryGenerator_SimpleGrid::StaticClass());
			TestNotNull(TEXT("AddOption returns the option"), Option);
			TestNotNull(TEXT("AddOption built the editor graph"), Query->EdGraph.Get());
			TestNotNull(TEXT("with a root node"), UEnvironmentQueryToolset::GetRootGraphNode(Query.Get()));
			TestEqual(TEXT("The graph lists the option"), UEnvironmentQueryToolset::GetOptionGraphNodes(Query.Get()).Num(), 1);
			TestEqual(TEXT("The query has one option"), Query->GetOptions().Num(), 1);
		});

		It(TEXT("Raises on MoveOption with a null, missing or foreign option"), [this]()
		{
			UEnvQuery* Query = Sandbox->CreateQuery();
			UEnvQuery* OtherQuery = Sandbox->CreateQuery();
			UEnvironmentQueryToolset::AddOption(Query, UEnvQueryGenerator_SimpleGrid::StaticClass());
			UEnvironmentQueryGraphNode* Foreign = UEnvironmentQueryToolset::AddOption(OtherQuery, UEnvQueryGenerator_SimpleGrid::StaticClass());
			TestTrue(TEXT("MoveOption raises on a null option"),
				CaptureRaise([Query]() { UEnvironmentQueryToolset::MoveOption(Query, nullptr, 0); }).Contains(TEXT("Option is null")));
			TestTrue(TEXT("MoveOption raises on a null query"),
				CaptureRaise([Foreign]() { UEnvironmentQueryToolset::MoveOption(nullptr, Foreign, 0); }).Contains(TEXT("Query is null")));
			TestTrue(TEXT("MoveOption raises on another query's option"),
				CaptureRaise([Query, Foreign]() { UEnvironmentQueryToolset::MoveOption(Query, Foreign, 0); }).Contains(TEXT("is not an option of")));
			TStrongObjectPtr<UEnvQuery> Graphless(CreateGraphlessQuery());
			UEnvQuery* RawGraphless = Graphless.Get();
			TestTrue(TEXT("MoveOption raises on a query without an editor graph"),
				CaptureRaise([RawGraphless, Foreign]() { UEnvironmentQueryToolset::MoveOption(RawGraphless, Foreign, 0); }).Contains(TEXT("has no editor graph yet")));
		});
	});
}

#endif  // WITH_DEV_AUTOMATION_TESTS
