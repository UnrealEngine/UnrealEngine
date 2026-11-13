// Copyright Epic Games, Inc. All Rights Reserved.

#include "PredictsVarTypesProbe.h"

#include "Cadence/CadenceReports.h"
#include "Cadence/CadenceStateCacheSubsystem.h"
#include "Cadence/CadenceSubsystem.h"
#include "Cadence/CadenceVisualDebugger.h"
#include "CadenceTestWorlds.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "EntityVerseEngineSubsystem.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "IVersePredictsModule.h"
#include "Misc/AutomationTest.h"
#include "Misc/CString.h"
#include "Misc/Optional.h"
#include "ReplicationEntityComponent.h"
#include "SimulationEntity.h"
#include "Tests/EnsureScope.h"
#include "Tests/NetTestHelpers.h"
#include "TransformEntityComponent.h"
#include "UObject/EnumProperty.h"
#include "UObject/GarbageCollection.h"
#include "UObject/PropertyOptional.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Utils/ContentScopeRepository.h"
#include "VerseExecution.h"
#include "VerseVM/VVMVerseClass.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace CadenceSceneGraphTests
{

/** What the probe's six option vars hold, each unset or its value: OptionalMode by its enumerator's number, OptionalTarget by the object, and OptionalNested, an option of an option of an int, by the option inside it. */
struct FPredictsVarTypesOptions
{
	TOptional<int64> Count;
	TOptional<bool> Armed;
	TOptional<double> Ratio;
	TOptional<int64> Mode;
	TOptional<UObject*> Target;
	TOptional<TOptional<int64>> Nested;

	/** What OptionalNested holds with its outer option set: Inner, the option inside it, set or not. */
	static TOptional<TOptional<int64>> MakeNested(TOptional<int64> Inner)
	{
		TOptional<TOptional<int64>> Result;
		Result.Emplace(Inner);
		return Result;
	}

	bool operator==(const FPredictsVarTypesOptions& Other) const
	{
		return Count == Other.Count && Armed == Other.Armed && Ratio == Other.Ratio && Mode == Other.Mode && Target == Other.Target && Nested == Other.Nested;
	}

	/** For a failed check's message. Target reads as its address: the specs compare the object and never dereference it. */
	FString ToString() const
	{
		return FString::Printf(TEXT("Count=%s Armed=%s Ratio=%s Mode=%s Target=%s Nested=%s"),
			Count.IsSet() ? *LexToString(Count.GetValue()) : TEXT("unset"),
			Armed.IsSet() ? *LexToString(Armed.GetValue()) : TEXT("unset"),
			Ratio.IsSet() ? *FString::SanitizeFloat(Ratio.GetValue()) : TEXT("unset"),
			Mode.IsSet() ? *LexToString(Mode.GetValue()) : TEXT("unset"),
			Target.IsSet() ? *FString::Printf(TEXT("%p"), Target.GetValue()) : TEXT("unset"),
			!Nested.IsSet() ? TEXT("unset") : Nested.GetValue().IsSet() ? *FString::Printf(TEXT("option{%lld}"), Nested.GetValue().GetValue()) : TEXT("option{unset}"));
	}
};

/**
 * A <predicts> var that references an object, or that is an option, is cached for resimulation.
 * A reference in sync is captured and keeps its object while the client replays, a reference the server changed reaches the client and is what a
 * later correction restores, a reference the client alone changed goes back to the server's object, and a reference to an object that is garbage
 * or collected is restored as null and stays null.
 * An option, of an int, a logic, a float, an enum, an object or another option, in sync, unset or set, is captured and keeps its state while the
 * client replays, an option the server sets, unsets or changes from one value to another reaches the client and is what a later correction
 * restores, an option the client alone set goes back to unset, and a set option whose object is garbage or collected is restored unset and
 * stays unset.
 */
BEGIN_DEFINE_CADENCE_SPEC(FPredictsVarTypesTest, UE::Cadence::Tests::FWorldsSpecBase, "Cadence.SceneGraph.PredictsVarTypes", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	FSetupEntityNetTests SetupNetTests;

	verse::entity* ServerEntity = nullptr;
	verse::predicts_var_types_probe* ServerProbe = nullptr;
	verse::predicts_var_types_probe* ClientProbe = nullptr;

	/** What the probe's Target, Other and Decoy vars reference once the client holds the server's values. Compared, never dereferenced: a test marks ClientTarget as garbage. */
	UObject* ServerTarget = nullptr;
	UObject* ClientTarget = nullptr;
	UObject* ClientOther = nullptr;
	UObject* ClientDecoy = nullptr;

	/** What the client probe's OptionalTarget held once the client had the server's set options. Compared, never dereferenced: a test marks it as garbage. */
	UObject* ClientOptionalTarget = nullptr;

	/** The numbers of the enumerators Idle, Active and Done of OptionalMode's enum. */
	TOptional<int64> ModeIdle;
	TOptional<int64> ModeActive;
	TOptional<int64> ModeDone;

	/** Game-thread resims of the client's world that replayed at least one frame, since the worlds were set up. */
	int32 ClientReplays = 0;
	FDelegateHandle ResimHandle;

	static constexpr int32 MaxSetupTicks = 300;
	/** Frames each side holds its packets back under Cadence, so a received state lands on a frame the client has already left. */
	static constexpr uint32 LagFrames = 4;
	/** How long a change the server made may take to reach the client's head: the lag both ways and the payload interval on top. */
	static constexpr int32 MaxCorrectionTicks = 150;
	/** How long the client's handler may take to act on a flag the server set. */
	static constexpr int32 MaxClientChangeTicks = 120;
	static constexpr int32 NumNudges = 12;
	static constexpr int32 TicksPerNudge = 10;

	virtual bool SetUpWorlds() override
	{
		Fixture.LagFrames = LagFrames;
		ServerEntity = nullptr;
		ServerProbe = nullptr;
		ClientProbe = nullptr;
		ServerTarget = nullptr;
		ClientTarget = nullptr;
		ClientOther = nullptr;
		ClientDecoy = nullptr;
		ClientOptionalTarget = nullptr;
		ModeIdle.Reset();
		ModeActive.Reset();
		ModeDone.Reset();
		ClientReplays = 0;

		SetupNetTests.SetReplicationSystem(EReplicationSystem::Iris);
		SetupNetTests.BeforeEach();
		if (!TestNotNull(TEXT("Verse.Predicts.Enabled cvar exists"), IConsoleManager::Get().FindConsoleVariable(TEXT("Verse.Predicts.Enabled"))))
		{
			return false;
		}
		Fixture.CVars.SetInt(TEXT("Verse.Predicts.Enabled"), 1);
		Fixture.CVars.SetInt(TEXT("cadence.Debug.Reports"), 1);

		UE::Cadence::Tests::FFixtureOptions Options = FixtureOptions();
		Options.OnWorldsCreated = [this](UE::Net::FTestWorlds& TestWorld) { SetupNetTests.OnTestWorldCreated(TestWorld); };
		if (!Fixture.SetUp(*this, Options))
		{
			return false;
		}

		{
			/** Predicts reads GWorld to tell server from client, and the probe is a server object. */
			UE::Cadence::Tests::FScopedGWorld ServerGWorld(Fixture.ServerContext.World);
			verse::simulation_entity* ServerSim = ASimulationEntity::GetSimulationEntity(Fixture.ServerContext.World, Fixture.ServerContext.World->PersistentLevel);
			if (!TestNotNull(TEXT("Fixture setup: server simulation entity"), ServerSim))
			{
				return false;
			}
			ServerEntity = FEntityAutomationAccess::CreateEntity(ServerSim);
			if (!TestNotNull(TEXT("Fixture setup: the probe entity"), ServerEntity))
			{
				return false;
			}
			/** Replicated, so the client owns the probe object a replicated <predicts> handler's Self resolves to. */
			UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::replication_component>(ServerEntity);
			ServerEntity->CreateComponentNative<verse::transform_component>();
			ServerProbe = ServerEntity->CreateComponentNative<verse::predicts_var_types_probe>();
			if (!TestNotNull(TEXT("Fixture setup: the probe"), ServerProbe))
			{
				return false;
			}
		}
		/** The heartbeat keeps payloads arriving for the probe. */
		CallOn(Fixture.ServerContext.World, [this]() { ServerProbe->SetHeartbeatOn(verse::FExecutionContext::GetActiveContext(), true); });

		if (!TestTrue(FString::Printf(TEXT("Fixture setup: Cadence engaged on the server and the client within %d ticks"), MaxSetupTicks), Fixture.TickUntilEngaged(MaxSetupTicks)))
		{
			return false;
		}

		ResimHandle = UE::Cadence::Reports::OnResim().AddLambda([this](const FCadenceResimReport& Report)
		{
			if (Fixture.ClientContext.World != nullptr && Report.World == Fixture.ClientContext.World && Report.ReplayedFrames > 0)
			{
				++ClientReplays;
			}
		});

		/** The entity must replicate, Predicts must deliver the handler and the client must have run it. */
		const bool bClientReady = Fixture.TickUntil([this]()
		{
			FindClientProbe();
			return ClientProbe != nullptr && ReadHeartbeat(Fixture.ClientContext.World, ClientProbe) > 0;
		}, MaxSetupTicks);
		if (!TestTrue(FString::Printf(TEXT("Fixture setup: the client has the probe and runs its <predicts> handler within %d ticks"), MaxSetupTicks), bClientReady))
		{
			return false;
		}

		/** Past the first corrections after engaging, and past the first payloads the client's var source consumed. */
		Fixture.Tick(60);

		ServerTarget = ReadReference(ServerProbe, "Target");
		ClientTarget = ReadReference(ClientProbe, "Target");
		ClientOther = ReadReference(ClientProbe, "Other");
		ClientDecoy = ReadReference(ClientProbe, "Decoy");
		const bool bThreeObjects = ClientTarget != nullptr && ClientOther != nullptr && ClientDecoy != nullptr && ClientTarget != ClientOther && ClientTarget != ClientDecoy && ClientOther != ClientDecoy;
		if (!TestTrue(TEXT("Fixture setup: Target, Other and Decoy are object-reference <predicts> vars, and reference three objects on the client"), ServerTarget != nullptr && bThreeObjects))
		{
			return false;
		}

		if (!TestTrue(TEXT("Fixture setup: the probe's six option <predicts> vars are options of an int, a logic, a float, an enum, an object and an option of an int, on the server and the client"), HasOptionVars(ServerProbe) && HasOptionVars(ClientProbe)))
		{
			return false;
		}

		ModeIdle = FindModeEnumerator(ClientProbe, TEXT("Idle"));
		ModeActive = FindModeEnumerator(ClientProbe, TEXT("Active"));
		ModeDone = FindModeEnumerator(ClientProbe, TEXT("Done"));
		if (!TestTrue(TEXT("Fixture setup: OptionalMode's enum has the enumerators Idle, Active and Done"), ModeIdle.IsSet() && ModeActive.IsSet() && ModeDone.IsSet()))
		{
			return false;
		}
		if (!TestTrue(TEXT("Fixture setup: every option starts unset on the server and the client"), OptionsUnset(ServerProbe) && OptionsUnset(ClientProbe)))
		{
			return false;
		}

		const UCadenceStateCacheSubsystem* ClientStateCache = UCadenceStateCacheSubsystem::GetActiveFor(Fixture.ClientContext.World);
		return TestTrue(TEXT("Fixture setup: the client tracks the probe's <predicts> vars"), ClientStateCache != nullptr && ClientStateCache->IsTracked(ClientProbe));
	}

	void FindClientProbe()
	{
		if (ClientProbe != nullptr || ServerEntity == nullptr || !Fixture.TestWorld.IsValid())
		{
			return;
		}
		verse::entity* ClientEntity = Cast<verse::entity>(Fixture.TestWorld->FindReplicatedObjectOnClient(ServerEntity, Fixture.ClientId));
		ClientProbe = ClientEntity != nullptr ? ClientEntity->GetComponentByType<verse::predicts_var_types_probe>() : nullptr;
	}

	/** Runs Call under World's GWorld and simulation entity scope, the way a spec reaches a probe's native-callable. */
	void CallOn(UWorld* World, TFunctionRef<void()> Call)
	{
		UE::Cadence::Tests::FScopedGWorld ScopedGWorld(World);
		verse::simulation_entity* Sim = ASimulationEntity::GetSimulationEntity(World, World->PersistentLevel);
		UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), Sim);
		Call();
	}

	void SetSwapOnClient(bool bSwap)
	{
		CallOn(Fixture.ServerContext.World, [this, bSwap]() { ServerProbe->SetSwapOnClient(verse::FExecutionContext::GetActiveContext(), bSwap); });
	}

	void SetClientSetsOptions(bool bSets)
	{
		CallOn(Fixture.ServerContext.World, [this, bSets]() { ServerProbe->SetClientSetsOptions(verse::FExecutionContext::GetActiveContext(), bSets); });
	}

	void SetClientClearsOptions(bool bClears)
	{
		CallOn(Fixture.ServerContext.World, [this, bClears]() { ServerProbe->SetClientClearsOptions(verse::FExecutionContext::GetActiveContext(), bClears); });
	}

	int64 ReadHeartbeat(UWorld* World, verse::predicts_var_types_probe* Probe)
	{
		int64 Value = 0;
		CallOn(World, [Probe, &Value]() { Value = Probe->ReadHeartbeat(verse::FExecutionContext::GetActiveContext()).Get(0); });
		return Value;
	}

	int64 ReadServerNudges(UWorld* World, verse::predicts_var_types_probe* Probe)
	{
		int64 Value = 0;
		CallOn(World, [Probe, &Value]() { Value = Probe->ReadServerNudges(verse::FExecutionContext::GetActiveContext()).Get(0); });
		return Value;
	}

	/** The property of Probe's <predicts> var VarName, or null when Probe's class has no such var. */
	static const FProperty* FindVarProperty(const verse::predicts_var_types_probe* Probe, const ANSICHAR* VarName)
	{
		const UObject* Container = Probe;
		const UVerseClass* Class = Container != nullptr ? Cast<UVerseClass>(Container->GetClass()) : nullptr;
		const FPredictsVarInfo* Var = Class != nullptr ? Class->FindPredictsVar(FAnsiString(VarName)) : nullptr;
		return Var != nullptr ? Class->FindPropertyByName(Var->PropertyName) : nullptr;
	}

	/** The object Probe's <predicts> var VarName references; null when it references none, or when the var is not an object reference. */
	static UObject* ReadReference(const verse::predicts_var_types_probe* Probe, const ANSICHAR* VarName)
	{
		const UObject* Container = Probe;
		const FObjectProperty* Property = CastField<FObjectProperty>(FindVarProperty(Probe, VarName));
		return Property != nullptr ? Property->GetObjectPropertyValue_InContainer(Container) : nullptr;
	}

	/** Probe's <predicts> var VarName when it is an option whose value is a ValuePropertyType, else null. */
	template<typename ValuePropertyType>
	static const FOptionalProperty* FindOptionVar(const verse::predicts_var_types_probe* Probe, const ANSICHAR* VarName)
	{
		const FOptionalProperty* Property = CastField<FOptionalProperty>(FindVarProperty(Probe, VarName));
		return Property != nullptr && Property->GetValueProperty()->IsA<ValuePropertyType>() ? Property : nullptr;
	}

	/** The value of Probe's option <predicts> var VarName, as ReadValue reads it from the value's property and address; unset when the option is, or when the var is not an option of a ValuePropertyType. */
	template<typename ValuePropertyType, typename ValueType>
	static TOptional<ValueType> ReadOption(const verse::predicts_var_types_probe* Probe, const ANSICHAR* VarName, TFunctionRef<ValueType(const ValuePropertyType& ValueProperty, const void* Value)> ReadValue)
	{
		const FOptionalProperty* Property = FindOptionVar<ValuePropertyType>(Probe, VarName);
		if (Property == nullptr)
		{
			return TOptional<ValueType>();
		}

		const UObject* Container = Probe;
		const void* Option = Property->ContainerPtrToValuePtr<void>(Container);
		if (!Property->IsSet(Option))
		{
			return TOptional<ValueType>();
		}
		return ReadValue(*CastFieldChecked<ValuePropertyType>(Property->GetValueProperty()), Property->GetValuePointerForRead(Option));
	}

	/** What Probe's six option vars hold. */
	static FPredictsVarTypesOptions ReadOptions(const verse::predicts_var_types_probe* Probe)
	{
		FPredictsVarTypesOptions Values;
		Values.Count = ReadOption<FInt64Property, int64>(Probe, "OptionalCount", [](const FInt64Property& ValueProperty, const void* Value) { return ValueProperty.GetPropertyValue(Value); });
		Values.Armed = ReadOption<FBoolProperty, bool>(Probe, "OptionalArmed", [](const FBoolProperty& ValueProperty, const void* Value) { return ValueProperty.GetPropertyValue(Value); });
		Values.Ratio = ReadOption<FDoubleProperty, double>(Probe, "OptionalRatio", [](const FDoubleProperty& ValueProperty, const void* Value) { return ValueProperty.GetPropertyValue(Value); });
		Values.Mode = ReadOption<FEnumProperty, int64>(Probe, "OptionalMode", [](const FEnumProperty& ValueProperty, const void* Value) { return ValueProperty.GetUnderlyingProperty()->GetSignedIntPropertyValue(Value); });
		Values.Target = ReadOption<FObjectProperty, UObject*>(Probe, "OptionalTarget", [](const FObjectProperty& ValueProperty, const void* Value) { return ValueProperty.GetObjectPropertyValue(Value); });
		Values.Nested = ReadOption<FOptionalProperty, TOptional<int64>>(Probe, "OptionalNested", [](const FOptionalProperty& InnerProperty, const void* Inner)
		{
			const FInt64Property* IntProperty = CastField<FInt64Property>(InnerProperty.GetValueProperty());
			return IntProperty != nullptr && InnerProperty.IsSet(Inner) ? TOptional<int64>(IntProperty->GetPropertyValue(InnerProperty.GetValuePointerForRead(Inner))) : TOptional<int64>();
		});
		return Values;
	}

	/** Whether Probe's six option vars are options of an int, a logic, a float, an enum, an object and an option of an int. */
	static bool HasOptionVars(const verse::predicts_var_types_probe* Probe)
	{
		const FOptionalProperty* Nested = FindOptionVar<FOptionalProperty>(Probe, "OptionalNested");
		if (Nested == nullptr || !CastFieldChecked<FOptionalProperty>(Nested->GetValueProperty())->GetValueProperty()->IsA<FInt64Property>())
		{
			return false;
		}
		return FindOptionVar<FInt64Property>(Probe, "OptionalCount") != nullptr && FindOptionVar<FBoolProperty>(Probe, "OptionalArmed") != nullptr && FindOptionVar<FDoubleProperty>(Probe, "OptionalRatio") != nullptr
			&& FindOptionVar<FEnumProperty>(Probe, "OptionalMode") != nullptr && FindOptionVar<FObjectProperty>(Probe, "OptionalTarget") != nullptr;
	}

	/** The number of the enumerator of OptionalMode's enum that reads VerseName in Verse source; unset when the enum has none. */
	static TOptional<int64> FindModeEnumerator(const verse::predicts_var_types_probe* Probe, const TCHAR* VerseName)
	{
		const FOptionalProperty* Property = FindOptionVar<FEnumProperty>(Probe, "OptionalMode");
		const UEnum* Enum = Property != nullptr ? CastFieldChecked<FEnumProperty>(Property->GetValueProperty())->GetEnum() : nullptr;
		if (Enum == nullptr)
		{
			return TOptional<int64>();
		}

		/** Matched by how the name ends: Verse mangles some names with a prefix (UE::Cadence::VD::Private::DemangleVerseName). */
		for (int32 EnumeratorIndex = 0; EnumeratorIndex < Enum->NumEnums(); ++EnumeratorIndex)
		{
			if (Enum->GetNameStringByIndex(EnumeratorIndex).EndsWith(VerseName, ESearchCase::CaseSensitive))
			{
				return Enum->GetValueByIndex(EnumeratorIndex);
			}
		}
		return TOptional<int64>();
	}

	/** Whether Probe's six option vars are all unset. */
	static bool OptionsUnset(const verse::predicts_var_types_probe* Probe)
	{
		return ReadOptions(Probe) == FPredictsVarTypesOptions();
	}

	/** What the client holds once it follows the probe's SetOptionsOnServer. The logic is set to false, which only the option being set tells from unset. Target is the client's object for the server's, kept in ClientOptionalTarget. */
	FPredictsVarTypesOptions ServerSetOptions() const
	{
		return FPredictsVarTypesOptions{ .Count = 7, .Armed = false, .Ratio = 1.5, .Mode = ModeIdle, .Target = ClientOptionalTarget, .Nested = FPredictsVarTypesOptions::MakeNested(TOptional<int64>(7)) };
	}

	/** What the client holds once it follows every Change...OnServer of the probe: each option set to another value than SetOptionsOnServer set. */
	FPredictsVarTypesOptions ServerChangedOptions() const
	{
		return FPredictsVarTypesOptions{ .Count = 8, .Armed = true, .Ratio = 2.5, .Mode = ModeActive, .Target = ClientOther, .Nested = FPredictsVarTypesOptions::MakeNested(TOptional<int64>(8)) };
	}

	/** What the probe's client runs put in the options while ClientSetsOptions is set. */
	FPredictsVarTypesOptions ClientSetOptions() const
	{
		return FPredictsVarTypesOptions{ .Count = 99, .Armed = true, .Ratio = 99.5, .Mode = ModeDone, .Target = ClientDecoy, .Nested = FPredictsVarTypesOptions::MakeNested(TOptional<int64>(99)) };
	}

