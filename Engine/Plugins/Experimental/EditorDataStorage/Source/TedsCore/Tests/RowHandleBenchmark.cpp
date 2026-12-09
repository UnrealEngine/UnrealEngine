// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Algo/Sort.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Framework/TypedElementRowHandleArray.h"
#include "Elements/Framework/TypedElementTestColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Logging/LogMacros.h"
#include "Math/RandomStream.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Serialization/JsonWriter.h"

#include <type_traits>

DEFINE_LOG_CATEGORY_STATIC(LogTedsRowHandleBenchmark, Log, All);

// Times the TEDS calls that take or return row handles, so the same source can be built with RowHandle as uint64 and as
// FTedsRowHandle and the two editors compared. Run it with
//   Teds.Benchmark.RowHandle Rows=65536 Rounds=12 Out=<file.json>
// Each kernel reports nanoseconds per operation for every round. The first two rounds are warm-up and aren't reported.
namespace UE::Editor::DataStorage::Tests::RowHandleBenchmark
{
	using namespace UE::Editor::DataStorage::Queries;

	constexpr int32 WarmUpRounds = 2;

	class FBenchmark
	{
	public:
		FBenchmark(ICoreProvider& InStorage, int32 InRowCount)
			: Storage(InStorage)
			, RowCount(InRowCount)
		{
		}

		void Run(int32 Rounds)
		{
			Setup();
			for (int32 Round = 0; Round < Rounds + WarmUpRounds; ++Round)
			{
				bRecording = Round >= WarmUpRounds;
				RunRound(Round);
			}
			Teardown();
		}

		FString ToJson() const
		{
			FString Json;
			TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Json);
			Writer->WriteObjectStart();
			Writer->WriteValue(TEXT("variant"), std::is_same_v<FTedsRowHandle, uint64> ? TEXT("uint64") : TEXT("FTedsRowHandle"));
			Writer->WriteValue(TEXT("rows"), RowCount);
			Writer->WriteValue(TEXT("sink"), FString::Printf(TEXT("%llu"), Sink));
			Writer->WriteObjectStart(TEXT("kernels"));
			for (const TPair<FString, TArray<double>>& Kernel : Results)
			{
				Writer->WriteArrayStart(Kernel.Key);
				for (double NsPerOp : Kernel.Value)
				{
					Writer->WriteValue(NsPerOp);
				}
				Writer->WriteArrayEnd();
			}
			Writer->WriteObjectEnd();
			Writer->WriteObjectEnd();
			Writer->Close();
			return Json;
		}

		void LogSummary() const
		{
			for (const TPair<FString, TArray<double>>& Kernel : Results)
			{
				TArray<double> Sorted = Kernel.Value;
				Sorted.Sort();
				UE_LOGF(LogTedsRowHandleBenchmark, Display, "%-36ls median %8.2f ns/op", *Kernel.Key, Sorted.IsEmpty() ? 0.0 : Sorted[Sorted.Num() / 2]);
			}
		}

	private:
		template<typename FunctionType>
		void Time(const TCHAR* Name, int32 Operations, FunctionType&& Function)
		{
			const uint64 Start = FPlatformTime::Cycles64();
			Function();
			const uint64 End = FPlatformTime::Cycles64();
			if (bRecording)
			{
				const double Nanoseconds = FPlatformTime::ToSeconds64(End - Start) * 1.0e9;
				Results.FindOrAdd(Name).Add(Nanoseconds / FMath::Max(Operations, 1));
			}
		}

		void Setup()
		{
			Table = Storage.FindTable(TableName);
			if (Table == InvalidTableHandle)
			{
				Table = Storage.RegisterTable({ FTestColumnInt::StaticStruct() }, TableName);
			}

			Hierarchy = Storage.FindHierarchyByName(HierarchyName);
			if (!Storage.IsValidHierarchyHandle(Hierarchy))
			{
				Hierarchy = Storage.RegisterHierarchy(FHierarchyRegistrationParams{ .Name = HierarchyName });
			}

			Relation = Storage.FindRelationType(RelationName);
			if (!Storage.IsValidRelationType(Relation))
			{
				FRelationRegistrationParams Params;
				Params.Name = RelationName;
				Params.Traits.HierarchyMode = EHierarchyMode::WalkOnly;
				Params.Traits.Object.bExclusive = true;
				Relation = Storage.RegisterRelationType(Params);
			}

			Query = Storage.RegisterQuery(Select().ReadOnly<FTestColumnInt>().Compile());

			Rows.Reserve(RowCount);
			Storage.BatchAddRow(Table, RowCount, [this](FTedsRowHandle Row)
				{
					Rows.Add(Row);
				});
			int32 Value = 0;
			for (FTedsRowHandle Row : Rows)
			{
				Storage.GetColumn<FTestColumnInt>(Row)->TestInt = Value++;
			}

			Shuffled = Rows;
			FRandomStream Random(1234);
			for (int32 Index = Shuffled.Num() - 1; Index > 0; --Index)
			{
				Shuffled.Swap(Index, Random.RandRange(0, Index));
			}
		}

