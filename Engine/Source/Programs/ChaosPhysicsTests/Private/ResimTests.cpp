// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosTestHarness.h"

#include "Chaos/CollisionFilterData.h"
#include "Chaos/ParticleHandle.h"
#include "Chaos/PBDRigidsEvolutionGBF.h"
#include "Chaos/PhysicsResimulationManager.h"
#include "Chaos/SimCallbackObject.h"
#include "Chaos/Sphere.h"
#include "ChaosSolversModule.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ScopeExit.h"
#include "PBDRigidsSolver.h"
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "RewindData.h"

/** Resim consistency tests: every resim optimization CVar must give the same result as with the CVar off, and the resim must end where
  * the forward run ended. The solvers run single threaded in FixedSync mode, with rewind capture. */
namespace ChaosResimTests
{
	using namespace Chaos;

namespace
{
	/** The collision settings of the unit test evolutions. */
	void InitUnitTestEvolutionSettings(FPBDRigidsEvolution& Evolution)
	{
		FCollisionDetectorSettings DetectorSettings = Evolution.GetCollisionConstraints().GetDetectorSettings();
		DetectorSettings.BoundsExpansion = 3.0f;
		DetectorSettings.bDeferNarrowPhase = false;
		DetectorSettings.bAllowManifolds = true;
		Evolution.GetCollisionConstraints().SetDetectorSettings(DetectorSettings);
	}

	/** Shapes collide with everything as simple collision. Set the filter before the proxy is registered. */
	void SetParticleSimDataToCollide(TArray<FGeometryParticle*> ParticleArray)
	{
		for (FGeometryParticle* Particle : ParticleArray)
		{
			for (const TUniquePtr<FPerShapeData>& Shape : Particle->ShapesArray())
			{
				PRAGMA_DISABLE_INTERNAL_WARNINGS
				Shape->SetShapeFilterData(Filter::FShapeFilterBuilder::BuildBlockAll(EFilterFlags::SimpleCollision));
				PRAGMA_ENABLE_INTERNAL_WARNINGS
			}
		}
	}

	namespace ResimDriverTest
	{
		constexpr FReal FixedDt = 1;

		FPBDRigidsSolver* CreateSteppingSolver()
		{
			FChaosSolversModule* Module = FChaosSolversModule::GetModule();
			FPBDRigidsSolver* Solver = Module->CreateSolver(nullptr, /*AsyncDt=*/-1);
			InitUnitTestEvolutionSettings(*Solver->GetEvolution());
			Solver->SetThreadingMode_External(EThreadingModeTemp::SingleThread);
			return Solver;
		}

		void DestroySteppingSolver(FPBDRigidsSolver* Solver)
		{
			FChaosSolversModule::GetModule()->DestroySolver(Solver);
		}

		void StepForward(FPBDRigidsSolver* Solver, int32 NumSteps)
		{
			for (int32 Step = 0; Step < NumSteps; ++Step)
			{
				Solver->AdvanceAndDispatch_External(FixedDt);
				Solver->UpdateGameThreadStructures();
			}
		}

		/** Sets console variables for one test and restores them, so a failing test cannot leak them. */
		struct FScopedConsoleVariables
		{
			TArray<TPair<IConsoleVariable*, FString>> Saved;

			void Set(const TCHAR* Name, const TCHAR* Value)
			{
				IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(Name);
				CHECK((CVar) != (nullptr));
				if (CVar != nullptr)
				{
					Saved.Emplace(CVar, CVar->GetString());
					CVar->Set(Value, ECVF_SetByCode);
				}
			}

			~FScopedConsoleVariables()
			{
				for (const TPair<IConsoleVariable*, FString>& Entry : Saved)
				{
					Entry.Key->Set(*Entry.Value, ECVF_SetByCode);
				}
			}
		};
	}

	namespace RewindSkipUnchangedTest
	{
		using namespace ResimDriverTest;

		struct FBodyState
		{
			FVec3 X = FVec3(0);
			FRotation3 R = FRotation3::Identity;
			FVec3 V = FVec3(0);
			FVec3 W = FVec3(0);
			EObjectStateType ObjectState = EObjectStateType::Uninitialized;
			bool bDisabled = false;
			FReal InvM = 0;
			FReal LinearEtherDrag = 0;
			ESleepType SleepType = ESleepType::MaterialSleep;
			int32 NumCollisions = 0;
		};

		FBodyState CaptureBodyState(const FSingleParticlePhysicsProxy* Proxy)
		{
			const FGeometryParticleHandle* Handle = Proxy->GetHandle_LowLevel();
			FBodyState State;
			/** The physics thread creates the handle in the first step after RegisterObject. */
			if (Handle == nullptr)
			{
				return State;
			}
			State.X = Handle->GetX();
			State.R = Handle->GetR();
			if (const FKinematicGeometryParticleHandle* Kinematic = Handle->CastToKinematicParticle())
			{
				State.V = Kinematic->GetV();
				State.W = Kinematic->GetW();
			}
			if (const FPBDRigidParticleHandle* Rigid = Handle->CastToRigidParticle())
			{
				State.ObjectState = Rigid->ObjectState();
				State.bDisabled = Rigid->Disabled();
				State.InvM = Rigid->InvM();
				State.LinearEtherDrag = Rigid->LinearEtherDrag();
				State.SleepType = Rigid->SleepType();
				State.NumCollisions = Rigid->ParticleCollisions().Num();
			}
			return State;
		}

		TArray<FBodyState> CaptureAllBodyStates(const TArray<FSingleParticlePhysicsProxy*>& Proxies)
		{
			TArray<FBodyState> States;
			for (const FSingleParticlePhysicsProxy* Proxy : Proxies)
			{
				States.Add(CaptureBodyState(Proxy));
			}
			return States;
		}

		/** Woken, MadeKinematic, Disabled, MassChanged and MovedKinematic get one physics thread change at ChangeFrame. Sleeper,
		  * StillKinematic, Woken and MovedKinematic do not change before that, so their entries can age out of the rewind data. */
		enum class EBody : int32
		{
			Mover,
			Sleeper,
			StillKinematic,
			Woken,
			MadeKinematic,
			Disabled,
			MassChanged,
			MovedKinematic,
			Num
		};

		const char* const BodyNames[] = { "Mover", "Sleeper", "StillKinematic", "Woken", "MadeKinematic", "Disabled", "MassChanged", "MovedKinematic" };
		static_assert(UE_ARRAY_COUNT(BodyNames) == static_cast<int32>(EBody::Num));

		/** Bodies that change on every frame up to ChangeFrame, so they stay in the rewind data with either CVar value. */
		constexpr int32 NumAlwaysChangingBodies = 4;
		/** Sleeper and Woken: full resim bodies that do not change before ChangeFrame. */
		constexpr int32 NumUnchangedSleepingBodies = 2;

		constexpr int32 HistoryFrames = 20;
		/** Rewinds every RewindInterval frames before the change: with the skips off, these rewinds keep marking the unchanged
		  * bodies dirty. The span is longer than HistoryFrames, so with the skips on the unchanged bodies age out. */
		constexpr int32 FirstRepeatedRewindFrame = 30;
		constexpr int32 LastRepeatedRewindFrame = 70;
		constexpr int32 RewindInterval = 4;
		constexpr int32 RewindDepth = 3;
		constexpr int32 FinalRewindFrame = 70;
		constexpr int32 ChangeFrame = 72;
		constexpr int32 HeadFrame = 76;

		struct FRestoreCheckRewindCallback : public IRewindCallback
		{
			FPBDRigidsSolver* Solver = nullptr;
			TArray<FSingleParticlePhysicsProxy*> Proxies;
			int32 RequestedFrame = INDEX_NONE;
			/** State of every body after the rewind, before the first resim step runs. */
			int32 RestoredFrame = INDEX_NONE;
			TArray<FBodyState> RestoredStates;
			/** State of every body at the end of each resim step. */
			TMap<int32, TArray<FBodyState>> ResimEndStates;

			virtual int32 TriggerRewindIfNeeded_Internal(int32 LatestStepCompleted) override
			{
				const int32 Frame = RequestedFrame;
				RequestedFrame = INDEX_NONE;
				return Frame;
			}

			/** Runs on forward and on resim steps, so a resim repeats the change. */
			virtual void ProcessInputs_Internal(int32 PhysicsStep, const TArray<FSimCallbackInputAndObject>& SimCallbackInputs) override
			{
				if (PhysicsStep != ChangeFrame)
				{
					return;
				}

				FRigidBodyHandle_Internal* Woken = Proxies[static_cast<int32>(EBody::Woken)]->GetPhysicsThreadAPI();
				Woken->SetObjectState(EObjectStateType::Dynamic);
				Woken->SetV(FVec3(0, 0, 2));

				Proxies[static_cast<int32>(EBody::MadeKinematic)]->GetPhysicsThreadAPI()->SetObjectState(EObjectStateType::Kinematic);

				Solver->GetEvolution()->DisableParticle(Proxies[static_cast<int32>(EBody::Disabled)]->GetHandle_LowLevel());

				FRigidBodyHandle_Internal* MassChanged = Proxies[static_cast<int32>(EBody::MassChanged)]->GetPhysicsThreadAPI();
				MassChanged->SetM(5);
				MassChanged->SetInvM(FReal(0.2));

				FRigidBodyHandle_Internal* MovedKinematic = Proxies[static_cast<int32>(EBody::MovedKinematic)]->GetPhysicsThreadAPI();
				MovedKinematic->SetX(MovedKinematic->X() + FVec3(0, 0, 50));
			}

			virtual void PreResimStep_Internal(int32 PhysicsStep, bool bFirstStep) override
			{
				if (bFirstStep)
				{
					RestoredFrame = PhysicsStep;
					RestoredStates = CaptureAllBodyStates(Proxies);
				}
			}

			virtual void PostResimStep_Internal(int32 PhysicsStep) override
			{
				ResimEndStates.Add(PhysicsStep, CaptureAllBodyStates(Proxies));
			}
		};

		struct FRestoreScenarioResult
		{
			/** Index = frame: the state of every body at the start of that frame, before its push data. */
			TArray<TArray<FBodyState>> ForwardStates;
			int32 NumDirtyParticlesAtChange = INDEX_NONE;
			int32 RestoredFrame = INDEX_NONE;
			TArray<FBodyState> RestoredStates;
			TMap<int32, TArray<FBodyState>> ResimEndStates;
		};

		void SetSkipCVars(FScopedConsoleVariables& CVars, bool bSkipsOn, bool bOptimizedRewindData, bool bMarkDirtyOnlyOnChange, int32 SkipPropertiesMode)
		{
			/** Read when the rewind data is created, so set it before the solver. */
			CVars.Set(TEXT("p.Resim.RewindDataOptimization"), bOptimizedRewindData ? TEXT("1") : TEXT("0"));
			CVars.Set(TEXT("p.Resim.EnableAdaptiveCoalescing"), TEXT("0"));
			CVars.Set(TEXT("p.Resim.CooldownFrames"), TEXT("0"));
			CVars.Set(TEXT("p.Resim.RewindSkipUnchangedProperties"), bSkipsOn ? *FString::FromInt(SkipPropertiesMode) : TEXT("0"));
			CVars.Set(TEXT("p.Resim.RewindSkipUnchangedNonFrequentData"), bSkipsOn ? TEXT("1") : TEXT("0"));
			CVars.Set(TEXT("p.Resim.RewindMarkDirtyOnlyOnChange"), bMarkDirtyOnlyOnChange ? TEXT("1") : TEXT("0"));
		}

		FSingleParticlePhysicsProxy* AddBody(FPBDRigidsSolver* Solver, EBody Body, EObjectStateType ObjectState, const FVec3& V)
		{
			FSingleParticlePhysicsProxy* Proxy = FSingleParticlePhysicsProxy::Create(FPBDRigidParticle::CreateParticle());
			FRigidBodyHandle_External& Particle = Proxy->GetGameThreadAPI();
			Particle.SetGeometry(FImplicitObjectPtr(new Chaos::FSphere(FVec3(0), 10)));
			Solver->RegisterObject(Proxy);
			Particle.SetGravityEnabled(false);
			Particle.SetX(FVec3(1000 * static_cast<int32>(Body), 0, 100));
			Particle.SetV(V);
			Particle.SetObjectState(ObjectState);
			return Proxy;
		}

		/** Bodies far apart in zero gravity: rewinds every RewindInterval frames, one physics thread change at ChangeFrame, then a
		  * last rewind to FinalRewindFrame (before ChangeFrame) that must restore the state of the forward run. */
		[[nodiscard]] bool RunRestoreScenario(bool bSkipsOn, bool bOptimizedRewindData, FRestoreScenarioResult& Out, bool bMarkDirtyOnlyOnChange = false, int32 SkipPropertiesMode = 2)
		{
			FScopedConsoleVariables CVars;
			SetSkipCVars(CVars, bSkipsOn, bOptimizedRewindData, bMarkDirtyOnlyOnChange, SkipPropertiesMode);

			FPBDRigidsSolver* Solver = CreateSteppingSolver();
			ON_SCOPE_EXIT { DestroySteppingSolver(Solver); };
			Solver->SetStepMode(EPhysicsSolverStepMode::FixedSync, FixedDt);
			Solver->EnableRewindCapture(HistoryFrames, /*InUseCollisionResimCache=*/false);
			Solver->GetEvolution()->GetGravityForces().SetAcceleration(FVec3(0), 0);

			TUniquePtr<FRestoreCheckRewindCallback> OwnedCallback = MakeUnique<FRestoreCheckRewindCallback>();
			FRestoreCheckRewindCallback* Callback = OwnedCallback.Get();
			Callback->Solver = Solver;
			Callback->Proxies.Add(AddBody(Solver, EBody::Mover, EObjectStateType::Dynamic, FVec3(0, 0, 1)));
			Callback->Proxies.Add(AddBody(Solver, EBody::Sleeper, EObjectStateType::Sleeping, FVec3(0)));
			Callback->Proxies.Add(AddBody(Solver, EBody::StillKinematic, EObjectStateType::Kinematic, FVec3(0)));
			Callback->Proxies.Add(AddBody(Solver, EBody::Woken, EObjectStateType::Sleeping, FVec3(0)));
			Callback->Proxies.Add(AddBody(Solver, EBody::MadeKinematic, EObjectStateType::Dynamic, FVec3(1, 0, 0)));
			Callback->Proxies.Add(AddBody(Solver, EBody::Disabled, EObjectStateType::Dynamic, FVec3(1, 0, 0)));
			Callback->Proxies.Add(AddBody(Solver, EBody::MassChanged, EObjectStateType::Dynamic, FVec3(1, 0, 0)));
			Callback->Proxies.Add(AddBody(Solver, EBody::MovedKinematic, EObjectStateType::Kinematic, FVec3(0)));
			Solver->SetRewindCallback(MoveTemp(OwnedCallback));

			for (int32 Frame = 0; Frame < HeadFrame; ++Frame)
			{
				Out.ForwardStates.Add(CaptureAllBodyStates(Callback->Proxies));
				if (Frame == ChangeFrame)
				{
					Out.NumDirtyParticlesAtChange = Solver->GetRewindData()->GetNumDirtyParticles();
				}
				if (Frame >= FirstRepeatedRewindFrame && Frame <= LastRepeatedRewindFrame && (Frame % RewindInterval) == 0)
				{
					Callback->RequestedFrame = Frame - RewindDepth;
				}
				StepForward(Solver, 1);
			}
			Out.ForwardStates.Add(CaptureAllBodyStates(Callback->Proxies));

			Callback->RestoredFrame = INDEX_NONE;
			Callback->RestoredStates.Reset();
			Callback->ResimEndStates.Reset();
			Callback->RequestedFrame = FinalRewindFrame;
			StepForward(Solver, 1);

			Out.RestoredFrame = Callback->RestoredFrame;
			Out.RestoredStates = Callback->RestoredStates;
			Out.ResimEndStates = Callback->ResimEndStates;
			if (Out.RestoredFrame != FinalRewindFrame)
			{
				FAIL_CHECK("The final resim did not start at frame " << FinalRewindFrame << " (started at " << Out.RestoredFrame << ")");
				return false;
			}
			return true;
		}