#if WITH_CHAOS_VISUAL_DEBUGGER
	/**
	 * The value the visual debugger's decoder reads for the client probe's var VarName from the newest capture the client's state cache holds of
	 * the probe. Empty when the cache holds no capture, when the capture does not decode, or when it has no var of that name.
	 */
	FString ReadCapturedVarText(const TCHAR* VarName)
	{
		const UCadenceStateCacheSubsystem* ClientStateCache = UCadenceStateCacheSubsystem::GetActiveFor(Fixture.ClientContext.World);
		if (ClientStateCache == nullptr)
		{
			return FString();
		}

		/** The newest capture is the one the last frame left, a frame past the head; a frame between two time-spaced captures has none of its own. */
		constexpr uint64 MaxFramesBack = 8;
		const uint64 NewestFrame = UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World) + 1;
		TArray<uint8> Capture;
		for (uint64 FramesBack = 0; FramesBack <= MaxFramesBack && FramesBack <= NewestFrame && Capture.IsEmpty(); ++FramesBack)
		{
			if (!ClientStateCache->ReadOpaqueState(ClientProbe, NewestFrame - FramesBack, Capture))
			{
				Capture.Reset();
			}
		}

		TArray<FCadenceVDPredictsVar> Vars;
		if (Capture.IsEmpty() || !UE::Cadence::VD::DecodePredictsVars(*ClientProbe, Capture, Vars))
		{
			return FString();
		}
		const FCadenceVDPredictsVar* Var = Vars.FindByPredicate([VarName](const FCadenceVDPredictsVar& Candidate) { return Candidate.Name == VarName; });
		return Var != nullptr ? Var->Value : FString();
	}
