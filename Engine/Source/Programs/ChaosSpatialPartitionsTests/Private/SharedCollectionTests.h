// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "ChaosTestHarness.h"

#include "ChaosSpatialPartitions/SpatialHandle.h"

#include "TestVisitors.h"
#include "ObjectData.h"
#include "SharedHelpers.h"
#include "catch2/generators/catch_generators_range.hpp"

namespace Chaos::SpatialPartition
{
	inline void BuildObjectList(TArray<FObjectData>& Objects, const int32 ObjectCount, const TArray<FSpatialClassification>& Classifications, const FVec3& AabbSize = FVec3(1))
	{
		const int32 ClassificationCount = Classifications.Num();
		REQUIRE(ClassificationCount != 0);
		for (int32 I = 0; I < ObjectCount; ++I)
		{
			FObjectData Object
			{
				.Aabb = BuildAabbCenterExtents(FVec3(I, 0, 0), AabbSize),
				.UserData = I,
				.Classification = Classifications[I % ClassificationCount],
			};
			Objects.Emplace(Object);
		}
	}


	inline void BuildExpectedResults(const TArray<FObjectData>& Objects, const int32 IndexToSkip, TArray<FUserDataType>& OutResults)
	{
		for (int32 I = 0; I < Objects.Num(); ++I)
		{
			if (I != IndexToSkip)
			{
				OutResults.Add(Objects[I].UserData);
			}
		}
	}

	inline void BuildExpectedResults(const TArray<FObjectData>& Objects, const ESpatialCategory CategoryToInclude, TArray<FUserDataType>& OutResults)
	{
		for (const FObjectData& Object : Objects)
		{
			if (Object.Classification.GetCategory() == CategoryToInclude)
			{
				OutResults.Add(Object.UserData);
			}
		}
	}

	inline void AddUserData(const TArray<FObjectData>& Objects, const ESpatialCategoryMask CategoriesToInclude, const int32 IndexToSkip, TArray<FUserDataType>& OutResults)
	{
		for (int32 I = 0; I < Objects.Num(); ++I)
		{
			if (I != IndexToSkip && EnumHasAnyFlags(CategoriesToInclude, ToCategoryMask(Objects[I].Classification.GetCategory())))
			{
				OutResults.Add(Objects[I].UserData);
			}
		}
	}

	inline void AddUserData(const TArray<FObjectData>& Objects, const ESpatialCategoryMask CategoriesToInclude, TArray<FUserDataType>& OutResults)
	{
		AddUserData(Objects, CategoriesToInclude, INDEX_NONE, OutResults);
	}

	inline void BuildExpectedResults(const TArray<FObjectData>& Objects, const ESpatialCategoryMask CategoriesToInclude, const int32 IndexToSkip, TArray<FUserDataType>& OutResults)
	{
		AddUserData(Objects, CategoriesToInclude, IndexToSkip, OutResults);
	}

	inline void BuildExpectedResults(const TArray<FObjectData>& Objects, const ESpatialCategoryMask CategoriesToInclude, TArray<FUserDataType>& OutResults)
	{
		BuildExpectedResults(Objects, CategoriesToInclude, INDEX_NONE, OutResults);
	}

	inline TArray<FSpatialClassification> GetClassifications()
	{
		const TArray<FSpatialClassification> Result
		{
			FSpatialClassification(ESpatialCategory::Static),
			FSpatialClassification(ESpatialCategory::Kinematic),
			FSpatialClassification(ESpatialCategory::Dynamic),
		};
		return Result;
	}

	inline const TArray<ESpatialCategoryMask> GetTestMasks()
	{
		const TArray<ESpatialCategoryMask> Result
		{
			ESpatialCategoryMask::Static,
			ESpatialCategoryMask::Kinematic,
			ESpatialCategoryMask::Dynamic,
			ESpatialCategoryMask::All
		};
		return Result;
	}

	inline int32 GenerateCategoryIndex(const TArray<FSpatialClassification>& Classifications)
	{
		const int ClassificationCount = Classifications.Num();
		REQUIRE(ClassificationCount != 0);
		const int32 CategoryIndex = GENERATE_COPY(Catch::Generators::range(0, ClassificationCount));
		return CategoryIndex;
	}

	inline int32 GenerateCategoryOffset(const TArray<FSpatialClassification>& Classifications)
	{
		const int ClassificationCount = Classifications.Num();
		REQUIRE(ClassificationCount != 0);
		return GENERATE_COPY(Catch::Generators::range(1, ClassificationCount));
	}

	inline std::ostream& operator<<(std::ostream& Stream, const ESpatialCategory Category)
	{
		Stream << ToString(Category);
		return Stream;
	}

	// This provides `tostring` functionality for catch2 when the test fails.
	inline std::ostream& operator<<(std::ostream& Stream, const ESpatialCategoryMask Mask)
	{
		Stream << ToString(Mask);
		return Stream;
	}

	template <typename SpatialPartitionType, typename SpatialPartitionCreationFunction>
	struct TPerfContext
	{
		TArray<FObjectData> Objects;
		TUniquePtr<SpatialPartitionType> SpatialPartition;

		void Setup(SpatialPartitionCreationFunction CreationFn, const TArray<FSpatialClassification>& Classifications, int32 ObjectCount)
		{
			BuildObjectList(Objects, ObjectCount, Classifications);
			SpatialPartition.Reset(CreationFn());
		}