		constexpr FReal StateTolerance = 1.e-4;

		void ExpectSameBodyState(const FBodyState& Expected, const FBodyState& Actual, const char* Body, const char* Where, int32 Frame, bool bCheckInvM, FReal Tolerance = StateTolerance)
		{
			{
				INFO(Body << " X, " << Where << " frame " << Frame);
				CHECK((FVec3::Dist(Expected.X, Actual.X)) < (Tolerance));
			}
			{
				INFO(Body << " R, " << Where << " frame " << Frame);
				CHECK((Expected.R.Equals(Actual.R, Tolerance)));
			}
			{
				INFO(Body << " V, " << Where << " frame " << Frame);
				CHECK((FVec3::Dist(Expected.V, Actual.V)) < (Tolerance));
			}
			{
				INFO(Body << " W, " << Where << " frame " << Frame);
				CHECK((FVec3::Dist(Expected.W, Actual.W)) < (Tolerance));
			}
			{
				INFO(Body << " ObjectState, " << Where << " frame " << Frame);
				CHECK((static_cast<int32>(Expected.ObjectState)) == (static_cast<int32>(Actual.ObjectState)));
			}
			{
				INFO(Body << " Disabled, " << Where << " frame " << Frame);
				CHECK((Expected.bDisabled) == (Actual.bDisabled));
			}
			{
				INFO(Body << " SleepType, " << Where << " frame " << Frame);
				CHECK((static_cast<int32>(Expected.SleepType)) == (static_cast<int32>(Actual.SleepType)));
			}
			{
				INFO(Body << " LinearEtherDrag, " << Where << " frame " << Frame);
				CHECK(FMath::Abs(Expected.LinearEtherDrag - Actual.LinearEtherDrag) <= StateTolerance);
			}
			if (bCheckInvM)
			{
				{
					INFO(Body << " InvM, " << Where << " frame " << Frame);
					CHECK(FMath::Abs((Expected.InvM) - (Actual.InvM)) <= (StateTolerance));
				}
			}
		}

		/** Without p.Resim.RewindDataOptimization the rewind data does not record a mass change made on the physics thread, with
		  * the skips off and on, so the mass is only checked with the optimization. */
		void ExpectRestoreMatchesForwardRun(const FRestoreScenarioResult& Result, bool bOptimizedRewindData)
		{
			const TArray<FBodyState>& Expected = Result.ForwardStates[FinalRewindFrame];
			REQUIRE((Result.RestoredStates.Num()) == (Expected.Num()));
			for (int32 Body = 0; Body < Expected.Num(); ++Body)
			{
				ExpectSameBodyState(Expected[Body], Result.RestoredStates[Body], BodyNames[Body], "after the rewind", FinalRewindFrame, bOptimizedRewindData);
			}

			/** The resim repeats the change at ChangeFrame, so every resim step ends where the forward run ended it. */
			for (int32 Step = FinalRewindFrame; Step < HeadFrame; ++Step)
			{
				const TArray<FBodyState>* ResimEnd = Result.ResimEndStates.Find(Step);
				{
					INFO("No resim step " << Step);
					REQUIRE((ResimEnd) != (nullptr));
				}
				const TArray<FBodyState>& ForwardEnd = Result.ForwardStates[Step + 1];
				for (int32 Body = 0; Body < ForwardEnd.Num(); ++Body)
				{
					ExpectSameBodyState(ForwardEnd[Body], (*ResimEnd)[Body], BodyNames[Body], "end of resim step", Step, bOptimizedRewindData);
				}
			}
		}

		TEST_CASE("Resim - RewindSkipUnchanged_RestoreSkipsOff", "[Chaos][Resim][unit]")
		{
			for (int32 Optimized = 0; Optimized < 2; ++Optimized)
			{
				INFO((Optimized ? "RewindDataOptimization 1" : "RewindDataOptimization 0"));
				FRestoreScenarioResult Result;
				REQUIRE((RunRestoreScenario(/*bSkipsOn=*/false, Optimized == 1, Result)));
				ExpectRestoreMatchesForwardRun(Result, Optimized == 1);
			}
		}

		TEST_CASE("Resim - RewindSkipUnchanged_RestoreSkipsOn", "[Chaos][Resim][unit]")
		{
			for (int32 Optimized = 0; Optimized < 2; ++Optimized)
			{
				INFO((Optimized ? "RewindDataOptimization 1" : "RewindDataOptimization 0"));
				FRestoreScenarioResult Result;
				REQUIRE((RunRestoreScenario(/*bSkipsOn=*/true, Optimized == 1, Result)));
				ExpectRestoreMatchesForwardRun(Result, Optimized == 1);
			}
		}

		/** Documents which unchanged bodies stay in the rewind data with frequent rewinds and p.Resim.RewindDataOptimization (without
		  * it, every unchanged body ages out with the skips off and on).
		  * Skips off: SetParticleDynamicMisc puts every rewound non-dynamic particle in the transient dirty list, so the next step
		  * marks it dirty again and no unchanged body ages out.
		  * Skips on: the unchanged kinematic followers age out. The unchanged sleeping full resim bodies still stay, because
		  * RewindToFrame marks a full resim particle transient dirty when its history has an entry, also when the entry
		  * equals the current state. */
		TEST_CASE("Resim - RewindSkipUnchanged_UnchangedParticlesAgeOut", "[Chaos][Resim][unit]")
		{
			FRestoreScenarioResult ResultOff;
			FRestoreScenarioResult ResultOn;
			REQUIRE((RunRestoreScenario(/*bSkipsOn=*/false, /*bOptimizedRewindData=*/true, ResultOff)));
			REQUIRE((RunRestoreScenario(/*bSkipsOn=*/true, /*bOptimizedRewindData=*/true, ResultOn)));
			CHECK((ResultOff.NumDirtyParticlesAtChange) == (static_cast<int32>(EBody::Num)));
			CHECK((ResultOn.NumDirtyParticlesAtChange) == (NumAlwaysChangingBodies + NumUnchangedSleepingBodies));
		}

		/** Woken ages out of the rewind data and changes at ChangeFrame, after the last repeated rewind, so the final rewind must
		  * still restore it. */
		TEST_CASE("Resim - RewindSkipUnchanged_RestoreMarkDirtyOnlyOnChange", "[Chaos][Resim][unit]")
		{
			for (int32 Optimized = 0; Optimized < 2; ++Optimized)
			{
				INFO((Optimized ? "RewindDataOptimization 1" : "RewindDataOptimization 0"));
				FRestoreScenarioResult Result;
				REQUIRE((RunRestoreScenario(/*bSkipsOn=*/true, Optimized == 1, Result, /*bMarkDirtyOnlyOnChange=*/true)));
				ExpectRestoreMatchesForwardRun(Result, Optimized == 1);
			}
		}

		/** With p.Resim.RewindMarkDirtyOnlyOnChange the unchanged sleeping full resim bodies age out too, but only with the skips
		  * on: with the skips off, SetParticleDynamicMisc still marks every rewound non-dynamic particle transient dirty. */
		TEST_CASE("Resim - RewindSkipUnchanged_MarkDirtyOnlyOnChangeAgeOut", "[Chaos][Resim][unit]")
		{
			FRestoreScenarioResult ResultSkipsOff;
			FRestoreScenarioResult ResultSkipsOn;
			REQUIRE((RunRestoreScenario(/*bSkipsOn=*/false, /*bOptimizedRewindData=*/true, ResultSkipsOff, /*bMarkDirtyOnlyOnChange=*/true)));
			REQUIRE((RunRestoreScenario(/*bSkipsOn=*/true, /*bOptimizedRewindData=*/true, ResultSkipsOn, /*bMarkDirtyOnlyOnChange=*/true)));
			CHECK((ResultSkipsOff.NumDirtyParticlesAtChange) == (static_cast<int32>(EBody::Num)));
			CHECK((ResultSkipsOn.NumDirtyParticlesAtChange) == (NumAlwaysChangingBodies));
		}
	}

	namespace ResimConsistencyTest
	{
		using namespace ResimDriverTest;
		using RewindSkipUnchangedTest::FBodyState;
		using RewindSkipUnchangedTest::CaptureAllBodyStates;
		using RewindSkipUnchangedTest::ExpectSameBodyState;

		struct FResimScenarioSettings
		{
			FReal Dt = FixedDt;
			FVec3 Gravity = FVec3(0);
			int32 NumForwardSteps = 16;
			int32 ResimFrame = 2;
			int32 HistoryFrames = 20;
			bool bOptimizedRewindData = true;
			/** One accurate head frame, then groups of 4 frames. */
			bool bCoalescing = false;
			/** Set before the solver, after the defaults of the runner. */
			TArray<TPair<const TCHAR*, const TCHAR*>> CVars;
			/** Runs on the game thread before each forward step. The resim replays the changes from the recorded push data. */
			TFunction<void(const TArray<FSingleParticlePhysicsProxy*>& Proxies, int32 Frame)> GameThreadInputs;
		};

		struct FResimScenarioResult
		{
			TArray<FBodyState> HeadStates;
			/** EResimView bits of every body after the forward run, then the cached size of every view. */
			TArray<uint32> HeadViews;
			TArray<int32> ResimSteps;
			/** State of every body at the end of each resim step. */
			TMap<int32, TArray<FBodyState>> ResimEndStates;
			/** State of every body before each resim step: after the rewind data replays the history and the targets, before the solver steps. */
			TMap<int32, TArray<FBodyState>> PreStepStates;
			/** EResimView bits of every body before each resim step. */
			TMap<int32, TArray<uint32>> PreStepViews;
		};

		using FAddBodiesFunc = TFunctionRef<void(FPBDRigidsSolver& Solver, TArray<FSingleParticlePhysicsProxy*>& OutProxies)>;
		/** Runs on the physics thread in the forward run only, so the resim replays the change from the rewind history alone. */
		using FForwardInputsFunc = TFunction<void(FPBDRigidsSolver& Solver, const TArray<FSingleParticlePhysicsProxy*>& Proxies, int32 PhysicsStep)>;

		/** The particle views the solver iterates. A view that misses a refresh holds a body in the wrong views. */
		enum class EResimView : uint32
		{
			NonDisabled = 1 << 0,
			NonDisabledDynamic = 1 << 1,
			Active = 1 << 2,
			ActiveKinematic = 1 << 3,
			ActiveMovingKinematic = 1 << 4,
			ActiveStatic = 1 << 5,
			Dirty = 1 << 6,
		};

		template<typename TViewType>
		void AddViewBit(const TViewType& View, const TArray<FSingleParticlePhysicsProxy*>& Proxies, EResimView Bit, TArray<uint32>& OutBits)
		{
			for (const auto& Particle : View)
			{
				for (int32 Body = 0; Body < Proxies.Num(); ++Body)
				{
					if (Proxies[Body]->GetHandle_LowLevel() == Particle.Handle())
					{
						OutBits[Body] |= static_cast<uint32>(Bit);
					}
				}
			}
		}

		constexpr int32 NumResimViews = 7;

		/** One entry per body with its EResimView bits, then the cached size of every view. The iteration reads the live containers, but
		  * the solver also uses the cached size, which only a view refresh updates. */
		TArray<uint32> CaptureViews(const FPBDRigidsSOAs& Particles, const TArray<FSingleParticlePhysicsProxy*>& Proxies)
		{
			TArray<uint32> Bits;
			Bits.SetNumZeroed(Proxies.Num());
			AddViewBit(Particles.GetNonDisabledView(), Proxies, EResimView::NonDisabled, Bits);
			AddViewBit(Particles.GetNonDisabledDynamicView(), Proxies, EResimView::NonDisabledDynamic, Bits);
			AddViewBit(Particles.GetActiveParticlesView(), Proxies, EResimView::Active, Bits);
			AddViewBit(Particles.GetActiveKinematicParticlesView(), Proxies, EResimView::ActiveKinematic, Bits);
			AddViewBit(Particles.GetActiveMovingKinematicParticlesView(), Proxies, EResimView::ActiveMovingKinematic, Bits);
			AddViewBit(Particles.GetActiveStaticParticlesView(), Proxies, EResimView::ActiveStatic, Bits);
			AddViewBit(Particles.GetDirtyParticlesView(), Proxies, EResimView::Dirty, Bits);
			Bits.Add(static_cast<uint32>(Particles.GetNonDisabledView().Num()));
			Bits.Add(static_cast<uint32>(Particles.GetNonDisabledDynamicView().Num()));
			Bits.Add(static_cast<uint32>(Particles.GetActiveParticlesView().Num()));
			Bits.Add(static_cast<uint32>(Particles.GetActiveKinematicParticlesView().Num()));
			Bits.Add(static_cast<uint32>(Particles.GetActiveMovingKinematicParticlesView().Num()));
			Bits.Add(static_cast<uint32>(Particles.GetActiveStaticParticlesView().Num()));
			Bits.Add(static_cast<uint32>(Particles.GetDirtyParticlesView().Num()));
			return Bits;
		}

		struct FScenarioRewindCallback : public IRewindCallback
		{
			FPBDRigidsSolver* Solver = nullptr;
			TArray<FSingleParticlePhysicsProxy*> Proxies;
			FForwardInputsFunc ForwardInputs;
			int32 RequestedFrame = INDEX_NONE;
			TArray<int32> ResimSteps;
			TMap<int32, TArray<FBodyState>> ResimEndStates;
			TMap<int32, TArray<FBodyState>> PreStepStates;
			TMap<int32, TArray<uint32>> PreStepViews;

			virtual int32 TriggerRewindIfNeeded_Internal(int32 LatestStepCompleted) override
			{
				const int32 Frame = RequestedFrame;
				RequestedFrame = INDEX_NONE;
				return Frame;
			}

			virtual void ProcessInputs_Internal(int32 PhysicsStep, const TArray<FSimCallbackInputAndObject>& SimCallbackInputs) override
			{
				if (ForwardInputs && !Solver->GetEvolution()->IsResimming())
				{
					ForwardInputs(*Solver, Proxies, PhysicsStep);
				}
			}

			virtual void PreResimStep_Internal(int32 PhysicsStep, bool bFirstStep) override
			{
				PreStepStates.Add(PhysicsStep, CaptureAllBodyStates(Proxies));
				PreStepViews.Add(PhysicsStep, CaptureViews(Solver->GetParticles(), Proxies));
			}

			virtual void PostResimStep_Internal(int32 PhysicsStep) override
			{
				ResimSteps.Add(PhysicsStep);
				ResimEndStates.Add(PhysicsStep, CaptureAllBodyStates(Proxies));
			}
		};

