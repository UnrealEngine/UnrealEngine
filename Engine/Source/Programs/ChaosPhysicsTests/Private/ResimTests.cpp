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
			if (bCheckInvM)
			{
				{
					INFO(Body << " InvM, " << Where << " frame " << Frame);
					CHECK(FMath::Abs((Expected.InvM) - (Actual.InvM)) <= (StateTolerance));
				}
			}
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

} // namespace
} // namespace ChaosResimTests