		static void Setup(TArray<TPerfContext>& OutContexts, SpatialPartitionCreationFunction CreationFn, const int32 ContextsCount, const TArray<FSpatialClassification>& Classifications, const int32 ObjectCount)
		{
			OutContexts.SetNum(ContextsCount);
			for (int32 I = 0; I < ContextsCount; ++I)
			{
				OutContexts[I].Setup(CreationFn, Classifications, ObjectCount);
			}
		}

		static void BuildAllSpatialPartitions(TArray<TPerfContext>& Contexts)
		{
			for (TPerfContext& Context : Contexts)
			{
				BuildFromObjects(*Context.SpatialPartition, Context.Objects);
			}
		}
	};

	template <typename SpatialPartitionType>
	void TestCollectionBasicBuild(SpatialPartitionType& SpatialPartition, const TArray<FSpatialClassification> Classifications = GetClassifications(), const TArray<ESpatialCategoryMask> MasksToTest = GetTestMasks())
	{
		// Setup with one object in each category
		TArray<FObjectData> Objects;
		BuildObjectList(Objects, Classifications.Num(), Classifications);
		BuildFromObjects(SpatialPartition, Objects);

		for (ESpatialCategoryMask Mask : MasksToTest)
		{
			CAPTURE(Mask);
			TArray<FUserDataType> ExpectedResults;
			BuildExpectedResults(Objects, Mask, ExpectedResults);

			{
				INFO("Overlap");
				FOverlapQueryData QueryData(FAABB3(FVec3(0), FVec3(3)));
				FTestOverlapCollectorVisitor Visitor;
				SpatialPartition.Overlap(QueryData, Visitor, Mask);
				CHECK(Visitor.Results == ExpectedResults);
			}
			{
				INFO("Raycast");
				FRaycastQueryData QueryData
				{
					.Start = FVec3(-1, 0.5f, 0.5f),
					.Direction = FVec3(1, 0, 0),
					.Length = 20,
				};
				FTestRaycastCollectorVisitor Visitor;
				SpatialPartition.Raycast(QueryData, Visitor, Mask);
				CHECK(Visitor.Results == ExpectedResults);
			}
			{
				INFO("Sweep");
				FSweepQueryData QueryData
				{
					.Start = FVec3(-1, 0.5f, 0.5f),
					.Direction = FVec3(1, 0, 0),
					.HalfExtents = FVec3(1),
					.Length = 20,
				};
				FTestSweepCollectorVisitor Visitor;
				SpatialPartition.Sweep(QueryData, Visitor, Mask);
				CHECK(Visitor.Results == ExpectedResults);
			}
		}
	}

	template <typename SpatialPartitionType>
	void TestCollectionBasicInsert(SpatialPartitionType& SpatialPartition, const TArray<FSpatialClassification> Classifications = GetClassifications(), const TArray<ESpatialCategoryMask> MasksToTest = GetTestMasks())
	{
		const FVec3 AabbSize(1);

		// Setup 1 object of each category inside the collection
		TArray<FObjectData> Objects;
		BuildObjectList(Objects, Classifications.Num(), Classifications, AabbSize);
		BuildFromObjects(SpatialPartition, Objects);

		// Test adding one new object for each category
		const int32 CategoryIndex = GenerateCategoryIndex(Classifications);
		CAPTURE(Classifications[CategoryIndex]);
		const int32 TestIndex = Objects.Emplace(FObjectData{ .Aabb = BuildAabbCenterExtents(FVec3(3, 0, 0), AabbSize), .UserData = Classifications.Num() + 1, .Classification = Classifications[CategoryIndex] });
		InsertObject(SpatialPartition, Objects[TestIndex]);

		for (ESpatialCategoryMask Mask : MasksToTest)
		{
			CAPTURE(Mask);
			TArray<FUserDataType> ExpectedResults;
			BuildExpectedResults(Objects, Mask, ExpectedResults);

			{
				INFO("Overlap");
				FOverlapQueryData QueryData(FAABB3(FVec3(0), FVec3(4)));
				FTestOverlapCollectorVisitor Visitor;
				SpatialPartition.Overlap(QueryData, Visitor, Mask);
				CHECK(Visitor.Results == ExpectedResults);
			}
			{
				INFO("Raycast");
				FRaycastQueryData QueryData
				{
					.Start = FVec3(-1, 0.5f, 0.5f),
					.Direction = FVec3(1, 0, 0),
					.Length = 20,
				};
				FTestRaycastCollectorVisitor Visitor;
				SpatialPartition.Raycast(QueryData, Visitor, Mask);
				CHECK(Visitor.Results == ExpectedResults);
			}
			{
				INFO("Sweep");
				FSweepQueryData QueryData
				{
					.Start = FVec3(-1, 0.5f, 0.5f),
					.Direction = FVec3(1, 0, 0),
					.HalfExtents = FVec3(1),
					.Length = 20,
				};
				FTestSweepCollectorVisitor Visitor;
				SpatialPartition.Sweep(QueryData, Visitor, Mask);
				CHECK(Visitor.Results == ExpectedResults);
			}
		}
	}