		[[nodiscard]] bool RunResimScenario(const FResimScenarioSettings& Settings, FAddBodiesFunc AddBodies, FForwardInputsFunc ForwardInputs, FResimScenarioResult& Out)
		{
			FScopedConsoleVariables CVars;
			/** Read when the rewind data is created, so set it before the solver. */
			CVars.Set(TEXT("p.Resim.RewindDataOptimization"), Settings.bOptimizedRewindData ? TEXT("1") : TEXT("0"));
			CVars.Set(TEXT("p.Resim.EnableAdaptiveCoalescing"), Settings.bCoalescing ? TEXT("1") : TEXT("0"));
			CVars.Set(TEXT("p.Resim.CoalescingAccurateHeadFrames"), TEXT("1"));
			CVars.Set(TEXT("p.Resim.MaxCoalesceMultiplier"), TEXT("4"));
			/** A budget of a microsecond is always exceeded, so every frame past the accurate head coalesces. The budget is Dt times the
			  * multiplier, and a budget below one timer cycle turns coalescing off. */
			CVars.Set(TEXT("p.Resim.CoalescingBudgetMultiplier"), *FString::SanitizeFloat(1.e-6 / Settings.Dt));
			CVars.Set(TEXT("p.Resim.CooldownFrames"), TEXT("0"));
			for (const TPair<const TCHAR*, const TCHAR*>& CVar : Settings.CVars)
			{
				CVars.Set(CVar.Key, CVar.Value);
			}

			FPBDRigidsSolver* Solver = CreateSteppingSolver();
			ON_SCOPE_EXIT { DestroySteppingSolver(Solver); };
			Solver->SetStepMode(EPhysicsSolverStepMode::FixedSync, Settings.Dt);
			/** With one sub step, a coalesced step longer than the max delta time loses the rest of its time. */
			Solver->SetMaxDeltaTime_External(4 * Settings.Dt);
			Solver->EnableRewindCapture(Settings.HistoryFrames, /*InUseCollisionResimCache=*/false);
			Solver->GetEvolution()->GetGravityForces().SetAcceleration(Settings.Gravity, 0);

			TUniquePtr<FScenarioRewindCallback> OwnedCallback = MakeUnique<FScenarioRewindCallback>();
			FScenarioRewindCallback* Callback = OwnedCallback.Get();
			Callback->Solver = Solver;
			Callback->ForwardInputs = MoveTemp(ForwardInputs);
			AddBodies(*Solver, Callback->Proxies);
			Solver->SetRewindCallback(MoveTemp(OwnedCallback));

			auto Step = [Solver, &Settings]()
			{
				Solver->AdvanceAndDispatch_External(Settings.Dt);
				Solver->UpdateGameThreadStructures();
			};
			for (int32 Frame = 0; Frame < Settings.NumForwardSteps; ++Frame)
			{
				if (Settings.GameThreadInputs)
				{
					Settings.GameThreadInputs(Callback->Proxies, Frame);
				}
				Step();
			}
			Out.HeadStates = CaptureAllBodyStates(Callback->Proxies);
			Out.HeadViews = CaptureViews(Solver->GetParticles(), Callback->Proxies);

			Callback->RequestedFrame = Settings.ResimFrame;
			Step();

			Out.ResimSteps = Callback->ResimSteps;
			Out.ResimEndStates = Callback->ResimEndStates;
			Out.PreStepStates = Callback->PreStepStates;
			Out.PreStepViews = Callback->PreStepViews;
			if (Out.ResimSteps.Num() == 0 || Out.ResimSteps[0] != Settings.ResimFrame)
			{
				FAIL_CHECK("The resim did not start at frame " << Settings.ResimFrame);
				return false;
			}
			return true;
		}

		void ExpectSameResimSteps(const FResimScenarioResult& Expected, const FResimScenarioResult& Actual, TConstArrayView<const char*> BodyNames,
			FReal Tolerance = RewindSkipUnchangedTest::StateTolerance)
		{
			REQUIRE((Expected.ResimSteps) == (Actual.ResimSteps));
			for (int32 Step : Expected.ResimSteps)
			{
				const TArray<FBodyState>& ExpectedStates = Expected.ResimEndStates.FindChecked(Step);
				const TArray<FBodyState>& ActualStates = Actual.ResimEndStates.FindChecked(Step);
				for (int32 Body = 0; Body < ExpectedStates.Num(); ++Body)
				{
					ExpectSameBodyState(ExpectedStates[Body], ActualStates[Body], BodyNames[Body], "end of resim step", Step, /*bCheckInvM=*/true, Tolerance);
				}
			}
		}

		FSingleParticlePhysicsProxy* AddSphere(FPBDRigidsSolver& Solver, const FVec3& X, EObjectStateType ObjectState, const FVec3& V, bool bGravity = false)
		{
			FSingleParticlePhysicsProxy* Proxy = FSingleParticlePhysicsProxy::Create(FPBDRigidParticle::CreateParticle());
			FRigidBodyHandle_External& Particle = Proxy->GetGameThreadAPI();
			Particle.SetGeometry(FImplicitObjectPtr(new Chaos::FSphere(FVec3(0), 10)));
			Solver.RegisterObject(Proxy);
			Particle.SetGravityEnabled(bGravity);
			Particle.SetX(X);
			Particle.SetV(V);
			Particle.SetObjectState(ObjectState);
			return Proxy;
		}
	}

	namespace RewindSkipUnchangedTest
	{
		/** The end of the resim against the forward run, per body, with the thresholds of a changed particle: 0.5 cm and 1 cm/s. */
		void ExpectResimEndsNearHead(const ResimConsistencyTest::FResimScenarioResult& Result, TConstArrayView<const char*> Names, TConstArrayView<int32> Bodies)
		{
			const TArray<FBodyState>& EndStates = Result.ResimEndStates.FindChecked(Result.ResimSteps.Last());
			for (int32 Body : Bodies)
			{
				INFO(Names[Body] << ", forward run vs end of resim");
				CHECK((FVec3::Dist(Result.HeadStates[Body].X, EndStates[Body].X)) < (0.5));
				CHECK((FVec3::Dist(Result.HeadStates[Body].V, EndStates[Body].V)) < (1.0));
			}
		}

		/** Mode 1 skips the unchanged properties of the followers only. */
		TEST_CASE("Resim - RewindSkipUnchanged_RestoreSkipsMode1", "[Chaos][Resim][unit]")
		{
			for (int32 Optimized = 0; Optimized < 2; ++Optimized)
			{
				INFO((Optimized ? "RewindDataOptimization 1" : "RewindDataOptimization 0"));
				FRestoreScenarioResult Result;
				REQUIRE((RunRestoreScenario(/*bSkipsOn=*/true, Optimized == 1, Result, /*bMarkDirtyOnlyOnChange=*/false, /*SkipPropertiesMode=*/1)));
				ExpectRestoreMatchesForwardRun(Result, Optimized == 1);
			}
		}

		const char* const CoalescedBodyNames[] = { "Mover", "Sleeper", "StillKinematic", "MovedKinematic" };

		void AddCoalescedSkipBodies(FPBDRigidsSolver& Solver, TArray<FSingleParticlePhysicsProxy*>& OutProxies)
		{
			OutProxies.Add(ResimConsistencyTest::AddSphere(Solver, FVec3(0, 0, 100), EObjectStateType::Dynamic, FVec3(0, 0, 1)));
			OutProxies.Add(ResimConsistencyTest::AddSphere(Solver, FVec3(1000, 0, 100), EObjectStateType::Sleeping, FVec3(0)));
			OutProxies.Add(ResimConsistencyTest::AddSphere(Solver, FVec3(2000, 0, 100), EObjectStateType::Kinematic, FVec3(0)));
			OutProxies.Add(ResimConsistencyTest::AddSphere(Solver, FVec3(3000, 0, 100), EObjectStateType::Kinematic, FVec3(0)));
		}

		/** The skips change which particles stay in the rewind data, so they change how many frames adaptive coalescing merges in a
		  * real match. With the same coalescing, every resim step must end in the same state with the skips on and off. */
		TEST_CASE("Resim - RewindSkipUnchanged_SkipsWithCoalescing", "[Chaos][Resim][unit]")
		{
			constexpr int32 NumForwardSteps = 16;
			auto MoveKinematic = [](FPBDRigidsSolver& Solver, const TArray<FSingleParticlePhysicsProxy*>& Proxies, int32 PhysicsStep)
			{
				/** A change in the last forward frame is in the head state but in no history entry the resim reads, so stop one frame before. */
				if (PhysicsStep < NumForwardSteps - 1)
				{
					Proxies[3]->GetPhysicsThreadAPI()->SetX(FVec3(3000, 3 * PhysicsStep, 100));
				}
			};

			for (int32 Optimized = 0; Optimized < 2; ++Optimized)
			{
				INFO((Optimized ? "RewindDataOptimization 1" : "RewindDataOptimization 0"));
				ResimConsistencyTest::FResimScenarioSettings Settings;
				Settings.NumForwardSteps = NumForwardSteps;
				Settings.bOptimizedRewindData = Optimized == 1;
				Settings.bCoalescing = true;

				ResimConsistencyTest::FResimScenarioResult ResultOff;
				REQUIRE((ResimConsistencyTest::RunResimScenario(Settings, AddCoalescedSkipBodies, MoveKinematic, ResultOff)));

				Settings.CVars = {
					{ TEXT("p.Resim.RewindSkipUnchangedProperties"), TEXT("2") },
					{ TEXT("p.Resim.RewindSkipUnchangedNonFrequentData"), TEXT("1") },
					{ TEXT("p.Resim.RewindMarkDirtyOnlyOnChange"), TEXT("1") } };
				ResimConsistencyTest::FResimScenarioResult ResultOn;
				REQUIRE((ResimConsistencyTest::RunResimScenario(Settings, AddCoalescedSkipBodies, MoveKinematic, ResultOn)));

				CHECK((ResultOn.ResimSteps.Num()) > (1));
				CHECK((ResultOn.ResimSteps.Num()) < (NumForwardSteps - 2));
				ResimConsistencyTest::ExpectSameResimSteps(ResultOff, ResultOn, CoalescedBodyNames);
				for (const ResimConsistencyTest::FResimScenarioResult* Result : { &ResultOff, &ResultOn })
				{
					/** Mover and Sleeper resim fully, the kinematics follow. */
					ExpectResimEndsNearHead(*Result, CoalescedBodyNames, { 0, 1 });
					if (Optimized == 1)
					{
						ExpectResimEndsNearHead(*Result, CoalescedBodyNames, { 2, 3 });
					}
				}
			}
		}

		const char* const ContactBodyNames[] = { "Floor", "Bottom", "Top", "Slider" };

		void AddContactBodies(FPBDRigidsSolver& Solver, TArray<FSingleParticlePhysicsProxy*>& OutProxies)
		{
			/** The collision filter must be on the shapes before the proxy is registered. */
			FSingleParticlePhysicsProxy* Floor = FSingleParticlePhysicsProxy::Create(FGeometryParticle::CreateParticle());
			Floor->GetGameThreadAPI().SetGeometry(FImplicitObjectPtr(new TBox<FReal, 3>(FVec3(-1000, -1000, -20), FVec3(1000, 1000, 0))));
			SetParticleSimDataToCollide({ Floor->GetParticle_LowLevel() });
			Solver.RegisterObject(Floor);
			OutProxies.Add(Floor);

			auto AddBox = [&Solver, &OutProxies](const FVec3& X, const FVec3& V)
			{
				constexpr FReal Mass = 1;
				constexpr FReal HalfExtent = 10;
				FSingleParticlePhysicsProxy* Proxy = FSingleParticlePhysicsProxy::Create(FPBDRigidParticle::CreateParticle());
				FRigidBodyHandle_External& Particle = Proxy->GetGameThreadAPI();
				Particle.SetGeometry(FImplicitObjectPtr(new TBox<FReal, 3>(FVec3(-HalfExtent), FVec3(HalfExtent))));
				SetParticleSimDataToCollide({ Proxy->GetParticle_LowLevel() });
				Solver.RegisterObject(Proxy);
				const FReal Inertia = Mass * 4 * HalfExtent * HalfExtent / 6;
				Particle.SetM(Mass);
				Particle.SetInvM(1 / Mass);
				Particle.SetI(TVec3<FRealSingle>(static_cast<FRealSingle>(Inertia)));
				Particle.SetInvI(TVec3<FRealSingle>(static_cast<FRealSingle>(1 / Inertia)));
				Particle.SetGravityEnabled(true);
				Particle.SetX(X);
				Particle.SetV(V);
				OutProxies.Add(Proxy);
			};
			AddBox(FVec3(0, 0, 10), FVec3(0));
			AddBox(FVec3(0, 0, 30), FVec3(0));
			AddBox(FVec3(300, 0, 10), FVec3(200, 0, 0));
		}

		/** A stack and a sliding box on a floor, with and without coalescing. p.Resim.RewindSkipUnchangedProperties 2 alone resims to the
		  * same state as the skips off. p.Resim.RewindSkipUnchangedNonFrequentData 1 keeps the collisions of an unchanged particle through
		  * the rewind, so the warm start differs a little: about 0.001 cm and 0.005 cm/s here, far below the 0.5 cm of a changed particle. */
		TEST_CASE("Resim - RewindSkipUnchanged_NonFrequentDataWithContacts", "[Chaos][Resim][unit]")
		{
			constexpr FReal NonFrequentDataTolerance = 0.05;
			for (int32 Coalescing = 0; Coalescing < 2; ++Coalescing)
			{
				INFO((Coalescing ? "Coalescing on" : "Coalescing off"));
				ResimConsistencyTest::FResimScenarioSettings Settings;
				Settings.Dt = FReal(1) / 30;
				Settings.Gravity = FVec3(0, 0, -980);
				Settings.NumForwardSteps = 40;
				Settings.ResimFrame = 26;
				Settings.bCoalescing = Coalescing == 1;

				ResimConsistencyTest::FResimScenarioResult ResultOff;
				REQUIRE((ResimConsistencyTest::RunResimScenario(Settings, AddContactBodies, nullptr, ResultOff)));
				if (Coalescing == 1)
				{
					CHECK((ResultOff.ResimSteps.Num()) < (Settings.NumForwardSteps - Settings.ResimFrame));
				}

				Settings.CVars = { { TEXT("p.Resim.RewindSkipUnchangedProperties"), TEXT("2") } };
				ResimConsistencyTest::FResimScenarioResult ResultProps;
				REQUIRE((ResimConsistencyTest::RunResimScenario(Settings, AddContactBodies, nullptr, ResultProps)));
				ResimConsistencyTest::ExpectSameResimSteps(ResultOff, ResultProps, ContactBodyNames);

				Settings.CVars.Add({ TEXT("p.Resim.RewindSkipUnchangedNonFrequentData"), TEXT("1") });
				ResimConsistencyTest::FResimScenarioResult ResultNonFrequent;
				REQUIRE((ResimConsistencyTest::RunResimScenario(Settings, AddContactBodies, nullptr, ResultNonFrequent)));
				ResimConsistencyTest::ExpectSameResimSteps(ResultOff, ResultNonFrequent, ContactBodyNames, NonFrequentDataTolerance);
				/** Forward run against the end of the resim: the position error of every box is the same with and without the skip. */
				const TArray<FBodyState>& EndOff = ResultOff.ResimEndStates.FindChecked(ResultOff.ResimSteps.Last());
				const TArray<FBodyState>& EndNonFrequent = ResultNonFrequent.ResimEndStates.FindChecked(ResultNonFrequent.ResimSteps.Last());
				for (int32 Body = 1; Body < EndOff.Num(); ++Body)
				{
					INFO(ContactBodyNames[Body]);
					const FReal ErrorOff = FVec3::Dist(ResultOff.HeadStates[Body].X, EndOff[Body].X);
					const FReal ErrorNonFrequent = FVec3::Dist(ResultNonFrequent.HeadStates[Body].X, EndNonFrequent[Body].X);
					CHECK(FMath::Abs(ErrorOff - ErrorNonFrequent) <= NonFrequentDataTolerance);
				}
			}
		}

