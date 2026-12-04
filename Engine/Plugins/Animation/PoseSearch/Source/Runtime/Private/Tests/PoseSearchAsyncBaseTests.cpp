// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimSequence.h"
#include "Animation/PoseAsset.h"
#include "Animation/Skeleton.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/CriticalSection.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Internationalization/Internationalization.h"
#include "Misc/FrameRate.h"
#include "Misc/Guid.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeLock.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "PoseSearch/PoseSearchDefines.h"
#include "PoseSearch/PoseSearchDerivedData.h"
#include "PoseSearch/PoseSearchFeatureChannel_Position.h"
#include "PoseSearch/PoseSearchIndex.h"
#include "PoseSearch/PoseSearchNormalizationSet.h"
#include "PoseSearch/PoseSearchSchema.h"
#include "ReferenceSkeleton.h"
#include "Serialization/MemoryWriter.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "PoseSearchAsyncBaseTests"

#if ENABLE_ANIM_DEBUG

namespace UE::PoseSearch::AsyncBaseTests
{
	// the fixture's set has three databases, each indexed with its own schema: three distinct FSearchIndexBase keys
	static constexpr int32 NumBaseKeys = 3;

	// how long a.MotionMatch.Test.HoldSearchIndexBasesMs delays each base build and each base record store, so a step of the game thread
	// lands while they're in flight. Cancelling a request owner waits until its delayed builds and stores are due
	static constexpr int32 HoldMs = 1000;

	// counts the LogPoseSearch lines containing a substring; the base requests log from DDC callbacks and worker threads
	class FLogCapture final : public FOutputDevice
	{
	public:
		FLogCapture()
		{
			GLog->AddOutputDevice(this);
		}

		virtual ~FLogCapture() override
		{
			GLog->RemoveOutputDevice(this);
		}

		virtual void Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category) override
		{
			if (Category == LogPoseSearch.GetCategoryName())
			{
				FScopeLock Lock(&Mutex);
				Lines.Emplace(Message);
			}
		}

		virtual bool CanBeUsedOnAnyThread() const override { return true; }
		virtual bool CanBeUsedOnMultipleThreads() const override { return true; }

		int32 Count(const FString& Substring) const
		{
			FScopeLock Lock(&Mutex);
			int32 Num = 0;
			for (const FString& Line : Lines)
			{
				Num += Line.Contains(Substring) ? 1 : 0;
			}
			return Num;
		}

		// the keys logged on lines containing any of Substrings
		TSet<FString> GetKeys(TConstArrayView<FString> Substrings) const
		{
			FScopeLock Lock(&Mutex);
			TSet<FString> Keys;
			for (const FString& Line : Lines)
			{
				if (Substrings.ContainsByPredicate([&Line](const FString& Substring) { return Line.Contains(Substring); }))
				{
					Keys.Add(Line.Left(KeyLength));
				}
			}
			return Keys;
		}

		int32 CountEndingWith(const FString& Suffix) const
		{
			FScopeLock Lock(&Mutex);
			int32 Num = 0;
			for (const FString& Line : Lines)
			{
				Num += Line.EndsWith(Suffix) ? 1 : 0;
			}
			return Num;
		}

		// the number of distinct keys logged on lines containing any of Substrings, and the number of lines
		int32 CountDistinctKeys(TConstArrayView<FString> Substrings, int32& OutNumLines) const
		{
			FScopeLock Lock(&Mutex);
			TSet<FString> Keys;
			OutNumLines = 0;
			for (const FString& Line : Lines)
			{
				if (Substrings.ContainsByPredicate([&Line](const FString& Substring) { return Line.Contains(Substring); }))
				{
					++OutNumLines;
					Keys.Add(Line.Left(KeyLength));
				}
			}
			return Keys.Num();
		}

	private:
		// every line logged by a task or a base starts with its FIoHash key, printed as 40 hex digits
		static constexpr int32 KeyLength = 40;

