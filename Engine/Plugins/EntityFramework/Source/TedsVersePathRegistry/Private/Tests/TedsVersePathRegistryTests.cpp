// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/Build.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Algo/Sort.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/StringView.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "DataStorage/Features.h"
#include "DataStorage/MapKey.h"
#include "Elements/Columns/TedsTypeInfoColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "TedsVersePathAccess.h"
#include "TedsVersePathRegistry.h"
#include "TedsVersePathSyncImpl.h"
#include "Templates/UniquePtr.h"
#include "Tests/FakeVersePathRegistry.h"
#include "Verse/VersePathRegistry.h"
#include "VersePathRowUtils.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

namespace UE::Editor::DataStorage::VersePathRegistryApi::Tests
{
	using EFlags = UE::VersePathRegistry::EFlags;
	using EPathKind = UE::VersePathRegistry::EPathKind;
	using FFakeVersePathDesc = VersePathSync::Tests::FFakeVersePathDesc;
	using FFakeVersePathRegistry = VersePathSync::Tests::FFakeVersePathRegistry;
	using FWriterImpl = UTedsVersePathRegistryFactory::FWriterImpl;
	using FError = UE::UnifiedError::FError;
	using ESetting = EVersePathAccessSetting;

	/**
	 * Checks the public Verse path row and access functions against rows a Verse compile produces. A fake registry feeds the real
	 * sync writer, so rows carry the kinds, flags, access levels and grants of compiled code, and every check goes through the API that
	 * callers use. Every path lives under a per-test domain that AfterEach removes.
	 */
	BEGIN_DEFINE_SPEC(FVersePathRegistryApiSpec, "Editor.DataStorage.VersePathRegistry.Api",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

		ICoreProvider* Storage = nullptr;
		TUniquePtr<FFakeVersePathRegistry> Registry;
		TUniquePtr<FWriterImpl> Writer;
		FString Domain;

		/** The test's domain followed by Suffix, e.g. Path(TEXT("/Mod/Holder")). */
		FString Path(const TCHAR* Suffix) const
		{
			return Domain + Suffix;
		}

		/** Sends what the fake registry recorded since the last call to the writer, as a compile would. */
		void Compile()
		{
			Writer->OnVprAppended(*Storage, Registry->TakeEvents());
		}

		RowHandle RowAt(const FString& VersePath) const
		{
			return ResolveVersePathRow(*Storage, VersePath).GetValueOr(FTedsRowHandle{});
		}

		EVersePathKind KindAt(const FString& VersePath) const
		{
			return GetVersePathKind(*Storage, RowAt(VersePath)).GetValueOr(EVersePathKind::Undetermined);
		}

		/** Fails the test when the flag can't be read, so a missing row can't pass a check that a flag is unset. */
		bool HasFlag(RowHandle Row, EVersePathFlag Flag)
		{
			const TValueOrError<bool, FError> Result = HasVersePathFlag(*Storage, Row, Flag);
			TestTrue(TEXT("The flag can be read"), Result.HasValue());
			return Result.HasValue() && Result.GetValue();
		}

		RowHandle ParentOf(RowHandle Row) const
		{
			return GetVersePathParentRow(*Storage, Row).GetValueOr(FTedsRowHandle{});
		}

		TArray<RowHandle> GranteesOf(RowHandle Row, ESetting Setting) const
		{
			return GetVersePathAccessGranteeRows(*Storage, Row, Setting).GetValueOr(TArray<RowHandle>());
		}

		void TestAccessLevel(const TCHAR* What, const TValueOrError<EVerseAccessLevel, FError>& Actual, EVerseAccessLevel Expected)
		{
			TestEqual(What, Actual.HasValue() ? FString(LexToString(Actual.GetValue())) : FString(TEXT("(error)")), FString(LexToString(Expected)));
		}

		template <typename ValueType, typename ErrorType>
		void TestFailsWith(const TCHAR* What, const TValueOrError<ValueType, FError>& Result, const ErrorType& Expected)
		{
			TestTrue(What, Result.HasError() && Result.GetError() == Expected);
		}

		/** Type info rows a test adds, removed after the test. */
		TArray<RowHandle> TypeInfoRows;

		/** Adds a class type info row for VersePath, as TedsTypeInfo does for a loaded class. */
		RowHandle AddClassTypeInfoRow(const FString& VersePath)
		{
			const RowHandle Row = Storage->AddRow(Storage->FindTable(TypeInfo::TypeTableName));
			Storage->AddColumn<FTypeInfoTag>(Row);
			Storage->AddColumn<FClassTypeInfoTag>(Row);
			Storage->AddColumn(Row, FTypeInfoVersePathColumn{ .VersePath = FText::FromString(VersePath) });
			TypeInfoRows.Add(Row);
			return Row;
		}

		bool IsTypeInfoRowOf(RowHandle TypeInfoRow, RowHandle VersePathRow) const
		{
			return GetVersePathTypeInfoRow(*Storage, VersePathRow).GetValueOr(FTedsRowHandle{}) == TypeInfoRow;
		}

		/** Ticker handles of the waits a test starts, removed after the test. */
		TArray<FTSTicker::FDelegateHandle> WaitTickerHandles;

		/** Calls Done once Condition is true, or after MaxFrames frames, so a query of a later TEDS update can run first. */
		void WaitUntil(TFunction<bool()> Condition, const FDoneDelegate& Done, int32 MaxFrames = 60)
		{
			WaitTickerHandles.Add(FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
				[Condition = MoveTemp(Condition), Done, FramesLeft = MaxFrames](float) mutable
				{
					FramesLeft--;
					if (Condition() || FramesLeft <= 0)
					{
						Done.Execute();
						return false;
					}
					return true;
				})));
		}

		/** Paths a test grants without declaring them, so their stub rows are removed too. */
		TArray<FString> StubPaths;

		/** Removes every row at a declared or stub path or one of its ancestors, deepest first, then their mappings. */
		void RemoveEverythingUnderDomain()
		{
			TArray<FString> Paths = Registry->GetEverDeclaredPaths().Array();
			Paths.Append(StubPaths);
			TSet<FString> Keys;
			for (const FString& TestPath : Paths)
			{
				for (FString Key = NormalizeVersePathForLookup(TestPath); !Key.IsEmpty(); Key = GetParentVersePath(Key))
				{
					Keys.Add(Key);
				}
			}

			TArray<FString> SortedKeys = Keys.Array();
			Algo::Sort(SortedKeys, [](const FString& Lhs, const FString& Rhs) -> bool
				{
					return Lhs.Len() > Rhs.Len();
				});
			for (const FString& Key : SortedKeys)
			{
				const RowHandle Row = Storage->LookupMappedRow(VersePathMappingDomain, FMapKeyView(Key));
				if (Storage->IsRowAvailable(Row))
				{
					Storage->RemoveRow(Row);
				}
				Storage->RemoveRowMapping(VersePathMappingDomain, FMapKeyView(Key));
			}
		}

	END_DEFINE_SPEC(FVersePathRegistryApiSpec)

	void FVersePathRegistryApiSpec::Define()
	{
		BeforeEach([this]()
		{
			Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
			if (!TestNotNull(TEXT("TEDS is available"), Storage))
			{
				return;
			}

			Registry = MakeUnique<FFakeVersePathRegistry>();
			const FWriterImpl::FInit Init{
				.VersePathTable = Storage->FindTable(VersePathTableName),
				.VersePathDomainTable = Storage->FindTable(VersePathDomainTableName),
				.VersePathModuleTable = Storage->FindTable(VersePathModuleTableName),
				.VersePathClassTable = Storage->FindTable(VersePathClassTableName),
				.VersePathInterfaceTable = Storage->FindTable(VersePathInterfaceTableName),
				.VersePathFunctionTable = Storage->FindTable(VersePathFunctionTableName),
				.VersePathFieldTable = Storage->FindTable(VersePathFieldTableName),
				.VersePathAliasTable = Storage->FindTable(VersePathAliasTableName),
				.VersePathChildOfRelation = Storage->FindRelationType(VersePathChildOfRelationName),
				.VersePathSubClassRelation = Storage->FindRelationType(VersePathSubClassRelationName),
				.VersePathImplementsRelation = Storage->FindRelationType(VersePathImplementsRelationName),
				.VersePathGrantsReadAccessRelation = Storage->FindRelationType(VersePathGrantsReadAccessRelationName),
				.VersePathGrantsWriteAccessRelation = Storage->FindRelationType(VersePathGrantsWriteAccessRelationName),
				.VersePathGrantsConstructionAccessRelation = Storage->FindRelationType(VersePathGrantsConstructionAccessRelationName),
				.Registry = Registry.Get(),
			};
			const bool bRegistryRegistered = Init.VersePathClassTable != InvalidTableHandle
				&& Init.VersePathChildOfRelation != InvalidRelationTypeHandle
				&& GetVersePathRootRow(*Storage).GetValueOr(FTedsRowHandle{}) != InvalidRowHandle;
			if (!TestTrue(TEXT("The Verse path registry is registered"), bRegistryRegistered))
			{
				return;
			}

			// Lowercase hex, because lookups lowercase the domain segment.
			Domain = FString::Printf(TEXT("/tedsvprapitests%s@epicgames.com"), *FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower());
			Writer = MakeUnique<FWriterImpl>(Init);
		});

		AfterEach([this]()
		{
			for (const FTSTicker::FDelegateHandle& WaitTickerHandle : WaitTickerHandles)
			{
				FTSTicker::RemoveTicker(WaitTickerHandle);
			}
			WaitTickerHandles.Reset();
			if (Storage && Registry)
			{
				RemoveEverythingUnderDomain();
			}
			if (Storage)
			{
				for (const RowHandle Row : TypeInfoRows)
				{
					if (Storage->IsRowAvailable(Row))
					{
						Storage->RemoveRow(Row);
					}
				}
			}
			TypeInfoRows.Reset();
			StubPaths.Reset();
			Writer.Reset();
			Registry.Reset();
		});

		Describe("Reading compiled rows", [this]()
		{
			It("ReportsTheKindOfEachCompiledDefinition", [this]()
			{
				Registry->Add({.Path = Path(TEXT("/Mod")), .Kind = EPathKind::Module});
				Registry->Add({.Path = Path(TEXT("/Mod/Holder")), .Kind = EPathKind::Class});
				Registry->Add({.Path = Path(TEXT("/Mod/Shape")), .Kind = EPathKind::Interface});
				Registry->Add({.Path = Path(TEXT("/Mod/Holder/Count")), .Kind = EPathKind::Data});
				Registry->Add({.Path = Path(TEXT("/Mod/Nickname")), .Kind = EPathKind::Alias});
				Compile();

				TestTrue(TEXT("The compile's domain is a Domain"), KindAt(Domain) == EVersePathKind::Domain);
				TestTrue(TEXT("A module is a Module"), KindAt(Path(TEXT("/Mod"))) == EVersePathKind::Module);
				TestTrue(TEXT("A class is a Class"), KindAt(Path(TEXT("/Mod/Holder"))) == EVersePathKind::Class);
				TestTrue(TEXT("An interface is an Interface"), KindAt(Path(TEXT("/Mod/Shape"))) == EVersePathKind::Interface);
				TestTrue(TEXT("A data member is a Field"), KindAt(Path(TEXT("/Mod/Holder/Count"))) == EVersePathKind::Field);
				TestTrue(TEXT("An alias is an Alias"), KindAt(Path(TEXT("/Mod/Nickname"))) == EVersePathKind::Alias);
				TestTrue(TEXT("The registry's root is the Root"),
					GetVersePathKind(*Storage, GetVersePathRootRow(*Storage).GetValueOr(FTedsRowHandle{})).GetValueOr(EVersePathKind::Undetermined)
						== EVersePathKind::Root);
			});

			It("ReportsOnlyTheFlagsTheCompileSet", [this]()
			{
				Registry->Add({.Path = Path(TEXT("/Mod")), .Kind = EPathKind::Module});
				Registry->Add({.Path = Path(TEXT("/Mod/Shape")), .Kind = EPathKind::Class, .Flags = EFlags::Abstract});
				Registry->Add({.Path = Path(TEXT("/Mod/Square")), .Kind = EPathKind::Class, .Flags = EFlags::Final});
				Registry->Add({.Path = Path(TEXT("/Mod/Square/Size")), .Kind = EPathKind::Data,
					.Flags = EFlags::Var | EFlags::IgnoreAccessSpecifiers});
				Compile();

				const RowHandle ModRow = RowAt(Path(TEXT("/Mod")));
				const RowHandle ShapeRow = RowAt(Path(TEXT("/Mod/Shape")));
				const RowHandle SquareRow = RowAt(Path(TEXT("/Mod/Square")));
				const RowHandle SizeRow = RowAt(Path(TEXT("/Mod/Square/Size")));

				TestTrue(TEXT("An abstract class is Abstract"), HasFlag(ShapeRow, EVersePathFlag::Abstract));
				TestFalse(TEXT("An abstract class isn't Final"), HasFlag(ShapeRow, EVersePathFlag::Final));
				TestTrue(TEXT("A final class is Final"), HasFlag(SquareRow, EVersePathFlag::Final));
				TestFalse(TEXT("A final class isn't Abstract"), HasFlag(SquareRow, EVersePathFlag::Abstract));
				TestTrue(TEXT("A var field is Var"), HasFlag(SizeRow, EVersePathFlag::Var));
				TestTrue(TEXT("A field with its access specifier waived has IgnoreAccessSpecifiers"),
					HasFlag(SizeRow, EVersePathFlag::IgnoreAccessSpecifiers));
				TestFalse(TEXT("A module outside an Epic domain isn't an epic_internal scope"), HasFlag(ModRow, EVersePathFlag::EpicInternalScope));
			});

			It("RoundTripsAFieldPathThroughItsPathString", [this]()
			{
				// Field paths use '.' after a class, and lookups must accept that form.
				Registry->Add({.Path = Path(TEXT("/Mod")), .Kind = EPathKind::Module});
				Registry->Add({.Path = Path(TEXT("/Mod/Holder")), .Kind = EPathKind::Class});
				Registry->Add({.Path = Path(TEXT("/Mod/Holder/Count")), .Kind = EPathKind::Data});
				Compile();

				const RowHandle CountRow = RowAt(Path(TEXT("/Mod/Holder/Count")));
				const FString CountPath = GetVersePathStringForRow(*Storage, CountRow).GetValueOr(FString());
				TestEqual(TEXT("A field under a class is written with '.'"), CountPath, Path(TEXT("/Mod/Holder.Count")));
				TestEqual(TEXT("That string resolves back to the field"), RowAt(CountPath), CountRow);
				TestEqual(TEXT("The field's name is its last segment"),
					GetVersePathName(*Storage, CountRow).GetValueOr(NAME_None), FName(TEXT("Count")));
			});

			It("PutsTheCompiledDomainUnderTheVersePathRoot", [this]()
			{
				Registry->Add({.Path = Path(TEXT("/Mod")), .Kind = EPathKind::Module});
				Compile();

				const RowHandle RootRow = GetVersePathRootRow(*Storage).GetValueOr(FTedsRowHandle{});
				const RowHandle DomainRow = RowAt(Domain);
				const RowHandle ModRow = RowAt(Path(TEXT("/Mod")));
				TestEqual(TEXT("The domain's parent is the root"), ParentOf(DomainRow), RootRow);
				TestEqual(TEXT("The module's parent is the domain"), ParentOf(ModRow), DomainRow);
				TestEqual(TEXT("The root has no parent"), ParentOf(RootRow), FTedsRowHandle{});
				TestTrue(TEXT("The root lists the domain as a child"),
					GetVersePathChildRows(*Storage, RootRow).GetValueOr(TArray<RowHandle>()).Contains(DomainRow));
				TestEqual(TEXT("The root's path is \"/\""), GetVersePathStringForRow(*Storage, RootRow).GetValueOr(FString()), FString(TEXT("/")));
				TestEqual(TEXT("Paths leave the root out"), GetVersePathStringForRow(*Storage, ModRow).GetValueOr(FString()), Path(TEXT("/Mod")));
			});

			It("WalksTheTreeThroughTheParentRelationFromTheRootMapping", [this]()
			{
				Registry->Add({.Path = Path(TEXT("/Mod")), .Kind = EPathKind::Module});
				Compile();

				const TValueOrError<RelationTypeHandle, FError> ParentRelation = GetVersePathParentRelation(*Storage);
				if (!TestTrue(TEXT("The parent relation is registered"), ParentRelation.HasValue()))
				{
					return;
				}
				TestEqual(TEXT("The relation links the module to its domain"),
					Storage->GetRelationObject(ParentRelation.GetValue(), RowAt(Path(TEXT("/Mod")))), RowAt(Domain));

				const TTuple<FName, FMapKey> RootMapping = GetVersePathRootMapping();
				TestEqual(TEXT("The root mapping names the root row"),
					Storage->LookupMappedRow(RootMapping.Get<0>(), RootMapping.Get<1>()),
					GetVersePathRootRow(*Storage).GetValueOr(FTedsRowHandle{}));
			});

			It("MatchesOnlyTheRowsOfTheGivenKind", [this]()
			{
				Registry->Add({.Path = Path(TEXT("/Mod")), .Kind = EPathKind::Module});
				Registry->Add({.Path = Path(TEXT("/Mod/Holder")), .Kind = EPathKind::Class});
				Registry->Add({.Path = Path(TEXT("/Mod/Holder/Count")), .Kind = EPathKind::Data});
				Compile();

				Queries::FConditions Conditions = MatchVersePathKind(EVersePathKind::Module);
				Conditions.Compile(Queries::FEditorStorageQueryConditionCompileContext(Storage));
				TestFalse(TEXT("The domain doesn't match"), Storage->MatchesColumns(RowAt(Domain), Conditions));
				TestTrue(TEXT("The module matches"), Storage->MatchesColumns(RowAt(Path(TEXT("/Mod"))), Conditions));
				TestFalse(TEXT("The class doesn't match"), Storage->MatchesColumns(RowAt(Path(TEXT("/Mod/Holder"))), Conditions));
				TestFalse(TEXT("The field doesn't match"), Storage->MatchesColumns(RowAt(Path(TEXT("/Mod/Holder/Count"))), Conditions));
			});

			It("ReportsTheSuperClassOfAClass", [this]()
			{
				Registry->Add({.Path = Path(TEXT("/Mod")), .Kind = EPathKind::Module});
				Registry->Add({.Path = Path(TEXT("/Mod/Shape")), .Kind = EPathKind::Class});
				Registry->Add({.Path = Path(TEXT("/Mod/Square")), .Kind = EPathKind::Class, .ClassSuper = Path(TEXT("/Mod/Shape"))});
				Compile();

				TestEqual(TEXT("A subclass reports its super class"),
					GetVersePathSuperClassRow(*Storage, RowAt(Path(TEXT("/Mod/Square")))).GetValueOr(FTedsRowHandle{}),
					RowAt(Path(TEXT("/Mod/Shape"))));
				const TValueOrError<FTedsRowHandle, FError> NoSuperClass = GetVersePathSuperClassRow(*Storage, RowAt(Path(TEXT("/Mod/Shape"))));
				TestTrue(TEXT("A class with no super class reports none"), NoSuperClass.HasValue() && NoSuperClass.GetValue() == FTedsRowHandle{});
			});
		});

		Describe("Linking type info rows", [this]()
		{
			It("ReportsNoTypeInfoRowForAClassThatIsNotLoaded", [this]()
			{
				Registry->Add({.Path = Path(TEXT("/Mod")), .Kind = EPathKind::Module});
				Registry->Add({.Path = Path(TEXT("/Mod/Holder")), .Kind = EPathKind::Class});
				Compile();

				const TValueOrError<FTedsRowHandle, FError> Row = GetVersePathTypeInfoRow(*Storage, RowAt(Path(TEXT("/Mod/Holder"))));
				TestTrue(TEXT("The class has no type info row"), Row.HasValue() && Row.GetValue() == FTedsRowHandle{});
				TestFailsWith(TEXT("A row that isn't a Verse path row is refused"),
					GetVersePathTypeInfoRow(*Storage, InvalidRowHandle), VersePathRegistry::NotAVersePathRow);
			});

			LatentIt("LinksATypeInfoRowAddedAfterItsClassRow", [this](const FDoneDelegate& Done)
			{
				Registry->Add({.Path = Path(TEXT("/Mod")), .Kind = EPathKind::Module});
				Registry->Add({.Path = Path(TEXT("/Mod/Holder")), .Kind = EPathKind::Class});
				Compile();
				const RowHandle HolderRow = RowAt(Path(TEXT("/Mod/Holder")));

				// The link query runs before the type info row exists, so only the observer of the new type info row can link it
				WaitUntil(
					[]() { return false; },
					FDoneDelegate::CreateLambda([this, HolderRow, Done]()
					{
						const RowHandle TypeInfoRow = AddClassTypeInfoRow(Path(TEXT("/Mod/Holder")));

						WaitUntil(
							[this, TypeInfoRow, HolderRow]() { return IsTypeInfoRowOf(TypeInfoRow, HolderRow); },
							FDoneDelegate::CreateLambda([this, TypeInfoRow, HolderRow, Done]()
							{
								TestTrue(TEXT("The type info row is linked to its class row"), IsTypeInfoRowOf(TypeInfoRow, HolderRow));
								Done.Execute();
							}));
					}),
					/*MaxFrames=*/ 3);
			});

			LatentIt("LinksATypeInfoRowAddedBeforeItsClassRow", [this](const FDoneDelegate& Done)
			{
				const RowHandle TypeInfoRow = AddClassTypeInfoRow(Path(TEXT("/Mod/Holder")));

				// The link query runs while the class row is missing, so only the class row which appears later can link it
				WaitUntil(
					[]() { return false; },
					FDoneDelegate::CreateLambda([this, TypeInfoRow, Done]()
					{
						Registry->Add({.Path = Path(TEXT("/Mod")), .Kind = EPathKind::Module});
						Registry->Add({.Path = Path(TEXT("/Mod/Holder")), .Kind = EPathKind::Class});
						Compile();
						const RowHandle HolderRow = RowAt(Path(TEXT("/Mod/Holder")));

						WaitUntil(
							[this, TypeInfoRow, HolderRow]() { return IsTypeInfoRowOf(TypeInfoRow, HolderRow); },
							FDoneDelegate::CreateLambda([this, TypeInfoRow, HolderRow, Done]()
							{
								TestTrue(TEXT("The type info row is linked once its class row appears"), IsTypeInfoRowOf(TypeInfoRow, HolderRow));
								Done.Execute();
							}));
					}),
					/*MaxFrames=*/ 3);
			});

			LatentIt("DoesNotLinkATypeInfoRowToAModule", [this](const FDoneDelegate& Done)
			{
				Registry->Add({.Path = Path(TEXT("/Mod")), .Kind = EPathKind::Module});
				Compile();
				const RowHandle ModRow = RowAt(Path(TEXT("/Mod")));
				AddClassTypeInfoRow(Path(TEXT("/Mod")));

				WaitUntil(
					[]() { return false; },
					FDoneDelegate::CreateLambda([this, ModRow, Done]()
					{
						const TValueOrError<FTedsRowHandle, FError> ModTypeInfoRow = GetVersePathTypeInfoRow(*Storage, ModRow);
						TestTrue(TEXT("A module gets no type info row"), ModTypeInfoRow.HasValue() && ModTypeInfoRow.GetValue() == FTedsRowHandle{});
						Done.Execute();
					}),
					/*MaxFrames=*/ 3);
			});

			LatentIt("KeepsTheFirstTypeInfoRowWhenASecondOneHasTheSameVersePath", [this](const FDoneDelegate& Done)
			{
				Registry->Add({.Path = Path(TEXT("/Mod")), .Kind = EPathKind::Module});
				Registry->Add({.Path = Path(TEXT("/Mod/Holder")), .Kind = EPathKind::Class});
				Compile();
				const RowHandle HolderRow = RowAt(Path(TEXT("/Mod/Holder")));
				const RowHandle FirstTypeInfoRow = AddClassTypeInfoRow(Path(TEXT("/Mod/Holder")));

				WaitUntil(
					[this, FirstTypeInfoRow, HolderRow]() { return IsTypeInfoRowOf(FirstTypeInfoRow, HolderRow); },
					FDoneDelegate::CreateLambda([this, FirstTypeInfoRow, HolderRow, Done]()
					{
						const RowHandle SecondTypeInfoRow = AddClassTypeInfoRow(Path(TEXT("/Mod/Holder")));

						WaitUntil(
							[]() { return false; },
							FDoneDelegate::CreateLambda([this, FirstTypeInfoRow, SecondTypeInfoRow, HolderRow, Done]()
							{
								TestTrue(TEXT("The first type info row stays linked"), IsTypeInfoRowOf(FirstTypeInfoRow, HolderRow));
								TestFalse(TEXT("The second type info row isn't linked"),
									Storage->IsRowAvailable(Storage->GetRelationObject(
										Storage->FindRelationType(VersePathTypeInfoOfRelationName),
										SecondTypeInfoRow)));
								Done.Execute();
							}),
							/*MaxFrames=*/ 3);
					}));
			});

			LatentIt("LinksATypeInfoRowAgainWhenItsClassRowIsRemovedAndAddedBack", [this](const FDoneDelegate& Done)
			{
				Registry->Add({.Path = Path(TEXT("/Mod")), .Kind = EPathKind::Module});
				Registry->Add({.Path = Path(TEXT("/Mod/Holder")), .Kind = EPathKind::Class});
				Compile();
				const RowHandle FirstHolderRow = RowAt(Path(TEXT("/Mod/Holder")));
				const RowHandle TypeInfoRow = AddClassTypeInfoRow(Path(TEXT("/Mod/Holder")));

				WaitUntil(
					[this, TypeInfoRow, FirstHolderRow]() { return IsTypeInfoRowOf(TypeInfoRow, FirstHolderRow); },
					FDoneDelegate::CreateLambda([this, TypeInfoRow, FirstHolderRow, Done]()
					{
						TestTrue(TEXT("The type info row is linked to the first class row"), IsTypeInfoRowOf(TypeInfoRow, FirstHolderRow));

						// A compile which removes the class and adds it back gives it a new row, and CleanUp removes the old link
						Registry->Remove(Path(TEXT("/Mod/Holder")));
						Compile();
						Registry->Add({.Path = Path(TEXT("/Mod/Holder")), .Kind = EPathKind::Class});
						Compile();
						const RowHandle SecondHolderRow = RowAt(Path(TEXT("/Mod/Holder")));

						WaitUntil(
							[this, TypeInfoRow, SecondHolderRow]() { return IsTypeInfoRowOf(TypeInfoRow, SecondHolderRow); },
							FDoneDelegate::CreateLambda([this, TypeInfoRow, SecondHolderRow, Done]()
							{
								TestTrue(TEXT("The type info row is linked to the new class row"), IsTypeInfoRowOf(TypeInfoRow, SecondHolderRow));
								Done.Execute();
							}));
					}));
			});
		});

		Describe("Reading compiled access", [this]()
		{
			It("ReportsTheCompiledAccessLevels", [this]()
			{
				Registry->Add({.Path = Path(TEXT("/Mod")), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Internal});
				Registry->Add({.Path = Path(TEXT("/Mod/Holder")), .Kind = EPathKind::Class,
					.ReadAccess = EVerseAccessLevel::Public, .ConstructorAccess = EVerseAccessLevel::Protected});
				Compile();

				const RowHandle ModRow = RowAt(Path(TEXT("/Mod")));
				const RowHandle HolderRow = RowAt(Path(TEXT("/Mod/Holder")));
				TestAccessLevel(TEXT("Module read"), GetVersePathAccess(*Storage, ModRow, ESetting::Read), EVerseAccessLevel::Internal);
				TestAccessLevel(TEXT("Class read"), GetVersePathAccess(*Storage, HolderRow, ESetting::Read), EVerseAccessLevel::Public);
				TestAccessLevel(TEXT("Class construct"),
					GetVersePathAccess(*Storage, HolderRow, ESetting::Construct), EVerseAccessLevel::Protected);

				// Compiled levels belong to the row, so the editor shows them as set rather than as a fallback.
				const TOptional<EVerseAccessLevel> FoundRead =
					FindVersePathAccess(*Storage, HolderRow, ESetting::Read).GetValueOr(TOptional<EVerseAccessLevel>());
				TestTrue(TEXT("Find reports the compiled read level"), FoundRead.IsSet() && FoundRead.GetValue() == EVerseAccessLevel::Public);
				TestFalse(TEXT("A compiled row isn't authored"), IsVersePathAccessAuthored(*Storage, HolderRow).GetValueOr(true));
			});

			It("ReportsTheCompiledScopedGrants", [this]()
			{
				Registry->Add({.Path = Path(TEXT("/Mod")), .Kind = EPathKind::Module});
				Registry->Add({.Path = Path(TEXT("/Friend")), .Kind = EPathKind::Module});
				Registry->Add({.Path = Path(TEXT("/Mod/Holder")), .Kind = EPathKind::Class,
					.ReadAccess = EVerseAccessLevel::Scoped, .ConstructorAccess = EVerseAccessLevel::Scoped,
					.ReadGrants = {Path(TEXT("/Friend"))}, .ConstructorGrants = {Path(TEXT("/Friend"))}});
				Compile();

				const RowHandle HolderRow = RowAt(Path(TEXT("/Mod/Holder")));
				const TArray<FString> ReadGrants = GetVersePathAccessGrants(*Storage, HolderRow, ESetting::Read).GetValueOr(TArray<FString>());
				TestEqual(TEXT("One read grant"), ReadGrants.Num(), 1);
				TestTrue(TEXT("The read grant is the friend module"), ReadGrants.Contains(Path(TEXT("/Friend"))));
				TestTrue(TEXT("The construct grantee is the friend module's row"),
					GranteesOf(HolderRow, ESetting::Construct).Contains(RowAt(Path(TEXT("/Friend")))));
			});
		});

		Describe("Editing compiled access", [this]()
		{
			It("KeepsAnAccessEditAcrossTheNextCompile", [this]()
			{
				// The access combo changes a compiled class's read level, then the user's Verse is compiled again.
				const FFakeVersePathDesc Holder{.Path = Path(TEXT("/Mod/Holder")), .Kind = EPathKind::Class, .ReadAccess = EVerseAccessLevel::Public};
				Registry->Add({.Path = Path(TEXT("/Mod")), .Kind = EPathKind::Module});
				Registry->Add(Holder);
				Compile();

				const RowHandle HolderRow = RowAt(Holder.Path);
				TestFalse(TEXT("The edit succeeds"),
					SetVersePathAccess(*Storage, HolderRow, ESetting::Read, EVerseAccessLevel::Internal).HasError());
				TestTrue(TEXT("The edit marks the row authored"), IsVersePathAccessAuthored(*Storage, HolderRow).GetValueOr(false));

				Registry->Update(Holder);
				Compile();

				TestAccessLevel(TEXT("The edited level survives the compile"),
					GetVersePathAccess(*Storage, RowAt(Holder.Path), ESetting::Read), EVerseAccessLevel::Internal);
			});

			It("KeepsAGrantEditAcrossTheNextCompile", [this]()
			{
				// The scope grants list adds a module to a compiled class that declares no grants, then the Verse is compiled again.
				const FFakeVersePathDesc Holder{.Path = Path(TEXT("/Mod/Holder")), .Kind = EPathKind::Class, .ReadAccess = EVerseAccessLevel::Scoped};
				Registry->Add({.Path = Path(TEXT("/Mod")), .Kind = EPathKind::Module});
				Registry->Add({.Path = Path(TEXT("/Friend")), .Kind = EPathKind::Module});
				Registry->Add(Holder);
				Compile();

				const RowHandle FriendRow = RowAt(Path(TEXT("/Friend")));
				TestFalse(TEXT("The grant succeeds"),
					ReplaceVersePathAccessGrant(*Storage, RowAt(Holder.Path), ESetting::Read, InvalidRowHandle, FriendRow).HasError());

				Registry->Update(Holder);
				Compile();

				TestTrue(TEXT("The added grant survives the compile"), GranteesOf(RowAt(Holder.Path), ESetting::Read).Contains(FriendRow));
			});

			It("LetsTheNextCompileUpdateARowAfterAnEditThatChangesNothing", [this]()
			{
				// Re-picking the grantee a row already has must not freeze its access against later compiles.
				FFakeVersePathDesc Holder{.Path = Path(TEXT("/Mod/Holder")), .Kind = EPathKind::Class, .ReadAccess = EVerseAccessLevel::Scoped,
					.ReadGrants = {Path(TEXT("/Friend"))}};
				Registry->Add({.Path = Path(TEXT("/Mod")), .Kind = EPathKind::Module});
				Registry->Add({.Path = Path(TEXT("/Friend")), .Kind = EPathKind::Module});
				Registry->Add(Holder);
				Compile();

				const RowHandle HolderRow = RowAt(Holder.Path);
				const RowHandle FriendRow = RowAt(Path(TEXT("/Friend")));
				TestFalse(TEXT("Adding a module that is already granted succeeds"),
					ReplaceVersePathAccessGrant(*Storage, HolderRow, ESetting::Read, InvalidRowHandle, FriendRow).HasError());
				TestFalse(TEXT("An edit that changes nothing leaves the row unauthored"),
					IsVersePathAccessAuthored(*Storage, HolderRow).GetValueOr(true));
				TestTrue(TEXT("The module is still the only grantee"), GranteesOf(HolderRow, ESetting::Read) == TArray<RowHandle>{FriendRow});

				Holder.ReadAccess = EVerseAccessLevel::Internal;
				Holder.ReadGrants.Reset();
				Registry->Update(Holder);
				Compile();

				TestAccessLevel(TEXT("The compile's new level applies"),
					GetVersePathAccess(*Storage, RowAt(Holder.Path), ESetting::Read), EVerseAccessLevel::Internal);
			});
		});

		Describe("Granting epic_internal scopes", [this]()
		{
			It("LetsAnEpicInternalDefinitionGrantAnEpicInternalScope", [this]()
			{
				// The registry sets EpicInternalScope on an Epic-internal root and everything under it.
				Registry->Add({.Path = Path(TEXT("/Epic")), .Kind = EPathKind::Module, .Flags = EFlags::EpicInternalScope});
				Registry->Add({.Path = Path(TEXT("/Epic/Devices")), .Kind = EPathKind::Module, .Flags = EFlags::EpicInternalScope});
				Registry->Add({.Path = Path(TEXT("/Epic/Granter")), .Kind = EPathKind::Class,
					.ReadAccess = EVerseAccessLevel::Scoped, .Flags = EFlags::EpicInternalScope});
				Compile();

				const RowHandle GranterRow = RowAt(Path(TEXT("/Epic/Granter")));
				const RowHandle DevicesRow = RowAt(Path(TEXT("/Epic/Devices")));
				TestTrue(TEXT("The Epic module is an epic_internal scope"), HasFlag(DevicesRow, EVersePathFlag::EpicInternalScope));

				const TArray<FString> GrantPaths = {Path(TEXT("/Epic/Devices"))};
				const TValueOrError<TArray<FString>, FError> Dropped = SetVersePathAccessGrants(*Storage, GranterRow, ESetting::Read, GrantPaths);
				TestTrue(TEXT("Granting by path drops nothing"), Dropped.HasValue() && Dropped.GetValue().IsEmpty());
				TestTrue(TEXT("The Epic module is granted"), GranteesOf(GranterRow, ESetting::Read).Contains(DevicesRow));
			});

			It("RefusesAnOrdinaryDefinitionGrantingAnEpicInternalScope", [this]()
			{
				Registry->Add({.Path = Path(TEXT("/Epic")), .Kind = EPathKind::Module, .Flags = EFlags::EpicInternalScope});
				Registry->Add({.Path = Path(TEXT("/Epic/Devices")), .Kind = EPathKind::Module, .Flags = EFlags::EpicInternalScope});
				Registry->Add({.Path = Path(TEXT("/Game")), .Kind = EPathKind::Module});
				Registry->Add({.Path = Path(TEXT("/Game/Friend")), .Kind = EPathKind::Module});
				Registry->Add({.Path = Path(TEXT("/Game/Granter")), .Kind = EPathKind::Class, .ReadAccess = EVerseAccessLevel::Scoped});
				Compile();

				const RowHandle GranterRow = RowAt(Path(TEXT("/Game/Granter")));
				const RowHandle DevicesRow = RowAt(Path(TEXT("/Epic/Devices")));

				const TArray<FString> GrantPaths = {Path(TEXT("/Epic/Devices")), Path(TEXT("/Game/Friend"))};
				const TValueOrError<TArray<FString>, FError> Dropped = SetVersePathAccessGrants(*Storage, GranterRow, ESetting::Read, GrantPaths);
				TestTrue(TEXT("Only the Epic module is dropped"),
					Dropped.HasValue() && Dropped.GetValue() == TArray<FString>{Path(TEXT("/Epic/Devices"))});
				const TArray<RowHandle> Grantees = GranteesOf(GranterRow, ESetting::Read);
				TestTrue(TEXT("The ordinary module is granted"), Grantees.Contains(RowAt(Path(TEXT("/Game/Friend")))));
				TestFalse(TEXT("The Epic module isn't granted"), Grantees.Contains(DevicesRow));

				TestFailsWith(TEXT("Granting the Epic module by row is refused"),
					ReplaceVersePathAccessGrant(*Storage, GranterRow, ESetting::Read, InvalidRowHandle, DevicesRow),
					VersePathRegistry::EpicInternalScopeGrantNotAllowed);
			});

			It("DoesNotTreatAUserModuleNamedScriptAsEpicInternal", [this]()
			{
				// Only a top-level Script domain is Epic-internal, not a user module with the same name.
				Registry->Add({.Path = Path(TEXT("/Mod")), .Kind = EPathKind::Module});
				Registry->Add({.Path = Path(TEXT("/Mod/Granter")), .Kind = EPathKind::Class, .ReadAccess = EVerseAccessLevel::Scoped});
				Compile();

				const FString ScriptPath = Path(TEXT("/Proj/Script"));
				StubPaths.Add(ScriptPath);
				const RowHandle GranterRow = RowAt(Path(TEXT("/Mod/Granter")));
				const TArray<FString> GrantPaths = {ScriptPath};
				const TValueOrError<TArray<FString>, FError> Dropped = SetVersePathAccessGrants(*Storage, GranterRow, ESetting::Read, GrantPaths);
				TestTrue(TEXT("Granting by path drops nothing"), Dropped.HasValue() && Dropped.GetValue().IsEmpty());
				const RowHandle ScriptRow = RowAt(ScriptPath);
				TestTrue(TEXT("The Script module is granted"), GranteesOf(GranterRow, ESetting::Read).Contains(ScriptRow));
				TestFalse(TEXT("The Script module isn't Epic-internal"), IsEpicInternalAccessAllowed(*Storage, ScriptRow).GetValueOr(true));
			});
		});

		Describe("Refusing rows", [this]()
		{
			It("RefusesARowTheNextCompileRemoved", [this]()
			{
				// A widget can still hold a row handle after a compile removes the definition behind it.
				Registry->Add({.Path = Path(TEXT("/Mod")), .Kind = EPathKind::Module});
				Registry->Add({.Path = Path(TEXT("/Mod/Holder")), .Kind = EPathKind::Class});
				Compile();
				const RowHandle HolderRow = RowAt(Path(TEXT("/Mod/Holder")));
				TestTrue(TEXT("The class row is live before the compile removes it"), GetVersePathKind(*Storage, HolderRow).HasValue());

				Registry->Remove(Path(TEXT("/Mod/Holder")));
				Compile();

				TestFailsWith(TEXT("Reading its kind is refused"), GetVersePathKind(*Storage, HolderRow), VersePathRegistry::NotAVersePathRow);
				TestFailsWith(TEXT("Setting its access is refused"),
					SetVersePathAccess(*Storage, HolderRow, ESetting::Read, EVerseAccessLevel::Internal), VersePathRegistry::NotAVersePathRow);
				TestEqual(TEXT("Its path no longer resolves"), RowAt(Path(TEXT("/Mod/Holder"))), FTedsRowHandle{});
			});

			It("RefusesAccessADefinitionDoesNotHave", [this]()
			{
				Registry->Add({.Path = Path(TEXT("/Mod")), .Kind = EPathKind::Module});
				Registry->Add({.Path = Path(TEXT("/Mod/Holder")), .Kind = EPathKind::Class});
				Registry->Add({.Path = Path(TEXT("/Mod/Holder/Count")), .Kind = EPathKind::Data});
				Compile();

				TestFailsWith(TEXT("A domain has no access level"),
					GetVersePathAccess(*Storage, RowAt(Domain), ESetting::Read), VersePathRegistry::NoAccessLevel);
				TestFailsWith(TEXT("A field has no constructor access"),
					GetVersePathAccess(*Storage, RowAt(Path(TEXT("/Mod/Holder/Count"))), ESetting::Construct), VersePathRegistry::NotConstructible);
				TestFailsWith(TEXT("Setting EpicInternal outside an Epic scope is refused"),
					SetVersePathAccess(*Storage, RowAt(Path(TEXT("/Mod/Holder"))), ESetting::Read, EVerseAccessLevel::EpicInternal),
					VersePathRegistry::EpicInternalNotAllowed);
			});

			It("RefusesGrantsToAnythingButAModuleOrDomain", [this]()
			{
				// Every module is under the root, so a grant to it would reach them all.
				Registry->Add({.Path = Path(TEXT("/Mod")), .Kind = EPathKind::Module});
				Registry->Add({.Path = Path(TEXT("/Mod/Holder")), .Kind = EPathKind::Class, .ReadAccess = EVerseAccessLevel::Scoped});
				Registry->Add({.Path = Path(TEXT("/Mod/Other")), .Kind = EPathKind::Class});
				Compile();

				const RowHandle HolderRow = RowAt(Path(TEXT("/Mod/Holder")));
				const RowHandle OtherRow = RowAt(Path(TEXT("/Mod/Other")));
				const TArray<FString> GrantPaths = {TEXT("/"), Path(TEXT("/Mod/Other")), Path(TEXT("/Mod"))};
				const TValueOrError<TArray<FString>, FError> Dropped = SetVersePathAccessGrants(*Storage, HolderRow, ESetting::Read, GrantPaths);
				TestTrue(TEXT("The root and the class are dropped"),
					Dropped.HasValue() && Dropped.GetValue() == TArray<FString>{TEXT("/"), Path(TEXT("/Mod/Other"))});
				const TArray<RowHandle> Grantees = GranteesOf(HolderRow, ESetting::Read);
				TestTrue(TEXT("Only the module is granted"), Grantees.Num() == 1 && Grantees.Contains(RowAt(Path(TEXT("/Mod")))));

				TestFailsWith(TEXT("Granting the root by row is refused"),
					ReplaceVersePathAccessGrant(
						*Storage, HolderRow, ESetting::Read, InvalidRowHandle, GetVersePathRootRow(*Storage).GetValueOr(FTedsRowHandle{})),
					VersePathRegistry::NotAGrantableScope);
				TestFailsWith(TEXT("Granting a class by row is refused"),
					ReplaceVersePathAccessGrant(*Storage, HolderRow, ESetting::Read, InvalidRowHandle, OtherRow),
					VersePathRegistry::NotAGrantableScope);
			});

			It("LeavesOutAGrantFromAModuleToItself", [this]()
			{
				Registry->Add({.Path = Path(TEXT("/Mod")), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Scoped});
				Registry->Add({.Path = Path(TEXT("/Friend")), .Kind = EPathKind::Module});
				Compile();

				const RowHandle ModRow = RowAt(Path(TEXT("/Mod")));
				const RowHandle FriendRow = RowAt(Path(TEXT("/Friend")));
				const TArray<FString> GrantPaths = {Path(TEXT("/Mod")), Path(TEXT("/Friend"))};
				const TValueOrError<TArray<FString>, FError> Dropped = SetVersePathAccessGrants(*Storage, ModRow, ESetting::Read, GrantPaths);
				TestTrue(TEXT("Granting by path drops nothing"), Dropped.HasValue() && Dropped.GetValue().IsEmpty());
				const TArray<RowHandle> Grantees = GranteesOf(ModRow, ESetting::Read);
				TestTrue(TEXT("Only the other module is granted"), Grantees.Num() == 1 && Grantees.Contains(FriendRow));
			});
		});
	}
} // namespace UE::Editor::DataStorage::VersePathRegistryApi::Tests

#endif // WITH_DEV_AUTOMATION_TESTS
