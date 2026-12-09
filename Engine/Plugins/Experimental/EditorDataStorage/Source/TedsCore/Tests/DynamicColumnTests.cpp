// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/Framework/TypedElementTestColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Debug/TypedElementDatabaseDebugTypes.h"
#include "Misc/CoreDelegates.h"
#if WITH_TESTS

#include "Async/Async.h"
#include "Async/ParallelFor.h"
#include "DataStorage/Features.h"
#include "DynamicColumnGenerator.h"
#include "Elements/Framework/TypedElementColumnUtils.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"

#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "TickableEditorObject.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

#define TEST_IDENTIFIER_0 "StaticMesh"
#define TEST_IDENTIFIER_1 "Animation"
#define TEST_IDENTIFIER_2 "AudioClip"

namespace UE::Editor::DataStorage::Tests
{
	BEGIN_DEFINE_SPEC(DynamicColumnTestFixture, "Editor.DataStorage.Core.DynamicColumns", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		ICoreProvider* TedsInterface = nullptr;
		const FName TestTableName = TEXT("TestTable_DynamicColumnsTest");

		TableHandle TestTable;
		TArray<RowHandle> Rows;
		TArray<QueryHandle> QueryHandles;

		TArray<FName> Identifiers;

		TableHandle RegisterTestTable() const
		{
			const TableHandle Table = TedsInterface->FindTable(TestTableName);

			if (Table != InvalidTableHandle)
			{
				return Table;
			}

			return TedsInterface->RegisterTable(
			{
				FTestColumnA::StaticStruct()
			},
			TestTableName);
		}

		RowHandle CreateTestRow(TableHandle InTableHandle)
		{
			RowHandle Row = TedsInterface->AddRow(InTableHandle);
			Rows.Add(Row);
			return Row;
		}

		QueryHandle RegisterQuery(FQueryDescription&& Query)
		{
			QueryHandle QueryHandle = TedsInterface->RegisterQuery(MoveTemp(Query));
			QueryHandles.Add(QueryHandle);
			return QueryHandle;
		}


	END_DEFINE_SPEC(DynamicColumnTestFixture)

	void DynamicColumnTestFixture::Define()
	{
		BeforeEach([this]()
		{
			TedsInterface = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			TestTable = RegisterTestTable();
			Identifiers = { TEXT( TEST_IDENTIFIER_0 ), TEXT( TEST_IDENTIFIER_1 ), TEXT( TEST_IDENTIFIER_2 ) };
			TestTrue("", TedsInterface != nullptr);
		});

		Describe("", [this]
		{
			It(TEXT("Tags"), EAsyncExecution::TaskGraphMainThread, [this]()
			{
				// Add dynamic columns that are actually tags (ie. dataless)
				{
					for (int32 Index = 0; Index <= 2; ++Index)
					{
						CreateTestRow(TestTable);
					}

					TedsInterface->AddColumn<FTestDynamicTag>(Rows[0], Identifiers[0]);
					TedsInterface->AddColumn<FTestDynamicTag>(Rows[0], Identifiers[1]);

					TedsInterface->AddColumn<FTestDynamicTag>(Rows[1], Identifiers[0]);

					TedsInterface->AddColumn<FTestDynamicTag>(Rows[2], Identifiers[1]);

					// Check they were added
					// Note: There is no HasColumn function for syntactic sugar to get a dynamic column type
					TArray<const UScriptStruct*> DynamicTagTypes;

					DynamicTagTypes.Emplace(TedsInterface->FindDynamicColumnType<FTestDynamicTag>(Identifiers[0]));
					DynamicTagTypes.Emplace(TedsInterface->FindDynamicColumnType<FTestDynamicTag>(Identifiers[1]));

					TestTrue("Expected columns not found", TedsInterface->HasColumns(Rows[0], MakeConstArrayView({DynamicTagTypes[0], DynamicTagTypes[1]})));

					TestTrue("Expected columns not found", TedsInterface->HasColumns(Rows[1], MakeConstArrayView({DynamicTagTypes[0]})));
					TestFalse("Unexpected columns found", TedsInterface->HasColumns(Rows[1], MakeConstArrayView({DynamicTagTypes[1]})));

					TestFalse("Unexpected columns found", TedsInterface->HasColumns(Rows[2], MakeConstArrayView({DynamicTagTypes[0]})));
					TestTrue("Expected columns not found", TedsInterface->HasColumns(Rows[2], MakeConstArrayView({DynamicTagTypes[1]})));
				}

				// Check if two dynamic columns with the same string length are unique
				{
					using namespace UE::Editor::DataStorage::Queries;
					{
						FName FirstName = TColumn<FTestDynamicTag, "Truck">().Identifier;
						FName SecondName = TColumn<FTestDynamicTag, "Hello">().Identifier;
						TestNotEqual(TEXT("Different id with the same length should produce two different ids."), FirstName, SecondName);
					}
				}

				// Direct Query
				{
					{
						using namespace UE::Editor::DataStorage::Queries;

						TArray<RowHandle> RowsToMatch;
						TBitArray WasMatched;
						auto SetExpectedMatches = [&RowsToMatch, &WasMatched](TConstArrayView<RowHandle> Expectation)
						{
							RowsToMatch.Empty(RowsToMatch.Num());
							RowsToMatch.Append(Expectation);
							WasMatched.Reset();
							WasMatched.SetNum(Expectation.Num(), false);
						};
						auto GetMatchCount = [&WasMatched]()
						{
							return WasMatched.CountSetBits();
						};
						auto Callback = CreateDirectQueryCallbackBinding([this, &RowsToMatch, &WasMatched] (IDirectQueryContext& Context, const RowHandle* CallbackRows)
						{
							TConstArrayView<RowHandle> RowsView = MakeConstArrayView(CallbackRows, Context.GetRowCount());
							for (RowHandle Row : RowsView)
							{
								int32 Index = RowsToMatch.Find(Row);
								TestTrue(TEXT("Returned row in query is within expected match array"), Index != INDEX_NONE);
								if (Index != INDEX_NONE)
								{
									TestFalse("Returned row was not duplicated in the callback", WasMatched[Index]);
									WasMatched[Index] = true;
								}
							}
						});

						{
							// Should match Rows[0]
							QueryHandle Query = RegisterQuery(
								Select().
								Where(TColumn<FTestDynamicTag>(Identifiers[0]) && TColumn<FTestDynamicTag>(Identifiers[1])).
								Compile());

							SetExpectedMatches({Rows[0]});
							FQueryResult Result = TedsInterface->RunQuery(Query, Callback);
							TestEqual("Match Row[0]", Result.Count, GetMatchCount());
						}
						{
							// Should match Rows[0] (using compile time dynamic columns)
							QueryHandle Query = RegisterQuery(
								Select().
								Where(TColumn<FTestDynamicTag, TEST_IDENTIFIER_0>() && TColumn<FTestDynamicTag, TEST_IDENTIFIER_1>()).
								Compile());

							SetExpectedMatches({ Rows[0] });
							FQueryResult Result = TedsInterface->RunQuery(Query, Callback);
							TestEqual("Match Row[0]", Result.Count, GetMatchCount());
						}
						{
							// Should match Rows 0 and 1
							QueryHandle Query = RegisterQuery(
								Select().
								Where(TColumn<FTestDynamicTag>(Identifiers[0])).
								Compile());
							SetExpectedMatches({Rows[0], Rows[1]});
							FQueryResult Result = TedsInterface->RunQuery(Query, Callback);
							TestEqual("Match Row[0] and Row[1]", Result.Count, GetMatchCount());
						}
						{
							// Should match Rows 0 and 1 (using compile time dynamic columns)
							QueryHandle Query = RegisterQuery(
								Select().
								Where(TColumn<FTestDynamicTag, TEST_IDENTIFIER_0>()).
								Compile());
							SetExpectedMatches({ Rows[0], Rows[1] });
							FQueryResult Result = TedsInterface->RunQuery(Query, Callback);
							TestEqual("Match Row[0] and Row[1]", Result.Count, GetMatchCount());
						}
						{
							// Should match Rows 0 and 2
							QueryHandle Query = RegisterQuery(
								Select().
								Where(TColumn<FTestDynamicTag>(Identifiers[1])).
								Compile());
							SetExpectedMatches({Rows[0], Rows[2]});
							FQueryResult Result = TedsInterface->RunQuery(Query, Callback);
							TestEqual("Match Row[0] and Row[2]", Result.Count, GetMatchCount());
						}
						{
							// Should match Rows 0 and 2 (using compile time dynamic columns)
							QueryHandle Query = RegisterQuery(
								Select().
								Where(TColumn<FTestDynamicTag, TEST_IDENTIFIER_1>()).
								Compile());
							SetExpectedMatches({ Rows[0], Rows[2] });
							FQueryResult Result = TedsInterface->RunQuery(Query, Callback);
							TestEqual("Match Row[0] and Row[2]", Result.Count, GetMatchCount());
						}
						{
							// Should match Rows 0, 1 and 2
							QueryHandle Query = RegisterQuery(
								Select().
								Where(TColumn<FTestDynamicTag>(Identifiers[0]) || TColumn<FTestDynamicTag>(Identifiers[1])).
								Compile());
							SetExpectedMatches({Rows[0], Rows[1], Rows[2]});
							FQueryResult Result = TedsInterface->RunQuery(Query, Callback);
							TestEqual("Match All Rows", Result.Count, GetMatchCount());
						}
						{
							// Should match Rows 0, 1 and 2 (using compile time dynamic columns)
							QueryHandle Query = RegisterQuery(
								Select().
								Where(TColumn<FTestDynamicTag, TEST_IDENTIFIER_0>() || TColumn<FTestDynamicTag, TEST_IDENTIFIER_1>()).
								Compile());
							SetExpectedMatches({ Rows[0], Rows[1], Rows[2] });
							FQueryResult Result = TedsInterface->RunQuery(Query, Callback);
							TestEqual("Match All Rows", Result.Count, GetMatchCount());
						}
						{
							// Should match Rows 0, 1 and 2
							QueryHandle Query = RegisterQuery(
								Select().
								Where(TColumn<FTestDynamicTag>()).
								Compile());
							SetExpectedMatches({Rows[0], Rows[1], Rows[2]});
							FQueryResult Result = TedsInterface->RunQuery(Query, Callback);
							TestEqual("Match All Rows using template", Result.Count, GetMatchCount());
						}
					}
				}
			});

			It(TEXT("Columns"), EAsyncExecution::TaskGraphMainThread, [this]()
			{
				using namespace UE::Editor::DataStorage::Queries;

				// Add dynamic columns that have data
				{
					for (int32 Index = 0; Index <= 2; ++Index)
					{
						CreateTestRow(TestTable);
					}

					TedsInterface->AddColumn(Rows[0], Identifiers[0], FTestDynamicColumn
					{
						.IntArray = {1, 2, 3},
					});

					TedsInterface->AddColumn(Rows[0], Identifiers[1], FTestDynamicColumn
					{
						.IntArray = {10, 11, 12, 13},
					});

					TedsInterface->AddColumn(Rows[1], Identifiers[0], FTestDynamicColumn
					{
						.IntArray = {14, 15, 16},
					});

					TedsInterface->AddColumn(Rows[2], Identifiers[1], FTestDynamicColumn
					{
						.IntArray = {11, 22, 33, 43},
					});

					TestTrue("Expected columns not found", TedsInterface->HasColumns(Rows[0], TColumn<FTestDynamicColumn>(Identifiers[0]), TColumn<FTestDynamicColumn>(Identifiers[1])));
					TestTrue("Expected columns not found", TedsInterface->HasColumns(Rows[0], TColumn<FTestDynamicColumn, TEST_IDENTIFIER_0>(), TColumn<FTestDynamicColumn, TEST_IDENTIFIER_1>()));

					TestTrue("Expected columns not found", TedsInterface->HasColumns(Rows[1], TColumn<FTestDynamicColumn>(Identifiers[0])));
					TestTrue("Expected columns not found", TedsInterface->HasColumns(Rows[1], TColumn<FTestDynamicColumn, TEST_IDENTIFIER_0>()));
					TestFalse("Unexpected columns found", TedsInterface->HasColumns(Rows[1], TColumn<FTestDynamicColumn>(Identifiers[1])));
					TestFalse("Unexpected columns found", TedsInterface->HasColumns(Rows[1], TColumn<FTestDynamicColumn, TEST_IDENTIFIER_1>()));

					TestFalse("Unexpected columns found", TedsInterface->HasColumns(Rows[2], TColumn<FTestDynamicColumn>(Identifiers[0])));
					TestFalse("Unexpected columns found", TedsInterface->HasColumns(Rows[2], TColumn<FTestDynamicColumn, TEST_IDENTIFIER_0>()));
					TestTrue("Expected columns not found", TedsInterface->HasColumns(Rows[2], TColumn<FTestDynamicColumn>(Identifiers[1])));
					TestTrue("Expected columns not found", TedsInterface->HasColumns(Rows[2], TColumn<FTestDynamicColumn, TEST_IDENTIFIER_1>()));

					using namespace UE::Editor::DataStorage::Queries;

					{
						QueryHandle Query = RegisterQuery(
									Select().
									Where(TColumn<FTestDynamicColumn>()).
									Compile());

						FQueryResult Result = TedsInterface->RunQuery(Query);
						TestEqual("Unexpected number of rows queried", Result.Count, 3);
					}
				}
			});

			It(TEXT("Idempotency"), EAsyncExecution::TaskGraphMainThread, [this]()
			{
				const FName Key(TEXT("IdempotencyTest"));
				const UScriptStruct* First = TedsInterface->GenerateDynamicColumnType(*FTestDynamicTag::StaticStruct(), Key);
				const UScriptStruct* Second = TedsInterface->GenerateDynamicColumnType(*FTestDynamicTag::StaticStruct(), Key);

				TestNotNull("First generation returns a valid struct", First);
				TestEqual("Second call returns the same struct", First, Second);

				// Hot path: concurrent readers should all see the same already-registered struct
				TArray<const UScriptStruct*> HotPathResults;
				HotPathResults.SetNumZeroed(16);
				ParallelFor(16, [&](int32 Index)
				{
					HotPathResults[Index] = TedsInterface->GenerateDynamicColumnType(*FTestDynamicTag::StaticStruct(), Key);
				});
				for (const UScriptStruct* Result : HotPathResults)
				{
					TestEqual("Concurrent hot-path read returns the same struct", First, Result);
				}
			});

			It(TEXT("ConcurrentGeneration_SameKey"), EAsyncExecution::TaskGraphMainThread, [this]()
			{
				constexpr int32 NumThreads = 32;
				// A fixed identifier would only exercise the creation race on the first run in a session, because generation is
				// idempotent and the column then lives for the rest of the process. Every later run would take the read path.
				const FName Key(*FString::Printf(TEXT("ConcurrentSameKey_%s"), *FGuid::NewGuid().ToString()));
				TArray<const UScriptStruct*> Results;
				Results.SetNumZeroed(NumThreads);

				// All threads race to create the same column — only one write-path should win;
				// all others must return via the double-checked read path with the same pointer.
				ParallelFor(NumThreads, [&](int32 Index)
				{
					Results[Index] = TedsInterface->GenerateDynamicColumnType(*FTestDynamicTag::StaticStruct(), Key);
				});

				const UScriptStruct* Expected = Results[0];
				TestNotNull("At least one result should be valid", Expected);
				for (int32 I = 1; I < NumThreads; ++I)
				{
					TestEqual(
						FString::Printf(TEXT("Thread %d should return the same struct as thread 0"), I),
						Expected, Results[I]);
				}
			});

			It(TEXT("ConcurrentGeneration_DistinctKeys"), EAsyncExecution::TaskGraphMainThread, [this]()
			{
				constexpr int32 NumThreads = 32;
				TArray<const UScriptStruct*> Results;
				Results.SetNumZeroed(NumThreads);

				// Per-run prefix for the same reason as ConcurrentGeneration_SameKey: fixed identifiers would make every run
				// after the first take the read path instead of racing on creation.
				const FString KeyPrefix = FString::Printf(TEXT("ConcurrentDistinct_%s"), *FGuid::NewGuid().ToString());

				// Each thread creates a unique column — all should succeed concurrently
				// without interfering with each other's write-lock path.
				ParallelFor(NumThreads, [&](int32 Index)
				{
					const FName Key(*FString::Printf(TEXT("%s_%d"), *KeyPrefix, Index));
					Results[Index] = TedsInterface->GenerateDynamicColumnType(*FTestDynamicTag::StaticStruct(), Key);
				});

				for (int32 I = 0; I < NumThreads; ++I)
				{
					TestNotNull(FString::Printf(TEXT("Thread %d struct should be non-null"), I), Results[I]);
					if (Results[I])
					{
						TestTrue(
							FString::Printf(TEXT("Thread %d struct should derive from template"), I),
							Results[I]->IsChildOf(FTestDynamicTag::StaticStruct()));
					}
				}

				TSet<const UScriptStruct*> Unique;
				for (const UScriptStruct* S : Results)
				{
					Unique.Add(S);
				}
				TestEqual("All structs generated from distinct keys should be distinct", NumThreads, Unique.Num());
			});

			It(TEXT("DeferredFinalization"), EAsyncExecution::TaskGraphMainThread, [this]()
			{
				using namespace UE::Editor::DataStorage::Queries;

				// GenerateDynamicColumnType is idempotent and the resulting column lives for the rest of
				// the process, so a fixed identifier would only exercise "first-time creation" on the very
				// first run of this test in a given session. Use a fresh identifier every run so the
				// pre-drain assertions below are always exercising an actually-new column.
				const FName Key(*FString::Printf(TEXT("DeferredFinalizationKey_%s"), *FGuid::NewGuid().ToString()));

				// GenerateDynamicColumnType goes directly to FDynamicColumnGenerator with no FActiveCallScope,
				// so the query store has not been notified yet after this call.
				const UScriptStruct* ColumnStruct = TedsInterface->GenerateDynamicColumnType(
					*FTestDynamicTag::StaticStruct(), Key);
				TestNotNull("Generated struct should be valid", ColumnStruct);
				if (!ColumnStruct)
				{
					return;
				}

				// Identity is carried by the generated type itself, so it is available before any drain.
				TestEqual("Identifier should be available before drain", ColumnUtils::GetDynamicColumnIdentifier(ColumnStruct), Key);

				// AddRow uses FActiveCallScope, which triggers FlushDeferred on scope exit. That drains the
				// pending notifications, announcing the column to the query store.
				CreateTestRow(TestTable);

				// Column should be usable in a query — NotifyNewDynamicColumn fired during the drain.
				const RowHandle Row = CreateTestRow(TestTable);
				TedsInterface->AddColumn<FTestDynamicTag>(Row, Key);

				int32 MatchCount = 0;
				const QueryHandle Query = RegisterQuery(
					Select().
					Where(TColumn<FTestDynamicTag>(Key)).
					Compile());
				TedsInterface->RunQuery(Query, CreateDirectQueryCallbackBinding(
					[&MatchCount](IDirectQueryContext& Context, const RowHandle*)
					{
						MatchCount += Context.GetRowCount();
					}));
				TestEqual("Query should find exactly the row after drain", 1, MatchCount);
			});

			It(TEXT("Identity_ReverseLookup"), EAsyncExecution::TaskGraphMainThread, [this]()
			{
				const FName TagKey(*FString::Printf(TEXT("ReverseLookupTag_%s"), *FGuid::NewGuid().ToString()));
				const FName ColumnKey(*FString::Printf(TEXT("ReverseLookupColumn_%s"), *FGuid::NewGuid().ToString()));

				const UScriptStruct* TagType = TedsInterface->GenerateDynamicColumnType(*FTestDynamicTag::StaticStruct(), TagKey);
				const UScriptStruct* ColumnType = TedsInterface->GenerateDynamicColumnType(*FTestDynamicColumn::StaticStruct(), ColumnKey);

				CreateTestRow(TestTable);

				if (TagType != nullptr && ColumnType != nullptr)
				{
					TestTrue("Tag type should report as derived from a dynamic template",
						ColumnUtils::IsDerivedFromDynamicTemplate(TagType));
					TestTrue("Column type should report as derived from a dynamic template",
						ColumnUtils::IsDerivedFromDynamicTemplate(ColumnType));

					TestEqual("Tag identifier should round-trip", TagKey, ColumnUtils::GetDynamicColumnIdentifier(TagType));
					TestEqual("Column identifier should round-trip", ColumnKey, ColumnUtils::GetDynamicColumnIdentifier(ColumnType));
				}
				else
				{
					AddError(TEXT("Generated struct should be valid"));
				}
			});

			It(TEXT("Identity_Discrimination"), EAsyncExecution::TaskGraphMainThread, [this]()
			{
				const FName Key(*FString::Printf(TEXT("DiscriminationKey_%s"), *FGuid::NewGuid().ToString()));
				const UScriptStruct* GeneratedType = TedsInterface->GenerateDynamicColumnType(*FTestDynamicTag::StaticStruct(), Key);
				CreateTestRow(TestTable);

				const UScriptStruct* TemplateType = FTestDynamicTag::StaticStruct();
				const UScriptStruct* StaticType = FTestColumnA::StaticStruct();

				if (GeneratedType != nullptr)
				{
					TestTrue("Generated type is derived from a dynamic template", ColumnUtils::IsDerivedFromDynamicTemplate(GeneratedType));
					TestFalse("A template is not itself derived from a dynamic template",
						ColumnUtils::IsDerivedFromDynamicTemplate(TemplateType));
					TestFalse("A static column is not derived from a dynamic template",
						ColumnUtils::IsDerivedFromDynamicTemplate(StaticType));

					TestTrue("A template reports as a dynamic template", ColumnUtils::IsDynamicTemplate(TemplateType));
					TestFalse("A static column is not a dynamic template", ColumnUtils::IsDynamicTemplate(StaticType));

					TestEqual("A template has no identifier", FName(), ColumnUtils::GetDynamicColumnIdentifier(TemplateType));
					TestEqual("A static column has no identifier", FName(), ColumnUtils::GetDynamicColumnIdentifier(StaticType));
				}
				else
				{
					AddError(TEXT("Generated struct should be valid"));
				}
			});

			It(TEXT("Identity_MatchesTemplateLayout"), EAsyncExecution::TaskGraphMainThread, [this]()
			{
				const FName Key(*FString::Printf(TEXT("LayoutKey_%s"), *FGuid::NewGuid().ToString()));
				const UScriptStruct* Template = FTestDynamicColumn::StaticStruct();
				const UScriptStruct* GeneratedType = TedsInterface->GenerateDynamicColumnType(*Template, Key);

				if (GeneratedType != nullptr)
				{
					// The generated type only subclasses the template and adds no properties, so instance layout and the
					// C++ struct ops must be identical to the template's.
					TestEqual("Generated struct size should match the template", Template->GetStructureSize(), GeneratedType->GetStructureSize());
					TestTrue("Generated struct's super should be the template", GeneratedType->GetSuperStruct() == Template);
					TestTrue("Generated struct should derive from the template", GeneratedType->IsChildOf(Template));

					// UTedsDynamicColumn::PrepareCppStructOps adopts the template's ops, so construct, copy and destroy
					// run the template's native C++ operations rather than the property chain.
					TestNotNull("The native template should have CppStructOps", Template->GetCppStructOps());
					TestTrue("Generated struct should adopt the template's CppStructOps",
						GeneratedType->GetCppStructOps() == Template->GetCppStructOps());
					TestFalse("Adopting ops must not mark the generated struct native",
						(GeneratedType->StructFlags & STRUCT_Native) != 0);

					// Round-trip a non-trivial member through an actual row to prove the layout is usable, not just equal in size.
					const RowHandle Row = CreateTestRow(TestTable);
					TedsInterface->AddColumn<FTestDynamicColumn>(Row, Key);
					FTestDynamicColumn* Stored = TedsInterface->GetColumn<FTestDynamicColumn>(Row, Key);
					if (Stored != nullptr)
					{
						Stored->IntArray = { 7, 8, 9 };
						const FTestDynamicColumn* ReadBack = TedsInterface->GetColumn<FTestDynamicColumn>(Row, Key);
						if (ReadBack != nullptr && ReadBack->IntArray.Num() == 3)
						{
							TestEqual("Stored array contents should round-trip", 8, ReadBack->IntArray[1]);
						}
						else
						{
							AddError(TEXT("Dynamic column should still be retrievable with its contents after writing to it"));
						}
					}
					else
					{
						AddError(TEXT("Dynamic column should be retrievable from the row"));
					}
				}
				else
				{
					AddError(TEXT("Generated struct should be valid"));
				}
			});

			It(TEXT("TableVariant_ResolvesSourceTable"), EAsyncExecution::TaskGraphMainThread, [this]()
			{
				using namespace UE::Editor::DataStorage::Queries;

				// Adding a column that the registered table does not declare moves the row to a new archetype, which reaches
				// FTableManager::OnNewArchetype. That path recovers the source table's name from the table id tag's identity and
				// asserts if it cannot resolve it, so this exercises the identity lookup that Phase 1 replaces.
				// The per-run identifier keeps the resulting composition unique, otherwise the archetype is created once per
				// process and every later run in the same session is served from FTableManager's cache without reaching that path.
				const FName Key(*FString::Printf(TEXT("VariantKey_%s"), *FGuid::NewGuid().ToString()));
				const RowHandle Row = CreateTestRow(TestTable);
				TedsInterface->AddColumn<FTestColumnB>(Row);
				TedsInterface->AddColumn<FTestDynamicColumn>(Row, Key);

				int32 MatchCount = 0;
				const QueryHandle Query = RegisterQuery(
					Select().
					Where(TColumn<FTestColumnA>() && TColumn<FTestColumnB>()).
					Compile());
				TedsInterface->RunQuery(Query, CreateDirectQueryCallbackBinding(
					[&MatchCount](IDirectQueryContext& Context, const RowHandle*)
					{
						MatchCount += Context.GetRowCount();
					}));
				TestEqual("Variant row should still be queryable through its table's columns", 1, MatchCount);
			});

			It(TEXT("WildcardCondition_MatchesAnyVariant"), EAsyncExecution::TaskGraphMainThread, [this]()
			{
				using namespace UE::Editor::DataStorage::Queries;

				// A dynamic column condition without an identifier matches any variant of the template.
				const QueryHandle Query = RegisterQuery(
					Select().
					Where(TColumn<FTestColumnA>() && TColumn<FTestDynamicColumn>()).
					Compile());

				const FName Key(*FString::Printf(TEXT("WildcardKey_%s"), *FGuid::NewGuid().ToString()));
				const RowHandle WithVariant = CreateTestRow(TestTable);
				const RowHandle WithoutVariant = CreateTestRow(TestTable);
				TedsInterface->AddColumn<FTestDynamicColumn>(WithVariant, Key);

				TArray<RowHandle> Matched;
				TedsInterface->RunQuery(Query, CreateDirectQueryCallbackBinding(
					[&Matched](IDirectQueryContext& Context, const RowHandle* CallbackRows)
					{
						Matched.Append(MakeConstArrayView(CallbackRows, Context.GetRowCount()));
					}));

				TestTrue("Row with a variant should match", Matched.Contains(WithVariant));
				TestFalse("Row without a variant should not match", Matched.Contains(WithoutVariant));
			});

			It(TEXT("Layout_InheritsTemplateProperties"), EAsyncExecution::TaskGraphMainThread, [this]()
			{
				// SetSuperStruct plus StaticLink is what gives a generated type its properties. Without them the
				// reflection-driven construct/copy/destroy below has nothing to work with.
				const FName Key(*FString::Printf(TEXT("PropertyLayoutKey_%s"), *FGuid::NewGuid().ToString()));
				const UScriptStruct* Generated = TedsInterface->GenerateDynamicColumnType(*FTestDynamicColumn::StaticStruct(), Key);
				const UScriptStruct* Template = FTestDynamicColumn::StaticStruct();

				if (Generated == nullptr)
				{
					AddError(TEXT("Generated struct should be valid"));
					return;
				}

				const FProperty* TemplateProperty = Template->FindPropertyByName(TEXT("TestString"));
				const FProperty* GeneratedProperty = Generated->FindPropertyByName(TEXT("TestString"));
				TestNotNull("Template should declare the UPROPERTY member", TemplateProperty);
				TestNotNull("Generated type should inherit the template's UPROPERTY member", GeneratedProperty);

				if (TemplateProperty != nullptr && GeneratedProperty != nullptr)
				{
					TestEqual("Inherited property should sit at the template's offset",
						GeneratedProperty->GetOffset_ForInternal(), TemplateProperty->GetOffset_ForInternal());
				}

				int32 TemplatePropertyCount = 0;
				for (TFieldIterator<FProperty> It(Template); It; ++It)
				{
					++TemplatePropertyCount;
				}
				int32 GeneratedPropertyCount = 0;
				for (TFieldIterator<FProperty> It(Generated); It; ++It)
				{
					++GeneratedPropertyCount;
				}
				TestEqual("Generated type should expose exactly the template's properties", GeneratedPropertyCount, TemplatePropertyCount);

				// The non-UPROPERTY member is deliberately absent from reflection, which is what the copy test relies on.
				TestNull("Non-UPROPERTY member should have no FProperty", Generated->FindPropertyByName(TEXT("IntArray")));
			});

			It(TEXT("Layout_ReflectionCopyCarriesMembers"), EAsyncExecution::TaskGraphMainThread, [this]()
			{
				// CopyScriptStruct only reaches the template's native copy when STRUCT_CopyNative is set, which
				// requires the adopted CppStructOps. Without it the copy iterates FProperty entries and leaves
				// non-UPROPERTY members behind. Mass reaches this through MoveAssignScriptStruct in
				// FMassArchetypeData::BatchSetFragmentValues, the payload path column batching builds on.
				const FName Key(*FString::Printf(TEXT("ReflectionCopyKey_%s"), *FGuid::NewGuid().ToString()));
				const UScriptStruct* Generated = TedsInterface->GenerateDynamicColumnType(*FTestDynamicColumn::StaticStruct(), Key);

				if (Generated == nullptr)
				{
					AddError(TEXT("Generated struct should be valid"));
					return;
				}

				const int32 Size = Generated->GetStructureSize();
				void* Source = FMemory::Malloc(Size, Generated->GetMinAlignment());
				void* Destination = FMemory::Malloc(Size, Generated->GetMinAlignment());
				Generated->InitializeStruct(Source);
				Generated->InitializeStruct(Destination);

				FTestDynamicColumn* Typed = static_cast<FTestDynamicColumn*>(Source);
				Typed->TestString = TEXT("Persisted");
				Typed->IntArray = { 1, 2, 3 };

				Generated->CopyScriptStruct(Destination, Source);

				FTestDynamicColumn* Copied = static_cast<FTestDynamicColumn*>(Destination);
				TestEqual("UPROPERTY member should be carried by CopyScriptStruct", Copied->TestString, FString(TEXT("Persisted")));
				TestEqual("Non-UPROPERTY member should be carried by CopyScriptStruct", Copied->IntArray.Num(), 3);

				Generated->DestroyStruct(Source);
				Generated->DestroyStruct(Destination);
				FMemory::Free(Source);
				FMemory::Free(Destination);
			});

			It(TEXT("ColumnData_MembersSurviveArchetypeChange"), EAsyncExecution::TaskGraphMainThread, [this]()
			{
				// End-to-end consequence of the two tests above, through a real archetype migration.
				const FName Key(*FString::Printf(TEXT("MigrationKey_%s"), *FGuid::NewGuid().ToString()));
				const RowHandle Row = CreateTestRow(TestTable);

				TedsInterface->AddColumn(Row, Key, FTestDynamicColumn
				{
					.TestString = TEXT("Persisted"),
					.IntArray = { 1, 2, 3 }
				});

				// Adding a column the test table doesn't have moves the row to a different archetype.
				TedsInterface->AddColumn<FTestColumnInt>(Row);

				const FTestDynamicColumn* Column = TedsInterface->GetColumn<FTestDynamicColumn>(Row, Key);
				if (Column == nullptr)
				{
					AddError(TEXT("Dynamic column should survive an archetype change"));
					return;
				}

				TestEqual("UPROPERTY member should survive the archetype change", Column->TestString, FString(TEXT("Persisted")));
				TestEqual("Non-UPROPERTY member should survive the archetype change", Column->IntArray.Num(), 3);
			});

			It(TEXT("AsyncFlag_ClearedAtCreation"), EAsyncExecution::TaskGraphMainThread, [this]()
			{
				// The only test that asserts on the Async flag. Async(EAsyncExecution::Thread) guarantees a worker, unlike the
				// ParallelFor tests where the calling thread can run the iterations. Generation clears the flag before
				// returning, so no drain is needed to make the struct safe from CancelAsyncLoading.
				const FName Key(*FString::Printf(TEXT("OffThreadKey_%s"), *FGuid::NewGuid().ToString()));

				const UScriptStruct* GeneratedType = Async(EAsyncExecution::Thread, [this, Key]()
					{
						return TedsInterface->GenerateDynamicColumnType(*FTestDynamicTag::StaticStruct(), Key);
					}).Get();

				if (GeneratedType != nullptr)
				{
					TestFalse("Off-thread generation should leave no Async flag set",
						GeneratedType->HasAnyInternalFlags(EInternalObjectFlags::Async));
					TestTrue("Off-thread generation should leave the struct rooted",
						GeneratedType->IsRooted());
				}
				else
				{
					AddError(TEXT("Off-thread generation should produce a valid struct"));
				}
			});

			It(TEXT("ValueTag_GeneratesSharedColumn"), EAsyncExecution::TaskGraphMainThread, [this]()
			{
				// Value tags are the third template base type allowed by GenerateColumn, alongside FColumn and FTag. They route
				// through FValueTagManager and produce a shared column, and had no coverage anywhere before this.
				const FName Tag(*FString::Printf(TEXT("ValueTagKey_%s"), *FGuid::NewGuid().ToString()));
				const RowHandle Row = CreateTestRow(TestTable);
				TedsInterface->AddColumn<FValueTag>(Row, Tag, FName(TEXT("SomeValue")));

				bool bFoundSharedColumn = false;
				TedsInterface->ListColumns(Row, [&bFoundSharedColumn](const UScriptStruct& ColumnType)
					{
						if (ColumnType.IsChildOf(FTedsValueTagColumn::StaticStruct()))
						{
							bFoundSharedColumn = true;
						}
					});
				TestTrue("Value tag should add a column derived from the shared column template", bFoundSharedColumn);

				TedsInterface->RemoveColumn<FValueTag>(Row, Tag);
			});

			It(TEXT("RemoveDynamicColumn"), EAsyncExecution::TaskGraphMainThread, [this]()
			{
				const FName Key(*FString::Printf(TEXT("RemoveKey_%s"), *FGuid::NewGuid().ToString()));
				const RowHandle Row = CreateTestRow(TestTable);
				TedsInterface->AddColumn<FTestDynamicTag>(Row, Key);

				const UScriptStruct* Type = TedsInterface->FindDynamicColumnType<FTestDynamicTag>(Key);
				if (Type != nullptr)
				{
					TestTrue("Column should be present after add", TedsInterface->HasColumns(Row, MakeConstArrayView({ Type })));
					TedsInterface->RemoveColumn<FTestDynamicTag>(Row, Key);
					TestFalse("Column should be absent after remove", TedsInterface->HasColumns(Row, MakeConstArrayView({ Type })));
				}
				else
				{
					AddError(TEXT("Added dynamic column should be findable"));
				}
			});

			It(TEXT("FindDynamicColumnType_UnknownIdentifier"), EAsyncExecution::TaskGraphMainThread, [this]()
			{
				// Find is a pure lookup and must not generate on demand, otherwise callers cannot distinguish
				// "not created yet" from "created just now".
				const FName Key(*FString::Printf(TEXT("NeverGenerated_%s"), *FGuid::NewGuid().ToString()));
				TestNull("A never-generated identifier should not resolve",
					TedsInterface->FindDynamicColumnType<FTestDynamicTag>(Key));
			});

			It(TEXT("AddColumnsFromDescriptions_Direct"), EAsyncExecution::TaskGraphMainThread, [this]()
			{
				using namespace UE::Editor::DataStorage::Queries;

				// Fresh identifiers so the call has to generate the types rather than find existing ones.
				const FName TagKey(*FString::Printf(TEXT("DescriptionsDirectTag_%s"), *FGuid::NewGuid().ToString()));
				const FName ColumnKey(*FString::Printf(TEXT("DescriptionsDirectColumn_%s"), *FGuid::NewGuid().ToString()));
				const FDynamicColumnDescription Descriptions[] =
				{
					{ .TemplateType = FTestDynamicTag::StaticStruct(), .Identifier = TagKey },
					{ .TemplateType = FTestDynamicColumn::StaticStruct(), .Identifier = ColumnKey }
				};
				const RowHandle TargetRows[] = { CreateTestRow(TestTable), CreateTestRow(TestTable) };

				TedsInterface->AddColumns(MakeConstArrayView(TargetRows), MakeConstArrayView(Descriptions));

				for (RowHandle Row : TargetRows)
				{
					TestTrue("Direct call should add every described column immediately",
						TedsInterface->HasColumns(Row, TColumn<FTestDynamicTag>(TagKey), TColumn<FTestDynamicColumn>(ColumnKey)));
				}
			});

			It(TEXT("AddColumnsFromDescriptions_Processor"), EAsyncExecution::TaskGraphMainThread, [this]()
			{
				using namespace UE::Editor::DataStorage::Queries;

				// The trigger tag limits the processor to this test's row, and the fresh identifiers make the processor generate
				// the described types itself.
				const FName TriggerKey(*FString::Printf(TEXT("DescriptionsProcessorTrigger_%s"), *FGuid::NewGuid().ToString()));
				const FName TagKey(*FString::Printf(TEXT("DescriptionsProcessorTag_%s"), *FGuid::NewGuid().ToString()));
				const FName ColumnKey(*FString::Printf(TEXT("DescriptionsProcessorColumn_%s"), *FGuid::NewGuid().ToString()));
				const FDynamicColumnDescription Descriptions[] =
				{
					{ .TemplateType = FTestDynamicTag::StaticStruct(), .Identifier = TagKey },
					{ .TemplateType = FTestDynamicColumn::StaticStruct(), .Identifier = ColumnKey }
				};
				const RowHandle Row = CreateTestRow(TestTable);
				TedsInterface->AddColumn<FTestDynamicTag>(Row, TriggerKey);

				const QueryHandle Processor = TedsInterface->RegisterQuery(
					Select(
						TEXT("Add columns from dynamic column descriptions"),
						FProcessor(EQueryTickPhase::DuringPhysics, TedsInterface->GetQueryTickGroupName(EQueryTickGroups::Update)),
						[&Descriptions](IQueryContext& Context, const RowHandle* CallbackRows)
						{
							Context.AddColumns(MakeConstArrayView(CallbackRows, Context.GetRowCount()), MakeConstArrayView(Descriptions));
						})
					.Where(TColumn<FTestDynamicTag>(TriggerKey))
					.Compile());

				FTickableEditorObject::TickObjects(-1.f);
				TedsInterface->UnregisterQuery(Processor);

				TestTrue("Processor call should add every described column once its deferred command runs",
					TedsInterface->HasColumns(Row, TColumn<FTestDynamicTag>(TagKey), TColumn<FTestDynamicColumn>(ColumnKey)));
			});
#if WITH_EDITOR
			It(TEXT("AddColumnsFromDescriptions_ProcessorOnReservedRow"), EAsyncExecution::TaskGraphMainThread, [this]()
			{
				using namespace UE::Editor::DataStorage::Queries;

				const FName TriggerKey(*FString::Printf(TEXT("DescriptionsReservedTrigger_%s"), *FGuid::NewGuid().ToString()));
				const FName TagKey(*FString::Printf(TEXT("DescriptionsReservedTag_%s"), *FGuid::NewGuid().ToString()));
				const FName ColumnKey(*FString::Printf(TEXT("DescriptionsReservedColumn_%s"), *FGuid::NewGuid().ToString()));
				const FDynamicColumnDescription Descriptions[] =
				{
					{ .TemplateType = FTestDynamicTag::StaticStruct(), .Identifier = TagKey },
					{ .TemplateType = FTestDynamicColumn::StaticStruct(), .Identifier = ColumnKey }
				};
				const RowHandle TriggerRow = CreateTestRow(TestTable);
				TedsInterface->AddColumn<FTestDynamicTag>(TriggerRow, TriggerKey);
				const RowHandle Reserved = TedsInterface->ReserveRow();
				Rows.Add(Reserved);

				const QueryHandle Processor = TedsInterface->RegisterQuery(
					Select(
						TEXT("Add columns from dynamic column descriptions to a reserved row"),
						FProcessor(EQueryTickPhase::DuringPhysics, TedsInterface->GetQueryTickGroupName(EQueryTickGroups::Update)),
						[&Descriptions, Reserved](IQueryContext& Context, const RowHandle*)
						{
							Context.AddColumns(MakeConstArrayView(&Reserved, 1), MakeConstArrayView(Descriptions));
						})
					.Where(TColumn<FTestDynamicTag>(TriggerKey))
					.Compile());

				// The processor's Mass command finds the row still reserved, so it hands the add to the TEDS command buffer.
				FTickableEditorObject::TickObjects(-1.f);
				TedsInterface->UnregisterQuery(Processor);
				TestFalse("Reserved row should not be assigned until it's added to a table", TedsInterface->IsRowAssigned(Reserved));

				TedsInterface->AddRow(Reserved, TestTable);
				TestFalse("Queued columns should not be present before the command buffer is processed",
					TedsInterface->HasColumns(Reserved, TColumn<FTestDynamicTag>(TagKey), TColumn<FTestDynamicColumn>(ColumnKey)));

				FTickableEditorObject::TickObjects(-1.f);

				TestTrue("Queued columns should be added once the reserved row is assigned and the command buffer is processed",
					TedsInterface->HasColumns(Reserved, TColumn<FTestDynamicTag>(TagKey), TColumn<FTestDynamicColumn>(ColumnKey)));
			});
#endif // WITH_EDITOR
		});

		AfterEach([this]()
		{
			Identifiers.Empty(Identifiers.Num());
			for (RowHandle Row : Rows)
			{
				TedsInterface->RemoveRow(Row);
			}
			Rows.Empty(Rows.Num());

			for (QueryHandle QueryHandle : QueryHandles)
			{
				TedsInterface->UnregisterQuery(QueryHandle);
			}
			QueryHandles.Empty(QueryHandles.Num());

			TedsInterface = nullptr;
		});
	}
} // namespace UE::Editor::DataStorage::Tests

#undef TEST_IDENTIFIER_2
#undef TEST_IDENTIFIER_1
#undef TEST_IDENTIFIER_0

#endif // WITH_TESTS