		mutable FCriticalSection Mutex;
		TArray<FString> Lines;
	};

	// sets a console variable for the lifetime of the test and restores its value afterwards. It sets with the highest priority, as
	// FScopedCVarOverrideInt of the network tests does, so a value set from the console doesn't silently leave the test misconfigured;
	// the restored value keeps that priority
	struct FScopedConsoleVariable
	{
		FScopedConsoleVariable(const TCHAR* InName, int32 Value)
			: Name(InName)
			, Variable(IConsoleManager::Get().FindConsoleVariable(InName))
		{
			if (Variable)
			{
				PreviousValue = Variable->GetInt();
			}
			bApplied = Set(Value);
		}

		~FScopedConsoleVariable()
		{
			if (Variable)
			{
				Variable->Set(PreviousValue, ECVF_SetByConsole);
			}
		}

		// returns false if the variable doesn't exist or kept another value
		bool Set(int32 Value) const
		{
			if (!Variable)
			{
				return false;
			}
			Variable->Set(Value, ECVF_SetByConsole);
			return Variable->GetInt() == Value;
		}

		const TCHAR* Name;
		IConsoleVariable* Variable = nullptr;
		int32 PreviousValue = 0;
		bool bApplied = false;
	};

	// a normalization set of three databases over two schemas, on the engine SkeletalCube. The keys are composed from the content of the
	// objects and from the names of some of them, and names made with MakeUniqueObjectName repeat across editor sessions, so the
	// animation curves get the 128 bits of a new FGuid (amplitude, phase and offsets): every key of a fixture is new, and its first build
	// is a cold one, whatever a persistent or shared DDC holds from earlier runs
	struct FSetFixture
	{
		FLogCapture Log;
		TArray<TStrongObjectPtr<UObject>> Objects;
		USkeleton* Skeleton = nullptr;
		FName ChildBoneName;
		TArray<UPoseSearchDatabase*> Databases;
		UPoseSearchNormalizationSet* NormalizationSet = nullptr;
		FScopedConsoleVariable CacheSearchIndexBases{ TEXT("a.MotionMatch.CacheSearchIndexBases"), 1 };
		FScopedConsoleVariable ReindexAllReferencedDatabases{ TEXT("a.MotionMatch.ReindexAllReferencedDatabases"), 1 };
		FScopedConsoleVariable ForceIndexing{ TEXT("a.MotionMatch.Test.ForceIndexing"), 0 };
		FScopedConsoleVariable DeterminismIndexDatabase{ TEXT("a.MotionMatch.Test.Determinism.IndexDatabase"), 0 };
		FScopedConsoleVariable CorruptSearchIndexBases{ TEXT("a.MotionMatch.Test.CorruptSearchIndexBases"), 0 };
		FScopedConsoleVariable HoldSearchIndexBases{ TEXT("a.MotionMatch.Test.HoldSearchIndexBasesMs"), 0 };
		// set by a latent wait of the test that timed out or failed, so the steps queued after it don't run against unfinished or
		// invalid indexes
		bool bAborted = false;

		FSetFixture()
		{
			if (USkeletalMesh* CubeMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube")))
			{
				Skeleton = CubeMesh->GetSkeleton();
			}
			if (!Skeleton || Skeleton->GetReferenceSkeleton().GetNum() < 2)
			{
				Skeleton = nullptr;
				return;
			}
			Keep(Skeleton);
			ChildBoneName = Skeleton->GetReferenceSkeleton().GetBoneName(1);

			const FGuid Seed = FGuid::NewGuid();
			const FCurveParameters Curve{ 10.0 + 10.0 * ToUnit(Seed.A), UE_TWO_PI * ToUnit(Seed.B), ToUnit(Seed.C), ToUnit(Seed.D) };
			UPoseSearchSchema* SchemaA = MakeSchema(0.f);
			UPoseSearchSchema* SchemaB = MakeSchema(0.2f);
			NormalizationSet = Keep(NewObject<UPoseSearchNormalizationSet>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UPoseSearchNormalizationSet::StaticClass(), TEXT("PSN_AsyncBase"))));
			Databases.Add(MakeDatabase(SchemaA, { MakeSequence(TEXT("Seq_AsyncBase"), Curve, 1.0), MakeSequence(TEXT("Seq_AsyncBase"), Curve, 2.0) }));
			Databases.Add(MakeDatabase(SchemaA, { MakeSequence(TEXT("Seq_AsyncBase"), Curve, 3.0) }));
			Databases.Add(MakeDatabase(SchemaB, { MakeSequence(TEXT("Seq_AsyncBase"), Curve, 4.0) }));
			for (UPoseSearchDatabase* Database : Databases)
			{
				Database->NormalizationSet = NormalizationSet;
				NormalizationSet->Databases.Add(Database);
			}
		}

		// reports what keeps the fixture from testing what it should
		bool IsReady(FAutomationTestBase& Test) const
		{
			bool bReady = Test.TestNotNull(TEXT("SkeletalCube skeleton with a child bone"), Skeleton);
			for (const FScopedConsoleVariable* Variable : { &CacheSearchIndexBases, &ReindexAllReferencedDatabases, &ForceIndexing, &DeterminismIndexDatabase, &CorruptSearchIndexBases, &HoldSearchIndexBases })
			{
				bReady &= Test.TestTrue(FString::Printf(TEXT("%s exists and takes the value of the test"), Variable->Name), Variable->bApplied);
			}
			return bReady;
		}

		template<typename ObjectType>
		ObjectType* Keep(ObjectType* Object)
		{
			Objects.Emplace(Object);
			return Object;
		}

		struct FCurveParameters
		{
			double Amplitude = 10.0;
			double Phase = 0.0;
			double OffsetY = 0.0;
			double OffsetZ = 0.0;
		};

		static double ToUnit(uint32 Word)
		{
			return double(Word) / 4294967296.0;
		}

		UAnimSequence* MakeSequence(const TCHAR* BaseName, const FCurveParameters& Curve, double Scale)
		{
			constexpr int32 NumFrames = 30;
			UAnimSequence* Sequence = NewObject<UAnimSequence>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UAnimSequence::StaticClass(), FName(BaseName)));
			Sequence->SetSkeleton(Skeleton);
			const FTransform RefTransform = Skeleton->GetReferenceSkeleton().GetRefBonePose()[1];

			IAnimationDataController& Controller = Sequence->GetController();
			Controller.OpenBracket(LOCTEXT("InitSequence", "InitSequence"), false);
			Controller.InitializeModel();
			Controller.SetFrameRate(FFrameRate(30, 1), false);
			Controller.SetNumberOfFrames(NumFrames, false);
			Controller.AddBoneCurve(ChildBoneName, false);
			TArray<FVector3f> Positions;
			TArray<FQuat4f> Rotations;
			TArray<FVector3f> Scales;
			for (int32 Key = 0; Key <= NumFrames; ++Key)
			{
				const float Time = Key / 30.0f;
				const FVector Offset(Scale * Curve.Amplitude * FMath::Sin(Time * UE_TWO_PI + Curve.Phase), Curve.OffsetY, Curve.OffsetZ);
				Positions.Add(FVector3f(RefTransform.GetTranslation() + Offset));
				Rotations.Add(FQuat4f(RefTransform.GetRotation()));
				Scales.Add(FVector3f(RefTransform.GetScale3D()));
			}
			Controller.SetBoneTrackKeys(ChildBoneName, Positions, Rotations, Scales, false);
			Controller.NotifyPopulated();
			Controller.CloseBracket(false);

			Sequence->bLoop = true;
			Sequence->CacheDerivedDataForCurrentPlatform();
			Sequence->WaitOnExistingCompression();
			return Keep(Sequence);
		}

		UPoseSearchSchema* MakeSchema(float SampleTimeOffset)
		{
			UPoseSearchSchema* Schema = NewObject<UPoseSearchSchema>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UPoseSearchSchema::StaticClass(), TEXT("PSS_AsyncBase")));
			Schema->SampleRate = 30;
			Schema->AddSkeleton(Skeleton);
			UPoseSearchFeatureChannel_Position* Channel = NewObject<UPoseSearchFeatureChannel_Position>(Schema);
			Channel->Bone.BoneName = ChildBoneName;
			Channel->Weight = 1.f;
			Channel->SampleTimeOffset = SampleTimeOffset;
			Schema->AddChannel(Channel);
			Schema->PostEditChange();
			return Keep(Schema);
		}

		UPoseSearchDatabase* MakeDatabase(const UPoseSearchSchema* Schema, TConstArrayView<UAnimSequence*> Sequences)
		{
			UPoseSearchDatabase* Database = NewObject<UPoseSearchDatabase>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UPoseSearchDatabase::StaticClass(), TEXT("PSD_AsyncBase")));
			Database->Schema = Schema;
			Database->PoseSearchMode = EPoseSearchMode::BruteForce;
			for (UAnimSequence* Sequence : Sequences)
			{
				FPoseSearchDatabaseAnimationAsset Entry;
				Entry.AnimAsset = Sequence;
				Database->AddAnimationAsset(Entry);
			}
			return Keep(Database);
		}

		// an entry no sampler supports: every database of the set fails validating its inputs
		void AddUnsupportedAsset(int32 DatabaseIndex)
		{
			UPoseAsset* PoseAsset = Keep(NewObject<UPoseAsset>(GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UPoseAsset::StaticClass(), TEXT("PA_AsyncBase"))));
			PoseAsset->SetSkeleton(Skeleton);
			FPoseSearchDatabaseAnimationAsset Entry;
			Entry.AnimAsset = PoseAsset;
			Databases[DatabaseIndex]->AddAnimationAsset(Entry);
		}

		// the log captures every thread of the process, so the lines are told apart by the names of the fixture's databases, which every
		// line of a task or a base logs after its key: "<key> - <database> <What>"
		FString GetLine(const UPoseSearchDatabase* Database, const TCHAR* What) const
		{
			return FString::Printf(TEXT(" - %s %s"), *Database->GetName(), What);
		}

		int32 Count(const TCHAR* What) const
		{
			int32 Num = 0;
			for (const UPoseSearchDatabase* Database : Databases)
			{
				Num += Log.Count(GetLine(Database, What));
			}
			return Num;
		}

		TArray<FString> GetLines(const TCHAR* What) const
		{
			TArray<FString> Substrings;
			for (const UPoseSearchDatabase* Database : Databases)
			{
				Substrings.Add(GetLine(Database, What));
			}
			return Substrings;
		}

		int32 CountDistinctKeys(const TCHAR* What, int32& OutNumLines) const
		{
			return Log.CountDistinctKeys(GetLines(What), OutNumLines);
		}

		// the keys of the bases whose build was launched under a.MotionMatch.Test.HoldSearchIndexBasesMs, and of the bases built
		TSet<FString> GetHeldBaseBuildKeys() const
		{
			return Log.GetKeys(GetLines(TEXT("SearchIndexBase build held")));
		}

		TSet<FString> GetBuiltBaseKeys() const
		{
			return Log.GetKeys(GetLines(TEXT("SearchIndexBase Built")));
		}

		// the number of failure lines logged by each database of the set
		TArray<int32> CountFailures() const
		{
			TArray<int32> Counts;
			for (const UPoseSearchDatabase* Database : Databases)
			{
				Counts.Add(Log.Count(GetLine(Database, TEXT("BuildIndex Failed"))));
			}
			return Counts;
		}

		int32 CountBuiltBases() const
		{
			return Count(TEXT("SearchIndexBase Built"));
		}

		int32 CountBasesFromCache() const
		{
			return Count(TEXT("SearchIndexBase From Cache"));
		}

		int32 CountUnreadableBaseRecords() const
		{
			return Count(TEXT("cached SearchIndexBase is unreadable and will be rebuilt"));
		}

		// the number of times the task of each database of the set got pre-cancelled because of an edit of Object
		TArray<int32> CountPreCancelled(const UObject* Object) const
		{
			const FString What = FString(TEXT("PreCancelled because of ")) + Object->GetName();
			TArray<int32> Counts;
			for (const UPoseSearchDatabase* Database : Databases)
			{
				Counts.Add(Log.CountEndingWith(GetLine(Database, *What)));
			}
			return Counts;
		}

		// whether the task of every database of the set got pre-cancelled since Before (an edit can notify more than once)
		bool WerePreCancelled(const UObject* Object, const TArray<int32>& Before) const
		{
			const TArray<int32> After = CountPreCancelled(Object);
			for (int32 DatabaseIndex = 0; DatabaseIndex < Databases.Num(); ++DatabaseIndex)
			{
				if (After[DatabaseIndex] <= Before[DatabaseIndex])
				{
					return false;
				}
			}
			return true;
		}

		// every database requested before any is waited for, as when the editor opens a set
		void RequestAll() const
		{
			for (const UPoseSearchDatabase* Database : Databases)
			{
				FAsyncPoseSearchDatabasesManagement::RequestAsyncBuildIndex(Database, ERequestAsyncBuildFlag::ContinueRequest);
			}
		}

		bool BuildAll() const
		{
			RequestAll();
			return WaitAll();
		}

		bool WaitAll() const
		{
			bool bSucceeded = true;
			for (const UPoseSearchDatabase* Database : Databases)
			{
				bSucceeded &= FAsyncPoseSearchDatabasesManagement::RequestAsyncBuildIndex(Database, ERequestAsyncBuildFlag::ContinueRequest | ERequestAsyncBuildFlag::WaitForCompletion) == EAsyncBuildIndexResult::Success;
			}
			return bSucceeded;
		}

		// a setting read only by the final assembly: it changes the final key of every database of the set (the other members' keys
		// include it) and no base key. OnObjectModified is broadcast once per object per frame, so it runs a frame after the last edit
		void EditLateSetting(int32 DatabaseIndex) const
		{
			UPoseSearchDatabase* EditedDatabase = Databases[DatabaseIndex];
			EditedDatabase->Modify();
			EditedDatabase->KDTreeMaxLeafSize = EditedDatabase->KDTreeMaxLeafSize == 8 ? 16 : 8;
			EditedDatabase->PostEditChange();
		}

		// rebuilds every database of the fixture with the console variables as they are, even if nothing changed: the details panel
		// notifications of an edit of the normalization set that changes nothing cancel the fixture's tasks and nobody else's, and new
		// requests then start over with the unchanged keys, which a.MotionMatch.Test.ForceIndexing rebuilds although the DDC holds them.
		// Every member is requested before any is waited for, so the set shares its bases as in a first build
		bool RebuildAll(FAutomationTestBase& Test) const
		{
			const TArray<int32> NumPreCancelled = CountPreCancelled(NormalizationSet);

			FProperty* Property = FindFProperty<FProperty>(UPoseSearchNormalizationSet::StaticClass(), GET_MEMBER_NAME_CHECKED(UPoseSearchNormalizationSet, Databases));
			check(Property);
			FEditPropertyChain PropertyChain;
			PropertyChain.AddHead(Property);
			PropertyChain.SetActivePropertyNode(Property);
			NormalizationSet->PreEditChange(PropertyChain);
			FPropertyChangedEvent PropertyChangedEvent(Property, EPropertyChangeType::ValueSet);
			FPropertyChangedChainEvent PropertyChangedChainEvent(PropertyChain, PropertyChangedEvent);
			NormalizationSet->PostEditChangeChainProperty(PropertyChangedChainEvent);
			Test.TestTrue(TEXT("The edit of the normalization set cancelled every task of the fixture"), WerePreCancelled(NormalizationSet, NumPreCancelled));

			for (const UPoseSearchDatabase* Database : Databases)
			{
				FAsyncPoseSearchDatabasesManagement::RequestAsyncBuildIndex(Database, ERequestAsyncBuildFlag::NewRequest);
			}
			return WaitAll();
		}

		TArray<TArray<uint8>> GetIndexBytes() const
		{
			TArray<TArray<uint8>> AllBytes;
			for (const UPoseSearchDatabase* Database : Databases)
			{
				FSearchIndex SearchIndex = Database->GetSearchIndex();
				FMemoryWriter Writer(AllBytes.AddDefaulted_GetRef());
				Writer << SearchIndex;
			}
			return AllBytes;
		}

		// rebuilds every index with the bases built inline by each task (a.MotionMatch.CacheSearchIndexBases 0), compared with the
		// DDC record of the cached build (a.MotionMatch.Test.ForceIndexing 1, which logs a mismatch), and checks it really rebuilt
		TArray<TArray<uint8>> GetUncachedIndexBytes(FAutomationTestBase& Test) const
		{
			TArray<int32> NumSucceeded;
			for (const UPoseSearchDatabase* Database : Databases)
			{
				NumSucceeded.Add(Log.Count(GetLine(Database, TEXT("BuildIndex Succeeded"))));
			}
			const int32 NumBuiltBases = CountBuiltBases();
			const int32 NumBasesFromCache = CountBasesFromCache();
			const int32 NumMismatches = Count(TEXT("BuildIndex mismatch with DDC Index"));

			const bool bConfigured = Test.TestTrue(TEXT("Caching of the bases disabled"), CacheSearchIndexBases.Set(0)) && Test.TestTrue(TEXT("Forced indexing enabled"), ForceIndexing.Set(1));
			Test.TestTrue(TEXT("Uncached rebuild of the set"), bConfigured && RebuildAll(Test));
			Test.TestTrue(TEXT("Forced indexing disabled"), ForceIndexing.Set(0));
			Test.TestTrue(TEXT("Caching of the bases enabled"), CacheSearchIndexBases.Set(1));

			for (int32 DatabaseIndex = 0; DatabaseIndex < Databases.Num(); ++DatabaseIndex)
			{
				Test.TestEqual(FString::Printf(TEXT("Database %d indexed again without caching"), DatabaseIndex), Log.Count(GetLine(Databases[DatabaseIndex], TEXT("BuildIndex Succeeded"))) - NumSucceeded[DatabaseIndex], 1);
			}
			Test.TestEqual(TEXT("No base built or read as a shared base without caching"), CountBuiltBases() + CountBasesFromCache(), NumBuiltBases + NumBasesFromCache);
			Test.TestEqual(TEXT("No mismatch between the uncached build and the cached index"), Count(TEXT("BuildIndex mismatch with DDC Index")), NumMismatches);
			return GetIndexBytes();
		}
	};

	// polls Condition once per engine frame, so FAsyncPoseSearchDatabasesManagement::Tick drops the cancelled tasks in between. Condition
	// returns true to end the wait; it can add an error and abort the fixture to end it early. A timeout aborts the fixture too, and the
	// wait does nothing once the fixture is aborted
	class FWaitUntilLatentCommand final : public IAutomationLatentCommand
	{
	public:
		FWaitUntilLatentCommand(FAutomationTestBase& InTest, const TSharedRef<FSetFixture>& InFixture, const TCHAR* InDescription, TFunction<bool()> InCondition, double InTimeoutSeconds)
			: Test(InTest)
			, Fixture(InFixture)
			, Description(InDescription)
			, Condition(MoveTemp(InCondition))
			, TimeoutSeconds(InTimeoutSeconds)
		{
		}

		virtual bool Update() override
		{
			if (Fixture->bAborted || Condition())
			{
				return true;
			}

			const double Now = FPlatformTime::Seconds();
			if (StartTime < 0.0)
			{
				StartTime = Now;
			}
			else if (Now - StartTime > TimeoutSeconds)
			{
				Test.AddError(FString::Printf(TEXT("Timed out after %.0f seconds waiting until %s"), TimeoutSeconds, *Description));
				Fixture->bAborted = true;
				return true;
			}
			return false;
		}

	private:
		FAutomationTestBase& Test;
		TSharedRef<FSetFixture> Fixture;
		FString Description;
		TFunction<bool()> Condition;
		double TimeoutSeconds;
		double StartTime = -1.0;
	};

	static void WaitUntil(FAutomationTestBase& Test, const TSharedRef<FSetFixture>& Fixture, const TCHAR* Description, TFunction<bool()> Condition, double TimeoutSeconds = 60.0)
	{
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FWaitUntilLatentCommand>(Test, Fixture, Description, MoveTemp(Condition), TimeoutSeconds));
	}

	// every database of the fixture indexed, after the cancelled tasks have been dropped and requested again. A failed build ends the wait
	// and aborts the fixture
	static void WaitUntilIndexed(FAutomationTestBase& Test, const TSharedRef<FSetFixture>& Fixture)
	{
		WaitUntil(Test, Fixture, TEXT("every database is indexed"), [&Test, Fixture]()
			{
				bool bIndexed = true;
				for (const UPoseSearchDatabase* Database : Fixture->Databases)
				{
					const EAsyncBuildIndexResult Result = FAsyncPoseSearchDatabasesManagement::RequestAsyncBuildIndex(Database, ERequestAsyncBuildFlag::ContinueRequest);
					if (Result == EAsyncBuildIndexResult::Failed)
					{
						Test.AddError(FString::Printf(TEXT("Indexing %s failed"), *Database->GetName()));
						Fixture->bAborted = true;
						return true;
					}
					bIndexed &= Result == EAsyncBuildIndexResult::Success;
				}
				return bIndexed;
			});
	}

	// waits until a base build of the fixture is launched under a.MotionMatch.Test.HoldSearchIndexBasesMs and not built yet, and runs
	// Step in the same frame with the keys of those bases. The state is checked when Step runs, not inferred from a log line seen earlier,
	// so a slow game thread frame can't hand Step bases that are already built
	static void WaitUntilABaseBuildIsInFlight(FAutomationTestBase& Test, const TSharedRef<FSetFixture>& Fixture, TFunction<void(const TSet<FString>&)> Step)
	{
		WaitUntil(Test, Fixture, TEXT("a base build is in flight"), [Fixture, Step = MoveTemp(Step)]()
			{
				const TSet<FString> InFlightKeys = Fixture->GetHeldBaseBuildKeys().Difference(Fixture->GetBuiltBaseKeys());
				if (InFlightKeys.IsEmpty())
				{
					return false;
				}
				Step(InFlightKeys);
				return true;
			});
	}

	static void WaitFrames(int32 NumFrames)
	{
		TSharedRef<int32> Remaining = MakeShared<int32>(NumFrames);
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FFunctionLatentCommand>([Remaining]()
			{
				return --(*Remaining) < 0;
			}));
	}

	// runs Step unless a latent wait queued before it aborted the fixture
	static void Then(const TSharedRef<FSetFixture>& Fixture, TFunction<void()> Step)
	{
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FFunctionLatentCommand>([Fixture, Step = MoveTemp(Step)]()
			{
				if (!Fixture->bAborted)
				{
					Step();
				}
				return true;
			}));
	}
} // namespace UE::PoseSearch::AsyncBaseTests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPoseSearchAsyncBaseSharedBasesTest, "Animation.PoseSearch.AsyncBase.SetBasesAreBuiltOnceAndMatchTheUncachedBuild", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPoseSearchAsyncBaseSharedBasesTest::RunTest(const FString& Parameters)
{
	using namespace UE::PoseSearch;
	using namespace UE::PoseSearch::AsyncBaseTests;

	TSharedRef<FSetFixture> Fixture = MakeShared<FSetFixture>();
	if (!Fixture->IsReady(*this))
	{
		return false;
	}

	TestTrue(TEXT("Cold build of the set"), Fixture->BuildAll());
	int32 NumBuiltLines = 0;
	const int32 NumBuiltKeys = Fixture->CountDistinctKeys(TEXT("SearchIndexBase Built"), NumBuiltLines);
	TestEqual(TEXT("Every base of the set built"), NumBuiltKeys, NumBaseKeys);
	TestEqual(TEXT("Each base built once"), NumBuiltLines, NumBuiltKeys);
	TestEqual(TEXT("No base read from a cold cache"), Fixture->CountBasesFromCache(), 0);

	const TArray<TArray<uint8>> CachedBasesBytes = Fixture->GetIndexBytes();
	TestTrue(TEXT("Same index bytes as the uncached build"), CachedBasesBytes == Fixture->GetUncachedIndexBytes(*this));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPoseSearchAsyncBaseCancelTest, "Animation.PoseSearch.AsyncBase.EditWhileBasesAreInFlightEndsWithTheRightIndex", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPoseSearchAsyncBaseCancelTest::RunTest(const FString& Parameters)
{
	using namespace UE::PoseSearch;
	using namespace UE::PoseSearch::AsyncBaseTests;

	TSharedRef<FSetFixture> Fixture = MakeShared<FSetFixture>();
	if (!Fixture->IsReady(*this) || !TestTrue(TEXT("Base builds and stores held"), Fixture->HoldSearchIndexBases.Set(HoldMs)))
	{
		return false;
	}

	// OnObjectModified is broadcast once per object per frame, and building the fixture already modified its objects
	WaitFrames(1);
	Then(Fixture, [Fixture]()
		{
			Fixture->RequestAll();
		});
	WaitUntilABaseBuildIsInFlight(*this, Fixture, [this, Fixture](const TSet<FString>& InFlightKeys)
		{
			// the builds already launched stay held, and store their records at once: the next Tick destroys the cancelled tasks, which
			// would cancel a store still in flight
			TestTrue(TEXT("Base builds and stores no longer held"), Fixture->HoldSearchIndexBases.Set(0));

			// pre-cancelling waits for the tasks, so for the bases they claimed, and the edit keeps the base keys, so the bases are reused
			const TArray<int32> NumPreCancelled = Fixture->CountPreCancelled(Fixture->Databases[1]);
			Fixture->EditLateSetting(1);
			TestTrue(TEXT("The edit pre-cancelled every task of the set"), Fixture->WerePreCancelled(Fixture->Databases[1], NumPreCancelled));
			TestTrue(TEXT("Every base build in flight completed although its claimant was pre-cancelled"), Fixture->GetBuiltBaseKeys().Includes(InFlightKeys));
		});
	WaitUntilIndexed(*this, Fixture);
	Then(Fixture, [this, Fixture]()
		{
			int32 NumBuiltLines = 0;
			TestEqual(TEXT("Every base of the set built"), Fixture->CountDistinctKeys(TEXT("SearchIndexBase Built"), NumBuiltLines), NumBaseKeys);
			TestEqual(TEXT("Each base built once, the ones in flight during the edit included"), NumBuiltLines, NumBaseKeys);
			const TArray<TArray<uint8>> Bytes = Fixture->GetIndexBytes();
			TestTrue(TEXT("Same index bytes as the uncached build of the edited set"), Bytes == Fixture->GetUncachedIndexBytes(*this));
		});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPoseSearchAsyncBaseCorruptedRecordTest, "Animation.PoseSearch.AsyncBase.CorruptedBaseRecordIsRebuilt", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPoseSearchAsyncBaseCorruptedRecordTest::RunTest(const FString& Parameters)
{
	using namespace UE::PoseSearch;
	using namespace UE::PoseSearch::AsyncBaseTests;

	TSharedRef<FSetFixture> Fixture = MakeShared<FSetFixture>();
	if (!Fixture->IsReady(*this) || !TestTrue(TEXT("Base builds and stores held"), Fixture->HoldSearchIndexBases.Set(HoldMs)))
	{
		return false;
	}

	// every base record is stored truncated, by a slow store. Waiting for the set waits for those stores too, and the bases shared in
	// memory are released once every task of the set is waited for, so the next request reads the truncated records.
	// a.MotionMatch.Test.CorruptSearchIndexBases is global, set only for this build: a database outside the fixture storing a base
	// meanwhile stores it truncated, and its next request detects it, warns and rebuilds it
	TestTrue(TEXT("Truncated base records"), Fixture->CorruptSearchIndexBases.Set(1));
	TestTrue(TEXT("Cold build storing truncated base records"), Fixture->BuildAll());
	TestTrue(TEXT("Base records no longer truncated"), Fixture->CorruptSearchIndexBases.Set(0));
	TestTrue(TEXT("Base builds and stores no longer held"), Fixture->HoldSearchIndexBases.Set(0));
	// at least once: the warnings are logged by worker threads, and the exact count is checked on Log, which captures every thread
	AddExpectedMessage(TEXT("cached SearchIndexBase is unreadable and will be rebuilt"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0, false);

	WaitFrames(1);
	Then(Fixture, [Fixture]()
		{
			// the bases are read again, and found truncated
			Fixture->EditLateSetting(0);
		});
	WaitUntilIndexed(*this, Fixture);
	Then(Fixture, [this, Fixture]()
		{
			TestEqual(TEXT("Every truncated base record detected"), Fixture->CountUnreadableBaseRecords(), NumBaseKeys);
			TestEqual(TEXT("Every base built again"), Fixture->CountBuiltBases(), 2 * NumBaseKeys);
			TestEqual(TEXT("No base taken from a truncated record"), Fixture->CountBasesFromCache(), 0);
			const TArray<TArray<uint8>> Bytes = Fixture->GetIndexBytes();
			TestTrue(TEXT("Same index bytes as the uncached build"), Bytes == Fixture->GetUncachedIndexBytes(*this));
		});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPoseSearchAsyncBaseDestroyTest, "Animation.PoseSearch.AsyncBase.DestroyingTasksWithRequestsInFlightIsClean", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPoseSearchAsyncBaseDestroyTest::RunTest(const FString& Parameters)
{
	using namespace UE::PoseSearch;
	using namespace UE::PoseSearch::AsyncBaseTests;

	TSharedRef<FSetFixture> Fixture = MakeShared<FSetFixture>();
	if (!Fixture->IsReady(*this) || !TestTrue(TEXT("Base builds and stores held"), Fixture->HoldSearchIndexBases.Set(HoldMs)))
	{
		return false;
	}

	// the first database is requested without the rest of its set, so its task claims every base of the set before it launches a build,
	// and it alone stores base records. Its destructor cancels Owner, which waits for the assembly, so for every build, then
	// SearchIndexBaseOwner: each store is due a hold after its build ended, and the builds were launched together, so every store is
	// still pending then and is cancelled. With several claimants, a destructor waiting for its own delayed stores could let the store
	// of a task destroyed after it land first. The other tasks only depend on its claims
	TestTrue(TEXT("Referenced databases not requested"), Fixture->ReindexAllReferencedDatabases.Set(0));
	FAsyncPoseSearchDatabasesManagement::RequestAsyncBuildIndex(Fixture->Databases[0], ERequestAsyncBuildFlag::ContinueRequest);
	TestTrue(TEXT("Referenced databases requested"), Fixture->ReindexAllReferencedDatabases.Set(1));
	WaitUntilABaseBuildIsInFlight(*this, Fixture, [this, Fixture](const TSet<FString>& InFlightKeys)
		{
			Fixture->RequestAll();

			// destroys every task while its requests are in flight. Clear drops the tasks of every database of the editor session, not
			// only the fixture's: the others are requested again by whoever needs them
			FAsyncPoseSearchDatabasesManagement::Clear();
			TestTrue(TEXT("Every base build in flight completed while the tasks were destroyed"), Fixture->GetBuiltBaseKeys().Includes(InFlightKeys));
			TestTrue(TEXT("Base builds and stores no longer held"), Fixture->HoldSearchIndexBases.Set(0));

			const int32 NumBuiltBeforeClear = Fixture->CountBuiltBases();
			TestTrue(TEXT("Build after destroying the tasks"), Fixture->BuildAll());
			TestEqual(TEXT("No base record stored by the destroyed tasks: the destructor cancelled the stores in flight"), Fixture->CountBasesFromCache(), 0);
			TestEqual(TEXT("Every base built again"), Fixture->CountBuiltBases() - NumBuiltBeforeClear, NumBaseKeys);
			const TArray<TArray<uint8>> Bytes = Fixture->GetIndexBytes();
			TestTrue(TEXT("Same index bytes as the uncached build"), Bytes == Fixture->GetUncachedIndexBytes(*this));
		});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPoseSearchAsyncBaseWaitStoresTest, "Animation.PoseSearch.AsyncBase.WaitForCompletionReturnsWithEveryBaseRecordStored", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPoseSearchAsyncBaseWaitStoresTest::RunTest(const FString& Parameters)
{
	using namespace UE::PoseSearch;
	using namespace UE::PoseSearch::AsyncBaseTests;

	TSharedRef<FSetFixture> Fixture = MakeShared<FSetFixture>();
	if (!Fixture->IsReady(*this) || !TestTrue(TEXT("Base builds and stores held"), Fixture->HoldSearchIndexBases.Set(HoldMs)))
	{
		return false;
	}

	// with a slow store, the base records are still being stored when the bases are published
	TestTrue(TEXT("Cold build of the set"), Fixture->BuildAll());
	TestEqual(TEXT("Every base built"), Fixture->CountBuiltBases(), NumBaseKeys);

	// destroying the tasks right away cancels whatever they still have in flight. Clear drops the tasks of every database of the editor
	// session, not only the fixture's: the others are requested again by whoever needs them
	FAsyncPoseSearchDatabasesManagement::Clear();
	TestTrue(TEXT("Base builds and stores no longer held"), Fixture->HoldSearchIndexBases.Set(0));

	WaitFrames(1);
	Then(Fixture, [Fixture]()
		{
			Fixture->EditLateSetting(0);
		});
	WaitUntilIndexed(*this, Fixture);
	Then(Fixture, [this, Fixture]()
		{
			int32 NumLines = 0;
			TestEqual(TEXT("Every base read from the records stored before WaitForCompletion returned"), Fixture->CountDistinctKeys(TEXT("SearchIndexBase From Cache"), NumLines), NumBaseKeys);
			TestEqual(TEXT("No base built again"), Fixture->CountBuiltBases(), NumBaseKeys);
		});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPoseSearchAsyncBaseCacheHitTest, "Animation.PoseSearch.AsyncBase.EditThatKeepsTheBaseKeysReadsEveryBaseFromTheCache", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPoseSearchAsyncBaseCacheHitTest::RunTest(const FString& Parameters)
{
	using namespace UE::PoseSearch;
	using namespace UE::PoseSearch::AsyncBaseTests;

	TSharedRef<FSetFixture> Fixture = MakeShared<FSetFixture>();
	if (!Fixture->IsReady(*this))
	{
		return false;
	}

	TestTrue(TEXT("Cold build of the set"), Fixture->BuildAll());
	WaitFrames(1);
	Then(Fixture, [Fixture]()
		{
			Fixture->EditLateSetting(0);
		});
	WaitUntilIndexed(*this, Fixture);
	Then(Fixture, [this, Fixture]()
		{
			// the requests of the set start together, so each base is claimed and read by one task and shared with the others
			int32 NumLines = 0;
			TestEqual(TEXT("Every base read from the cache"), Fixture->CountDistinctKeys(TEXT("SearchIndexBase From Cache"), NumLines), NumBaseKeys);
			TestEqual(TEXT("Each base read once"), NumLines, NumBaseKeys);
			TestEqual(TEXT("No base built again"), Fixture->CountBuiltBases(), NumBaseKeys);
			const TArray<TArray<uint8>> Bytes = Fixture->GetIndexBytes();
			TestTrue(TEXT("Same index bytes as the uncached build of the edited set"), Bytes == Fixture->GetUncachedIndexBytes(*this));
		});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPoseSearchAsyncBaseForceIndexingTest, "Animation.PoseSearch.AsyncBase.ForceIndexingRebuildsTheBasesWithoutMismatchWithTheCachedRecords", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPoseSearchAsyncBaseForceIndexingTest::RunTest(const FString& Parameters)
{
	using namespace UE::PoseSearch;
	using namespace UE::PoseSearch::AsyncBaseTests;

	TSharedRef<FSetFixture> Fixture = MakeShared<FSetFixture>();
	if (!Fixture->IsReady(*this))
	{
		return false;
	}

	TestTrue(TEXT("Cold build of the set"), Fixture->BuildAll());
	const TArray<TArray<uint8>> Bytes = Fixture->GetIndexBytes();

	// every final and base record is in the DDC: forced indexing reads them, builds anyway and compares
	TestTrue(TEXT("Forced indexing enabled"), Fixture->ForceIndexing.Set(1));
	TestTrue(TEXT("Forced rebuild of the set"), Fixture->RebuildAll(*this));
	TestTrue(TEXT("Forced indexing disabled"), Fixture->ForceIndexing.Set(0));

	TestEqual(TEXT("Every base built again although its record is cached"), Fixture->CountBuiltBases(), 2 * NumBaseKeys);
	TestEqual(TEXT("No base taken from the cache"), Fixture->CountBasesFromCache(), 0);
	TestEqual(TEXT("No base mismatch with its cached record"), Fixture->Count(TEXT("SearchIndexBase mismatch with DDC")), 0);
	TestEqual(TEXT("No index mismatch with its cached record"), Fixture->Count(TEXT("BuildIndex mismatch with DDC Index")), 0);
	TestTrue(TEXT("Same index bytes as the cached build"), Bytes == Fixture->GetIndexBytes());

	// a matching record leaves no trace of being read, so a second set stores truncated base records first: forced indexing warns that
	// each is unreadable only if it really reads it. A put doesn't replace an existing record, so this needs keys of its own.
	// a.MotionMatch.Test.CorruptSearchIndexBases is global: a database outside the fixtures storing a base during this build stores it
	// truncated, and its next request detects it, warns and rebuilds it
	TSharedRef<FSetFixture> Truncated = MakeShared<FSetFixture>();
	if (!Truncated->IsReady(*this))
	{
		return false;
	}
	TestTrue(TEXT("Truncated base records"), Truncated->CorruptSearchIndexBases.Set(1));
	TestTrue(TEXT("Cold build storing truncated base records"), Truncated->BuildAll());
	TestTrue(TEXT("Base records no longer truncated"), Truncated->CorruptSearchIndexBases.Set(0));
	// at least once: the warnings are logged by worker threads, and the exact count is checked on Log, which captures every thread
	AddExpectedMessage(TEXT("cached SearchIndexBase is unreadable and will be rebuilt"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0, false);
	TestTrue(TEXT("Forced indexing of the second set enabled"), Truncated->ForceIndexing.Set(1));
	TestTrue(TEXT("Forced rebuild of the second set"), Truncated->RebuildAll(*this));
	TestTrue(TEXT("Forced indexing of the second set disabled"), Truncated->ForceIndexing.Set(0));
	TestEqual(TEXT("Every cached base record read by the forced rebuild"), Truncated->CountUnreadableBaseRecords(), NumBaseKeys);
	TestEqual(TEXT("Every base of the second set built again"), Truncated->CountBuiltBases(), 2 * NumBaseKeys);
	TestEqual(TEXT("No base of the second set taken from the cache"), Truncated->CountBasesFromCache(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPoseSearchAsyncBaseDeterminismTest, "Animation.PoseSearch.AsyncBase.DeterminismIndexDatabaseBuildsTheBasesWithoutReadingTheCache", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPoseSearchAsyncBaseDeterminismTest::RunTest(const FString& Parameters)
{
	using namespace UE::PoseSearch;
	using namespace UE::PoseSearch::AsyncBaseTests;

	TSharedRef<FSetFixture> Fixture = MakeShared<FSetFixture>();
	if (!Fixture->IsReady(*this))
	{
		return false;
	}

	// the base records are stored truncated, so a read of any of them warns that it is unreadable, even if the read is then ignored.
	// a.MotionMatch.Test.CorruptSearchIndexBases is global: a database outside the fixture storing a base during this build stores it
	// truncated, and its next request detects it, warns and rebuilds it
	TestTrue(TEXT("Truncated base records"), Fixture->CorruptSearchIndexBases.Set(1));
	TestTrue(TEXT("Cold build of the set"), Fixture->BuildAll());
	TestTrue(TEXT("Base records no longer truncated"), Fixture->CorruptSearchIndexBases.Set(0));
	WaitFrames(1);
	Then(Fixture, [this, Fixture]()
		{
			// the base records are in the DDC and the final ones aren't, for the edited setting
			TestTrue(TEXT("IndexDatabase determinism test enabled"), Fixture->DeterminismIndexDatabase.Set(1));
			Fixture->EditLateSetting(0);
		});
	WaitUntilIndexed(*this, Fixture);
	Then(Fixture, [this, Fixture]()
		{
			TestTrue(TEXT("IndexDatabase determinism test disabled"), Fixture->DeterminismIndexDatabase.Set(0));
			TestEqual(TEXT("Every base built again although its record is cached"), Fixture->CountBuiltBases(), 2 * NumBaseKeys);
			TestEqual(TEXT("No base record read"), Fixture->CountUnreadableBaseRecords(), 0);
			TestEqual(TEXT("No base read from the cache"), Fixture->CountBasesFromCache(), 0);
			TestEqual(TEXT("IndexDatabase deterministic"), Fixture->Log.Count(TEXT("not deterministic")), 0);
			const TArray<TArray<uint8>> Bytes = Fixture->GetIndexBytes();
			TestTrue(TEXT("Same index bytes as the uncached build of the edited set"), Bytes == Fixture->GetUncachedIndexBytes(*this));
		});
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPoseSearchAsyncBaseFailingMemberTest, "Animation.PoseSearch.AsyncBase.AFailingMemberFailsEachDatabaseOnceAsWithoutCaching", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FPoseSearchAsyncBaseFailingMemberTest::RunTest(const FString& Parameters)
{
	using namespace UE::PoseSearch;
	using namespace UE::PoseSearch::AsyncBaseTests;

	TSharedRef<FSetFixture> Cached = MakeShared<FSetFixture>();
	TSharedRef<FSetFixture> Uncached = MakeShared<FSetFixture>();
	if (!Cached->IsReady(*this) || !Uncached->IsReady(*this))
	{
		return false;
	}

	Cached->AddUnsupportedAsset(1);
	Uncached->AddUnsupportedAsset(1);
	AddExpectedError(TEXT("BuildIndex Failed because"), EAutomationExpectedErrorFlags::Contains, 0);

	TestFalse(TEXT("Cached build of a set with a failing member"), Cached->BuildAll());
	TestTrue(TEXT("Caching of the bases disabled"), Uncached->CacheSearchIndexBases.Set(0));
	TestFalse(TEXT("Uncached build of a set with a failing member"), Uncached->BuildAll());
	TestTrue(TEXT("Caching of the bases enabled"), Uncached->CacheSearchIndexBases.Set(1));

	const TArray<int32> CachedFailures = Cached->CountFailures();
	TestTrue(TEXT("Every database failed"), !CachedFailures.Contains(0));
	const TArray<int32> UncachedFailures = Uncached->CountFailures();
	for (int32 DatabaseIndex = 0; DatabaseIndex < CachedFailures.Num(); ++DatabaseIndex)
	{
		TestEqual(FString::Printf(TEXT("Failures logged by database %d, as without caching"), DatabaseIndex), CachedFailures[DatabaseIndex], UncachedFailures[DatabaseIndex]);
	}
	return true;
}

#endif // ENABLE_ANIM_DEBUG

#undef LOCTEXT_NAMESPACE

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