	template <typename SpatialPartitionType>
	void TestCollectionBasicUpdateSameCategory(SpatialPartitionType& SpatialPartition, const TArray<FSpatialClassification> Classifications = GetClassifications(), const TArray<ESpatialCategoryMask> MasksToTest = GetTestMasks())
	{
		const FVec3 UpdateOffset(0, 5, 0);

		// Setup 2 objects of each category inside the collection
		TArray<FObjectData> Objects;
		BuildObjectList(Objects, Classifications.Num() * 2, Classifications);
		BuildFromObjects(SpatialPartition, Objects);

		// Update one object by moving its aabb.
		const int32 IndexToUpdate = GenerateCategoryIndex(Classifications);
		CAPTURE(Objects[IndexToUpdate].Classification.GetCategory());
		Objects[IndexToUpdate].Aabb.MoveByVector(UpdateOffset);
		UpdateObject(SpatialPartition, Objects[IndexToUpdate]);

		for (ESpatialCategoryMask Mask : MasksToTest)
		{
			CAPTURE(Mask);
			TArray<FUserDataType> ExpectedResults0;
			BuildExpectedResults(Objects, Mask, IndexToUpdate, ExpectedResults0);
			TArray<FUserDataType> ExpectedResults1;
			if (EnumHasAnyFlags(Mask, ToCategoryMask(Objects[IndexToUpdate].Classification.GetCategory())))
			{
				ExpectedResults1.Add(Objects[IndexToUpdate].UserData);
			}

			{
				INFO("Overlap");
				FOverlapQueryData QueryData(FAABB3(FVec3(0), FVec3(6, 1, 1)));
				{
					INFO("Old Location");
					FTestOverlapCollectorVisitor Visitor;
					SpatialPartition.Overlap(QueryData, Visitor, Mask);
					CHECK(Visitor.Results == ExpectedResults0);
				}
				{
					INFO("New Location");
					FTestOverlapCollectorVisitor Visitor;
					QueryData.Aabb.MoveByVector(UpdateOffset);
					SpatialPartition.Overlap(QueryData, Visitor, Mask);
					CHECK(Visitor.Results == ExpectedResults1);
				}
			}
			{
				INFO("Raycast");
				FRaycastQueryData QueryData
				{
					.Start = FVec3(-1, 0.5f, 0.5f),
					.Direction = FVec3(1, 0, 0),
					.Length = 20,
				};
				
				{
					INFO("Old Location");
					FTestRaycastCollectorVisitor Visitor;
					SpatialPartition.Raycast(QueryData, Visitor, Mask);
					CHECK(Visitor.Results == ExpectedResults0);
				}
				{
					INFO("New Location");
					FTestRaycastCollectorVisitor Visitor;
					QueryData.Start += UpdateOffset;
					SpatialPartition.Raycast(QueryData, Visitor, Mask);
					CHECK(Visitor.Results == ExpectedResults1);
				}
			}
			{
				INFO("Sweep");
				FSweepQueryData QueryData
				{
					.Start = FVec3(-1, 0.5f, 0.5f),
					.Direction = FVec3(1, 0, 0),
					.HalfExtents = FVec3(1),
					.Length = 20,
				};
				{
					INFO("Old Location");
					FTestSweepCollectorVisitor Visitor;
					SpatialPartition.Sweep(QueryData, Visitor, Mask);
					CHECK(Visitor.Results == ExpectedResults0);
				}
				{
					INFO("New Location");
					FTestSweepCollectorVisitor Visitor;
					QueryData.Start += UpdateOffset;
					SpatialPartition.Sweep(QueryData, Visitor, Mask);
					CHECK(Visitor.Results == ExpectedResults1);
				}
			}
		}
	}

	template <typename SpatialPartitionType>
	void TestCollectionBasicUpdateDifferentCategory(SpatialPartitionType& SpatialPartition, const TArray<FSpatialClassification> Classifications = GetClassifications())
	{
		// This test doesn't work if there's only one classification
		check(Classifications.Num() > 1);

		const FVec3 AabbSize(1);

		// Setup one object in one category
		const int32 ClassificationIndex = GenerateCategoryIndex(Classifications);
		const int32 NewClassificationOffset = GenerateCategoryOffset(Classifications);
		const int32 NewClassificationIndex = (ClassificationIndex + NewClassificationOffset) % Classifications.Num();
		CAPTURE(Classifications[ClassificationIndex]);
		CAPTURE(Classifications[NewClassificationIndex]);
		FObjectData Object{ .Aabb = BuildAabbCenterExtents(FVec3(0), AabbSize), .UserData = 0, .Classification = Classifications[ClassificationIndex] };
		InsertObject(SpatialPartition, Object);

		// Change the classification to one of the other categories and verify the results.
		Object.Classification = Classifications[NewClassificationIndex];
		UpdateObject(SpatialPartition, Object);

		const TArray<FUserDataType> ExpectedResults{ Object.UserData };

		{
			INFO("Overlap");
			FTestOverlapCollectorVisitor Visitor;
			FOverlapQueryData QueryData(FAABB3(FVec3(0), FVec3(6, 1, 1)));
			SpatialPartition.Overlap(QueryData, Visitor, ESpatialCategoryMask::All);
			CHECK(Visitor.Results == ExpectedResults);
		}
		{
			INFO("Raycast");
			FTestRaycastCollectorVisitor Visitor;
			FRaycastQueryData QueryData
			{
				.Start = FVec3(-1, 0.5f, 0.5f),
				.Direction = FVec3(1, 0, 0),
				.Length = 20,
			};
			SpatialPartition.Raycast(QueryData, Visitor, ESpatialCategoryMask::All);
			CHECK(Visitor.Results == ExpectedResults);
		}
		{
			INFO("Sweep All");
			FTestSweepCollectorVisitor Visitor;
			FSweepQueryData QueryData
			{
				.Start = FVec3(-1, 0.5f, 0.5f),
				.Direction = FVec3(1, 0, 0),
				.HalfExtents = FVec3(1),
				.Length = 20,
			};
			SpatialPartition.Sweep(QueryData, Visitor, ESpatialCategoryMask::All);
			CHECK(Visitor.Results == ExpectedResults);
		}
	}