		/** Parity of p.Resim.RewindSkipUnchangedNonFrequentData with contacts at the rewind frame: a resting stack and a box that still slides
		  * on the floor. With the skip off, InvalidateParticle destroys the collisions at the rewind and the first resim step builds them new.
		  * With the skip on, the manifolds and the warm start from the head survive the rewind, which is a different approximation. Both resims
		  * must still end where the forward run ended, and every resim step must stay close to the skip off. */
		TEST_CASE("Resim - RewindSkipUnchanged_NonFrequentDataContactParity", "[Chaos][Resim][unit]")
		{
			/** Measured at the end of the resim against the forward run: 0.025 cm and 0.046 cm/s with the skip off, 0.024 cm and 0.033 cm/s with
			  * the skip on. In any resim step, on and off differ by up to 0.005 cm and 0.022 cm/s. */
			constexpr FReal ForwardParityTolerance = 0.1;
			constexpr FReal OnOffTolerance = 0.05;
			constexpr int32 FirstDynamicBody = 1;

			ResimConsistencyTest::FResimScenarioSettings Settings;
			Settings.Dt = FReal(1) / 30;
			Settings.Gravity = FVec3(0, 0, -980);
			Settings.NumForwardSteps = 20;
			/** The slider keeps its start velocity on this floor, so it still slides at the rewind frame. */
			Settings.ResimFrame = 8;

			ResimConsistencyTest::FResimScenarioResult Results[2];
			for (int32 Keep = 0; Keep < 2; ++Keep)
			{
				INFO((Keep ? "RewindSkipUnchangedNonFrequentData 1" : "RewindSkipUnchangedNonFrequentData 0"));
				Settings.CVars = {
					{ TEXT("p.Resim.RewindSkipUnchangedProperties"), TEXT("2") },
					{ TEXT("p.Resim.RewindSkipUnchangedNonFrequentData"), Keep ? TEXT("1") : TEXT("0") } };
				ResimConsistencyTest::FResimScenarioResult& Result = Results[Keep];
				REQUIRE((ResimConsistencyTest::RunResimScenario(Settings, AddContactBodies, nullptr, Result)));

				const TArray<FBodyState>& RewoundStates = Result.PreStepStates.FindChecked(Settings.ResimFrame);
				{
					INFO("The slider does not slide at the rewind frame");
					CHECK((FMath::Abs(RewoundStates[3].V.X)) > (10));
				}
				for (int32 Body = FirstDynamicBody; Body < RewoundStates.Num(); ++Body)
				{
					if (Keep == 1)
					{
						{
							INFO(ContactBodyNames[Body] << " has no collision after the rewind");
							CHECK((RewoundStates[Body].NumCollisions) > (0));
						}
					}
					else
					{
						{
							INFO(ContactBodyNames[Body] << " kept its collisions through InvalidateParticle");
							CHECK((RewoundStates[Body].NumCollisions) == (0));
						}
					}
				}

				/** Forward run against the end of the resim. */
				const TArray<FBodyState>& EndStates = Result.ResimEndStates.FindChecked(Result.ResimSteps.Last());
				for (int32 Body = FirstDynamicBody; Body < EndStates.Num(); ++Body)
				{
					ExpectSameBodyState(Result.HeadStates[Body], EndStates[Body], ContactBodyNames[Body], "forward run vs end of resim", Result.ResimSteps.Last(),
						/*bCheckInvM=*/true, ForwardParityTolerance);
				}
			}

			ResimConsistencyTest::ExpectSameResimSteps(Results[0], Results[1], ContactBodyNames, OnOffTolerance);
		}
	}

	/** Tests for p.Resim.SkipStepNonResimParticlesOnCoalescedFrames: in a coalesced resim group, the followers are stepped only for the
	  * target frame. Every run compares the follower state with the skip on and off, and the end of the resim with the forward run. */
	namespace SkipStepNonResimTest
	{
		using namespace ResimDriverTest;
		using RewindSkipUnchangedTest::FBodyState;
		using RewindSkipUnchangedTest::ExpectSameBodyState;
		using ResimConsistencyTest::FResimScenarioResult;

		enum class EFollowerBody : int32
		{
			Mover,
			MovedPlatform,
			ToggledPlatform,
			StateChangedPlatform,
			Num
		};

		const char* const FollowerBodyNames[] = { "Mover", "MovedPlatform", "ToggledPlatform", "StateChangedPlatform" };
		static_assert(UE_ARRAY_COUNT(FollowerBodyNames) == static_cast<int32>(EFollowerBody::Num));

		constexpr int32 NumForwardSteps = 16;
		/** With one accurate head frame and groups of 4, the resim steps frame 2 alone, then the groups 3..6, 7..10 and 11..14. */
		constexpr int32 DisableFrame = 3;
		constexpr int32 EnableFrame = 4;
		constexpr int32 MakeStaticFrame = 7;
		constexpr int32 MakeKinematicFrame = 8;
		/** Measured skip on vs off for the boxes on the follower platforms: see ResimCoalescing_SkipStepNonResimTransitionsWithContacts. */
		constexpr FReal ContactBoxTolerance = 0.05;

		void AddFollowerBodies(FPBDRigidsSolver& Solver, TArray<FSingleParticlePhysicsProxy*>& OutProxies)
		{
			OutProxies.Add(ResimConsistencyTest::AddSphere(Solver, FVec3(0, 0, 100), EObjectStateType::Dynamic, FVec3(0, 0, 1)));
			OutProxies.Add(ResimConsistencyTest::AddSphere(Solver, FVec3(1000, 0, 100), EObjectStateType::Kinematic, FVec3(0)));
			OutProxies.Add(ResimConsistencyTest::AddSphere(Solver, FVec3(2000, 0, 100), EObjectStateType::Kinematic, FVec3(0)));
			OutProxies.Add(ResimConsistencyTest::AddSphere(Solver, FVec3(3000, 0, 100), EObjectStateType::Kinematic, FVec3(0)));
		}

		void ChangePlatforms(FPBDRigidsSolver& Solver, const TArray<FSingleParticlePhysicsProxy*>& Proxies, int32 PhysicsStep)
		{
			/** A change in the last forward frame is in the head state but in no history entry the resim reads, so stop one frame before. */
			if (PhysicsStep < NumForwardSteps - 1)
			{
				FRigidBodyHandle_Internal* Moved = Proxies[static_cast<int32>(EFollowerBody::MovedPlatform)]->GetPhysicsThreadAPI();
				Moved->SetX(FVec3(1000, 3 * PhysicsStep, 100));
			}

			FGeometryParticleHandle* Toggled = Proxies[static_cast<int32>(EFollowerBody::ToggledPlatform)]->GetHandle_LowLevel();
			if (PhysicsStep == DisableFrame)
			{
				Solver.GetEvolution()->DisableParticle(Toggled);
			}
			else if (PhysicsStep == EnableFrame)
			{
				Solver.GetEvolution()->EnableParticle(Toggled);
			}

			FRigidBodyHandle_Internal* StateChanged = Proxies[static_cast<int32>(EFollowerBody::StateChangedPlatform)]->GetPhysicsThreadAPI();
			if (PhysicsStep == MakeStaticFrame)
			{
				StateChanged->SetObjectState(EObjectStateType::Static);
			}
			else if (PhysicsStep == MakeKinematicFrame)
			{
				StateChanged->SetObjectState(EObjectStateType::Kinematic);
			}
		}

		/** A frame of the group 3..6 that the coalesced step merges, so it is skipped and not the target frame. */
		constexpr int32 SimCommandFrame = 5;

		/** What a scheduled SimCommand saw when it ran in the resim: the frame and the position of the moved platform. */
		struct FSimCommandRead
		{
			int32 Frame = INDEX_NONE;
			FVec3 MovedPlatformX = FVec3(0);
		};

		/** Bodies far apart in zero gravity, so a coalesced step moves them exactly like the single steps it replaces. Steps NumForwardSteps
		  * frames forward, then one solver-run resim from frame 2 with every frame past the head coalesced in groups of 4. With OutResimSimCommandReads,
		  * a SimCommand scheduled on SimCommandFrame reads the moved platform; the resim runs it again on the skipped frame. */
		[[nodiscard]] bool RunFollowerScenario(bool bSkipOn, bool bOptimizedRewindData, FResimScenarioResult& Out, TArray<FSimCommandRead>* OutResimSimCommandReads = nullptr)
		{
			ResimConsistencyTest::FResimScenarioSettings Settings;
			Settings.NumForwardSteps = NumForwardSteps;
			Settings.bOptimizedRewindData = bOptimizedRewindData;
			Settings.bCoalescing = true;
			Settings.CVars = { { TEXT("p.Resim.SkipStepNonResimParticlesOnCoalescedFrames"), bSkipOn ? TEXT("1") : TEXT("0") } };

			TSharedRef<TArray<FSimCommandRead>> ResimReads = MakeShared<TArray<FSimCommandRead>>();
			if (OutResimSimCommandReads != nullptr)
			{
				Settings.GameThreadInputs = [ResimReads](const TArray<FSingleParticlePhysicsProxy*>& Proxies, int32 Frame)
				{
					if (Frame == 0)
					{
						FSingleParticlePhysicsProxy* Moved = Proxies[static_cast<int32>(EFollowerBody::MovedPlatform)];
						FPBDRigidsSolver* Solver = Moved->GetSolver<FPBDRigidsSolver>();
						Solver->EnqueueCommandScheduled_External(SimCommandFrame, [ResimReads, Moved, Solver]()
						{
							if (Solver->GetEvolution()->IsResimming())
							{
								ResimReads->Add({ Solver->GetCurrentFrame(), FVec3(Moved->GetHandle_LowLevel()->GetX()) });
							}
						});
					}
				};
			}

			if (!ResimConsistencyTest::RunResimScenario(Settings, AddFollowerBodies, ChangePlatforms, Out))
			{
				return false;
			}
			if (OutResimSimCommandReads != nullptr)
			{
				*OutResimSimCommandReads = *ResimReads;
			}

			/** The transitions must start and end inside one group, or the skip has nothing to leave out. */
			auto IsInsideGroup = [&Out](int32 FirstFrame, int32 LastFrame) -> bool
			{
				for (int32 Idx = 1; Idx < Out.ResimSteps.Num(); ++Idx)
				{
					if (FirstFrame > Out.ResimSteps[Idx - 1] && LastFrame < Out.ResimSteps[Idx])
					{
						return true;
					}
				}
				return false;
			};
			if (!IsInsideGroup(DisableFrame, EnableFrame) || !IsInsideGroup(MakeStaticFrame, MakeKinematicFrame))
			{
				FAIL_CHECK("The resim did not coalesce the transition frames into one group");
				return false;
			}
			return true;
		}

		/** A replay with no input change ends every body where the forward run left it: the three platforms resim as followers.
		  * Without p.Resim.RewindDataOptimization, a follower moved on the physics thread is replayed one frame late (with the skip on and
		  * off), so its end state is only checked with the optimization, the default. */
		void ExpectResimEndsAtHead(const FResimScenarioResult& Result, bool bOptimizedRewindData)
		{
			const int32 LastStep = Result.ResimSteps.Last();
			const TArray<FBodyState>& EndStates = Result.ResimEndStates.FindChecked(LastStep);
			for (int32 Body = 0; Body < static_cast<int32>(EFollowerBody::Num); ++Body)
			{
				if (Body == static_cast<int32>(EFollowerBody::Mover) || bOptimizedRewindData)
				{
					ExpectSameBodyState(Result.HeadStates[Body], EndStates[Body], FollowerBodyNames[Body], "forward run vs end of resim", LastStep, /*bCheckInvM=*/true);
				}
			}
		}

		/** The skip leaves out the follower steps of the frames a coalesced step merges. The follower state is absolute and the target frame
		  * sets it again before the solver steps, so every step of the resim ends in the same state with the skip on and off. */
		TEST_CASE("Resim - ResimCoalescing_SkipStepNonResimFollowersMatch", "[Chaos][Resim][unit]")
		{
			for (int32 Optimized = 0; Optimized < 2; ++Optimized)
			{
				INFO((Optimized ? "RewindDataOptimization 1" : "RewindDataOptimization 0"));
				FResimScenarioResult ResultOff;
				FResimScenarioResult ResultOn;
				REQUIRE((RunFollowerScenario(/*bSkipOn=*/false, Optimized == 1, ResultOff)));
				REQUIRE((RunFollowerScenario(/*bSkipOn=*/true, Optimized == 1, ResultOn)));
				ResimConsistencyTest::ExpectSameResimSteps(ResultOff, ResultOn, FollowerBodyNames);
				ExpectResimEndsAtHead(ResultOff, Optimized == 1);
				ExpectResimEndsAtHead(ResultOn, Optimized == 1);
			}
		}

		enum class EContactBody : int32
		{
			ToggledPlatform,
			ToggledBox,
			StateChangedPlatform,
			StateChangedBox,
			MovedPlatform,
			MovedBox,
			Num
		};

		const char* const ContactBodyNames[] = { "ToggledPlatform", "ToggledBox", "StateChangedPlatform", "StateChangedBox", "MovedPlatform", "MovedBox" };
		static_assert(UE_ARRAY_COUNT(ContactBodyNames) == static_cast<int32>(EContactBody::Num));

		FSingleParticlePhysicsProxy* GetContactProxy(const TArray<FSingleParticlePhysicsProxy*>& Proxies, EContactBody Body)
		{
			return Proxies[static_cast<int32>(Body)];
		}

		FSingleParticlePhysicsProxy* AddCollidingBox(FPBDRigidsSolver& Solver, const FVec3& X, const FVec3& HalfExtent, EObjectStateType ObjectState)
		{
			constexpr FReal Mass = 1;
			FSingleParticlePhysicsProxy* Proxy = FSingleParticlePhysicsProxy::Create(FPBDRigidParticle::CreateParticle());
			FRigidBodyHandle_External& Particle = Proxy->GetGameThreadAPI();
			Particle.SetGeometry(FImplicitObjectPtr(new TBox<FReal, 3>(-HalfExtent, HalfExtent)));
			/** The collision filter must be on the shapes before the proxy is registered. */
			SetParticleSimDataToCollide({ Proxy->GetParticle_LowLevel() });
			Solver.RegisterObject(Proxy);
			const FVec3 Size = 2 * HalfExtent;
			const FVec3 Inertia = FVec3(Size.Y * Size.Y + Size.Z * Size.Z, Size.X * Size.X + Size.Z * Size.Z, Size.X * Size.X + Size.Y * Size.Y) * (Mass / 12);
			Particle.SetM(Mass);
			Particle.SetInvM(1 / Mass);
			Particle.SetI(TVec3<FRealSingle>(static_cast<FRealSingle>(Inertia.X), static_cast<FRealSingle>(Inertia.Y), static_cast<FRealSingle>(Inertia.Z)));
			Particle.SetInvI(TVec3<FRealSingle>(static_cast<FRealSingle>(1 / Inertia.X), static_cast<FRealSingle>(1 / Inertia.Y), static_cast<FRealSingle>(1 / Inertia.Z)));
			Particle.SetGravityEnabled(ObjectState == EObjectStateType::Dynamic);
			Particle.SetX(X);
			Particle.SetObjectState(ObjectState);
			return Proxy;
		}