#endif // WITH_CHAOS_VISUAL_DEBUGGER

	/**
	 * Has the server change a var the client cannot predict NumNudges times, TicksPerNudge frames apart, then ticks until the client holds every
	 * change and TicksPerNudge frames more. Each change reaches the client as a state it did not predict: the client rewinds to the frame the
	 * state landed on and replays, restoring the probe's references and options on the way. True when Holds was true after every one of those
	 * frames. Adds an error when the client does not come to hold every change.
	 */
	bool HoldsWhileServerNudges(TFunctionRef<bool()> Holds)
	{
		bool bHeld = true;
		auto&& TickAndCheck = [this, &Holds, &bHeld](int32 NumTicks)
		{
			Fixture.TickUntil([&Holds, &bHeld]()
			{
				bHeld = bHeld && Holds();
				return false;
			}, NumTicks);
		};

		for (int32 Nudge = 0; Nudge < NumNudges; ++Nudge)
		{
			CallOn(Fixture.ServerContext.World, [this]() { ServerProbe->NudgeServer(verse::FExecutionContext::GetActiveContext()); });
			TickAndCheck(TicksPerNudge);
		}

		const bool bNudgesArrived = Fixture.TickUntil([this, &Holds, &bHeld]()
		{
			bHeld = bHeld && Holds();
			return ReadServerNudges(Fixture.ClientContext.World, ClientProbe) == NumNudges;
		}, MaxCorrectionTicks);

		/** The last change has landed: these frames follow the replay it caused. */
		TickAndCheck(TicksPerNudge);
		TestTrue(FString::Printf(TEXT("the client holds all %d server nudges within %d more frames"), NumNudges, MaxCorrectionTicks), bNudgesArrived);
		return bHeld;
	}

	/** Has the client's handler point Target at Decoy's object, where the server never points it. False, the error added, when it did not within MaxClientChangeTicks frames. */
	bool SwapTargetOnClient()
	{
		SetSwapOnClient(true);
		const bool bSwapped = Fixture.TickUntil([this]() { return ReadReference(ClientProbe, "Target") == ClientDecoy; }, MaxClientChangeTicks);
		return TestTrue(FString::Printf(TEXT("the client's handler pointed Target at Decoy's object within %d frames"), MaxClientChangeTicks), bSwapped);
	}

	/** Marks Object, which no var on the client references, as garbage and forgets it and, when bCollectGarbage, has a garbage collection free it. False, the error added, when the collection did not. */
	bool MarkGarbageAndForget(UObject*& Object, bool bCollectGarbage)
	{
		const TWeakObjectPtr<UObject> Weak(Object);
		Object->MarkAsGarbage();
		Object = nullptr;
		if (!bCollectGarbage)
		{
			return true;
		}

		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		return TestTrue(TEXT("the garbage collection freed the object marked as garbage"), Weak.Get(/*bEvenIfGarbage*/ true) == nullptr);
	}

	/** Marks the client's first Target object as garbage once no var on the client references it and, when bCollectGarbage, has a garbage collection free it. Then has the server's state come back, and checks that the client's Target is null and stays null. */
	void TestGarbageTargetRestoresNull(bool bCollectGarbage)
	{
		if (!SwapTargetOnClient())
		{
			return;
		}

		/** No var on the client references the server's Target now; Predicts alone holds the object, as it holds one the server has let go of until it is collected. */
		if (!MarkGarbageAndForget(ClientTarget, bCollectGarbage))
		{
			return;
		}

		SetSwapOnClient(false);
		const bool bRestoredNull = Fixture.TickUntil([this]() { return ReadReference(ClientProbe, "Target") == nullptr; }, MaxCorrectionTicks);
		if (!TestTrue(FString::Printf(TEXT("the client's Target is null within %d frames: the server's object is gone on the client"), MaxCorrectionTicks), bRestoredNull))
		{
			return;
		}

		/** Every capture from here on is taken with Target null, and each nudge has the client rewind to one of them and replay. */
		const bool bStayedNull = HoldsWhileServerNudges([this]() { return ReadReference(ClientProbe, "Target") == nullptr && ReadReference(ClientProbe, "Other") == ClientOther && ReadReference(ClientProbe, "Decoy") == ClientDecoy; });
		TestTrue(TEXT("Target stayed null, and Other and Decoy kept their objects, on the client after every later frame"), bStayedNull);
	}

	/** Has the server set every option, and ticks until the client holds ServerSetOptions, with OptionalTarget at an object of its own (none of Target's, Other's and Decoy's), kept in ClientOptionalTarget. False, the error added, when the client did not within MaxCorrectionTicks frames. */
	bool SetOptionsOnServerAndFollow()
	{
		CallOn(Fixture.ServerContext.World, [this]() { ServerProbe->SetOptionsOnServer(verse::FExecutionContext::GetActiveContext()); });
		const bool bFollowed = Fixture.TickUntil([this]()
		{
			const FPredictsVarTypesOptions Client = ReadOptions(ClientProbe);
			ClientOptionalTarget = Client.Target.Get(nullptr);
			const bool bOwnObject = ClientOptionalTarget != nullptr && ClientOptionalTarget != ClientTarget && ClientOptionalTarget != ClientOther && ClientOptionalTarget != ClientDecoy;
			return bOwnObject && Client == ServerSetOptions();
		}, MaxCorrectionTicks);
		return TestTrue(FString::Printf(TEXT("the client's options hold what the server set, OptionalTarget an object of its own, within %d frames of the server setting them (the client holds %s)"), MaxCorrectionTicks, *ReadOptions(ClientProbe).ToString()), bFollowed);
	}

	/** Has the server change one set option to another value through Change, and ticks until the client's options are Expected. False, the error added, when they were not within MaxCorrectionTicks frames. */
	bool ChangeOptionOnServerAndFollow(const TCHAR* VarName, TFunctionRef<void(verse::predicts_var_types_probe& Probe)> Change, const FPredictsVarTypesOptions& Expected)
	{
		CallOn(Fixture.ServerContext.World, [this, &Change]() { Change(*ServerProbe); });
		const bool bFollowed = Fixture.TickUntil([this, &Expected]() { return ReadOptions(ClientProbe) == Expected; }, MaxCorrectionTicks);
		return TestTrue(FString::Printf(TEXT("the client's %s holds the value the server changed it to, and the other options theirs, within %d frames (the client holds %s, the server's are %s)"), VarName, MaxCorrectionTicks, *ReadOptions(ClientProbe).ToString(), *Expected.ToString()), bFollowed);
	}

	/** Has the client's handler set every option to ClientSetOptions, where the server never does. False, the error added, when it did not within MaxClientChangeTicks frames. */
	bool SetOptionsOnClient()
	{
		SetClientSetsOptions(true);
		const bool bSet = Fixture.TickUntil([this]() { return ReadOptions(ClientProbe) == ClientSetOptions(); }, MaxClientChangeTicks);
		return TestTrue(FString::Printf(TEXT("the client's handler set every option, OptionalTarget to Decoy's object, within %d frames (the client holds %s)"), MaxClientChangeTicks, *ReadOptions(ClientProbe).ToString()), bSet);
	}

	/** Has the client's handler unset every option, where the server does not. False, the error added, when it did not within MaxClientChangeTicks frames. */
	bool ClearOptionsOnClient()
	{
		SetClientClearsOptions(true);
		const bool bCleared = Fixture.TickUntil([this]() { return OptionsUnset(ClientProbe); }, MaxClientChangeTicks);
		return TestTrue(FString::Printf(TEXT("the client's handler unset every option within %d frames (the client holds %s)"), MaxClientChangeTicks, *ReadOptions(ClientProbe).ToString()), bCleared);
	}

	/** Has the client's handler unset every option and then stop. False, the error added, unless a correction puts Expected, the server's options as the client's var source holds them, back within MaxCorrectionTicks frames. */
	bool ClientClearIsCorrectedTo(const FPredictsVarTypesOptions& Expected)
	{
		if (!ClearOptionsOnClient())
		{
			return false;
		}

		SetClientClearsOptions(false);
		const bool bCorrected = Fixture.TickUntil([this, &Expected]() { return ReadOptions(ClientProbe) == Expected; }, MaxCorrectionTicks);
		return TestTrue(FString::Printf(TEXT("the client's options hold the server's again within %d frames of its handler leaving them alone (the client holds %s, the server's are %s)"), MaxCorrectionTicks, *ReadOptions(ClientProbe).ToString(), *Expected.ToString()), bCorrected);
	}

	/** Has the client's handler set every option and then stop. False, the error added, unless a correction unsets them again within MaxCorrectionTicks frames. */
	bool ClientSetIsCorrectedToUnset()
	{
		if (!SetOptionsOnClient())
		{
			return false;
		}

		SetClientSetsOptions(false);
		const bool bCorrected = Fixture.TickUntil([this]() { return OptionsUnset(ClientProbe); }, MaxCorrectionTicks);
		return TestTrue(FString::Printf(TEXT("the client's options are unset again within %d frames of its handler leaving them alone (the client holds %s)"), MaxCorrectionTicks, *ReadOptions(ClientProbe).ToString()), bCorrected);
	}

	/** Has the client hold the server's set OptionalTarget, marks that object as garbage once no var on the client references it and, when bCollectGarbage, has a garbage collection free it. Then has the server's state come back, and checks that the client's OptionalTarget is unset and stays unset while the other options hold the server's values. */
	void TestGarbageOptionRestoresUnset(bool bCollectGarbage)
	{
		if (!SetOptionsOnServerAndFollow() || !ClearOptionsOnClient())
		{
			return;
		}

		/** What the correction restores: the server's options, with OptionalTarget unset, since its object is gone on the client. */
		FPredictsVarTypesOptions Expected = ServerSetOptions();
		Expected.Target.Reset();

		/** No var on the client references the server's OptionalTarget object now; Predicts alone holds the object, as it holds one the server has let go of until it is collected. */
		if (!MarkGarbageAndForget(ClientOptionalTarget, bCollectGarbage))
		{
			return;
		}

		/** The other options coming back show the correction restored the server's state, where OptionalTarget is set to the object that is gone. */
		SetClientClearsOptions(false);
		const bool bOthersRestored = Fixture.TickUntil([this, &Expected]()
		{
			FPredictsVarTypesOptions Client = ReadOptions(ClientProbe);
			Client.Target.Reset();
			return Client == Expected;
		}, MaxCorrectionTicks);
		if (!TestTrue(FString::Printf(TEXT("the client's other options hold the server's values again within %d frames (the client holds %s)"), MaxCorrectionTicks, *ReadOptions(ClientProbe).ToString()), bOthersRestored))
		{
			return;
		}
		TestFalse(TEXT("and the client's OptionalTarget is unset: the server's object is gone on the client"), ReadOptions(ClientProbe).Target.IsSet());

		/** Every capture from here on is taken with OptionalTarget unset, and each nudge has the client rewind to one of them and replay. */
		TestTrue(TEXT("OptionalTarget stayed unset, and the other options kept the server's values, on the client after every later frame"), HoldsWhileServerNudges([this, &Expected]() { return ReadOptions(ClientProbe) == Expected; }));
	}

	void TearDownWorlds()
	{
		UE::Cadence::Reports::OnResim().Remove(ResimHandle);
		ResimHandle.Reset();
		/** Shutting the worlds down cancels the probe's subscription outside a server GWorld scope, which Predicts ensures on (see PredictsInputDispatchTest). */
		FEnsureScope IgnoreTeardownUnregisterEnsure([](const FEnsureHandlerArgs& Args)
		{
			return FCStringAnsi::Strstr(Args.Expression, "IsServerWorld(GWorld)") != nullptr;
		});
		ServerEntity = nullptr;
		ServerProbe = nullptr;
		ClientProbe = nullptr;
		ServerTarget = nullptr;
		ClientTarget = nullptr;
		ClientOther = nullptr;
		ClientDecoy = nullptr;
		ClientOptionalTarget = nullptr;
		Fixture.TearDown();
		/** Predicts keeps per-client state with no per-world cleanup, so drop it or the destroyed test worlds leak. */
		VersePredicts().ResetAllDataAndCallbacks();
		SetupNetTests.AfterEach();
	}