	template <typename SpatialPartitionType>
	void TestCollectionBasicRemove(SpatialPartitionType& SpatialPartition, const TArray<FSpatialClassification> Classifications = GetClassifications(), const TArray<ESpatialCategoryMask> MasksToTest = GetTestMasks())
	{
		// Setup two objects of each category inside the collection.
		TArray<FObjectData> Objects;
		BuildObjectList(Objects, Classifications.Num() * 2, Classifications);
		BuildFromObjects(SpatialPartition, Objects);

		// Run a test where one object is removed (try each category).
		const int32 IndexToRemove = GenerateCategoryIndex(Classifications);
		CAPTURE(Objects[IndexToRemove].Classification.GetCategory());
		RemoveObject(SpatialPartition, Objects[IndexToRemove]);

		for (ESpatialCategoryMask Mask : MasksToTest)
		{
			CAPTURE(Mask);
			TArray<FUserDataType> ExpectedResults;
			BuildExpectedResults(Objects, Mask, IndexToRemove, ExpectedResults);

			{
				INFO("Overlap");
				FOverlapQueryData QueryData(FAABB3(FVec3(0), FVec3(6)));
				FTestOverlapCollectorVisitor Visitor;
				SpatialPartition.Overlap(QueryData, Visitor, Mask);
				CHECK(Visitor.Results == ExpectedResults);
			}
			{
				INFO("Raycast");
				FRaycastQueryData QueryData
				{
					.Start = FVec3(-1, 0.5f, 0.5f),
					.Direction = FVec3(1, 0, 0),
					.Length = 20,
				};
				FTestRaycastCollectorVisitor Visitor;
				SpatialPartition.Raycast(QueryData, Visitor, Mask);
				CHECK(Visitor.Results == ExpectedResults);
			}
			{
				INFO("Sweep");
				FSweepQueryData QueryData
				{
					.Start = FVec3(-1, 0.5f, 0.5f),
					.Direction = FVec3(1, 0, 0),
					.HalfExtents = FVec3(1),
					.Length = 20,
				};
				FTestSweepCollectorVisitor Visitor;
				SpatialPartition.Sweep(QueryData, Visitor, Mask);
				CHECK(Visitor.Results == ExpectedResults);
			}
		}
	}

	template <typename SpatialPartitionType>
	void TestCollectionBasicSelfQuery(SpatialPartitionType& SpatialPartition, const TArray<FSpatialClassification> Classifications = GetClassifications())
	{
		// TODO: Need to figure out how to test the "all" category mask. 
		// This is typically only really used for dynamic though so for now this test is reasonable.

		using FPair = FTestSelfQueryCollectorVisitor::FPair;
		// Setup two objects of each category inside the collection.
		TArray<FObjectData> Objects;
		BuildObjectList(Objects, Classifications.Num(), Classifications);
		BuildFromObjects(SpatialPartition, Objects);

		// Should be no results to start
		for (const FSpatialClassification& Classification : Classifications)
		{
			FTestSelfQueryCollectorVisitor Visitor;
			SpatialPartition.SelfQuery(Visitor, ToCategoryMask(Classification.GetCategory()));
			CHECK(Visitor.Results.IsEmpty());
		}

		const int32 ObjectCategoryIndex = GenerateCategoryIndex(Classifications);
		const int32 TestIndex = Objects.Emplace(FObjectData{ .Aabb = FAABB3(FVec3(0, 0, 0), FVec3(3, 1, 1)), .UserData = 3, .Classification = Classifications[ObjectCategoryIndex] });
		FObjectData& TestObject = Objects[TestIndex];
		InsertObject(SpatialPartition, TestObject);

		// Now we expect results only in the category we added
		for (int32 I = 0; I < Classifications.Num(); ++I)
		{
			FTestSelfQueryCollectorVisitor Visitor;
			SpatialPartition.SelfQuery(Visitor, ToCategoryMask(Classifications[I].GetCategory()));
			if (I == ObjectCategoryIndex)
			{
				const TArray<FPair> Expected{ FPair {Objects[ObjectCategoryIndex].UserData, TestObject.UserData} };
				CHECK(Visitor.Results == Expected);
			}
			else
			{
				CHECK(Visitor.Results.IsEmpty());
			}
		}

		// Now update the object so it isn't overlapping anything
		TestObject.Aabb.MoveByVector(FVec3(0, 5, 0));
		UpdateObject(SpatialPartition, TestObject);
		for (const FSpatialClassification& Classification : Classifications)
		{
			FTestSelfQueryCollectorVisitor Visitor;
			SpatialPartition.SelfQuery(Visitor, ToCategoryMask(Classification.GetCategory()));
			CHECK(Visitor.Results.IsEmpty());
		}

		// Move back, we should get results again
		TestObject.Aabb.MoveByVector(FVec3(0, -5, 0));
		UpdateObject(SpatialPartition, TestObject);
		for (int32 I = 0; I < Classifications.Num(); ++I)
		{
			FTestSelfQueryCollectorVisitor Visitor;
			SpatialPartition.SelfQuery(Visitor, ToCategoryMask(Classifications[I].GetCategory()));
			if (I == ObjectCategoryIndex)
			{
				const TArray<FPair> Expected{ FPair {Objects[ObjectCategoryIndex].UserData, TestObject.UserData} };
				CHECK(Visitor.Results == Expected);
			}
			else
			{
				CHECK(Visitor.Results.IsEmpty());
			}
		}

		// Remove the object so we should have no results
		RemoveObject(SpatialPartition, TestObject);
		for (const FSpatialClassification& Classification : Classifications)
		{
			FTestSelfQueryCollectorVisitor Visitor;
			SpatialPartition.SelfQuery(Visitor, ToCategoryMask(Classification.GetCategory()));
			CHECK(Visitor.Results.IsEmpty());
		}
	}