		void Teardown()
		{
			Storage.UnregisterQuery(Query);
			Storage.BatchRemoveRows(Rows);
			Rows.Empty();
			Shuffled.Empty();
		}

		void RunRound(int32 Round)
		{
			RowLifetime();
			RowLookups();
			Columns();
			Queries();
			Mapping();
			Hierarchies(Round);
			Relations();
			Containers();
		}

		void RowLifetime()
		{
			TArray<FTedsRowHandle> Added;
			Added.Reserve(RowCount);
			Time(TEXT("BatchAddRow"), RowCount, [this, &Added]()
				{
					Storage.BatchAddRow(Table, RowCount, [&Added](FTedsRowHandle Row)
						{
							Added.Add(Row);
						});
				});
			Time(TEXT("BatchRemoveRows"), RowCount, [this, &Added]()
				{
					Storage.BatchRemoveRows(Added);
				});

			const int32 SingleCount = RowCount / 4;
			Added.Reset();
			Time(TEXT("AddRow"), SingleCount, [this, &Added, SingleCount]()
				{
					for (int32 Index = 0; Index < SingleCount; ++Index)
					{
						Added.Add(Storage.AddRow(Table));
					}
				});
			Time(TEXT("RemoveRow"), SingleCount, [this, &Added]()
				{
					for (FTedsRowHandle Row : Added)
					{
						Storage.RemoveRow(Row);
					}
				});
		}

		void RowLookups()
		{
			Time(TEXT("IsRowAssigned"), RowCount, [this]()
				{
					uint64 Count = 0;
					for (FTedsRowHandle Row : Shuffled)
					{
						Count += Storage.IsRowAssigned(Row) ? 1 : 0;
					}
					Sink += Count;
				});
			Time(TEXT("GetColumn"), RowCount, [this]()
				{
					uint64 Sum = 0;
					for (FTedsRowHandle Row : Shuffled)
					{
						Sum += Storage.GetColumn<FTestColumnInt>(Row)->TestInt;
					}
					Sink += Sum;
				});
			Time(TEXT("HasColumns"), RowCount, [this]()
				{
					uint64 Count = 0;
					const UScriptStruct* Columns[] = { FTestColumnInt::StaticStruct() };
					for (FTedsRowHandle Row : Shuffled)
					{
						Count += Storage.HasColumns(Row, Columns) ? 1 : 0;
					}
					Sink += Count;
				});
		}

		void Columns()
		{
			const int32 Count = RowCount / 4;
			TConstArrayView<FTedsRowHandle> Subset(Shuffled.GetData(), Count);
			Time(TEXT("AddColumn (tag)"), Count, [this, Subset]()
				{
					for (FTedsRowHandle Row : Subset)
					{
						Storage.AddColumn<FTestTagColumnA>(Row);
					}
				});
			Time(TEXT("RemoveColumn (tag)"), Count, [this, Subset]()
				{
					for (FTedsRowHandle Row : Subset)
					{
						Storage.RemoveColumn<FTestTagColumnA>(Row);
					}
				});
		}

		void Queries()
		{
			Time(TEXT("RunQuery (direct, per row)"), RowCount, [this]()
				{
					uint64 Sum = 0;
					Storage.RunQuery(Query, CreateDirectQueryCallbackBinding(
						[&Sum](IDirectQueryContext& Context, const FTedsRowHandle* QueryRows, const FTestColumnInt* Ints)
						{
							const int32 Count = static_cast<int32>(Context.GetRowCount());
							for (int32 Index = 0; Index < Count; ++Index)
							{
								Sum += QueryRows[Index].AsNumber() + Ints[Index].TestInt;
							}
						}));
					Sink += Sum;
				});
		}