		/** A dynamic box rests on each kinematic platform, so the resim bodies touch the followers. */
		void AddContactFollowerBodies(FPBDRigidsSolver& Solver, TArray<FSingleParticlePhysicsProxy*>& OutProxies)
		{
			for (int32 Pair = 0; Pair < 3; ++Pair)
			{
				const FReal X = 1000 * Pair;
				OutProxies.Add(AddCollidingBox(Solver, FVec3(X, 0, 0), FVec3(100, 100, 10), EObjectStateType::Kinematic));
				OutProxies.Add(AddCollidingBox(Solver, FVec3(X, 0, 20), FVec3(10), EObjectStateType::Dynamic));
			}
		}

		void ChangeContactPlatforms(FPBDRigidsSolver& Solver, const TArray<FSingleParticlePhysicsProxy*>& Proxies, int32 PhysicsStep)
		{
			FGeometryParticleHandle* Toggled = GetContactProxy(Proxies, EContactBody::ToggledPlatform)->GetHandle_LowLevel();
			if (PhysicsStep == DisableFrame)
			{
				Solver.GetEvolution()->DisableParticle(Toggled);
			}
			else if (PhysicsStep == EnableFrame)
			{
				Solver.GetEvolution()->EnableParticle(Toggled);
			}

			FRigidBodyHandle_Internal* StateChanged = GetContactProxy(Proxies, EContactBody::StateChangedPlatform)->GetPhysicsThreadAPI();
			if (PhysicsStep == MakeStaticFrame)
			{
				StateChanged->SetObjectState(EObjectStateType::Static);
			}
			else if (PhysicsStep == MakeKinematicFrame)
			{
				StateChanged->SetObjectState(EObjectStateType::Kinematic);
			}

			/** A change in the last forward frame is in the head state but in no history entry the resim reads, so stop one frame before. */
			if (PhysicsStep < NumForwardSteps - 1)
			{
				GetContactProxy(Proxies, EContactBody::MovedPlatform)->GetPhysicsThreadAPI()->SetX(FVec3(2000, PhysicsStep, 0));
			}
		}

		/** The resim step of the group that contains Frame. */
		int32 FindTargetStep(const FResimScenarioResult& Result, int32 Frame)
		{
			for (int32 Step : Result.ResimSteps)
			{
				if (Step >= Frame)
				{
					return Step;
				}
			}
			return INDEX_NONE;
		}

		[[nodiscard]] bool RunContactFollowerScenario(bool bSkipOn, FResimScenarioResult& Out)
		{
			ResimConsistencyTest::FResimScenarioSettings Settings;
			Settings.Dt = FReal(1) / 30;
			Settings.Gravity = FVec3(0, 0, -980);
			Settings.NumForwardSteps = NumForwardSteps;
			Settings.bCoalescing = true;
			Settings.CVars = { { TEXT("p.Resim.SkipStepNonResimParticlesOnCoalescedFrames"), bSkipOn ? TEXT("1") : TEXT("0") } };
			if (!ResimConsistencyTest::RunResimScenario(Settings, AddContactFollowerBodies, ChangeContactPlatforms, Out))
			{
				return false;
			}
			/** The transitions must start and end inside one group, or the skip has nothing to leave out. */
			const int32 ToggleTarget = FindTargetStep(Out, DisableFrame);
			const int32 StateTarget = FindTargetStep(Out, MakeStaticFrame);
			if (ToggleTarget <= EnableFrame || ToggleTarget == FindTargetStep(Out, DisableFrame - 1)
				|| StateTarget <= MakeKinematicFrame || StateTarget == FindTargetStep(Out, MakeStaticFrame - 1))
			{
				FAIL_CHECK("The resim did not coalesce the transition frames into one group");
				return false;
			}
			return true;
		}

		/** Dynamic boxes rest on the follower platforms, with coalescing on. The platform of the first box is disabled and enabled again inside
		  * one coalesced group, the platform of the second box goes Kinematic/Static/Kinematic inside the next group, and the third platform moves.
		  * With the skip on, the disable and enable are not replayed: the first box keeps its height through the target step of the group (the
		  * observable of the skip) and ends within 2 cm of the forward run, which lost the support for one frame (forward 18.9 cm, skip on 20 cm).
		  * The followers and the other two boxes must end every resim step in the same state with the skip on and off.
		  * Measured with the skip off (not checked, so a later fix cannot break this test): the replayed disable and enable inside the group make
		  * the first box fall freely for the whole coalesced step (17 cm), and it then falls through its platform. Without coalescing the resim
		  * ends at the forward run in both modes. */
		TEST_CASE("Resim - ResimCoalescing_SkipStepNonResimTransitionsWithContacts", "[Chaos][Resim][unit]")
		{
			FResimScenarioResult ResultOff;
			FResimScenarioResult ResultOn;
			REQUIRE((RunContactFollowerScenario(/*bSkipOn=*/false, ResultOff)));
			REQUIRE((RunContactFollowerScenario(/*bSkipOn=*/true, ResultOn)));
			REQUIRE((ResultOff.ResimSteps) == (ResultOn.ResimSteps));

			constexpr int32 ToggledBox = static_cast<int32>(EContactBody::ToggledBox);
			const int32 HeadStep = ResultOn.ResimSteps[0];
			const int32 ToggleTarget = FindTargetStep(ResultOn, DisableFrame);
			{
				/** The observable of the skip: a replayed disable takes the support away from the box for at least part of the step. */
				const FBodyState& BeforeGroup = ResultOn.ResimEndStates.FindChecked(HeadStep)[ToggledBox];
				const FBodyState& AfterGroup = ResultOn.ResimEndStates.FindChecked(ToggleTarget)[ToggledBox];
				INFO("Skip on: the disable and enable of the platform must not run, so the box keeps its height in the target step " << ToggleTarget);
				CHECK((FMath::Abs(AfterGroup.X.Z - BeforeGroup.X.Z)) < (0.01));
				CHECK((FMath::Abs(AfterGroup.V.Z)) < (1.0));
			}
			{
				INFO("Skip on: the box must end on its platform, within 2 cm of the forward run");
				const TArray<FBodyState>& End = ResultOn.ResimEndStates.FindChecked(ResultOn.ResimSteps.Last());
				CHECK((FVec3::Dist(End[ToggledBox].X, ResultOn.HeadStates[ToggledBox].X)) < (2.0));
			}
			for (int32 Step : ResultOff.ResimSteps)
			{
				const TArray<FBodyState>& StatesOff = ResultOff.ResimEndStates.FindChecked(Step);
				const TArray<FBodyState>& StatesOn = ResultOn.ResimEndStates.FindChecked(Step);
				for (int32 Body = 0; Body < static_cast<int32>(EContactBody::Num); ++Body)
				{
					if (Body == ToggledBox)
					{
						continue;
					}
					/** Platforms are at even indices: the followers must match exactly, the boxes within the warm start difference. */
					const bool bPlatform = (Body % 2) == 0;
					ExpectSameBodyState(StatesOff[Body], StatesOn[Body], ContactBodyNames[Body], "end of resim step", Step, /*bCheckInvM=*/true,
						bPlatform ? RewindSkipUnchangedTest::StateTolerance : ContactBoxTolerance);
				}
			}

			for (const FResimScenarioResult* Result : { &ResultOff, &ResultOn })
			{
				const TArray<FBodyState>& End = Result->ResimEndStates.FindChecked(Result->ResimSteps.Last());
				CHECK_FALSE((End[static_cast<int32>(EContactBody::ToggledPlatform)].bDisabled));
				CHECK((static_cast<int32>(End[static_cast<int32>(EContactBody::StateChangedPlatform)].ObjectState)) == (static_cast<int32>(EObjectStateType::Kinematic)));
				for (EContactBody Box : { EContactBody::StateChangedBox, EContactBody::MovedBox })
				{
					INFO(ContactBodyNames[static_cast<int32>(Box)] << " must still rest on its platform");
					CHECK((FMath::Abs(End[static_cast<int32>(Box)].X.Z - 20)) < (1.0));
				}
			}
		}

		/** A SimCommand scheduled on a skipped frame of a coalesced group runs in the resim and can read a follower. With the skip on, that frame
		  * still updates the followers, so the command sees the same follower state as with the skip off. */
		TEST_CASE("Resim - ResimCoalescing_SkipStepNonResimSimCommandSeesFollowers", "[Chaos][Resim][unit]")
		{
			FResimScenarioResult ResultOff;
			FResimScenarioResult ResultOn;
			TArray<FSimCommandRead> ReadsOff;
			TArray<FSimCommandRead> ReadsOn;
			REQUIRE((RunFollowerScenario(/*bSkipOn=*/false, /*bOptimizedRewindData=*/true, ResultOff, &ReadsOff)));
			REQUIRE((RunFollowerScenario(/*bSkipOn=*/true, /*bOptimizedRewindData=*/true, ResultOn, &ReadsOn)));

			REQUIRE((ReadsOff.Num()) == (1));
			REQUIRE((ReadsOn.Num()) == (1));
			CHECK((ReadsOn[0].Frame) == (ReadsOff[0].Frame));
			{
				INFO("The SimCommand did not run on a skipped frame, so the test proves nothing");
				CHECK_FALSE((ResultOn.ResimSteps.Contains(ReadsOn[0].Frame)));
				CHECK((ReadsOn[0].Frame) > (ResultOn.ResimSteps[0]));
			}
			{
				INFO("The SimCommand saw a stale follower position with the skip on");
				CHECK((FVec3::Dist(ReadsOff[0].MovedPlatformX, ReadsOn[0].MovedPlatformX)) <= (UE_KINDA_SMALL_NUMBER));
			}
			ResimConsistencyTest::ExpectSameResimSteps(ResultOff, ResultOn, FollowerBodyNames);
		}

		const char* const MassFollowerBodyNames[] = { "Mover", "MassPlatform" };
		constexpr int32 MassPlatform = 1;
		/** Both inside the group 3..6: the platform moves away and gets a new mass, then comes back to its old position before the target frame. */
		constexpr int32 MassMoveFrame = 4;
		constexpr int32 MassReturnFrame = 5;

		void AddMassFollowerBodies(FPBDRigidsSolver& Solver, TArray<FSingleParticlePhysicsProxy*>& OutProxies)
		{
			OutProxies.Add(ResimConsistencyTest::AddSphere(Solver, FVec3(0, 0, 100), EObjectStateType::Dynamic, FVec3(0, 0, 1)));
			OutProxies.Add(ResimConsistencyTest::AddSphere(Solver, FVec3(1000, 0, 100), EObjectStateType::Kinematic, FVec3(0)));
		}

		void MoveAndChangeMass(FPBDRigidsSolver& Solver, const TArray<FSingleParticlePhysicsProxy*>& Proxies, int32 PhysicsStep)
		{
			FRigidBodyHandle_Internal* Platform = Proxies[MassPlatform]->GetPhysicsThreadAPI();
			if (PhysicsStep == MassMoveFrame)
			{
				Platform->SetX(FVec3(1000, 50, 100));
				Platform->SetM(5);
				Platform->SetInvM(FReal(0.2));
			}
			else if (PhysicsStep == MassReturnFrame)
			{
				Platform->SetX(FVec3(1000, 0, 100));
			}
		}

		/** Without p.Resim.RewindDataOptimization, StepNonResimParticles applies the other properties of a follower (here the mass) only on a
		  * frame where its pose changes, and it replays a follower moved on the physics thread one frame late. Here only the merged frames of a
		  * group see the pose change, so the skip must not apply: every resim step must match the skip off, and the resim must end with the new
		  * mass. If the skip applied, the platform would end frame 6 at the wrong position. */
		TEST_CASE("Resim - ResimCoalescing_SkipStepNonResimNeedsOptimization", "[Chaos][Resim][unit]")
		{
			FResimScenarioResult Results[2];
			for (int32 SkipOn = 0; SkipOn < 2; ++SkipOn)
			{
				INFO((SkipOn ? "SkipStepNonResimParticlesOnCoalescedFrames 1" : "SkipStepNonResimParticlesOnCoalescedFrames 0"));
				ResimConsistencyTest::FResimScenarioSettings Settings;
				Settings.NumForwardSteps = NumForwardSteps;
				Settings.bOptimizedRewindData = false;
				Settings.bCoalescing = true;
				Settings.CVars = { { TEXT("p.Resim.SkipStepNonResimParticlesOnCoalescedFrames"), SkipOn ? TEXT("1") : TEXT("0") } };
				FResimScenarioResult& Result = Results[SkipOn];
				REQUIRE((ResimConsistencyTest::RunResimScenario(Settings, AddMassFollowerBodies, MoveAndChangeMass, Result)));

				{
					INFO("The forward run did not keep the new mass, so the test proves nothing");
					CHECK((FMath::Abs(Result.HeadStates[MassPlatform].InvM - FReal(0.2))) <= (UE_KINDA_SMALL_NUMBER));
				}
				const TArray<FBodyState>& End = Result.ResimEndStates.FindChecked(Result.ResimSteps.Last());
				{
					INFO("The resim lost the mass change of the merged frames");
					CHECK((FMath::Abs(End[MassPlatform].InvM - Result.HeadStates[MassPlatform].InvM)) <= (UE_KINDA_SMALL_NUMBER));
				}
			}
			ResimConsistencyTest::ExpectSameResimSteps(Results[0], Results[1], MassFollowerBodyNames);
		}
	}

	/** Tests for p.Resim.DeferParticleViewUpdates and p.Resim.SkipEmptyObjectStateUpdate. Both change only when the rewind data refreshes
	  * the particle views, so every run must match the run with both off: the state of every body before and after each resim step, and the
	  * views that hold each body before the solver steps. */
	namespace ResimViewUpdateTest
	{
		using namespace ResimDriverTest;
		using RewindSkipUnchangedTest::FBodyState;
		using RewindSkipUnchangedTest::ExpectSameBodyState;
		using ResimConsistencyTest::FResimScenarioResult;

		enum class EViewBody : int32
		{
			Targeted,
			Disabled,
			Woken,
			ToggledPlatform,
			StateChangedPlatform,
			MovedPlatform,
			Num
		};

		const char* const ViewBodyNames[] = { "Targeted", "Disabled", "Woken", "ToggledPlatform", "StateChangedPlatform", "MovedPlatform" };
		static_assert(UE_ARRAY_COUNT(ViewBodyNames) == static_cast<int32>(EViewBody::Num));

		constexpr int32 NumForwardSteps = 16;
		/** After the resim frame 2, so the rewind restores the state from before the change. */
		constexpr int32 FullResimChangeFrame = 5;
		/** The frames between the two targets get interpolated awake targets (p.Resim.InterpolateTargetGaps). */
		constexpr int32 SleepTargetFrame = 6;
		constexpr int32 WakeTargetFrame = 9;
		constexpr int32 DisableFrame = 3;
		constexpr int32 EnableFrame = 4;
		constexpr int32 MakeStaticFrame = 7;
		constexpr int32 MakeKinematicFrame = 8;

