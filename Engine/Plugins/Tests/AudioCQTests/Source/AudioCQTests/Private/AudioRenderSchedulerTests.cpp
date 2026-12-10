// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/RandomShuffle.h"
#include "AudioRenderSchedulerTester.h"
#include "CoreMinimal.h"
#include "CQTest.h"
#include "Math/RandomStream.h"

TEST_CLASS_WITH_TAGS(AudioRenderSchedulerTests, "Audio.RenderScheduler", "[MustPass]")
{
	TUniquePtr<IAudioRenderSchedulerTester> Tester;
	TArray<int> Results;

	void AddStepRange(int Num)
	{
		// Add the steps in random order for better test coverage
		TArray<int> Range;
		for (int i = 0; i < Num; ++i)
		{
			Range.Add(i);
		}

		Algo::RandomShuffle(Range);
		for (int i : Range)
		{
			Tester->AddStep(i);
		}
	}

	BEFORE_EACH()
	{
		Tester = IAudioRenderSchedulerTester::Create();
	}

	AFTER_EACH()
	{
		Tester.Reset();
		Results.Empty();
	}

	TEST_METHOD(EmptyTest)
	{
		TestCommandBuilder.Do([this]()
			{
				Results = Tester->Run();
				ASSERT_THAT(AreEqual(Results.Num(), 0));
			});
	}

	TEST_METHOD(OneStep)
	{
		TestCommandBuilder.Do([this]()
			{
				Tester->AddStep(7);

				Results = Tester->Run();

				ASSERT_THAT(AreEqual(Results.Num(), 1));
				ASSERT_THAT(AreEqual(Results[0], 7));
			});
	}

	TEST_METHOD(TwoSteps)
	{
		TestCommandBuilder.Do([this]()
			{
				AddStepRange(2);
				Tester->AddDependency(0, 1);

				Results = Tester->Run();

				ASSERT_THAT(AreEqual(Results.Num(), 2));
				ASSERT_THAT(AreEqual(Results[0], 0));
				ASSERT_THAT(AreEqual(Results[1], 1));
			});
	}

	TEST_METHOD(UnconnectedSteps)
	{
		TestCommandBuilder.Do([this]()
			{
				AddStepRange(10);

				Results = Tester->Run();

				ASSERT_THAT(AreEqual(Results.Num(), 10));
				for (int i = 0; i < 10; ++i)
				{
					ASSERT_THAT(IsTrue(Results.Contains(i)));
				}
			});
	}

	TEST_METHOD(SinglePrereq)
	{
		TestCommandBuilder.Do([this]()
			{
				AddStepRange(10);
				for (int i = 1; i < 10; ++i)
				{
					Tester->AddDependency(0, i);
				}

				Results = Tester->Run();

				ASSERT_THAT(AreEqual(Results.Num(), 10));
				for (int i = 0; i < 10; ++i)
				{
					ASSERT_THAT(IsTrue(Results.Contains(i)));
				}
				ASSERT_THAT(AreEqual(Results[0], 0));
			});
	}

	TEST_METHOD(SinglePrereqDoubled)
	{
		TestCommandBuilder.Do([this]()
			{
				// Make sure that multiple redundant dependencies work just as well as single dependencies
				AddStepRange(10);
				for (int i = 1; i < 10; ++i)
				{
					Tester->AddDependency(0, i);
					Tester->AddDependency(0, i);
				}

				Results = Tester->Run();

				ASSERT_THAT(AreEqual(Results.Num(), 10));
				for (int i = 0; i < 10; ++i)
				{
					ASSERT_THAT(IsTrue(Results.Contains(i)));
				}
				ASSERT_THAT(AreEqual(Results[0], 0));
			});
	}

	TEST_METHOD(SinglePostreq)
	{
		TestCommandBuilder.Do([this]()
			{
				AddStepRange(10);
				for (int i = 1; i < 10; ++i)
				{
					Tester->AddDependency(i, 0);
				}

				Results = Tester->Run();

				ASSERT_THAT(AreEqual(Results.Num(), 10));
				for (int i = 0; i < 10; ++i)
				{
					ASSERT_THAT(IsTrue(Results.Contains(i)));
				}
				ASSERT_THAT(AreEqual(Results[9], 0));
			});
	}

	TEST_METHOD(BasicCylce)
	{
		TestCommandBuilder.Do([this]()
			{
				AddStepRange(3);
				Tester->AddDependency(0, 1);
				Tester->AddDependency(1, 2);
				Tester->AddDependency(2, 0);

				Results = Tester->Run();

				// Every dependency belongs to a cycle, so the contract permits any order.
				ASSERT_THAT(AreEqual(Results.Num(), 3));
				for (int Step = 0; Step < 3; ++Step)
				{
					ASSERT_THAT(IsTrue(Results.Contains(Step)));
				}
			});
	}

	TEST_METHOD(MiddleCycle)
	{
		TestCommandBuilder.Do([this]()
			{
				AddStepRange(5);
				Tester->AddDependency(0, 1);
				Tester->AddDependency(1, 2);
				Tester->AddDependency(2, 3);
				Tester->AddDependency(3, 1);
				Tester->AddDependency(1, 4);
				Tester->AddDependency(2, 4);
				Tester->AddDependency(3, 4);

				Results = Tester->Run();

				// Preserve 0 -> 1 and the inputs to 4. Step 0 can interleave with the cycle.
				ASSERT_THAT(AreEqual(Results.Num(), 5));
				for (int Step = 0; Step < 5; ++Step)
				{
					ASSERT_THAT(IsTrue(Results.Contains(Step)));
				}
				ASSERT_THAT(IsTrue(Results.Find(0) < Results.Find(1)));
				ASSERT_THAT(AreEqual(Results[4], 4));
			});
	}

	TEST_METHOD(TwoCycles)
	{
		TestCommandBuilder.Do([this]()
			{
				AddStepRange(7);
				Tester->AddDependency(0, 1);
				Tester->AddDependency(1, 2);
				Tester->AddDependency(2, 0);

				Tester->AddDependency(0, 3);
				Tester->AddDependency(1, 3);
				Tester->AddDependency(2, 3);

				Tester->AddDependency(3, 4);
				Tester->AddDependency(3, 5);
				Tester->AddDependency(3, 6);

				Tester->AddDependency(4, 5);
				Tester->AddDependency(5, 6);
				Tester->AddDependency(6, 4);

				Results = Tester->Run();

				// The noncyclic dependencies put 3 between the two groups, but do not order either cycle.
				ASSERT_THAT(AreEqual(Results.Num(), 7));
				ASSERT_THAT(AreEqual(Results[3], 3));
				for (int Step = 0; Step < 3; ++Step)
				{
					ASSERT_THAT(IsTrue(Results.Contains(Step)));
					ASSERT_THAT(IsTrue(Results.Find(Step) < 3));
					ASSERT_THAT(IsTrue(Results.Contains(Step + 4)));
					ASSERT_THAT(IsTrue(Results.Find(Step + 4) > 3));
				}
			});
	}

	TEST_METHOD(OnlyPhantomSteps)
	{
		TestCommandBuilder.Do([this]()
			{
				// In this test we register a dependency, but not the actual steps involved.
				Tester->AddDependency(0, 1);

				Results = Tester->Run();

				ASSERT_THAT(AreEqual(Results.Num(), 0));
			});
	}

	TEST_METHOD(MiddlePhantomSteps)
	{
		TestCommandBuilder.Do([this]()
			{
				AddStepRange(2);
				Tester->AddDependency(1, 2);
				Tester->AddDependency(2, 3);
				Tester->AddDependency(3, 0);

				Results = Tester->Run();

				ASSERT_THAT(AreEqual(Results.Num(), 2));
				ASSERT_THAT(AreEqual(Results[0], 1));
				ASSERT_THAT(AreEqual(Results[1], 0));
			});
	}

	TEST_METHOD(DenseGraph)
	{
		TestCommandBuilder.Do([this]()
			{
				AddStepRange(10);
				for (int i = 0; i < 10; ++i)
				{
					for (int j = i; j < 10; ++j)
					{
						Tester->AddDependency(i, j);
					}
				}

				Results = Tester->Run();

				ASSERT_THAT(AreEqual(Results.Num(), 10));
				for (int i = 0; i < 10; ++i)
				{
					ASSERT_THAT(AreEqual(Results[i], i));
				}
			});
	}

	TEST_METHOD(DenseGraphWithCycles)
	{
		TestCommandBuilder.Do([this]()
			{
				AddStepRange(10);
				for (int i = 0; i < 10; ++i)
				{
					for (int j = 0; j < 10; ++j)
					{
						Tester->AddDependency(i, j);
					}
				}

				Results = Tester->Run();

				// The order is completely arbitrary here, but we check that the scheduler managed to chew through all the cycles
				//  and schedule every step.
				ASSERT_THAT(AreEqual(Results.Num(), 10));
				for (int i = 0; i < 10; ++i)
				{
					ASSERT_THAT(IsTrue(Results.Contains(i)));
				}
			});
	}

	TEST_METHOD(RandomDependencyGraphs)
	{
		TestCommandBuilder.Do([this]()
			{
				constexpr int NumSteps = 10;
				constexpr int NumIterations = 100;
				constexpr int BaseSeed = 398401;
				for (int Iteration = 0; Iteration < NumIterations; ++Iteration)
				{
					// Each graph has its own seed so failures can be reproduced independently using the reported context.
					// Note that not all iterations will create a cycle.
					const int Seed = BaseSeed + Iteration;
					FRandomStream Random(Seed);
					Tester = IAudioRenderSchedulerTester::Create();

					TArray<int> StepOrder;
					for (int Step = 0; Step < NumSteps; ++Step)
					{
						StepOrder.Add(Step);
					}
					Algo::RandomShuffle(StepOrder, Random);
					for (int Step : StepOrder)
					{
						Tester->AddStep(Step);
					}

					// Sample 5-20 distinct directed edges without self-links.
					TArray<TPair<int, int>> Dependencies;
					for (int FirstStep = 0; FirstStep < NumSteps; ++FirstStep)
					{
						for (int SecondStep = 0; SecondStep < NumSteps; ++SecondStep)
						{
							if (FirstStep != SecondStep)
							{
								Dependencies.Emplace(FirstStep, SecondStep);
							}
						}
					}
					Algo::RandomShuffle(Dependencies, Random);
					Dependencies.SetNum(Random.RandRange(5, 20));

					bool Reachable[NumSteps][NumSteps] = {};
					for (const TPair<int, int>& Dependency : Dependencies)
					{
						Tester->AddDependency(Dependency.Key, Dependency.Value);
						Reachable[Dependency.Key][Dependency.Value] = true;
					}

					// Compute reachability in the original graph independently of the scheduler's cycle breaking.
					for (int Via = 0; Via < NumSteps; ++Via)
					{
						for (int From = 0; From < NumSteps; ++From)
						{
							for (int To = 0; To < NumSteps; ++To)
							{
								Reachable[From][To] |= Reachable[From][Via] && Reachable[Via][To];
							}
						}
					}

					// Check both the initial schedule and reuse of its cached ordering and cycle cuts.
					for (int RunIndex = 0; RunIndex < 2; ++RunIndex)
					{
						const FString Context = FString::Printf(TEXT("Seed=%d Iteration=%d Run=%d"), Seed, Iteration, RunIndex);
						Results = Tester->Run();
						ASSERT_THAT(AreEqual(Results.Num(), NumSteps, Context));

						TArray<int> Positions;
						Positions.Init(INDEX_NONE, NumSteps);
						for (int Position = 0; Position < Results.Num(); ++Position)
						{
							const int Step = Results[Position];
							ASSERT_THAT(IsTrue(Step >= 0 && Step < NumSteps, Context));
							ASSERT_THAT(AreEqual(Positions[Step], INDEX_NONE, Context));
							Positions[Step] = Position;
						}

						for (const TPair<int, int>& Dependency : Dependencies)
						{
							const int FirstStep = Dependency.Key;
							const int SecondStep = Dependency.Value;
							const bool bRespected = Positions[FirstStep] < Positions[SecondStep];
							// X -> Y belongs to a cycle exactly when there is a path from Y back to X.
							const bool bBelongsToCycle = Reachable[SecondStep][FirstStep];
							ASSERT_THAT(IsTrue(bRespected || bBelongsToCycle,
								FString::Printf(TEXT("%s: Noncyclic dependency %d -> %d violated (positions %d, %d)"),
									*Context, FirstStep, SecondStep, Positions[FirstStep], Positions[SecondStep])));
						}
					}
				}
			});
	}

	TEST_METHOD(TwoCyclesRepeated)
	{
		TestCommandBuilder.Do([this]()
			{
				// 0-1-2 form a cycle, then 3, then 4-5-6 in a cycle
				AddStepRange(7);
				Tester->AddDependency(0, 1);
				Tester->AddDependency(1, 2);
				Tester->AddDependency(2, 0);

				Tester->AddDependency(0, 3);
				Tester->AddDependency(1, 3);
				Tester->AddDependency(2, 3);

				Tester->AddDependency(3, 4);
				Tester->AddDependency(3, 5);
				Tester->AddDependency(3, 6);

				Tester->AddDependency(4, 5);
				Tester->AddDependency(5, 6);
				Tester->AddDependency(6, 4);

				// Reusing the cached schedule must obey the same contract, not a particular total order.
				for (int RunIndex = 0; RunIndex < 2; ++RunIndex)
				{
					Results = Tester->Run();
					ASSERT_THAT(AreEqual(Results.Num(), 7));
					ASSERT_THAT(AreEqual(Results[3], 3));
					for (int Step = 0; Step < 3; ++Step)
					{
						ASSERT_THAT(IsTrue(Results.Contains(Step)));
						ASSERT_THAT(IsTrue(Results.Find(Step) < 3));
						ASSERT_THAT(IsTrue(Results.Contains(Step + 4)));
						ASSERT_THAT(IsTrue(Results.Find(Step + 4) > 3));
					}
				}

				// Now rearrange a bit and check that the results update correctly.
				Tester->RemoveDependency(3, 4);
				Tester->RemoveDependency(4, 5);
				Tester->RemoveDependency(6, 4);
				Tester->AddDependency(4, 0);
				Tester->AddDependency(4, 1);
				Tester->AddDependency(4, 2);

				Results = Tester->Run();

				ASSERT_THAT(AreEqual(Results.Num(), 7));
				ASSERT_THAT(AreEqual(Results[0], 4));
				for (int Step = 0; Step < 3; ++Step)
				{
					ASSERT_THAT(IsTrue(Results.Contains(Step)));
				}
				ASSERT_THAT(AreEqual(Results[4], 3));
				ASSERT_THAT(AreEqual(Results[5], 5));
				ASSERT_THAT(AreEqual(Results[6], 6));
			});
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS