// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Blueprint/ScriptExceptionCapture.h"
#include "EditApi/NiagaraEditApiCompilation.h"
#include "EditApi/NiagaraEditApiEmitters.h"
#include "EditApi/NiagaraEditApiLightweight.h"
#include "IPythonScriptPlugin.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "Misc/ScopeExit.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraEmitterFactoryNew.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraPlatformSet.h"
#include "NiagaraSystem.h"
#include "ScopedTransaction.h"
#include "Templates/UniquePtr.h"
#include "Tests/NiagaraEditorTestUtilities.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

BEGIN_DEFINE_SPEC(FNiagaraEditApiEmittersSpec, "Niagara.Editor.EditApi.Emitters", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TUniquePtr<FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer> Transactions;
	TStrongObjectPtr<UNiagaraEditApiEmitters> Api;

	/** Script errors Call raised, which Python turns into exceptions. */
	FString CaptureScriptErrors(TFunction<void()>&& Call)
	{
		// The capture claims the error but ThrowScriptException still logs it, and these errors are expected.
		LOG_SCOPE_VERBOSITY_OVERRIDE(LogScript, ELogVerbosity::Error);
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(Call));
		return Capture.GetCapturedMessage();
	}

	void TestRaised(const TCHAR* What, TFunction<void()>&& Call, const FString& Needle)
	{
		const FString Error = CaptureScriptErrors(MoveTemp(Call));
		TestTrue(FString::Printf(TEXT("%s raises mentioning '%s': %s"), What, *Needle, *Error), !Error.IsEmpty() && Error.Contains(Needle));
	}

	void TestNotRaised(const TCHAR* What, TFunction<void()>&& Call)
	{
		const FString Error = CaptureScriptErrors(MoveTemp(Call));
		TestTrue(FString::Printf(TEXT("%s raises nothing: %s"), What, *Error), Error.IsEmpty());
	}

	/** A system holding one instance of an empty standard emitter. */
	TStrongObjectPtr<UNiagaraSystem> MakeSystem()
	{
		TStrongObjectPtr<UNiagaraEmitter> Source(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
		return TStrongObjectPtr<UNiagaraSystem>(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Source.Get()));
	}
END_DEFINE_SPEC(FNiagaraEditApiEmittersSpec)