		FSingleParticlePhysicsProxy* GetProxy(const TArray<FSingleParticlePhysicsProxy*>& Proxies, EViewBody Body)
		{
			return Proxies[static_cast<int32>(Body)];
		}

		void AddViewBodies(FPBDRigidsSolver& Solver, TArray<FSingleParticlePhysicsProxy*>& OutProxies)
		{
			OutProxies.Add(ResimConsistencyTest::AddSphere(Solver, FVec3(0, 0, 100), EObjectStateType::Dynamic, FVec3(0, 0, 1), /*bGravity=*/true));
			OutProxies.Add(ResimConsistencyTest::AddSphere(Solver, FVec3(1000, 0, 100), EObjectStateType::Dynamic, FVec3(0, 0, 1), /*bGravity=*/true));
			OutProxies.Add(ResimConsistencyTest::AddSphere(Solver, FVec3(2000, 0, 100), EObjectStateType::Sleeping, FVec3(0), /*bGravity=*/true));
			OutProxies.Add(ResimConsistencyTest::AddSphere(Solver, FVec3(3000, 0, 100), EObjectStateType::Kinematic, FVec3(0)));
			OutProxies.Add(ResimConsistencyTest::AddSphere(Solver, FVec3(4000, 0, 100), EObjectStateType::Kinematic, FVec3(0)));
			OutProxies.Add(ResimConsistencyTest::AddSphere(Solver, FVec3(5000, 0, 100), EObjectStateType::Kinematic, FVec3(0)));
		}

		/** Forward run only. The rewind undoes the changes of the full resim bodies, the targets are applied in the resim, and the platforms
		  * resim as followers that replay their history. */
		void ChangeBodies(FPBDRigidsSolver& Solver, const TArray<FSingleParticlePhysicsProxy*>& Proxies, int32 PhysicsStep)
		{
			if (PhysicsStep == FullResimChangeFrame)
			{
				Solver.GetEvolution()->DisableParticle(GetProxy(Proxies, EViewBody::Disabled)->GetHandle_LowLevel());
				GetProxy(Proxies, EViewBody::Woken)->GetPhysicsThreadAPI()->SetObjectState(EObjectStateType::Dynamic);
			}

			if (PhysicsStep == SleepTargetFrame || PhysicsStep == WakeTargetFrame)
			{
				FGeometryParticleHandle& Targeted = *GetProxy(Proxies, EViewBody::Targeted)->GetHandle_LowLevel();
				const bool bSleep = PhysicsStep == SleepTargetFrame;
				Solver.GetRewindData()->SetTargetStateAtFrame(Targeted, PhysicsStep, FFrameAndPhase::PrePushData, Targeted.GetX(), Targeted.GetR(),
					bSleep ? FVec3(0) : FVec3(0, 0, 2), FVec3(0), bSleep);
			}

			FGeometryParticleHandle* Toggled = GetProxy(Proxies, EViewBody::ToggledPlatform)->GetHandle_LowLevel();
			if (PhysicsStep == DisableFrame)
			{
				Solver.GetEvolution()->DisableParticle(Toggled);
			}
			else if (PhysicsStep == EnableFrame)
			{
				Solver.GetEvolution()->EnableParticle(Toggled);
			}

			FRigidBodyHandle_Internal* StateChanged = GetProxy(Proxies, EViewBody::StateChangedPlatform)->GetPhysicsThreadAPI();
			if (PhysicsStep == MakeStaticFrame)
			{
				StateChanged->SetObjectState(EObjectStateType::Static);
			}
			else if (PhysicsStep == MakeKinematicFrame)
			{
				StateChanged->SetObjectState(EObjectStateType::Kinematic);
			}

			/** A change in the last forward frame is in the head state but in no history entry the resim reads, so stop one frame before. */
			if (PhysicsStep < NumForwardSteps - 1)
			{
				GetProxy(Proxies, EViewBody::MovedPlatform)->GetPhysicsThreadAPI()->SetX(FVec3(5000, 3 * PhysicsStep, 100));
			}
		}

		struct FViewRunSettings
		{
			bool bOptimizedRewindData = true;
			bool bCoalescing = false;
			/** With np2.Resim.ApplyTargetsWhileResimulating 0, ApplyTargets runs only in the first resim step, so its view refresh cannot hide a
			  * missing refresh of StepNonResimParticles in the later steps. */
			bool bApplyTargetsWhileResimulating = true;
		};

		[[nodiscard]] bool RunViewScenario(bool bDeferViews, bool bSkipEmpty, const FViewRunSettings& Run, FResimScenarioResult& Out)
		{
			ResimConsistencyTest::FResimScenarioSettings Settings;
			Settings.NumForwardSteps = NumForwardSteps;
			Settings.Gravity = FVec3(0, 0, -100);
			Settings.bOptimizedRewindData = Run.bOptimizedRewindData;
			Settings.bCoalescing = Run.bCoalescing;
			Settings.CVars = {
				{ TEXT("p.Resim.DeferParticleViewUpdates"), bDeferViews ? TEXT("1") : TEXT("0") },
				{ TEXT("p.Resim.SkipEmptyObjectStateUpdate"), bSkipEmpty ? TEXT("1") : TEXT("0") },
				{ TEXT("np2.Resim.ApplyTargetsWhileResimulating"), Run.bApplyTargetsWhileResimulating ? TEXT("1") : TEXT("0") } };
			return ResimConsistencyTest::RunResimScenario(Settings, AddViewBodies, ChangeBodies, Out);
		}

		/** The run with both CVars off must reach every path the CVars change, or a match proves nothing. */
		void ExpectScenarioChangesViews(const FResimScenarioResult& Result, const FViewRunSettings& Run)
		{
			const int32 FirstStep = Result.ResimSteps[0];
			const TArray<FBodyState>& First = Result.PreStepStates.FindChecked(FirstStep);
			{
				INFO("The rewind did not enable the particle again");
				CHECK_FALSE((First[static_cast<int32>(EViewBody::Disabled)].bDisabled));
			}
			CHECK((Result.PreStepViews.FindChecked(FirstStep)[static_cast<int32>(EViewBody::Disabled)] & static_cast<uint32>(ResimConsistencyTest::EResimView::NonDisabled)));
			{
				INFO("The rewind did not put the particle to sleep again");
				CHECK((static_cast<int32>(First[static_cast<int32>(EViewBody::Woken)].ObjectState)) == (static_cast<int32>(EObjectStateType::Sleeping)));
			}
			if (Run.bApplyTargetsWhileResimulating)
			{
				{
					INFO("ApplyTargets did not apply the sleep target");
					CHECK((static_cast<int32>(Result.PreStepStates.FindChecked(SleepTargetFrame)[static_cast<int32>(EViewBody::Targeted)].ObjectState)) == (static_cast<int32>(EObjectStateType::Sleeping)));
				}
			}
			if (Run.bApplyTargetsWhileResimulating && !Run.bCoalescing)
			{
				{
					INFO("ApplyTargets did not apply the interpolated awake target");
					CHECK((static_cast<int32>(Result.PreStepStates.FindChecked(WakeTargetFrame - 1)[static_cast<int32>(EViewBody::Targeted)].ObjectState)) == (static_cast<int32>(EObjectStateType::Dynamic)));
				}
			}

			/** Both CVars change StepNonResimParticles only with p.Resim.RewindDataOptimization. */
			if (Run.bOptimizedRewindData && !Run.bCoalescing)
			{
				bool bToggledDisabled = false;
				bool bStateChangedStatic = false;
				for (const TPair<int32, TArray<FBodyState>>& Step : Result.PreStepStates)
				{
					bToggledDisabled |= Step.Value[static_cast<int32>(EViewBody::ToggledPlatform)].bDisabled;
					bStateChangedStatic |= Step.Value[static_cast<int32>(EViewBody::StateChangedPlatform)].ObjectState == EObjectStateType::Static;
				}
				{
					INFO("StepNonResimParticles did not replay the disable");
					CHECK((bToggledDisabled));
				}
				{
					INFO("StepNonResimParticles did not replay the object state change");
					CHECK((bStateChangedStatic));
				}
			}
		}

		void ExpectSamePreStep(const FResimScenarioResult& Expected, const FResimScenarioResult& Actual)
		{
			REQUIRE((Expected.ResimSteps) == (Actual.ResimSteps));
			for (int32 Step : Expected.ResimSteps)
			{
				const TArray<FBodyState>& ExpectedStates = Expected.PreStepStates.FindChecked(Step);
				const TArray<FBodyState>& ActualStates = Actual.PreStepStates.FindChecked(Step);
				const TArray<uint32>& ExpectedViews = Expected.PreStepViews.FindChecked(Step);
				const TArray<uint32>& ActualViews = Actual.PreStepViews.FindChecked(Step);
				for (int32 Body = 0; Body < static_cast<int32>(EViewBody::Num); ++Body)
				{
					ExpectSameBodyState(ExpectedStates[Body], ActualStates[Body], ViewBodyNames[Body], "start of resim step", Step, /*bCheckInvM=*/true);
					{
						INFO(ViewBodyNames[Body] << " particle views, start of resim step " << Step);
						CHECK((ExpectedViews[Body]) == (ActualViews[Body]));
					}
				}
				REQUIRE((ExpectedViews.Num()) == (static_cast<int32>(EViewBody::Num) + ResimConsistencyTest::NumResimViews));
				REQUIRE((ActualViews.Num()) == (ExpectedViews.Num()));
				for (int32 View = static_cast<int32>(EViewBody::Num); View < ExpectedViews.Num(); ++View)
				{
					{
						INFO("Cached size of view " << View - static_cast<int32>(EViewBody::Num) << ", start of resim step " << Step);
						CHECK((ExpectedViews[View]) == (ActualViews[View]));
					}
				}
			}
		}

		void ExpectSameAsDefault(bool bDeferViews, bool bSkipEmpty)
		{
			for (int32 Variant = 0; Variant < 8; ++Variant)
			{
				FViewRunSettings Run;
				Run.bOptimizedRewindData = (Variant & 1) != 0;
				Run.bCoalescing = (Variant & 2) != 0;
				Run.bApplyTargetsWhileResimulating = (Variant & 4) == 0;
				{
					INFO((Run.bOptimizedRewindData ? "RewindDataOptimization 1" : "RewindDataOptimization 0"));
					INFO((Run.bCoalescing ? "Coalescing on" : "Coalescing off"));
					INFO((Run.bApplyTargetsWhileResimulating ? "ApplyTargetsWhileResimulating 1" : "ApplyTargetsWhileResimulating 0"));
					FResimScenarioResult ResultDefault;
					FResimScenarioResult Result;
					REQUIRE((RunViewScenario(/*bDeferViews=*/false, /*bSkipEmpty=*/false, Run, ResultDefault)));
					REQUIRE((RunViewScenario(bDeferViews, bSkipEmpty, Run, Result)));
					ExpectScenarioChangesViews(ResultDefault, Run);
					ExpectSamePreStep(ResultDefault, Result);
					ResimConsistencyTest::ExpectSameResimSteps(ResultDefault, Result, ViewBodyNames);
				}
			}
		}

		/** The enables, disables and object state changes of the rewind, the targets and the follower replay refresh the views once at the end. */
		TEST_CASE("Resim - ResimViews_DeferParticleViewUpdates", "[Chaos][Resim][unit]")
		{
			ExpectSameAsDefault(/*bDeferViews=*/true, /*bSkipEmpty=*/false);
		}

		/** ApplyTargets and StepNonResimParticles skip the object state update on the frames with no target and no follower state change. */
		TEST_CASE("Resim - ResimViews_SkipEmptyObjectStateUpdate", "[Chaos][Resim][unit]")
		{
			ExpectSameAsDefault(/*bDeferViews=*/false, /*bSkipEmpty=*/true);
		}

		/** With both on, a deferred enable or disable alone must still refresh the views, although the object state update lists are empty. */
		TEST_CASE("Resim - ResimViews_DeferAndSkipEmpty", "[Chaos][Resim][unit]")
		{
			ExpectSameAsDefault(/*bDeferViews=*/true, /*bSkipEmpty=*/true);
		}

		/** The run is longer than the rewind history, so the dynamic misc entry of the registration has left the history and the rewind
		  * does not call SetParticleDynamicMisc (which refreshes the views) for the platform. */
		constexpr int32 KinematicTargetForwardSteps = 40;
		constexpr int32 KinematicTargetResimFrame = 30;
		constexpr int32 FirstKinematicTargetFrame = 26;
		/** Before the resim frame: the push data of the first resim step has no target, so only the rewind restores one. */
		constexpr int32 LastKinematicTargetFrame = 29;
		const char* const KinematicTargetBodyNames[] = { "KinematicTargetPlatform" };

		void AddKinematicTargetPlatform(FPBDRigidsSolver& Solver, TArray<FSingleParticlePhysicsProxy*>& OutProxies)
		{
			OutProxies.Add(ResimConsistencyTest::AddSphere(Solver, FVec3(0, 0, 100), EObjectStateType::Kinematic, FVec3(0)));
		}

		/** Targets in the first frames only, so the platform is no moving kinematic at the head. The resim replays them from the push data. */
		void SetKinematicTargetOnGameThread(const TArray<FSingleParticlePhysicsProxy*>& Proxies, int32 Frame)
		{
			if (Frame >= FirstKinematicTargetFrame && Frame <= LastKinematicTargetFrame)
			{
				Proxies[0]->GetGameThreadAPI().SetKinematicTarget(FRigidTransform3(FVec3(0, 5 * Frame, 100), FRotation3::Identity));
			}
		}