	template <typename SpatialPartitionType, typename SpatialPartitionCreationFunction>
	void TestCollectionBasicInsertPerf(SpatialPartitionCreationFunction CreationFn, const TArray<FSpatialClassification> Classifications = GetClassifications(), const int32 ObjectsPerClassification = 1000)
	{
		using FPerfContext = TPerfContext<SpatialPartitionType, SpatialPartitionCreationFunction>;
		const int32 ObjectCount = Classifications.Num() * ObjectsPerClassification;

		BENCHMARK_ADVANCED("Insert")(Catch::Benchmark::Chronometer meter)
		{
			TArray<FPerfContext> Contexts;
			FPerfContext::Setup(Contexts, CreationFn, meter.runs(), Classifications, ObjectCount);

			meter.measure([&Contexts](int I)
			{
				FPerfContext& Context = Contexts[I];
				for (FObjectData& Object : Context.Objects)
				{
					InsertObject(*Context.SpatialPartition, Object);
				}
			});
		};
	}

	template <typename SpatialPartitionType, typename SpatialPartitionCreationFunction>
	void TestCollectionBasicUpdatePerf(SpatialPartitionCreationFunction CreationFn, const TArray<FSpatialClassification> Classifications = GetClassifications(), const int32 ObjectsPerClassification = 1000)
	{
		using FPerfContext = TPerfContext<SpatialPartitionType, SpatialPartitionCreationFunction>;
		const int32 ObjectCount = Classifications.Num() * ObjectsPerClassification;

		BENCHMARK_ADVANCED("Update")(Catch::Benchmark::Chronometer meter)
		{
			TArray<FPerfContext> Contexts;
			FPerfContext::Setup(Contexts, CreationFn, meter.runs(), Classifications, ObjectCount);
			FPerfContext::BuildAllSpatialPartitions(Contexts);
			for (FPerfContext& Context : Contexts)
			{
				for (FObjectData& Obj : Context.Objects)
				{
					Obj.Aabb.MoveByVector(FVec3(0, 10, 0));
				}
			}

			meter.measure([&Contexts](int I)
			{
				FPerfContext& Context = Contexts[I];
				for (FObjectData& Object : Context.Objects)
				{
					UpdateObject(*Context.SpatialPartition, Object);
				}
			});
		};
	}

	template <typename SpatialPartitionType, typename SpatialPartitionCreationFunction>
	void TestCollectionBasicRemovePerf(SpatialPartitionCreationFunction CreationFn, const TArray<FSpatialClassification> Classifications = GetClassifications(), const int32 ObjectsPerClassification = 1000)
	{
		using FPerfContext = TPerfContext<SpatialPartitionType, SpatialPartitionCreationFunction>;
		const int32 ObjectCount = Classifications.Num() * ObjectsPerClassification;

		BENCHMARK_ADVANCED("Remove - Dirty")(Catch::Benchmark::Chronometer meter)
		{
			TArray<FPerfContext> Contexts;
			FPerfContext::Setup(Contexts, CreationFn, meter.runs(), Classifications, ObjectCount);
			FPerfContext::BuildAllSpatialPartitions(Contexts);

			meter.measure([&Contexts](int I)
			{
				FPerfContext& Context = Contexts[I];
				for (FObjectData& Object : Context.Objects)
				{
					RemoveObject(*Context.SpatialPartition, Object);
				}
			});
		};
		BENCHMARK_ADVANCED("Remove - Pristine")(Catch::Benchmark::Chronometer meter)
		{
			TArray<FPerfContext> Contexts;
			FPerfContext::Setup(Contexts, CreationFn, meter.runs(), Classifications, ObjectCount);
			FPerfContext::BuildAllSpatialPartitions(Contexts);

			// Force all spatial partitions to be in a pristine state
			for (FPerfContext& Context : Contexts)
			{
				Rebuild(*Context.SpatialPartition);
			}

			meter.measure([&Contexts](int I)
			{
				FPerfContext& Context = Contexts[I];
				for (FObjectData& Object : Context.Objects)
				{
					RemoveObject(*Context.SpatialPartition, Object);
				}
			});
		};
	}