void FNiagaraEditApiEmittersSpec::Define()
{
	BeforeEach([this]()
	{
		Transactions = MakeUnique<FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer>();
		Api.Reset(NewObject<UNiagaraEditApiEmitters>());
	});

	AfterEach([this]()
	{
		Api.Reset();
		Transactions.Reset();
	});

	It("keeps settings pinned across version relocation, independent edits and deletion", [this]()
	{
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NiagaraEditApiEmitters_%s"), *FGuid::NewGuid().ToString()));
		TStrongObjectPtr<UNiagaraEmitter> Asset(NewObject<UNiagaraEmitter>(Package, TEXT("Emitter"), RF_Public | RF_Transactional));
		UNiagaraEmitterFactoryNew::InitializeEmitter(Asset.Get(), false);
		Asset->EnableVersioning();
		const FGuid First = Asset->GetExposedVersion().VersionGuid;
		const FGuid Second = Asset->AddNewVersion(2, 1);
		const TArray<FNiagaraApiEmitterVersion> Versions = Api->GetVersions(Asset.Get());
		if (!TestEqual(TEXT("Both versions listed"), Versions.Num(), 2))
		{
			return;
		}

		TestEqual(TEXT("Lowest version listed first"), Versions[0].Id.GetGuid(), First);
		TestTrue(TEXT("First version is the exposed version"), Versions[0].bExposed);
		const FNiagaraApiEmitterVersion& Record = Versions[1];
		TestTrue(TEXT("Second record carries its displayed numbers"), Record.MajorVersion == 2 && Record.MinorVersion == 1);
		TestFalse(TEXT("Second version is not the exposed version"), Record.bExposed);
		TestEqual(TEXT("Version record identifies the native version"), Record.Id.GetGuid(), Second);
		TStrongObjectPtr<UNiagaraEmitterVersionSettings> Settings(Api->GetAssetVersionSettings(Asset.Get(), Record.Id));
		if (!TestNotNull(TEXT("Selected hidden version"), Settings.Get()))
		{
			return;
		}

		Asset->AddNewVersion(2, 2);
		FVersionedNiagaraEmitterData* Selected = Asset->GetEmitterData(Second);
		const bool bOtherLocalSpace = Asset->GetEmitterData(First)->bLocalSpace;
		Selected->bLocalSpace = !bOtherLocalSpace;
		TestEqual(TEXT("Reads independent edits after relocation"), Settings->GetLocalSpace(), !bOtherLocalSpace);
		Settings->SetDeterminismMode(ENiagaraDeterminismMode::Fixed);
		Settings->SetRandomSeed(937);
		TestEqual(TEXT("Native version contains the authored seed"), Selected->RandomSeed, 937);
		TestNotEqual(TEXT("Exposed version retains its own seed"), Asset->GetEmitterData(First)->RandomSeed, 937);
		Asset->DeleteVersion(Second);
		TestRaised(TEXT("Writing a deleted version"), [&Settings]() { Settings->SetRandomSeed(123); }, TEXT("stale"));
		TestRaised(TEXT("Reading a deleted version"), [&Settings]() { Settings->GetRandomSeed(); }, TEXT("stale"));
		TestNotEqual(TEXT("A stale write cannot reach the exposed version"), Asset->GetEmitterData(First)->RandomSeed, 123);
		TestRaised(TEXT("Reacquiring a deleted version"), [this, &Asset, &Record]() { Api->GetAssetVersionSettings(Asset.Get(), Record.Id); }, TEXT("has no version"));
	});

	It("selects and edits an exact emitter version from Python", [this]()
	{
		IPythonScriptPlugin* Python = IPythonScriptPlugin::Get();
		if (!Python || !Python->IsPythonAvailable())
		{
			AddInfo(TEXT("Python is unavailable in this editor."));
			return;
		}

		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NiagaraEditApiEmitters_%s"), *FGuid::NewGuid().ToString()));
		TStrongObjectPtr<UNiagaraEmitter> Asset(NewObject<UNiagaraEmitter>(Package, TEXT("Emitter"), RF_Public | RF_Transactional));
		UNiagaraEmitterFactoryNew::InitializeEmitter(Asset.Get(), false);
		Asset->EnableVersioning();
		const FGuid Exposed = Asset->GetExposedVersion().VersionGuid;
		const FGuid Hidden = Asset->AddNewVersion(2, 1);
		const int32 OriginalSeed = Asset->GetEmitterData(Exposed)->RandomSeed;
		const int32 NewSeed = OriginalSeed ^ 1;
		FPythonCommandEx Command;
		Command.ExecutionMode = EPythonCommandExecutionMode::ExecuteFile;
		Command.FileExecutionScope = EPythonFileExecutionScope::Private;
		Command.Command = FString::Printf(TEXT(
			"import unreal\n"
			"emitter = unreal.find_object(None, '%s')\n"
			"api = unreal.get_editor_subsystem(unreal.NiagaraEditApiSubsystem).emitters\n"
			"version = next(v for v in api.get_versions(emitter) if (v.major_version, v.minor_version) == (2, 1))\n"
			"settings = api.get_asset_version_settings(emitter, version.id)\n"
			"settings.set_determinism_mode(unreal.NiagaraDeterminismMode.FIXED)\n"
			"settings.set_random_seed(%d)\n"), *Asset->GetPathName(), NewSeed);
		if (!TestTrue(TEXT("Python selected version 2.1"), Python->ExecPythonCommandEx(Command)))
		{
			AddError(Command.CommandResult);
			return;
		}

		TestEqual(TEXT("Python edited the selected version"), Asset->GetEmitterData(Hidden)->RandomSeed, NewSeed);
		TestEqual(TEXT("Exposed version retained its seed"), Asset->GetEmitterData(Exposed)->RandomSeed, OriginalSeed);
	});

	It("refuses a lightweight emitter by name", [this]()
	{
		TStrongObjectPtr<UNiagaraSystem> System = MakeSystem();
		const FNiagaraEmitterHandle Lightweight = GetMutableDefault<UNiagaraEditApiLightweight>()->AddLightweightEmitter(System.Get());
		TestRaised(TEXT("Settings of a lightweight emitter"), [this, &System, &Lightweight]() { Api->GetVersionSettings(System.Get(), Lightweight); }, TEXT("lightweight"));
		System->KillAllActiveCompilations();
	});

	It("enables, adds, exposes and deletes versions of an emitter asset, raising why it refuses", [this]()
	{
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NiagaraEditApiEmitters_%s"), *FGuid::NewGuid().ToString()));
		TStrongObjectPtr<UNiagaraEmitter> Asset(NewObject<UNiagaraEmitter>(Package, TEXT("Emitter"), RF_Public | RF_Transactional));
		UNiagaraEmitterFactoryNew::InitializeEmitter(Asset.Get(), false);
		UNiagaraEmitter* Emitter = Asset.Get();
		TestRaised(TEXT("A null emitter"), [this]() { Api->EnableVersioning(nullptr); }, TEXT("standalone Niagara emitter asset"));
		TestRaised(TEXT("Adding a version before versioning is on"), [this, Emitter]() { Api->AddVersion(Emitter, 2, 0); }, TEXT("does not have versioning enabled"));
		TestNotRaised(TEXT("Enabling versioning"), [this, Emitter]() { Api->EnableVersioning(Emitter); });
		TestRaised(TEXT("Enabling versioning again"), [this, Emitter]() { Api->EnableVersioning(Emitter); }, TEXT("already has versioning enabled"));
		const FNiagaraApiEmitterVersionId First(Emitter->GetExposedVersion().VersionGuid);
		TestRaised(TEXT("Adding 1.0"), [this, Emitter]() { Api->AddVersion(Emitter, 1, 0); }, TEXT("is not a version to add"));
		FNiagaraApiEmitterVersionId Second;
		TestNotRaised(TEXT("Adding 2.0"), [this, Emitter, &Second]() { Second = Api->AddVersion(Emitter, 2, 0); });
		TestTrue(TEXT("Adding 2.0 returns its id"), Second.GetGuid().IsValid() && Emitter->GetEmitterData(Second.GetGuid()) != nullptr);
		TestEqual(TEXT("Adding a version keeps the exposed one"), Emitter->GetExposedVersion().VersionGuid, First.GetGuid());
		TestRaised(TEXT("Adding 2.0 again"), [this, Emitter]() { Api->AddVersion(Emitter, 2, 0); }, TEXT("already has version"));
		TestRaised(TEXT("Exposing the exposed version"), [this, Emitter, &First]() { Api->ExposeVersion(Emitter, First); }, TEXT("already the exposed one"));
		TestRaised(TEXT("Exposing an unknown version"), [this, Emitter]() { Api->ExposeVersion(Emitter, FNiagaraApiEmitterVersionId(FGuid::NewGuid())); }, TEXT("has no version"));
		TestNotRaised(TEXT("Exposing 2.0"), [this, Emitter, &Second]() { Api->ExposeVersion(Emitter, Second); });
		TestEqual(TEXT("2.0 is exposed"), Emitter->GetExposedVersion().VersionGuid, Second.GetGuid());
		TestRaised(TEXT("Deleting the exposed version"), [this, Emitter, &Second]() { Api->DeleteVersion(Emitter, Second); }, TEXT("cannot be deleted"));
		TestRaised(TEXT("Deleting 1.0"), [this, Emitter, &First]() { Api->DeleteVersion(Emitter, First); }, TEXT("cannot be deleted"));
		TestNotRaised(TEXT("Exposing 1.0"), [this, Emitter, &First]() { Api->ExposeVersion(Emitter, First); });
		TestNotRaised(TEXT("Deleting 2.0"), [this, Emitter, &Second]() { Api->DeleteVersion(Emitter, Second); });
		TestEqual(TEXT("Only 1.0 remains"), Api->GetVersions(Emitter).Num(), 1);
	});

	It("sets and removes an emitter asset's parent, raising why it refuses", [this]()
	{
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NiagaraEditApiEmitters_%s"), *FGuid::NewGuid().ToString()));
		TStrongObjectPtr<UNiagaraEmitter> ChildAsset(NewObject<UNiagaraEmitter>(Package, TEXT("Child"), RF_Public | RF_Transactional));
		TStrongObjectPtr<UNiagaraEmitter> ParentAsset(NewObject<UNiagaraEmitter>(Package, TEXT("Parent"), RF_Public | RF_Transactional));
		UNiagaraEmitterFactoryNew::InitializeEmitter(ChildAsset.Get(), false);
		UNiagaraEmitterFactoryNew::InitializeEmitter(ParentAsset.Get(), false);
		UNiagaraEmitter* Child = ChildAsset.Get();
		UNiagaraEmitter* Parent = ParentAsset.Get();
		const FNiagaraApiEmitterVersionId ChildVersion(Child->GetExposedVersion().VersionGuid);
		const FNiagaraApiEmitterVersionId ParentVersion(Parent->GetExposedVersion().VersionGuid);
		const FNiagaraApiEmitterVersionId Unset;
		TestRaised(TEXT("Removing a parent it lacks"), [this, Child, &ChildVersion]() { Api->RemoveParent(Child, ChildVersion); }, TEXT("does not inherit"));
		TestRaised(TEXT("An unknown version"), [this, Child, Parent, &Unset]() { Api->SetParent(Child, FNiagaraApiEmitterVersionId(FGuid::NewGuid()), Parent, Unset); }, TEXT("has no version"));
		TestRaised(TEXT("A null parent"), [this, Child, &ChildVersion, &Unset]() { Api->SetParent(Child, ChildVersion, nullptr, Unset); }, TEXT("emitter asset to inherit from"));
		TestRaised(TEXT("Inheriting from itself"), [this, Child, &ChildVersion, &Unset]() { Api->SetParent(Child, ChildVersion, Child, Unset); }, TEXT("cannot inherit from itself"));
		TestNotRaised(TEXT("Inheriting from the parent's exposed version"), [this, Child, Parent, &ChildVersion, &Unset]() { Api->SetParent(Child, ChildVersion, Parent, Unset); });
		const FVersionedNiagaraEmitter Inherited = Child->GetEmitterData(ChildVersion.GetGuid())->GetParent();
		TestTrue(TEXT("The child inherits from the parent's exposed version"), Inherited.Emitter == Parent && Inherited.Version == ParentVersion.GetGuid());
		TestRaised(TEXT("A parent inheriting from its child"), [this, Child, Parent, &ChildVersion, &ParentVersion]() { Api->SetParent(Parent, ParentVersion, Child, ChildVersion); }, TEXT("cannot inherit from itself"));
		TestNotRaised(TEXT("Removing the parent"), [this, Child, &ChildVersion]() { Api->RemoveParent(Child, ChildVersion); });
		TestNull(TEXT("The child no longer inherits"), Child->GetEmitterData(ChildVersion.GetGuid())->GetParent().Emitter.Get());
	});

	It("validates dependencies, updates execution order and goes stale when its handle is rebound", [this]()
	{
		TStrongObjectPtr<UNiagaraEmitter> Source(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
		TStrongObjectPtr<UNiagaraSystem> System(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Source.Get()));
		FNiagaraEditorUtilities::AddEmitterToSystem(*System, *Source, Source->GetExposedVersion().VersionGuid);
		const FNiagaraEmitterHandle Producer = System->GetEmitterHandle(1);
		const UNiagaraEditApiCompilation* Compilation = GetDefault<UNiagaraEditApiCompilation>();
		TestEqual(TEXT("Both emitters compiled before editing"), Compilation->Compile(System.Get()).Status, ENiagaraEditApiCompileStatus::UpToDate);
		FNiagaraEmitterHandle& Consumer = System->GetEmitterHandle(0);
		const FVersionedNiagaraEmitter Original = Consumer.GetInstance();
		TStrongObjectPtr<UNiagaraEmitterVersionSettings> Settings(Api->GetVersionSettings(System.Get(), Consumer));
		if (!TestNotNull(TEXT("Consumer settings"), Settings.Get()))
		{
			return;
		}

		FNiagaraDataInterfaceEmitterBinding Unknown;
		Unknown.EmitterName = TEXT("NoSuchEmitter");
		TestRaised(TEXT("A dependency on an emitter the system lacks"), [&Settings, &Unknown]() { Settings->SetEmitterDependencies({ Unknown }); }, TEXT("NoSuchEmitter"));
		TestEqual(TEXT("Refused dependency is not stored"), Settings->GetEmitterDependencies().Num(), 0);
		FNiagaraDataInterfaceEmitterBinding Dependency;
		Dependency.EmitterName = Producer.GetName();
		Settings->SetEmitterDependencies({ Dependency });
		const TConstArrayView<FNiagaraEmitterExecutionIndex> Order = System->GetEmitterExecutionOrder();
		if (TestEqual(TEXT("Both emitters scheduled"), Order.Num(), 2))
		{
			TestEqual(TEXT("Producer runs before the consumer"), Order[0].EmitterIndex, 1);
		}

		Settings->SetLocalSpace(!Settings->GetLocalSpace());
		System->WaitForCompilationComplete();
		const TConstArrayView<FNiagaraEmitterExecutionIndex> CompiledOrder = System->GetEmitterExecutionOrder();
		if (TestEqual(TEXT("Both emitters scheduled after the edits compile"), CompiledOrder.Num(), 2))
		{
			TestEqual(TEXT("Compiled system runs the producer first"), CompiledOrder[0].EmitterIndex, 1);
		}

		TestEqual(TEXT("Edits compile both emitters"), Compilation->GetCompileState(System.Get()).Status, ENiagaraEditApiCompileStatus::UpToDate);
		Consumer.SetInstance(Producer.GetInstance());
		const bool bReplacementState = Producer.GetEmitterData()->bLocalSpace;
		TestRaised(TEXT("Writing through a rebound handle"), [&Settings, bReplacementState]() { Settings->SetLocalSpace(!bReplacementState); }, TEXT("stale"));
		TestEqual(TEXT("Matching handle id cannot redirect old settings"), Producer.GetEmitterData()->bLocalSpace, bReplacementState);
		Consumer.SetInstance(Original);
		System->KillAllActiveCompilations();
	});

	It("rechecks the seed condition after owner modification listeners run", [this]()
	{
		TStrongObjectPtr<UNiagaraSystem> System = MakeSystem();
		const FNiagaraEmitterHandle& Handle = System->GetEmitterHandles()[0];
		const FVersionedNiagaraEmitter Target = Handle.GetInstance();
		TStrongObjectPtr<UNiagaraEmitterVersionSettings> Settings(Api->GetVersionSettings(System.Get(), Handle));
		Target.GetEmitterData()->DeterminismMode = ENiagaraDeterminismMode::Unique;
		const int32 Seed = Settings->GetRandomSeed();
		// The fixture and the edit run in one frame. Allow the edit's Modify broadcast after setup.
		FCoreUObjectDelegates::ObjectsModifiedThisFrame.Remove(Target.Emitter);
		const FDelegateHandle Listener = FCoreUObjectDelegates::OnObjectModified.AddLambda([Target] AUTORTFM_ENABLE (UObject* Object)
		{
			if (Object == Target.Emitter)
			{
				Target.GetEmitterData()->DeterminismMode = ENiagaraDeterminismMode::Disabled;
			}
		});
		const FGuid ChangeId = Target.Emitter->GetChangeId();
		int32 Notifications = 0;
		const FDelegateHandle Changed = Target.Emitter->OnPropertiesChanged().AddLambda([&Notifications]() { ++Notifications; });
		TestRaised(TEXT("A seed whose determinism a listener disabled"), [&Settings, Seed]() { Settings->SetRandomSeed(Seed ^ 1); }, TEXT("determinism"));
		Target.Emitter->OnPropertiesChanged().Remove(Changed);
		FCoreUObjectDelegates::OnObjectModified.Remove(Listener);
		TestEqual(TEXT("Rejected write does not broadcast a change"), Notifications, 0);
		TestEqual(TEXT("Rejected write preserves change ID"), Target.Emitter->GetChangeId(), ChangeId);
		TestEqual(TEXT("Listener disabled determinism before the write"), Settings->GetDeterminismMode(), ENiagaraDeterminismMode::Disabled);
		TestEqual(TEXT("Seed write was rejected"), Settings->GetRandomSeed(), Seed);
		Transactions->Undo();
		TestEqual(TEXT("The listener's own edit remains undoable"), Settings->GetDeterminismMode(), ENiagaraDeterminismMode::Unique);
		System->KillAllActiveCompilations();
	});

	It("raises for values the current settings do not allow and leaves them unchanged", [this]()
	{
		TStrongObjectPtr<UNiagaraSystem> System = MakeSystem();
		TStrongObjectPtr<UNiagaraEmitterVersionSettings> Settings(Api->GetVersionSettings(System.Get(), System->GetEmitterHandles()[0]));
		Settings->SetAllocationMode(EParticleAllocationMode::ManualEstimate);
		Settings->SetPreAllocationCount(75);
		TestRaised(TEXT("A negative pre-allocation"), [&Settings]() { Settings->SetPreAllocationCount(-1); }, TEXT("non-negative"));
		TestEqual(TEXT("Refused pre-allocation is not stored"), Settings->GetPreAllocationCount(), 75);
		Settings->SetSimTarget(ENiagaraSimTarget::CPUSim);
		TestRaised(TEXT("A GPU spawn limit on a CPU emitter"), [&Settings]() { Settings->SetMaxGPUParticlesSpawnPerFrame(8); }, TEXT("GPU"));
		Settings->SetCalculateBoundsMode(ENiagaraEmitterCalculateBoundMode::Dynamic);
		TestRaised(TEXT("Fixed bounds in dynamic bounds mode"), [&Settings]() { Settings->SetFixedBounds(FBox(FVector(-1.0), FVector(1.0))); }, TEXT("fixed bounds mode"));
		Settings->SetCalculateBoundsMode(ENiagaraEmitterCalculateBoundMode::Fixed);
		TestRaised(TEXT("An inverted box"), [&Settings]() { Settings->SetFixedBounds(FBox(FVector(1.0), FVector(-1.0))); }, TEXT("ordered"));
		TestNotRaised(TEXT("An ordered box in fixed bounds mode"), [&Settings]() { Settings->SetFixedBounds(FBox(FVector(-2.0), FVector(2.0))); });
		TestEqual(TEXT("Accepted box is stored"), Settings->GetFixedBounds().Max.X, 2.0);
		System->KillAllActiveCompilations();
	});

	It("reevaluates a cached platform selection after whole-value replacement", [this]()
	{
		TStrongObjectPtr<UNiagaraSystem> System = MakeSystem();
		const FNiagaraEmitterHandle& Handle = System->GetEmitterHandles()[0];
		TStrongObjectPtr<UNiagaraEmitterVersionSettings> Settings(Api->GetVersionSettings(System.Get(), Handle));
		// Every platform set shares one dirty frame, so each replacement caches its result in a frame after the last dirty one.
		// Only the setting's own change notification can then make the copied cache stale.
		TGuardValue<uint32> FrameGuard(GFrameNumber, GFrameNumber);
		auto MakeReplacementWithStaleCache = [this]()
		{
			GFrameNumber = FMath::Max(GFrameNumber, FNiagaraPlatformSet::GetLastDirtiedFrame()) + 1;
			FNiagaraPlatformSet Replacement;
			TestTrue(TEXT("All quality levels enabled before editing the mask"), Replacement.IsActive());
			Replacement.QualityLevelMask = 0;
			TestTrue(TEXT("Mask edit alone keeps the cached result"), Replacement.IsActive());
			return Replacement;
		};
		Settings->SetPlatforms(MakeReplacementWithStaleCache());
		TestFalse(TEXT("Emitter reevaluates the replacement mask"), Handle.GetEmitterData()->Platforms.IsActive());
		FNiagaraEmitterScalabilityOverrides Overrides;
		Overrides.Overrides.AddDefaulted_GetRef().Platforms = MakeReplacementWithStaleCache();
		Settings->SetScalabilityOverrides(Overrides);
		const TArray<FNiagaraEmitterScalabilityOverride>& Applied = Handle.GetEmitterData()->ScalabilityOverrides.Overrides;
		if (TestEqual(TEXT("Override installed"), Applied.Num(), 1))
		{
			TestFalse(TEXT("Override reevaluates the replacement mask"), Applied[0].Platforms.IsActive());
		}

		System->KillAllActiveCompilations();
	});

	It("undoes sets made inside one transaction in one step", [this]()
	{
		TStrongObjectPtr<UNiagaraSystem> System = MakeSystem();
		TStrongObjectPtr<UNiagaraEmitterVersionSettings> Settings(Api->GetVersionSettings(System.Get(), System->GetEmitterHandles()[0]));
		Settings->SetDeterminismMode(ENiagaraDeterminismMode::Disabled);
		const int32 Seed = Settings->GetRandomSeed();
		const bool bLocalSpace = Settings->GetLocalSpace();
		{
			const FScopedTransaction Transaction(INVTEXT("Edit several emitter settings"));
			Settings->SetDeterminismMode(ENiagaraDeterminismMode::Unique);
			Settings->SetRandomSeed(Seed ^ 1);
			Settings->SetLocalSpace(!bLocalSpace);
		}

		TestEqual(TEXT("Seed written"), Settings->GetRandomSeed(), Seed ^ 1);
		Transactions->Undo();
		TestEqual(TEXT("Undo restores determinism"), Settings->GetDeterminismMode(), ENiagaraDeterminismMode::Disabled);
		TestEqual(TEXT("Undo restores seed"), Settings->GetRandomSeed(), Seed);
		TestEqual(TEXT("Undo restores local space"), Settings->GetLocalSpace(), bLocalSpace);
		System->KillAllActiveCompilations();
	});

	It("notifies the native emitter once and restores the spawn script on undo and redo", [this]()
	{
		TStrongObjectPtr<UNiagaraSystem> System = MakeSystem();
		const FNiagaraEmitterHandle& Handle = System->GetEmitterHandles()[0];
		const FVersionedNiagaraEmitter Target = Handle.GetInstance();
		TStrongObjectPtr<UNiagaraEmitterVersionSettings> Settings(Api->GetVersionSettings(System.Get(), Handle));
		TStrongObjectPtr<UNiagaraEmitterVersionSettings> OtherSettings(Api->GetVersionSettings(System.Get(), Handle));
		if (!TestNotNull(TEXT("Selected instance"), Settings.Get()))
		{
			return;
		}

		FVersionedNiagaraEmitterData* Data = Target.GetEmitterData();
		const ENiagaraInterpolatedSpawnMode Initial = Data->InterpolatedSpawnMode;
		const ENiagaraScriptUsage InitialUsage = Data->SpawnScriptProps.Script->GetUsage();
		const ENiagaraInterpolatedSpawnMode Desired = Initial == ENiagaraInterpolatedSpawnMode::NoInterpolation ? ENiagaraInterpolatedSpawnMode::Interpolation : ENiagaraInterpolatedSpawnMode::NoInterpolation;
		const ENiagaraScriptUsage ExpectedUsage = Desired == ENiagaraInterpolatedSpawnMode::NoInterpolation ? ENiagaraScriptUsage::ParticleSpawnScript : ENiagaraScriptUsage::ParticleSpawnScriptInterpolated;
		int32 Notifications = 0;
		ENiagaraScriptUsage ObservedUsage = InitialUsage;
		const FDelegateHandle Listener = Target.Emitter->OnPropertiesChanged().AddLambda([&Notifications, &ObservedUsage, Target]()
		{
			++Notifications;
			ObservedUsage = Target.GetEmitterData()->SpawnScriptProps.Script->GetUsage();
		});
		ON_SCOPE_EXIT
		{
			Target.Emitter->OnPropertiesChanged().Remove(Listener);
			System->KillAllActiveCompilations();
		};
		Settings->SetInterpolatedSpawnMode(Desired);
		TestEqual(TEXT("Other settings of the same version read the edit"), OtherSettings->GetInterpolatedSpawnMode(), Desired);
		TestEqual(TEXT("Emitter broadcasts the mutation once"), Notifications, 1);
		TestEqual(TEXT("Listener sees the updated script usage"), ObservedUsage, ExpectedUsage);
		const int32 TransactionCount = Transactions->GetQueueLength();
		Settings->SetInterpolatedSpawnMode(Desired);
		TestEqual(TEXT("Identical write produces no notification"), Notifications, 1);
		TestEqual(TEXT("Identical write produces no transaction"), Transactions->GetQueueLength(), TransactionCount);
		Transactions->Undo();
		TestEqual(TEXT("Settings follow undo"), Settings->GetInterpolatedSpawnMode(), Initial);
		TestEqual(TEXT("Undo restores the script usage"), Target.GetEmitterData()->SpawnScriptProps.Script->GetUsage(), InitialUsage);
		Transactions->Redo();
		TestEqual(TEXT("Settings follow redo"), Settings->GetInterpolatedSpawnMode(), Desired);
		TestEqual(TEXT("Redo restores the script usage"), Target.GetEmitterData()->SpawnScriptProps.Script->GetUsage(), ExpectedUsage);
	});
}

#endif