		/** With p.Resim.RewindDataOptimization, the rewind restores the kinematic target of the platform and adds it to the moving kinematics
		  * (MarkMovingKinematic), which does not refresh the views. Nothing else in this rewind refreshes them, and there is no server target,
		  * so the first ApplyTargets has empty update lists. The views and the states must still match the run with both CVars off. The
		  * iteration over a view reads the live containers; only the cached view size can be stale, and the forward run already leaves it
		  * stale when a platform stops moving, so this test cannot see a missing refresh of the cached size on this path. */
		TEST_CASE("Resim - ResimViews_RestoredKinematicTarget", "[Chaos][Resim][unit]")
		{
			const TPair<bool, bool> CVarSets[] = { { true, false }, { false, true }, { true, true } };
			for (int32 Variant = 0; Variant < 4; ++Variant)
			{
				for (const TPair<bool, bool>& CVarSet : CVarSets)
				{
					FViewRunSettings Run;
					Run.bOptimizedRewindData = (Variant & 1) != 0;
					Run.bCoalescing = (Variant & 2) != 0;
					INFO((Run.bOptimizedRewindData ? "RewindDataOptimization 1" : "RewindDataOptimization 0"));
					INFO((Run.bCoalescing ? "Coalescing on" : "Coalescing off"));
					INFO("DeferParticleViewUpdates " << CVarSet.Key << ", SkipEmptyObjectStateUpdate " << CVarSet.Value);

					FResimScenarioResult Results[2];
					for (int32 Idx = 0; Idx < 2; ++Idx)
					{
						ResimConsistencyTest::FResimScenarioSettings Settings;
						Settings.NumForwardSteps = KinematicTargetForwardSteps;
						Settings.ResimFrame = KinematicTargetResimFrame;
						Settings.bOptimizedRewindData = Run.bOptimizedRewindData;
						Settings.bCoalescing = Run.bCoalescing;
						Settings.CVars = {
							{ TEXT("p.Resim.DeferParticleViewUpdates"), (Idx == 1 && CVarSet.Key) ? TEXT("1") : TEXT("0") },
							{ TEXT("p.Resim.SkipEmptyObjectStateUpdate"), (Idx == 1 && CVarSet.Value) ? TEXT("1") : TEXT("0") } };
						Settings.GameThreadInputs = SetKinematicTargetOnGameThread;
						REQUIRE(ResimConsistencyTest::RunResimScenario(Settings, AddKinematicTargetPlatform, nullptr, Results[Idx]));
					}

					const FResimScenarioResult& ResultDefault = Results[0];
					const FResimScenarioResult& Result = Results[1];
					constexpr uint32 MovingKinematic = static_cast<uint32>(ResimConsistencyTest::EResimView::ActiveMovingKinematic);
					if (Run.bOptimizedRewindData)
					{
						INFO("The platform must not move at the head, and the rewind must restore its kinematic target");
						CHECK_FALSE((ResultDefault.HeadViews[0] & MovingKinematic));
						CHECK((ResultDefault.PreStepViews.FindChecked(ResultDefault.ResimSteps[0])[0] & MovingKinematic));
					}

					REQUIRE((ResultDefault.ResimSteps) == (Result.ResimSteps));
					for (int32 Step : ResultDefault.ResimSteps)
					{
						INFO("Start of resim step " << Step);
						CHECK((ResultDefault.PreStepViews.FindChecked(Step)) == (Result.PreStepViews.FindChecked(Step)));
						ExpectSameBodyState(ResultDefault.PreStepStates.FindChecked(Step)[0], Result.PreStepStates.FindChecked(Step)[0],
							KinematicTargetBodyNames[0], "start of resim step", Step, /*bCheckInvM=*/true);
					}
					ResimConsistencyTest::ExpectSameResimSteps(ResultDefault, Result, KinematicTargetBodyNames);
				}
			}
		}
	}

	/** Tests for p.Chaos.Solver.DynamicMiscSingleSOAUpdate: SetParticleDynamicMisc moves a non-clustered particle to its SOAs and lists only
	  * once. SetParticleDynamicMisc runs for game thread changes in the forward run and in the resim, and for the history at the rewind. Every
	  * run must match the run with the CVar off: the head state, the state before and after each resim step, and the particle views. */
	namespace DynamicMiscSingleSOAUpdateTest
	{
		using namespace ResimDriverTest;
		using RewindSkipUnchangedTest::FBodyState;
		using RewindSkipUnchangedTest::ExpectSameBodyState;
		using ResimConsistencyTest::FResimScenarioResult;

		enum class EMiscBody : int32
		{
			NeverSleepDynamic,
			NeverSleepSleeping,
			PutToSleep,
			WokenUp,
			KinematicAndBack,
			DisabledAndBack,
			DragOnSleeping,
			DragOnKinematic,
			/** Gets NeverSleep, then the game thread sets it to sleep: the pushed data has Sleeping and NeverSleep, the case that keeps the
			  * second SOA update. */
			SleepWithNeverSleep,
			DragOnDynamic,
			/** Gets a kinematic target every frame, so it is in the moving kinematics list when the drag changes. */
			DragOnMovingKinematic,
			Num
		};

		const char* const MiscBodyNames[] = { "NeverSleepDynamic", "NeverSleepSleeping", "PutToSleep", "WokenUp", "KinematicAndBack", "DisabledAndBack",
			"DragOnSleeping", "DragOnKinematic", "SleepWithNeverSleep", "DragOnDynamic", "DragOnMovingKinematic" };
		static_assert(UE_ARRAY_COUNT(MiscBodyNames) == static_cast<int32>(EMiscBody::Num));

		constexpr int32 NumForwardSteps = 16;
		constexpr int32 SleepTypeFrame = 3;
		constexpr int32 ObjectStateFrame = 4;
		constexpr int32 LeaveFrame = 5;
		constexpr int32 DragFrame = 6;
		constexpr int32 ReturnFrame = 8;

		FRigidBodyHandle_External& GameThreadAPI(const TArray<FSingleParticlePhysicsProxy*>& Proxies, EMiscBody Body)
		{
			return Proxies[static_cast<int32>(Body)]->GetGameThreadAPI();
		}

		void AddMiscBodies(FPBDRigidsSolver& Solver, TArray<FSingleParticlePhysicsProxy*>& OutProxies)
		{
			const EObjectStateType States[] = { EObjectStateType::Dynamic, EObjectStateType::Sleeping, EObjectStateType::Dynamic, EObjectStateType::Sleeping,
				EObjectStateType::Dynamic, EObjectStateType::Dynamic, EObjectStateType::Sleeping, EObjectStateType::Kinematic, EObjectStateType::Dynamic,
				EObjectStateType::Dynamic, EObjectStateType::Kinematic };
			static_assert(UE_ARRAY_COUNT(States) == static_cast<int32>(EMiscBody::Num));
			for (int32 Body = 0; Body < static_cast<int32>(EMiscBody::Num); ++Body)
			{
				const bool bDynamic = States[Body] == EObjectStateType::Dynamic;
				OutProxies.Add(ResimConsistencyTest::AddSphere(Solver, FVec3(1000 * Body, 0, 100), States[Body], bDynamic ? FVec3(0, 0, 1) : FVec3(0),
					/*bGravity=*/States[Body] != EObjectStateType::Kinematic));
			}
		}

		/** Every change pushes the full dynamic misc data of the particle, so SetParticleDynamicMisc runs with and without an object state change. */
		void ChangeMiscOnGameThread(const TArray<FSingleParticlePhysicsProxy*>& Proxies, int32 Frame)
		{
			const FReal MovingKinematicX = 1000 * static_cast<int32>(EMiscBody::DragOnMovingKinematic);
			GameThreadAPI(Proxies, EMiscBody::DragOnMovingKinematic).SetKinematicTarget(FRigidTransform3(FVec3(MovingKinematicX, 5 * Frame, 100), FRotation3::Identity));

			if (Frame == SleepTypeFrame)
			{
				GameThreadAPI(Proxies, EMiscBody::NeverSleepDynamic).SetSleepType(ESleepType::NeverSleep);
				/** Also wakes the particle. */
				GameThreadAPI(Proxies, EMiscBody::NeverSleepSleeping).SetSleepType(ESleepType::NeverSleep);
				GameThreadAPI(Proxies, EMiscBody::SleepWithNeverSleep).SetSleepType(ESleepType::NeverSleep);
			}
			else if (Frame == ObjectStateFrame)
			{
				GameThreadAPI(Proxies, EMiscBody::PutToSleep).SetObjectState(EObjectStateType::Sleeping);
				GameThreadAPI(Proxies, EMiscBody::WokenUp).SetObjectState(EObjectStateType::Dynamic);
				GameThreadAPI(Proxies, EMiscBody::SleepWithNeverSleep).SetObjectState(EObjectStateType::Sleeping);
			}
			else if (Frame == LeaveFrame)
			{
				GameThreadAPI(Proxies, EMiscBody::KinematicAndBack).SetObjectState(EObjectStateType::Kinematic);
				GameThreadAPI(Proxies, EMiscBody::DisabledAndBack).SetDisabled(true);
			}
			else if (Frame == DragFrame)
			{
				GameThreadAPI(Proxies, EMiscBody::DragOnSleeping).SetLinearEtherDrag(0.5);
				GameThreadAPI(Proxies, EMiscBody::DragOnKinematic).SetLinearEtherDrag(0.5);
				GameThreadAPI(Proxies, EMiscBody::DragOnDynamic).SetLinearEtherDrag(0.5);
				GameThreadAPI(Proxies, EMiscBody::DragOnMovingKinematic).SetLinearEtherDrag(0.5);
			}
			else if (Frame == ReturnFrame)
			{
				GameThreadAPI(Proxies, EMiscBody::KinematicAndBack).SetObjectState(EObjectStateType::Dynamic);
				GameThreadAPI(Proxies, EMiscBody::DisabledAndBack).SetDisabled(false);
			}
		}

		struct FMiscRunVariant
		{
			bool bOptimizedRewindData = true;
			bool bCoalescing = false;
			/** With p.Resim.DeferParticleViewUpdates, the rewind calls SetParticleDynamicMisc with the view updates off. */
			bool bDeferViews = false;
			/** Without p.Resim.RewindMarkDirtyOnlyOnChange, the rewind marks every particle with history dirty, which hides the dirty marks of the
			  * pushes in the views before the first resim step. */
			bool bMarkDirtyOnlyOnChange = false;

			static FMiscRunVariant FromIndex(int32 Index)
			{
				FMiscRunVariant Variant;
				Variant.bOptimizedRewindData = (Index & 1) != 0;
				Variant.bCoalescing = (Index & 2) != 0;
				Variant.bDeferViews = (Index & 4) != 0;
				Variant.bMarkDirtyOnlyOnChange = (Index & 8) != 0;
				return Variant;
			}
		};
		constexpr int32 NumMiscRunVariants = 16;

		[[nodiscard]] bool RunMiscScenario(bool bSingleSOAUpdate, const FMiscRunVariant& Variant, FResimScenarioResult& Out, bool bSkipUnchangedObjectState = false)
		{
			const bool bOptimizedRewindData = Variant.bOptimizedRewindData;
			const bool bCoalescing = Variant.bCoalescing;
			ResimConsistencyTest::FResimScenarioSettings Settings;
			Settings.NumForwardSteps = NumForwardSteps;
			Settings.Gravity = FVec3(0, 0, -100);
			Settings.bOptimizedRewindData = bOptimizedRewindData;
			Settings.bCoalescing = bCoalescing;
			Settings.CVars = {
				{ TEXT("p.Chaos.Solver.DynamicMiscSingleSOAUpdate"), bSingleSOAUpdate ? TEXT("1") : TEXT("0") },
				{ TEXT("p.Chaos.Solver.DynamicMiscSkipUnchangedObjectState"), bSkipUnchangedObjectState ? TEXT("1") : TEXT("0") },
				{ TEXT("p.Resim.DeferParticleViewUpdates"), Variant.bDeferViews ? TEXT("1") : TEXT("0") },
				{ TEXT("p.Resim.RewindMarkDirtyOnlyOnChange"), Variant.bMarkDirtyOnlyOnChange ? TEXT("1") : TEXT("0") } };
			Settings.GameThreadInputs = ChangeMiscOnGameThread;
			return ResimConsistencyTest::RunResimScenario(Settings, AddMiscBodies, nullptr, Out);
		}

		/** The run with the CVar off must reach the changed paths, or a match proves nothing. */
		void ExpectScenarioChangesMisc(const FResimScenarioResult& Result)
		{
			auto HeadState = [&Result](EMiscBody Body) -> const FBodyState& { return Result.HeadStates[static_cast<int32>(Body)]; };
			CHECK((static_cast<int32>(HeadState(EMiscBody::NeverSleepDynamic).SleepType)) == (static_cast<int32>(ESleepType::NeverSleep)));
			CHECK((static_cast<int32>(HeadState(EMiscBody::NeverSleepSleeping).ObjectState)) == (static_cast<int32>(EObjectStateType::Dynamic)));
			CHECK((static_cast<int32>(HeadState(EMiscBody::PutToSleep).ObjectState)) == (static_cast<int32>(EObjectStateType::Sleeping)));
			CHECK((static_cast<int32>(HeadState(EMiscBody::WokenUp).ObjectState)) == (static_cast<int32>(EObjectStateType::Dynamic)));
			CHECK((static_cast<int32>(HeadState(EMiscBody::KinematicAndBack).ObjectState)) == (static_cast<int32>(EObjectStateType::Dynamic)));
			CHECK_FALSE((HeadState(EMiscBody::DisabledAndBack).bDisabled));

			/** The drag-only pushes are the main case of the skip: they must reach the physics thread, in the forward run and in the resim. */
			for (EMiscBody Body : { EMiscBody::DragOnSleeping, EMiscBody::DragOnKinematic, EMiscBody::DragOnDynamic, EMiscBody::DragOnMovingKinematic })
			{
				INFO(MiscBodyNames[static_cast<int32>(Body)] << ": the drag push did not reach the physics thread");
				CHECK(FMath::Abs(HeadState(Body).LinearEtherDrag - 0.5) <= RewindSkipUnchangedTest::StateTolerance);
				for (int32 Step : Result.ResimSteps)
				{
					if (Step > DragFrame)
					{
						INFO("Start of resim step " << Step);
						CHECK(FMath::Abs(Result.PreStepStates.FindChecked(Step)[static_cast<int32>(Body)].LinearEtherDrag - 0.5) <= RewindSkipUnchangedTest::StateTolerance);
					}
				}
			}
			{
				/** Both start with the same velocity under gravity; only DragOnDynamic has drag. */
				INFO("The drag did not slow DragOnDynamic down");
				CHECK(FMath::Abs(HeadState(EMiscBody::DragOnDynamic).V.Z) < FMath::Abs(HeadState(EMiscBody::NeverSleepDynamic).V.Z) - 1);
			}

			/** The rewind to frame 2 restores the state from before every change. */
			const TArray<FBodyState>& Rewound = Result.PreStepStates.FindChecked(Result.ResimSteps[0]);
			CHECK((static_cast<int32>(Rewound[static_cast<int32>(EMiscBody::NeverSleepSleeping)].ObjectState)) == (static_cast<int32>(EObjectStateType::Sleeping)));
			CHECK((static_cast<int32>(Rewound[static_cast<int32>(EMiscBody::NeverSleepDynamic)].SleepType)) == (static_cast<int32>(ESleepType::MaterialSleep)));
			CHECK((static_cast<int32>(Rewound[static_cast<int32>(EMiscBody::PutToSleep)].ObjectState)) == (static_cast<int32>(EObjectStateType::Dynamic)));
			CHECK((static_cast<int32>(Rewound[static_cast<int32>(EMiscBody::WokenUp)].ObjectState)) == (static_cast<int32>(EObjectStateType::Sleeping)));
		}

		void ExpectSameViews(const TArray<uint32>& Expected, const TArray<uint32>& Actual, const char* Where, int32 Step)
		{
			REQUIRE((Expected.Num()) == (static_cast<int32>(EMiscBody::Num) + ResimConsistencyTest::NumResimViews));
			REQUIRE((Actual.Num()) == (Expected.Num()));
			for (int32 Idx = 0; Idx < Expected.Num(); ++Idx)
			{
				if (Idx < static_cast<int32>(EMiscBody::Num))
				{
					{
						INFO(MiscBodyNames[Idx] << " particle views, " << Where << " " << Step);
						CHECK((Expected[Idx]) == (Actual[Idx]));
					}
				}
				else
				{
					{
						INFO("Cached size of view " << Idx - static_cast<int32>(EMiscBody::Num) << ", " << Where << " " << Step);
						CHECK((Expected[Idx]) == (Actual[Idx]));
					}
				}
			}
		}

