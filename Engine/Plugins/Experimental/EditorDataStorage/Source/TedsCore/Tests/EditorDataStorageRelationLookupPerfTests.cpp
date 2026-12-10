// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataStorage/Features.h"
#include "Elements/Framework/TypedElementTestColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "HAL/PlatformTime.h"
#include "ProfilingDebugging/MiscTrace.h"

// Compiled out unless TedsCore.Build.cs opts into perf tests, so this benchmark doesn't slow down the regular automated tests.
#if WITH_TESTS && WITH_TEDS_PERF_TESTS

#include "Misc/AutomationTest.h"

/**
 * Timings for the relation lookups that return rows: GetRelationSubjects for one object (parent) with 10k and 100k subjects
 * (children), into a new array and into a reused one, and GetRelationObject for each of those subjects. The relation type has
 * an exclusive object, like a hierarchy registered with relation storage, but no interval encoding: these lookups don't use it,
 * and keeping intervals for 100k children of one parent makes the setup very slow. The test only fails on wrong results.
 * Timings, and how they grow from 10k to 100k children, are reported as telemetry and in the log rather than checked:
 * wall-clock time on a shared machine depends on cache sizes and on whatever else the editor is doing, so a fixed limit fails
 * at random. Each measured section is a trace region named "RelationLookup.<N>k.<Section>".
 */
namespace UE::Editor::DataStorage::Tests
{
	BEGIN_DEFINE_SPEC(FTedsRelationLookupPerfSpec, "Perf.DataStorage.Relations.GetRelationSubjects",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::PerfFilter)
		static constexpr int32 Repeats = 5;
		const FName TestTableName = TEXT("TestTable_RelationLookupPerf");
		const FName RelationName = TEXT("TestRelation_RelationLookupPerf_Flat");
		ICoreProvider* Storage = nullptr;
		TArray<RowHandle> RowsToRemove;

		/** The fastest of Repeats runs of Run, in milliseconds, all inside the trace region RegionName. */
		static double TimeFastest(const FString& RegionName, TFunctionRef<void()> Run)
		{
			TRACE_BEGIN_REGION(*RegionName);
			double Fastest = TNumericLimits<double>::Max();
			for (int32 Index = 0; Index < Repeats; ++Index)
			{
				const double Start = FPlatformTime::Seconds();
				Run();
				Fastest = FMath::Min(Fastest, (FPlatformTime::Seconds() - Start) * 1000.0);
			}
			TRACE_END_REGION(*RegionName);
			return Fastest;
		}

		RelationTypeHandle FindOrRegisterRelation() const
		{
			// Relation types can't be unregistered, so a second run reuses the first run's type.
			const RelationTypeHandle Existing = Storage->FindRelationType(RelationName);
			if (Storage->IsValidRelationType(Existing))
			{
				return Existing;
			}
			// The roles of a hierarchy registered with EBackend::Relations, without interval encoding.
			FRelationRegistrationParams Params;
			Params.Name = RelationName;
			Params.Traits.HierarchyMode = EHierarchyMode::Disabled;
			Params.Traits.Subject.bExclusive = false;
			Params.Traits.Object.bExclusive = true;
			Params.Traits.Object.DestructionPolicy = FTedsRelationRoleTraits::EDestructionPolicy::CleanUp;
			return Storage->RegisterRelationType(Params);
		}

		void RemoveRows()
		{
			if (Storage)
			{
				for (const RowHandle Row : RowsToRemove)
				{
					if (Storage->IsRowAvailable(Row))
					{
						Storage->RemoveRow(Row);
					}
				}
			}
			RowsToRemove.Reset();
		}
	END_DEFINE_SPEC(FTedsRelationLookupPerfSpec)