	template <typename SpatialPartitionType, typename SpatialPartitionCreationFunction>
	void TestCollectionBasicRemovePerfWithSplitClassifications(SpatialPartitionCreationFunction CreationFn, const int32 ObjectsPerClassification = 1000)
	{
		SECTION("Dynamic Only")
		{
			const TArray<FSpatialClassification> Classifications
			{
				FSpatialClassification(ESpatialCategory::Dynamic),
			};
			TestCollectionBasicRemovePerf<SpatialPartitionType>(CreationFn, Classifications, ObjectsPerClassification);
		}
		SECTION("Static Only")
		{

			const TArray<FSpatialClassification> Classifications
			{
				FSpatialClassification(ESpatialCategory::Static),
			};
			TestCollectionBasicRemovePerf<SpatialPartitionType>(CreationFn, Classifications, ObjectsPerClassification);
		}
		SECTION("Mixed")
		{
			// Only test dynamic + static since kinematic is grouped with static now. This would give a false bias since it'd effectively double dynamic's size.
			const TArray<FSpatialClassification> Classifications
			{
				FSpatialClassification(ESpatialCategory::Dynamic),
				FSpatialClassification(ESpatialCategory::Static),
			};
			TestCollectionBasicRemovePerf<SpatialPartitionType>(CreationFn, Classifications, ObjectsPerClassification);
		}
	}

	template <typename SpatialPartitionType, typename SpatialPartitionCreationFunction>
	void TestCollectionBasicRebuildPerf(SpatialPartitionCreationFunction CreationFn, const TArray<FSpatialClassification> Classifications = GetClassifications(), const int32 ObjectsPerClassification = 1000)
	{
		using FPerfContext = TPerfContext<SpatialPartitionType, SpatialPartitionCreationFunction>;
		const int32 ObjectCount = Classifications.Num() * ObjectsPerClassification;

		BENCHMARK_ADVANCED("Rebuild")(Catch::Benchmark::Chronometer meter)
		{
			TArray<FPerfContext> Contexts;
			FPerfContext::Setup(Contexts, CreationFn, meter.runs(), Classifications, ObjectCount);
			FPerfContext::BuildAllSpatialPartitions(Contexts);

			meter.measure([&Contexts](int I)
			{
				Rebuild(*Contexts[I].SpatialPartition);
			});
		};
	}

	template <typename SpatialPartitionType>
	void TestCollectionBasicOverlapPerf(SpatialPartitionType& SpatialPartition, const TArray<FSpatialClassification> Classifications = GetClassifications(), const int32 ObjectsPerClassification = 1000)
	{
		const int32 ObjectCount = Classifications.Num() * ObjectsPerClassification;
		TArray<FObjectData> Objects;
		BuildObjectList(Objects, ObjectCount, Classifications);
		BuildFromObjects(SpatialPartition, Objects);

		// Move everything, causing the spatial partition to be in a dirty state
		for (FObjectData& Obj : Objects)
		{
			Obj.Aabb.MoveByVector(FVec3(0, 100, 0));
			UpdateObject(SpatialPartition, Obj);
		}
		BENCHMARK("Overlaps - Dirty")
		{
			for (const FObjectData& Obj : Objects)
			{
				const FOverlapQueryData QueryData(Obj.Aabb);
				FTestOverlapAccumulatorVisitor Visitor;
				SpatialPartition.Overlap(QueryData, Visitor);
			}
		};

		// Now do a clean rebuild such that we're in the best state possible
		Rebuild(SpatialPartition);
		BENCHMARK("Overlaps - Pristine")
		{
			for (const FObjectData& Obj : Objects)
			{
				const FOverlapQueryData QueryData(Obj.Aabb);
				FTestOverlapAccumulatorVisitor Visitor;
				SpatialPartition.Overlap(QueryData, Visitor);
			}
		};
	}