		void Mapping()
		{
			Time(TEXT("MapRow"), RowCount, [this]()
				{
					uint64 Key = 0;
					for (FTedsRowHandle Row : Rows)
					{
						Storage.MapRow(MappingDomain, FMapKey(Key++), Row);
					}
				});
			Time(TEXT("LookupMappedRow"), RowCount, [this]()
				{
					uint64 Sum = 0;
					FRandomStream Random(42);
					for (int32 Index = 0; Index < RowCount; ++Index)
					{
						const uint64 Key = static_cast<uint64>(Random.RandRange(0, RowCount - 1));
						Sum += (Storage.LookupMappedRow(MappingDomain, FMapKeyView(Key))).AsNumber();
					}
					Sink += Sum;
				});
			Time(TEXT("RemoveRowMapping"), RowCount, [this]()
				{
					for (uint64 Key = 0; Key < static_cast<uint64>(RowCount); ++Key)
					{
						Storage.RemoveRowMapping(MappingDomain, FMapKeyView(Key));
					}
				});
		}

		void Hierarchies(int32 Round)
		{
			// Alternate between two fan-outs so every round really re-parents each row.
			const int32 FanOut = (Round % 2 == 0) ? 8 : 4;
			Time(TEXT("SetParentRow"), RowCount - 1, [this, FanOut]()
				{
					for (int32 Index = 1; Index < RowCount; ++Index)
					{
						Storage.SetParentRow(Hierarchy, Rows[Index], Rows[(Index - 1) / FanOut]);
					}
				});
			Time(TEXT("GetParentRow"), RowCount, [this]()
				{
					uint64 Sum = 0;
					for (FTedsRowHandle Row : Shuffled)
					{
						Sum += Storage.GetParentRow(Hierarchy, Row).AsNumber();
					}
					Sink += Sum;
				});
			Time(TEXT("GetParentRow (walk to root)"), RowCount, [this]()
				{
					uint64 Steps = 0;
					for (FTedsRowHandle Row : Shuffled)
					{
						for (FTedsRowHandle Current = Storage.GetParentRow(Hierarchy, Row); Current != FTedsRowHandle{};
							Current = Storage.GetParentRow(Hierarchy, Current))
						{
							++Steps;
						}
					}
					Sink += Steps;
				});
			Time(TEXT("WalkDepthFirst (per row)"), RowCount, [this]()
				{
					uint64 Sum = 0;
					Storage.WalkDepthFirst(Hierarchy, Rows[0], [&Sum](const ICoreProvider&, FTedsRowHandle Owner, FTedsRowHandle Target)
						{
							Sum += Target.AsNumber();
						});
					Sink += Sum;
				});
		}

		void Relations()
		{
			const int32 Count = RowCount / 4;
			TArray<FTedsRowHandle> Created;
			Created.Reserve(Count);
			Time(TEXT("CreateRelation"), Count - 1, [this, Count, &Created]()
				{
					for (int32 Index = 1; Index < Count; ++Index)
					{
						Created.Add(Storage.CreateRelation(Relation, Rows[Index], Rows[(Index - 1) / 8]));
					}
				});
			Time(TEXT("HasRelation"), Count - 1, [this, Count]()
				{
					uint64 Found = 0;
					for (int32 Index = 1; Index < Count; ++Index)
					{
						Found += Storage.HasRelation(Relation, Rows[Index], Rows[(Index - 1) / 8]) ? 1 : 0;
					}
					Sink += Found;
				});
			Time(TEXT("GetRelationObject"), Count, [this, Count]()
				{
					uint64 Sum = 0;
					for (int32 Index = 0; Index < Count; ++Index)
					{
						Sum += Storage.GetRelationObject(Relation, Rows[Index]).AsNumber();
					}
					Sink += Sum;
				});
			Time(TEXT("TraverseAncestors (per row)"), Count, [this, Count]()
				{
					uint64 Steps = 0;
					for (int32 Index = 0; Index < Count; ++Index)
					{
						Storage.TraverseAncestors(Relation, Rows[Index], [&Steps](FTedsRowHandle Ancestor, int32 Depth)
							{
								++Steps;
								return true;
							});
					}
					Sink += Steps;
				});
			Time(TEXT("DestroyRelation"), Count - 1, [this, Count]()
				{
					for (int32 Index = 1; Index < Count; ++Index)
					{
						Storage.DestroyRelation(Relation, Rows[Index], Rows[(Index - 1) / 8]);
					}
				});
		}