	void FTedsRelationLookupPerfSpec::Define()
	{
		BeforeEach([this]()
		{
			Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			TestNotNull("Editor data storage is available", Storage);
		});

		It("One parent with 10k and 100k children", [this]()
		{
			if (!Storage)
			{
				return;
			}
			const RelationTypeHandle Relation = FindOrRegisterRelation();
			if (!TestTrue("Relation type is registered", Storage->IsValidRelationType(Relation)))
			{
				return;
			}
			TableHandle Table = Storage->FindTable(TestTableName);
			if (Table == InvalidTableHandle)
			{
				Table = Storage->RegisterTable({ FTestColumnA::StaticStruct() }, TestTableName);
			}

			TMap<int32, double> NewArrayMs;
			for (const int32 Count : { 10000, 100000 })
			{
				const FString Prefix = FString::Printf(TEXT("RelationLookup.%dk."), Count / 1000);
				const double SetupStart = FPlatformTime::Seconds();
				const RowHandle Parent = Storage->AddRow(Table);
				RowsToRemove.Add(Parent);
				TArray<RowHandle> Children;
				Children.Reserve(Count);
				for (int32 Index = 0; Index < Count; ++Index)
				{
					Children.Add(Storage->AddRow(Table));
				}
				RowsToRemove.Append(Children);
				Storage->BatchCreateRelations(Relation, Children, TConstArrayView<RowHandle>(&Parent, 1));
				AddTelemetryData(Prefix + TEXT("Setup.Ms"), (FPlatformTime::Seconds() - SetupStart) * 1000.0);

				// A new array per call: what a caller with a local array pays.
				int32 NewArrayNum = 0;
				const double NewMs = TimeFastest(Prefix + TEXT("GetRelationSubjects.NewArray"), [this, Relation, Parent, &NewArrayNum]()
					{
						TArray<RowHandle> Subjects;
						Storage->GetRelationSubjects(Relation, Parent, Subjects);
						NewArrayNum = Subjects.Num();
					});

				// One array reused across calls: GetRelationSubjects resets it first, so it keeps its allocation.
				TArray<RowHandle> Reused;
				const double ReusedMs = TimeFastest(Prefix + TEXT("GetRelationSubjects.ReusedArray"), [this, Relation, Parent, &Reused]()
					{
						Storage->GetRelationSubjects(Relation, Parent, Reused);
					});

				// GetRelationObject for every child, the lookup behind GetParentRow with relation storage.
				int32 CorrectParents = 0;
				const double ObjectMs = TimeFastest(Prefix + TEXT("GetRelationObject"), [this, Relation, Parent, &Children, &CorrectParents]()
					{
						int32 Correct = 0;
						for (const RowHandle Child : Children)
						{
							Correct += Storage->GetRelationObject(Relation, Child) == Parent ? 1 : 0;
						}
						CorrectParents = Correct;
					});

				AddTelemetryData(Prefix + TEXT("GetRelationSubjects.NewArray.Ms"), NewMs);
				AddTelemetryData(Prefix + TEXT("GetRelationSubjects.ReusedArray.Ms"), ReusedMs);
				AddTelemetryData(Prefix + TEXT("GetRelationObject.Ms"), ObjectMs);
				AddTelemetryData(Prefix + TEXT("GetRelationObject.NsPerCall"), ObjectMs * 1000000.0 / Count);

				TestEqual(FString::Printf(TEXT("%d children: GetRelationSubjects into a new array returns every child"), Count), NewArrayNum, Count);
				TestEqual(FString::Printf(TEXT("%d children: GetRelationSubjects into a reused array returns every child"), Count), Reused.Num(), Count);
				TArray<RowHandle> SortedSubjects = Reused;
				SortedSubjects.Sort();
				TArray<RowHandle> SortedChildren = Children;
				SortedChildren.Sort();
				TestTrue(FString::Printf(TEXT("%d children: GetRelationSubjects returns exactly the children"), Count), SortedSubjects == SortedChildren);
				TestEqual(FString::Printf(TEXT("%d children: GetRelationObject finds the parent of every child"), Count), CorrectParents, Count);

				// Calling again into the same array replaces its content instead of appending to it.
				Storage->GetRelationSubjects(Relation, Parent, Reused);
				TestEqual(FString::Printf(TEXT("%d children: a second call resets the array first"), Count), Reused.Num(), Count);

				NewArrayMs.Add(Count, NewMs);
				RemoveRows();
			}

			const double Ratio = NewArrayMs[100000] / FMath::Max(NewArrayMs[10000], 0.001);
			AddTelemetryData(TEXT("RelationLookup.GetRelationSubjects.NewArray.Ratio100kTo10k"), Ratio);
			// Reported, not checked: 10x is linear. Compare runs on the same machine (telemetry, or the trace regions) instead.
			AddInfo(FString::Printf(TEXT("GetRelationSubjects into a new array: 100k children cost %.1fx 10k children (10x is linear): %.3f ms vs %.3f ms"),
				Ratio, NewArrayMs[100000], NewArrayMs[10000]));
		});

		AfterEach([this]()
		{
			RemoveRows();
			Storage = nullptr;
		});
	}
} // namespace UE::Editor::DataStorage::Tests

#endif // WITH_TESTS && WITH_TEDS_PERF_TESTS