	template <typename CollectionType>
	void TestCollectionInfiniteBounds(CollectionType& Collection)
	{
		// Puts an object with infinite bounds next to a finite one: expects queries to find it everywhere after an insert or an update, and nowhere after a remove, before and after a rebuild.
		const TArray<FSpatialClassification> Classifications = GetClassifications();
		const FAABB3 FiniteAabb = BuildAabbCenterExtents(FVec3(0), FVec3(1));
		const FAABB3 FarAabb = BuildAabbCenterExtents(FVec3(1000), FVec3(1));
		const FUserDataType InfiniteUserData = 0;
		const FUserDataType FiniteUserData = 1;
		const TArray<FUserDataType> InfiniteResults{ InfiniteUserData };
		const TArray<FUserDataType> FiniteResults{ FiniteUserData };
		const TArray<FUserDataType> BothResults{ InfiniteUserData, FiniteUserData };

		const int32 CategoryIndex = GenerateCategoryIndex(Classifications);
		const bool bRebuildBefore = GENERATE(false, true);
		CAPTURE(CategoryIndex, bRebuildBefore);

		FObjectData InfiniteObject{ .Aabb = MakeInfiniteAabb(), .UserData = InfiniteUserData, .Classification = Classifications[CategoryIndex] };
		FObjectData FiniteObject{ .Aabb = FiniteAabb, .UserData = FiniteUserData, .Classification = Classifications[CategoryIndex] };
		InsertObject(Collection, InfiniteObject);
		InsertObject(Collection, FiniteObject);
		if (bRebuildBefore)
		{
			Rebuild(Collection);
		}

		SECTION("Insert")
		{
			// Validate both objects are found near the finite object and only the infinite one far away
			CHECK(CollectOverlaps(Collection, FiniteAabb, ESpatialCategoryMask::All) == BothResults);
			CHECK(CollectOverlaps(Collection, FarAabb, ESpatialCategoryMask::All) == InfiniteResults);

			// Rebuild and validate the same results
			Rebuild(Collection);
			CHECK(CollectOverlaps(Collection, FiniteAabb, ESpatialCategoryMask::All) == BothResults);
			CHECK(CollectOverlaps(Collection, FarAabb, ESpatialCategoryMask::All) == InfiniteResults);
		}
		SECTION("Update")
		{
			// Update the infinite object without changing it and validate both objects are found near the finite object and only the infinite one far away
			UpdateObject(Collection, InfiniteObject);
			CHECK(CollectOverlaps(Collection, FiniteAabb, ESpatialCategoryMask::All) == BothResults);
			CHECK(CollectOverlaps(Collection, FarAabb, ESpatialCategoryMask::All) == InfiniteResults);

			// Rebuild and validate the same results
			Rebuild(Collection);
			CHECK(CollectOverlaps(Collection, FiniteAabb, ESpatialCategoryMask::All) == BothResults);
			CHECK(CollectOverlaps(Collection, FarAabb, ESpatialCategoryMask::All) == InfiniteResults);
		}
		SECTION("Remove")
		{
			// Remove the infinite object and validate only the finite one is left
			RemoveObject(Collection, InfiniteObject);
			CHECK(CollectOverlaps(Collection, FiniteAabb, ESpatialCategoryMask::All) == FiniteResults);
			CHECK(CollectOverlaps(Collection, FarAabb, ESpatialCategoryMask::All).IsEmpty());

			// Rebuild and validate the same results
			Rebuild(Collection);
			CHECK(CollectOverlaps(Collection, FiniteAabb, ESpatialCategoryMask::All) == FiniteResults);
			CHECK(CollectOverlaps(Collection, FarAabb, ESpatialCategoryMask::All).IsEmpty());
		}
	}

	template <typename CollectionType>
	void TestCollectionCategoryChange(CollectionType& Collection)
	{
		// Changes an object's category, optionally changing it back before a rebuild: expects queries to find it only for its current category, before and after a rebuild.
		const TArray<FSpatialClassification> Classifications = GetClassifications();
		const FAABB3 ObjectAabb = BuildAabbCenterExtents(FVec3(0), FVec3(1));

		const int32 FromIndex = GenerateCategoryIndex(Classifications);
		const int32 ToOffset = GenerateCategoryOffset(Classifications);
		const int32 ToIndex = (FromIndex + ToOffset) % Classifications.Num();
		const bool bRebuildBefore = GENERATE(false, true);
		const ESpatialCategoryMask FromMask = ToCategoryMask(Classifications[FromIndex].GetCategory());
		const ESpatialCategoryMask ToMask = ToCategoryMask(Classifications[ToIndex].GetCategory());
		CAPTURE(FromIndex, ToIndex, FromMask, ToMask, bRebuildBefore);

		FObjectData Object{ .Aabb = ObjectAabb, .UserData = 0, .Classification = Classifications[FromIndex] };
		InsertObject(Collection, Object);
		if (bRebuildBefore)
		{
			Rebuild(Collection);
		}

		SECTION("Change")
		{
			// Update and validate the old/new categories
			Object.Classification = Classifications[ToIndex];
			UpdateObject(Collection, Object);
			CHECK(CollectOverlaps(Collection, Object.Aabb, ToMask) == TArray<FUserDataType>{ Object.UserData });
			CHECK(CollectOverlaps(Collection, Object.Aabb, FromMask).IsEmpty());

			// Rebuild and validate the old/new categories
			Rebuild(Collection);
			CHECK(CollectOverlaps(Collection, Object.Aabb, ToMask) == TArray<FUserDataType>{ Object.UserData });
			CHECK(CollectOverlaps(Collection, Object.Aabb, FromMask).IsEmpty());
		}
		SECTION("Change And Back")
		{
			// Update to the new category and back, then validate the old/new categories
			Object.Classification = Classifications[ToIndex];
			UpdateObject(Collection, Object);
			Object.Classification = Classifications[FromIndex];
			UpdateObject(Collection, Object);
			CHECK(CollectOverlaps(Collection, Object.Aabb, FromMask) == TArray<FUserDataType>{ Object.UserData });
			CHECK(CollectOverlaps(Collection, Object.Aabb, ToMask).IsEmpty());

			// Rebuild and validate the old/new categories
			Rebuild(Collection);
			CHECK(CollectOverlaps(Collection, Object.Aabb, FromMask) == TArray<FUserDataType>{ Object.UserData });
			CHECK(CollectOverlaps(Collection, Object.Aabb, ToMask).IsEmpty());
		}
	}