		void ExpectSameMiscRuns(const FResimScenarioResult& ResultOff, const FResimScenarioResult& ResultOn)
		{
			for (int32 Body = 0; Body < static_cast<int32>(EMiscBody::Num); ++Body)
			{
				ExpectSameBodyState(ResultOff.HeadStates[Body], ResultOn.HeadStates[Body], MiscBodyNames[Body], "head", NumForwardSteps, /*bCheckInvM=*/true);
			}
			ExpectSameViews(ResultOff.HeadViews, ResultOn.HeadViews, "head", NumForwardSteps);

			REQUIRE((ResultOff.ResimSteps) == (ResultOn.ResimSteps));
			for (int32 Step : ResultOff.ResimSteps)
			{
				const TArray<FBodyState>& StatesOff = ResultOff.PreStepStates.FindChecked(Step);
				const TArray<FBodyState>& StatesOn = ResultOn.PreStepStates.FindChecked(Step);
				for (int32 Body = 0; Body < static_cast<int32>(EMiscBody::Num); ++Body)
				{
					ExpectSameBodyState(StatesOff[Body], StatesOn[Body], MiscBodyNames[Body], "start of resim step", Step, /*bCheckInvM=*/true);
				}
				ExpectSameViews(ResultOff.PreStepViews.FindChecked(Step), ResultOn.PreStepViews.FindChecked(Step), "start of resim step", Step);
			}
			ResimConsistencyTest::ExpectSameResimSteps(ResultOff, ResultOn, MiscBodyNames);
		}

		TEST_CASE("Resim - DynamicMiscSingleSOAUpdate_MatchesTwoSOAUpdates", "[Chaos][Resim][unit]")
		{
			for (int32 VariantIndex = 0; VariantIndex < NumMiscRunVariants; ++VariantIndex)
			{
				const FMiscRunVariant Variant = FMiscRunVariant::FromIndex(VariantIndex);
				INFO((Variant.bOptimizedRewindData ? "RewindDataOptimization 1" : "RewindDataOptimization 0"));
				INFO((Variant.bCoalescing ? "Coalescing on" : "Coalescing off"));
				INFO((Variant.bDeferViews ? "DeferParticleViewUpdates 1" : "DeferParticleViewUpdates 0"));
				INFO((Variant.bMarkDirtyOnlyOnChange ? "RewindMarkDirtyOnlyOnChange 1" : "RewindMarkDirtyOnlyOnChange 0"));
				FResimScenarioResult ResultOff;
				FResimScenarioResult ResultOn;
				REQUIRE((RunMiscScenario(/*bSingleSOAUpdate=*/false, Variant, ResultOff)));
				REQUIRE((RunMiscScenario(/*bSingleSOAUpdate=*/true, Variant, ResultOn)));
				ExpectScenarioChangesMisc(ResultOff);
				ExpectSameMiscRuns(ResultOff, ResultOn);
			}
		}

		/** p.Chaos.Solver.DynamicMiscSkipUnchangedObjectState skips the object state update of the bodies whose state does not change (the drag
		  * changes, and every push of a body that changes something else). The transient dirty list and the cached view sizes must still
		  * match, also with p.Chaos.Solver.DynamicMiscSingleSOAUpdate, where no SOA update at all runs for these bodies. */
		TEST_CASE("Resim - DynamicMiscSkipUnchangedObjectState_MatchesFullUpdate", "[Chaos][Resim][unit]")
		{
			for (int32 VariantIndex = 0; VariantIndex < 2 * NumMiscRunVariants; ++VariantIndex)
			{
				const FMiscRunVariant Variant = FMiscRunVariant::FromIndex(VariantIndex % NumMiscRunVariants);
				const bool bSingleSOAUpdate = VariantIndex >= NumMiscRunVariants;
				INFO((Variant.bOptimizedRewindData ? "RewindDataOptimization 1" : "RewindDataOptimization 0"));
				INFO((Variant.bCoalescing ? "Coalescing on" : "Coalescing off"));
				INFO((Variant.bDeferViews ? "DeferParticleViewUpdates 1" : "DeferParticleViewUpdates 0"));
				INFO((Variant.bMarkDirtyOnlyOnChange ? "RewindMarkDirtyOnlyOnChange 1" : "RewindMarkDirtyOnlyOnChange 0"));
				INFO((bSingleSOAUpdate ? "DynamicMiscSingleSOAUpdate 1" : "DynamicMiscSingleSOAUpdate 0"));
				FResimScenarioResult ResultOff;
				FResimScenarioResult ResultOn;
				REQUIRE((RunMiscScenario(bSingleSOAUpdate, Variant, ResultOff, /*bSkipUnchangedObjectState=*/false)));
				REQUIRE((RunMiscScenario(bSingleSOAUpdate, Variant, ResultOn, /*bSkipUnchangedObjectState=*/true)));
				ExpectScenarioChangesMisc(ResultOff);
				{
					INFO("The moving kinematic did not move, so its skip proves nothing");
					CHECK((ResultOff.HeadStates[static_cast<int32>(EMiscBody::DragOnMovingKinematic)].X.Y) > (0));
				}
				ExpectSameMiscRuns(ResultOff, ResultOn);
			}
		}

		const char* const LowLevelWakeBodyNames[] = { "LowLevelWoken" };
		constexpr int32 LowLevelWakeFrame = 4;
		constexpr int32 LowLevelWakePushFrame = 5;

		void AddLowLevelWakeBody(FPBDRigidsSolver& Solver, TArray<FSingleParticlePhysicsProxy*>& OutProxies)
		{
			OutProxies.Add(ResimConsistencyTest::AddSphere(Solver, FVec3(0, 0, 100), EObjectStateType::Sleeping, FVec3(0), /*bGravity=*/true));
		}

		/** The same wake as FieldVectorForceUpdate: the object state only, without the SOA and list update. */
		void WakeAtLowLevel(FPBDRigidsSolver& Solver, const TArray<FSingleParticlePhysicsProxy*>& Proxies, int32 PhysicsStep)
		{
			if (PhysicsStep == LowLevelWakeFrame)
			{
				Proxies[0]->GetHandle_LowLevel()->CastToRigidParticle()->SetObjectStateLowLevel(EObjectStateType::Dynamic);
			}
		}

		/** The game thread still has the particle asleep, so it wakes it too; the pushed object state then matches the low-level one. */
		void WakeOnGameThread(const TArray<FSingleParticlePhysicsProxy*>& Proxies, int32 Frame)
		{
			if (Frame == LowLevelWakePushFrame)
			{
				Proxies[0]->GetGameThreadAPI().SetObjectState(EObjectStateType::Dynamic);
				Proxies[0]->GetGameThreadAPI().SetLinearEtherDrag(0.1);
			}
		}

		/** A sleeping particle without contacts (no island node, so the island manager does not repair it) is woken at low level, like a force
		  * field does, and stays out of the active list. The game thread then wakes it too, so the pushed object state (Dynamic) equals the
		  * low-level one, and only the object state update repairs the lists. With both p.Chaos.Solver.DynamicMiscSingleSOAUpdate and
		  * p.Chaos.Solver.DynamicMiscSkipUnchangedObjectState, the skip must not take that repair away: the particle must fall exactly like with
		  * both CVars off. */
		TEST_CASE("Resim - DynamicMiscSkipUnchangedObjectState_LowLevelWakeRepaired", "[Chaos][Resim][unit]")
		{
			for (int32 Optimized = 0; Optimized < 2; ++Optimized)
			{
				INFO((Optimized ? "RewindDataOptimization 1" : "RewindDataOptimization 0"));
				FResimScenarioResult Results[2];
				for (int32 CVarsOn = 0; CVarsOn < 2; ++CVarsOn)
				{
					ResimConsistencyTest::FResimScenarioSettings Settings;
					Settings.NumForwardSteps = NumForwardSteps;
					Settings.Gravity = FVec3(0, 0, -100);
					Settings.bOptimizedRewindData = Optimized == 1;
					Settings.CVars = {
						{ TEXT("p.Chaos.Solver.DynamicMiscSingleSOAUpdate"), CVarsOn ? TEXT("1") : TEXT("0") },
						{ TEXT("p.Chaos.Solver.DynamicMiscSkipUnchangedObjectState"), CVarsOn ? TEXT("1") : TEXT("0") } };
					Settings.GameThreadInputs = WakeOnGameThread;
					REQUIRE((ResimConsistencyTest::RunResimScenario(Settings, AddLowLevelWakeBody, WakeAtLowLevel, Results[CVarsOn])));
				}
				const FResimScenarioResult& ResultOff = Results[0];
				const FResimScenarioResult& ResultOn = Results[1];
				{
					INFO("With both CVars off, the push must repair the lists, so the particle falls");
					CHECK((ResultOff.HeadStates[0].V.Z) < (-1.0));
					CHECK((static_cast<int32>(ResultOff.HeadStates[0].ObjectState)) == (static_cast<int32>(EObjectStateType::Dynamic)));
				}
				ExpectSameBodyState(ResultOff.HeadStates[0], ResultOn.HeadStates[0], LowLevelWakeBodyNames[0], "head", NumForwardSteps, /*bCheckInvM=*/true);
				{
					INFO("Particle views at the head");
					CHECK((ResultOff.HeadViews) == (ResultOn.HeadViews));
				}
				REQUIRE((ResultOff.ResimSteps) == (ResultOn.ResimSteps));
				for (int32 Step : ResultOff.ResimSteps)
				{
					INFO("Start of resim step " << Step);
					CHECK((ResultOff.PreStepViews.FindChecked(Step)) == (ResultOn.PreStepViews.FindChecked(Step)));
					ExpectSameBodyState(ResultOff.PreStepStates.FindChecked(Step)[0], ResultOn.PreStepStates.FindChecked(Step)[0], LowLevelWakeBodyNames[0],
						"start of resim step", Step, /*bCheckInvM=*/true);
				}
				ResimConsistencyTest::ExpectSameResimSteps(ResultOff, ResultOn, LowLevelWakeBodyNames);
			}
		}

		const char* const IslandBodyNames[] = { "Floor", "MaterialSleepBox", "NeverSleepBox", "SleepAgainBox" };
		constexpr int32 MaterialSleepBox = 1;
		constexpr int32 NeverSleepBox = 2;
		/** Starts with NeverSleep, so its island node caches thresholds that never sleep, and gets MaterialSleep back from the game thread. */
		constexpr int32 SleepAgainBox = 3;

		void AddIslandBodies(FPBDRigidsSolver& Solver, TArray<FSingleParticlePhysicsProxy*>& OutProxies)
		{
			/** The collision filter must be on the shapes before the proxy is registered. */
			FSingleParticlePhysicsProxy* Floor = FSingleParticlePhysicsProxy::Create(FGeometryParticle::CreateParticle());
			Floor->GetGameThreadAPI().SetGeometry(FImplicitObjectPtr(new TBox<FReal, 3>(FVec3(-1000, -1000, -20), FVec3(1000, 1000, 0))));
			SetParticleSimDataToCollide({ Floor->GetParticle_LowLevel() });
			Solver.RegisterObject(Floor);
			OutProxies.Add(Floor);

			for (const FVec3& X : { FVec3(0, 0, 10), FVec3(300, 0, 10), FVec3(600, 0, 10) })
			{
				constexpr FReal Mass = 1;
				constexpr FReal HalfExtent = 10;
				FSingleParticlePhysicsProxy* Proxy = FSingleParticlePhysicsProxy::Create(FPBDRigidParticle::CreateParticle());
				FRigidBodyHandle_External& Particle = Proxy->GetGameThreadAPI();
				Particle.SetGeometry(FImplicitObjectPtr(new TBox<FReal, 3>(FVec3(-HalfExtent), FVec3(HalfExtent))));
				SetParticleSimDataToCollide({ Proxy->GetParticle_LowLevel() });
				Solver.RegisterObject(Proxy);
				const FReal Inertia = Mass * 4 * HalfExtent * HalfExtent / 6;
				Particle.SetM(Mass);
				Particle.SetInvM(1 / Mass);
				Particle.SetI(TVec3<FRealSingle>(static_cast<FRealSingle>(Inertia)));
				Particle.SetInvI(TVec3<FRealSingle>(static_cast<FRealSingle>(1 / Inertia)));
				Particle.SetGravityEnabled(true);
				Particle.SetX(X);
				OutProxies.Add(Proxy);
			}
			OutProxies[SleepAgainBox]->GetGameThreadAPI().SetSleepType(ESleepType::NeverSleep);
		}

		/** A box in contact is a node of an island, and the island manager caches the sleep thresholds of its nodes. With the CVar on,
		  * SetParticleDynamicMisc must still refresh this cache (UpdateParticleMaterial). The island manager also reads NeverSleep from the
		  * particle, so a stale cache shows only on the box that goes back from NeverSleep to MaterialSleep: it would never fall asleep. */
		TEST_CASE("Resim - DynamicMiscSingleSOAUpdate_NeverSleepInIsland", "[Chaos][Resim][unit]")
		{
			FResimScenarioResult Results[2];
			for (int32 SingleSOAUpdate = 0; SingleSOAUpdate < 2; ++SingleSOAUpdate)
			{
				INFO((SingleSOAUpdate ? "DynamicMiscSingleSOAUpdate 1" : "DynamicMiscSingleSOAUpdate 0"));
				ResimConsistencyTest::FResimScenarioSettings Settings;
				Settings.Dt = FReal(1) / 30;
				Settings.Gravity = FVec3(0, 0, -980);
				Settings.NumForwardSteps = 90;
				Settings.ResimFrame = 75;
				Settings.CVars = { { TEXT("p.Chaos.Solver.DynamicMiscSingleSOAUpdate"), SingleSOAUpdate ? TEXT("1") : TEXT("0") } };
				Settings.GameThreadInputs = [](const TArray<FSingleParticlePhysicsProxy*>& Proxies, int32 Frame)
				{
					if (Frame == SleepTypeFrame)
					{
						Proxies[NeverSleepBox]->GetGameThreadAPI().SetSleepType(ESleepType::NeverSleep);
						Proxies[SleepAgainBox]->GetGameThreadAPI().SetSleepType(ESleepType::MaterialSleep);
					}
				};
				FResimScenarioResult& Result = Results[SingleSOAUpdate];
				REQUIRE((ResimConsistencyTest::RunResimScenario(Settings, AddIslandBodies, nullptr, Result)));

				{
					INFO("The resting box did not fall asleep, so the NeverSleep box proves nothing");
					CHECK((static_cast<int32>(Result.HeadStates[MaterialSleepBox].ObjectState)) == (static_cast<int32>(EObjectStateType::Sleeping)));
				}
				CHECK((static_cast<int32>(Result.HeadStates[NeverSleepBox].ObjectState)) == (static_cast<int32>(EObjectStateType::Dynamic)));
				CHECK((static_cast<int32>(Result.HeadStates[NeverSleepBox].SleepType)) == (static_cast<int32>(ESleepType::NeverSleep)));
				CHECK((Result.HeadStates[NeverSleepBox].NumCollisions) > (0));
				{
					INFO("The island did not use the MaterialSleep thresholds after the change from NeverSleep");
					CHECK((static_cast<int32>(Result.HeadStates[SleepAgainBox].ObjectState)) == (static_cast<int32>(EObjectStateType::Sleeping)));
				}
			}

			for (int32 Body = 0; Body < UE_ARRAY_COUNT(IslandBodyNames); ++Body)
			{
				ExpectSameBodyState(Results[0].HeadStates[Body], Results[1].HeadStates[Body], IslandBodyNames[Body], "head", 0, /*bCheckInvM=*/true);
			}
			ResimConsistencyTest::ExpectSameResimSteps(Results[0], Results[1], IslandBodyNames);
		}
	}
} // namespace
} // namespace ChaosResimTests