		void Containers()
		{
			FRowHandleArray Array;
			Time(TEXT("FRowHandleArray Append+Sort"), RowCount, [this, &Array]()
				{
					Array.Append(Shuffled);
					Array.Sort();
				});
			TArray<FTedsRowHandle> Half;
			Half.Reserve(RowCount / 2);
			for (int32 Index = 0; Index < RowCount; Index += 2)
			{
				Half.Add(Shuffled[Index]);
			}
			FRowHandleArray Evens;
			Evens.Append(Half);
			Evens.Sort();
			Time(TEXT("FRowHandleArray SortedMerge"), RowCount + Half.Num(), [&Array, &Evens]()
				{
					Array.SortedMerge(Evens);
				});
			Time(TEXT("FRowHandleArray MakeUnique"), Array.Num(), [&Array]()
				{
					Array.MakeUnique();
				});
			Time(TEXT("FRowHandleArray Contains"), RowCount, [this, &Array]()
				{
					uint64 Found = 0;
					for (FTedsRowHandle Row : Shuffled)
					{
						Found += Array.Contains(Row) ? 1 : 0;
					}
					Sink += Found;
				});
			Time(TEXT("FRowHandleArray Remove (sorted)"), Half.Num(), [&Array, &Evens]()
				{
					Array.Remove(Evens.GetRows());
				});

			TSet<FTedsRowHandle> Set;
			Time(TEXT("TSet<RowHandle> Add"), RowCount, [this, &Set]()
				{
					Set.Reserve(RowCount);
					for (FTedsRowHandle Row : Shuffled)
					{
						Set.Add(Row);
					}
				});
			Time(TEXT("TSet<RowHandle> Contains"), RowCount, [this, &Set]()
				{
					uint64 Found = 0;
					for (FTedsRowHandle Row : Rows)
					{
						Found += Set.Contains(Row) ? 1 : 0;
					}
					Sink += Found;
				});

			TArray<FTedsRowHandle> ToSort = Shuffled;
			Time(TEXT("Algo::Sort TArray<RowHandle>"), RowCount, [&ToSort]()
				{
					Algo::Sort(ToSort);
				});
			Sink += ToSort[0].AsNumber();
		}

		ICoreProvider& Storage;
		const int32 RowCount;
		bool bRecording = false;
		uint64 Sink = 0;

		const FName TableName = TEXT("RowHandleBenchmark_Table");
		const FName HierarchyName = TEXT("RowHandleBenchmark_Hierarchy");
		const FName RelationName = TEXT("RowHandleBenchmark_Relation");
		const FName MappingDomain = TEXT("RowHandleBenchmark_Mapping");

		TableHandle Table = InvalidTableHandle;
		FHierarchyHandle Hierarchy;
		RelationTypeHandle Relation = InvalidRelationTypeHandle;
		QueryHandle Query = InvalidQueryHandle;
		TArray<FTedsRowHandle> Rows;
		TArray<FTedsRowHandle> Shuffled;
		TMap<FString, TArray<double>> Results;
	};

	static FAutoConsoleCommand RowHandleBenchmarkCommand(
		TEXT("Teds.Benchmark.RowHandle"),
		TEXT("Teds.Benchmark.RowHandle [Rows=65536] [Rounds=12] [Out=<file.json>]: times TEDS calls that take or return row handles."),
		FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
		{
			const FString Joined = FString::Join(Args, TEXT(" "));
			int32 RowCount = 65536;
			int32 Rounds = 12;
			FString OutPath;
			FParse::Value(*Joined, TEXT("Rows="), RowCount);
			FParse::Value(*Joined, TEXT("Rounds="), Rounds);
			FParse::Value(*Joined, TEXT("Out="), OutPath);

			ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			if (Storage == nullptr)
			{
				UE_LOGF(LogTedsRowHandleBenchmark, Error, "TEDS isn't available.");
				return;
			}

			FBenchmark Benchmark(*Storage, FMath::Max(RowCount, 64));
			Benchmark.Run(FMath::Max(Rounds, 1));
			Benchmark.LogSummary();
			if (!OutPath.IsEmpty())
			{
				FFileHelper::SaveStringToFile(Benchmark.ToJson(), *OutPath);
				UE_LOGF(LogTedsRowHandleBenchmark, Display, "Wrote %ls", *OutPath);
			}
		}));
} // namespace UE::Editor::DataStorage::Tests::RowHandleBenchmark

#endif // WITH_TESTS