	template <typename CollectionType>
	void TestCollectionFiniteInfiniteBoundsChange(CollectionType& Collection)
	{
		// Changes an object's bounds, optionally changing them back before a rebuild: expects queries to find it exactly where its current aabb overlaps, before and after a rebuild.
		const TArray<FSpatialClassification> Classifications = GetClassifications();
		const FAABB3 FiniteAabb = BuildAabbCenterExtents(FVec3(0), FVec3(1));
		const FAABB3 FarAabb = BuildAabbCenterExtents(FVec3(1000), FVec3(1));
		const TArray<FAABB3> Aabbs{ FiniteAabb, MakeInfiniteAabb() };
		const FUserDataType ObjectUserData = 0;
		const TArray<FUserDataType> NoResults;
		const TArray<FUserDataType> ObjectResults{ ObjectUserData };

		const int32 CategoryIndex = GenerateCategoryIndex(Classifications);
		const int32 FromIndex = GENERATE(0, 1);
		const int32 ToIndex = (FromIndex + 1) % Aabbs.Num();
		const bool bRebuildBefore = GENERATE(false, true);
		// Only the infinite aabb (index 1) is found far away.
		const TArray<FUserDataType>& ExpectedFarFrom = (FromIndex == 1) ? ObjectResults : NoResults;
		const TArray<FUserDataType>& ExpectedFarTo = (ToIndex == 1) ? ObjectResults : NoResults;
		CAPTURE(Classifications[CategoryIndex], FromIndex, ToIndex, bRebuildBefore);

		FObjectData Object{ .Aabb = Aabbs[FromIndex], .UserData = ObjectUserData, .Classification = Classifications[CategoryIndex] };
		InsertObject(Collection, Object);
		if (bRebuildBefore)
		{
			Rebuild(Collection);
		}

		SECTION("Change")
		{
			// Update and validate the new/old locations
			Object.Aabb = Aabbs[ToIndex];
			UpdateObject(Collection, Object);
			CHECK(CollectOverlaps(Collection, FiniteAabb, ESpatialCategoryMask::All) == ObjectResults);
			CHECK(CollectOverlaps(Collection, FarAabb, ESpatialCategoryMask::All) == ExpectedFarTo);

			// Rebuild and validate the new/old locations
			Rebuild(Collection);
			CHECK(CollectOverlaps(Collection, FiniteAabb, ESpatialCategoryMask::All) == ObjectResults);
			CHECK(CollectOverlaps(Collection, FarAabb, ESpatialCategoryMask::All) == ExpectedFarTo);
		}
		SECTION("Change And Back")
		{
			// Update to the new bounds and back, then validate the new/old locations
			Object.Aabb = Aabbs[ToIndex];
			UpdateObject(Collection, Object);
			Object.Aabb = Aabbs[FromIndex];
			UpdateObject(Collection, Object);
			CHECK(CollectOverlaps(Collection, FiniteAabb, ESpatialCategoryMask::All) == ObjectResults);
			CHECK(CollectOverlaps(Collection, FarAabb, ESpatialCategoryMask::All) == ExpectedFarFrom);

			// Rebuild and validate the new/old locations
			Rebuild(Collection);
			CHECK(CollectOverlaps(Collection, FiniteAabb, ESpatialCategoryMask::All) == ObjectResults);
			CHECK(CollectOverlaps(Collection, FarAabb, ESpatialCategoryMask::All) == ExpectedFarFrom);
		}
	}

	template <typename CollectionType>
	void TestCollectionRemoveFromEachCategory(CollectionType& Collection)
	{
		// Removes one of two objects, optionally updating it first without a rebuild: expects queries to return only the other one, before and after a rebuild.
		const TArray<FSpatialClassification> Classifications = GetClassifications();
		const FAABB3 Aabb0 = BuildAabbCenterExtents(FVec3(0), FVec3(1));
		const FAABB3 Aabb1 = BuildAabbCenterExtents(FVec3(3, 0, 0), FVec3(1));
		const FAABB3 Aabb01 = Union(Aabb0, Aabb1);
		// Between the two objects, so it's still inside Aabb01.
		const FAABB3 MovedAabb1 = BuildAabbCenterExtents(FVec3(1.5, 0, 0), FVec3(1));

		const int32 CategoryIndex = GenerateCategoryIndex(Classifications);
		const bool bRebuildBefore = GENERATE(false, true);
		CAPTURE(CategoryIndex, bRebuildBefore);

		FObjectData Object0{ .Aabb = Aabb0, .UserData = 0, .Classification = Classifications[CategoryIndex] };
		FObjectData Object1{ .Aabb = Aabb1, .UserData = 1, .Classification = Classifications[CategoryIndex] };
		InsertObject(Collection, Object0);
		InsertObject(Collection, Object1);
		if (bRebuildBefore)
		{
			Rebuild(Collection);
		}

		SECTION("Remove")
		{
			// Remove object 1 and validate only object 0 is left
			RemoveObject(Collection, Object1);
			CHECK(CollectOverlaps(Collection, Aabb01, ESpatialCategoryMask::All) == TArray<FUserDataType>{ Object0.UserData });

			// Rebuild and validate only object 0 is left
			Rebuild(Collection);
			CHECK(CollectOverlaps(Collection, Aabb01, ESpatialCategoryMask::All) == TArray<FUserDataType>{ Object0.UserData });
		}
		SECTION("Update Then Remove")
		{
			// Move object 1, then remove it, and validate only object 0 is left
			Object1.Aabb = MovedAabb1;
			UpdateObject(Collection, Object1);
			RemoveObject(Collection, Object1);
			CHECK(CollectOverlaps(Collection, Aabb01, ESpatialCategoryMask::All) == TArray<FUserDataType>{ Object0.UserData });

			// Rebuild and validate only object 0 is left
			Rebuild(Collection);
			CHECK(CollectOverlaps(Collection, Aabb01, ESpatialCategoryMask::All) == TArray<FUserDataType>{ Object0.UserData });
		}
	}
} // namespace Chaos::SpatialPartition