END_DEFINE_CADENCE_SPEC(FPredictsVarTypesTest)

void FPredictsVarTypesTest::Define()
{
	AfterEach([this]()
	{
		TearDownWorlds();
	});

	DefineForEachCadenceMode([this]()
	{
		It("a reference in sync is captured and keeps its object while the client replays", [this]()
		{
			ClientReplays = 0;
			const bool bReferencesHeld = HoldsWhileServerNudges([this]() { return ReadReference(ClientProbe, "Target") == ClientTarget && ReadReference(ClientProbe, "Other") == ClientOther && ReadReference(ClientProbe, "Decoy") == ClientDecoy; });
			TestTrue(TEXT("Target, Other and Decoy referenced the same three objects on the client after every frame"), bReferencesHeld);
			TestTrue(TEXT("the client rewound and replayed frames while the references were watched"), ClientReplays > 0);

#if WITH_CHAOS_VISUAL_DEBUGGER
			/** The capture a rewind restores from holds the references themselves, read here the way the visual debugger reads a capture. */
			const FString CapturedTarget = ReadCapturedVarText(TEXT("Target"));
			const FString CapturedOther = ReadCapturedVarText(TEXT("Other"));
			TestTrue(FString::Printf(TEXT("the client's newest capture of the probe holds Target's object (read \"%s\", the object is %s)"), *CapturedTarget, *ClientTarget->GetName()),
				!CapturedTarget.IsEmpty() && CapturedTarget != TEXT("None") && ClientTarget->GetName().EndsWith(CapturedTarget));
			TestTrue(FString::Printf(TEXT("and Other's object (read \"%s\", the object is %s)"), *CapturedOther, *ClientOther->GetName()),
				!CapturedOther.IsEmpty() && CapturedOther != TEXT("None") && ClientOther->GetName().EndsWith(CapturedOther));
			TestTrue(TEXT("and the two captured references differ"), CapturedTarget != CapturedOther);
#endif // WITH_CHAOS_VISUAL_DEBUGGER
		});

		It("a reference the server changes reaches the client and is what a correction restores", [this]()
		{
			/** The server's payload carries Target itself. */
			CallOn(Fixture.ServerContext.World, [this]() { ServerProbe->SwapOnServer(verse::FExecutionContext::GetActiveContext()); });
			const bool bFollowed = Fixture.TickUntil([this]() { return ReadReference(ClientProbe, "Target") == ClientOther; }, MaxCorrectionTicks);
			if (!TestTrue(FString::Printf(TEXT("the client's Target references Other's object within %d frames of the server's change"), MaxCorrectionTicks), bFollowed))
			{
				return;
			}

			/** A correction puts back the server state the client's var source holds. Had the source not taken the received reference into it, undoing the client's own change would bring back Target's first object. */
			if (!SwapTargetOnClient())
			{
				return;
			}
			SetSwapOnClient(false);
			const bool bCorrected = Fixture.TickUntil([this]() { return ReadReference(ClientProbe, "Target") != ClientDecoy; }, MaxCorrectionTicks);
			TestTrue(FString::Printf(TEXT("the client's own change to Target was undone within %d frames"), MaxCorrectionTicks), bCorrected);
			TestTrue(TEXT("and Target went back to Other's object, where the server had pointed it"), ReadReference(ClientProbe, "Target") == ClientOther);

			const bool bReferencesHeld = HoldsWhileServerNudges([this]() { return ReadReference(ClientProbe, "Target") == ClientOther && ReadReference(ClientProbe, "Other") == ClientOther && ReadReference(ClientProbe, "Decoy") == ClientDecoy; });
			TestTrue(TEXT("Target and Other referenced Other's object on the client after every later frame"), bReferencesHeld);
			TestTrue(TEXT("the server's Target references the server's Other, not its first object"), ReadReference(ServerProbe, "Target") == ReadReference(ServerProbe, "Other") && ReadReference(ServerProbe, "Target") != ServerTarget);
		});

		It("a reference only the client changes goes back to the server's object", [this]()
		{
			if (!SwapTargetOnClient())
			{
				return;
			}

			/** The server's payload carries the cleared flag alone; Target comes back from the server state the client's var source holds. */
			SetSwapOnClient(false);
			const bool bCorrected = Fixture.TickUntil([this]() { return ReadReference(ClientProbe, "Target") == ClientTarget; }, MaxCorrectionTicks);
			TestTrue(FString::Printf(TEXT("the client's Target references the server's object again within %d frames"), MaxCorrectionTicks), bCorrected);
			TestTrue(TEXT("the server's Target never changed"), ReadReference(ServerProbe, "Target") == ServerTarget);
		});

		It("a reference whose object is garbage is restored as null and stays null", [this]()
		{
			TestGarbageTargetRestoresNull(/*bCollectGarbage*/ false);
		});

		It("a reference whose object is collected is restored as null and stays null", [this]()
		{
			TestGarbageTargetRestoresNull(/*bCollectGarbage*/ true);
		});

		It("an unset option in sync stays unset while the client replays", [this]()
		{
			ClientReplays = 0;
			TestTrue(TEXT("every option was unset on the client after every frame"), HoldsWhileServerNudges([this]() { return OptionsUnset(ClientProbe); }));
			TestTrue(TEXT("the client rewound and replayed frames while the options were watched"), ClientReplays > 0);

#if WITH_CHAOS_VISUAL_DEBUGGER
			/** The capture a rewind restores from holds the options themselves, read here the way the visual debugger reads a capture. */
			for (const TCHAR* VarName : { TEXT("OptionalCount"), TEXT("OptionalArmed"), TEXT("OptionalRatio"), TEXT("OptionalMode"), TEXT("OptionalTarget"), TEXT("OptionalNested") })
			{
				TestEqual(FString::Printf(TEXT("the client's newest capture of the probe holds %s unset"), VarName), ReadCapturedVarText(VarName), FString(TEXT("false")));
			}
#endif // WITH_CHAOS_VISUAL_DEBUGGER
		});

		It("a set option in sync is captured and keeps its value while the client replays", [this]()
		{
			if (!SetOptionsOnServerAndFollow())
			{
				return;
			}

			const FPredictsVarTypesOptions Expected = ServerSetOptions();
			ClientReplays = 0;
			TestTrue(TEXT("every option kept the server's value, OptionalTarget the same object, on the client after every frame"), HoldsWhileServerNudges([this, &Expected]() { return ReadOptions(ClientProbe) == Expected; }));
			TestTrue(TEXT("the client rewound and replayed frames while the options were watched"), ClientReplays > 0);

#if WITH_CHAOS_VISUAL_DEBUGGER
			/** The capture a rewind restores from holds the options themselves, read here the way the visual debugger reads a capture. */
			const FString CapturedTarget = ReadCapturedVarText(TEXT("OptionalTarget"));
			TestEqual(TEXT("the client's newest capture of the probe holds OptionalCount's value"), ReadCapturedVarText(TEXT("OptionalCount")), FString(TEXT("option{7}")));
			TestEqual(TEXT("and OptionalArmed set to false, apart from unset"), ReadCapturedVarText(TEXT("OptionalArmed")), FString(TEXT("option{false}")));
			TestEqual(TEXT("and OptionalRatio's value"), ReadCapturedVarText(TEXT("OptionalRatio")), FString(TEXT("option{1.5}")));
			TestEqual(TEXT("and OptionalMode's enumerator"), ReadCapturedVarText(TEXT("OptionalMode")), FString(TEXT("option{Idle}")));
			TestEqual(TEXT("and OptionalNested's value inside both its options"), ReadCapturedVarText(TEXT("OptionalNested")), FString(TEXT("option{option{7}}")));
			const bool bCapturedSet = CapturedTarget.StartsWith(TEXT("option{")) && CapturedTarget.EndsWith(TEXT("}"));
			const FString CapturedObject = bCapturedSet ? CapturedTarget.Mid(7, CapturedTarget.Len() - 8) : FString();
			TestTrue(FString::Printf(TEXT("and OptionalTarget's object (read \"%s\", the object is %s)"), *CapturedTarget, *ClientOptionalTarget->GetName()),
				!CapturedObject.IsEmpty() && CapturedObject != TEXT("None") && ClientOptionalTarget->GetName().EndsWith(CapturedObject));
#endif // WITH_CHAOS_VISUAL_DEBUGGER
		});

		It("an option the server sets reaches the client and is what a correction restores", [this]()
		{
			/** The server's payload carries the set options themselves. */
			if (!SetOptionsOnServerAndFollow())
			{
				return;
			}

			/** A correction puts back the server state the client's var source holds. Had the source not taken the received options into it, undoing the client's own change would leave them unset. */
			const FPredictsVarTypesOptions Expected = ServerSetOptions();
			if (!ClientClearIsCorrectedTo(Expected))
			{
				return;
			}
			TestTrue(TEXT("every option kept the server's value, OptionalTarget the same object, on the client after every later frame"), HoldsWhileServerNudges([this, &Expected]() { return ReadOptions(ClientProbe) == Expected; }));
			TestTrue(TEXT("the server's OptionalCount is still set to its value"), ReadOptions(ServerProbe).Count == Expected.Count);
		});

		It("an option the server changes to another value reaches the client and is what a correction restores", [this]()
		{
			if (!SetOptionsOnServerAndFollow())
			{
				return;
			}

			/**
			 * One option per payload: the changed option is then the only var the client mispredicted, and it is set on both sides, so the client
			 * follows only when two set options of that kind compare by their values.
			 */
			const FPredictsVarTypesOptions Changed = ServerChangedOptions();
			FPredictsVarTypesOptions Expected = ServerSetOptions();
			Expected.Count = Changed.Count;
			if (!ChangeOptionOnServerAndFollow(TEXT("OptionalCount"), [](verse::predicts_var_types_probe& Probe) { Probe.ChangeOptionalCountOnServer(verse::FExecutionContext::GetActiveContext()); }, Expected))
			{
				return;
			}
			Expected.Armed = Changed.Armed;
			if (!ChangeOptionOnServerAndFollow(TEXT("OptionalArmed"), [](verse::predicts_var_types_probe& Probe) { Probe.ChangeOptionalArmedOnServer(verse::FExecutionContext::GetActiveContext()); }, Expected))
			{
				return;
			}
			Expected.Ratio = Changed.Ratio;
			if (!ChangeOptionOnServerAndFollow(TEXT("OptionalRatio"), [](verse::predicts_var_types_probe& Probe) { Probe.ChangeOptionalRatioOnServer(verse::FExecutionContext::GetActiveContext()); }, Expected))
			{
				return;
			}
			Expected.Mode = Changed.Mode;
			if (!ChangeOptionOnServerAndFollow(TEXT("OptionalMode"), [](verse::predicts_var_types_probe& Probe) { Probe.ChangeOptionalModeOnServer(verse::FExecutionContext::GetActiveContext()); }, Expected))
			{
				return;
			}
			Expected.Target = Changed.Target;
			if (!ChangeOptionOnServerAndFollow(TEXT("OptionalTarget"), [](verse::predicts_var_types_probe& Probe) { Probe.ChangeOptionalTargetOnServer(verse::FExecutionContext::GetActiveContext()); }, Expected))
			{
				return;
			}
			Expected.Nested = Changed.Nested;
			if (!ChangeOptionOnServerAndFollow(TEXT("OptionalNested"), [](verse::predicts_var_types_probe& Probe) { Probe.ChangeOptionalNestedOnServer(verse::FExecutionContext::GetActiveContext()); }, Expected))
			{
				return;
			}

			/** The option inside OptionalNested goes unset while the one around it stays set, which is not the var going unset: the correction below has to put back exactly that. */
			Expected.Nested = FPredictsVarTypesOptions::MakeNested(TOptional<int64>());
			if (!ChangeOptionOnServerAndFollow(TEXT("OptionalNested"), [](verse::predicts_var_types_probe& Probe) { Probe.UnsetOptionalNestedInnerOnServer(verse::FExecutionContext::GetActiveContext()); }, Expected))
			{
				return;
			}

			/** A correction puts back the server state the client's var source holds. Had the source not taken the changed options into it, undoing the client's own change would bring back the values the server first set. */
			if (!ClientClearIsCorrectedTo(Expected))
			{
				return;
			}
			TestTrue(TEXT("every option kept the value the server changed it to on the client after every later frame"), HoldsWhileServerNudges([this, &Expected]() { return ReadOptions(ClientProbe) == Expected; }));
		});

		It("an option the server unsets reaches the client and is what a correction restores", [this]()
		{
			if (!SetOptionsOnServerAndFollow())
			{
				return;
			}

			/** The server's payload carries the unset options themselves. */
			CallOn(Fixture.ServerContext.World, [this]() { ServerProbe->ClearOptionsOnServer(verse::FExecutionContext::GetActiveContext()); });
			const bool bFollowed = Fixture.TickUntil([this]() { return OptionsUnset(ClientProbe); }, MaxCorrectionTicks);
			if (!TestTrue(FString::Printf(TEXT("the client's options are unset within %d frames of the server unsetting them"), MaxCorrectionTicks), bFollowed))
			{
				return;
			}

			/** A correction puts back the server state the client's var source holds. Had the source not taken the received options into it, undoing the client's own change would bring back the values the server first set. */
			if (!ClientSetIsCorrectedToUnset())
			{
				return;
			}
			TestTrue(TEXT("every option stayed unset on the client after every later frame"), HoldsWhileServerNudges([this]() { return OptionsUnset(ClientProbe); }));
			TestTrue(TEXT("the server's options are unset"), OptionsUnset(ServerProbe));
		});

		It("an option only the client sets goes back to unset", [this]()
		{
			/** The server's payload carries the cleared flag alone; the unset options come back from the server state the client's var source holds. */
			ClientSetIsCorrectedToUnset();
			TestTrue(TEXT("the server's options never changed"), OptionsUnset(ServerProbe));
		});

		It("a set option whose object is garbage is restored unset and stays unset", [this]()
		{
			TestGarbageOptionRestoresUnset(/*bCollectGarbage*/ false);
		});

		It("a set option whose object is collected is restored unset and stays unset", [this]()
		{
			TestGarbageOptionRestoresUnset(/*bCollectGarbage*/ true);
		});
	});
}

} // namespace CadenceSceneGraphTests

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
