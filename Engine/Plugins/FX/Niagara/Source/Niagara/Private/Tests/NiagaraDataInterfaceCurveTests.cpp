// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Async/Async.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformProperties.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "NiagaraDataInterfaceCurve.h"
#include "NiagaraDataInterfaceCurveTestTypes.h"
#include "NiagaraTestVMFunctionContext.h"
#include "Serialization/ArchiveObjectCrc32.h"
#include "Serialization/ArchiveSavePackageData.h"
#include "Serialization/ObjectWriter.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/ArchiveCookContext.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/PropertyAccessUtil.h"
#include "UObject/StrongObjectPtr.h"

#include <atomic>

namespace NiagaraDataInterfaceCurveBaseImpl
{
	bool& GetCookLockingForTestsOnThisThread();
}

namespace NiagaraDataInterfaceCurveTestsLocal
{
	using UE::Niagara::Test::FTestVMFunctionContext;

	/** How long the archetype race runs; a failing build usually diverges within a few hundred saves. */
	constexpr double ArchetypeRaceSeconds = 2.0;

	/** Serializes Object as a cook save for TargetPlatform does, which strips the curve keys and rebuilds the lookup table. */
	TArray<uint8> CookSave(UObject& Object, const ITargetPlatform& TargetPlatform)
	{
		UPackage* Package = Object.GetPackage();
		FObjectSaveContextData SaveContextData(Package, &TargetPlatform, TEXT(""), SAVE_None);
		FObjectSavePackageSerializeContext SerializeContext(SaveContextData);
		FArchiveCookContext CookContext(Package, UE::Cook::ECookType::ByTheBook, UE::Cook::ECookingDLC::No, &TargetPlatform, nullptr);
		FArchiveSavePackageData SavePackageData(SerializeContext, &TargetPlatform, &CookContext);

		TArray<uint8> Bytes;
		FObjectWriter Writer(Bytes);
		Writer.SetSavePackageData(&SavePackageData);
		Writer.SetFilterEditorOnly(true);
		Object.Serialize(Writer);
		return Bytes;
	}

	/** A registered target that cooks without editor data, the host's game target when it has one; null if none is registered. */
	const ITargetPlatform* FindCookedGamePlatform()
	{
		ITargetPlatformManagerModule* PlatformManager = GetTargetPlatformManager();
		if (PlatformManager == nullptr)
		{
			return nullptr;
		}

		auto IsCookedGamePlatform = [](const ITargetPlatform* TargetPlatform)
		{
			return TargetPlatform != nullptr && TargetPlatform->RequiresCookedData() && !TargetPlatform->HasEditorOnlyData();
		};

		if (const ITargetPlatform* HostPlatform = PlatformManager->FindTargetPlatform(FName(FPlatformProperties::IniPlatformName())); IsCookedGamePlatform(HostPlatform))
		{
			return HostPlatform;
		}
		for (const ITargetPlatform* TargetPlatform : PlatformManager->GetTargetPlatforms())
		{
			if (IsCookedGamePlatform(TargetPlatform))
			{
				return TargetPlatform;
			}
		}
		return nullptr;
	}

	/** A linear curve from 1 at time 0 to 3 at time 1, so it reads 2 at time 0.5. */
	FRichCurve MakeLinearCurve()
	{
		FRichCurve Curve;
		Curve.SetKeyInterpMode(Curve.AddKey(0.0f, 1.0f), RCIM_Linear);
		Curve.SetKeyInterpMode(Curve.AddKey(1.0f, 3.0f), RCIM_Linear);
		return Curve;
	}

	/** Samples the curve at X through its bound VM function, as a compiled script would. */
	float SampleWithVM(UNiagaraDataInterfaceCurve& DataInterface, float X)
	{
		FVMExternalFunctionBindingInfo BindingInfo;
		BindingInfo.Name = DataInterface.GetCurveSampleFunctionName();
		BindingInfo.InputParamLocations.Init(true, 1);
		BindingInfo.NumOutputs = 1;
		FVMExternalFunction Function;
		DataInterface.GetVMExternalFunction(BindingInfo, nullptr, Function);

		FTestVMFunctionContext Context(1);
		Context.AddConstantInput<float>(X);
		const int32 Output = Context.AddOutput();
		return Context.Execute(Function) ? Context.GetOutput<float>(Output, 0) : -1.0f;
	}
}

/**
 * Curve data interfaces sample a lookup table built from their keys, so every edit to the keys or the table settings must rebuild it.
 * Catches a curve whose keys read back correctly while the simulation samples a stale table, as when Python or a toolset writes the curve.
 */
BEGIN_DEFINE_SPEC(FNiagaraDataInterfaceCurveSpec, "Niagara.Runtime.DataInterfaces.Curve",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraDataInterfaceCurve> DataInterface;
END_DEFINE_SPEC(FNiagaraDataInterfaceCurveSpec)

void FNiagaraDataInterfaceCurveSpec::Define()
{
	using namespace NiagaraDataInterfaceCurveTestsLocal;

	BeforeEach([this]()
	{
		DataInterface.Reset(NewObject<UNiagaraDataInterfaceCurve>(GetTransientPackage(), NAME_None, RF_Transient));
		// Keep the full table so fx.Niagara.LUT.OptimizeThreshold can't change the sampled values.
		DataInterface->bOptimizeLUT = false;
	});

	AfterEach([this]()
	{
		DataInterface->MarkAsGarbage();
		DataInterface.Reset();
	});

	It(TEXT("Samples a curve written through the property path Python's set_editor_property uses"), [this]()
	{
		const FRichCurve NewCurve = MakeLinearCurve();
		const FProperty* CurveProperty = FindFProperty<FProperty>(UNiagaraDataInterfaceCurve::StaticClass(), GET_MEMBER_NAME_CHECKED(UNiagaraDataInterfaceCurve, Curve));
		const EPropertyAccessResultFlags Result = PropertyAccessUtil::SetPropertyValue_Object(CurveProperty, DataInterface.Get(), CurveProperty, &NewCurve, INDEX_NONE, PropertyAccessUtil::EditorReadOnlyFlags, EPropertyAccessChangeNotifyMode::Default);

		TestEqual(TEXT("Fixture: the write succeeds"), Result, EPropertyAccessResultFlags::Success);
		TestEqual(TEXT("Fixture: the keys read back"), DataInterface->Curve.Eval(0.5f), 2.0f, 0.001f);
		TestTrue(TEXT("Fixture: the VM samples the lookup table"), static_cast<bool>(DataInterface->bUseLUT));
		TestEqual(TEXT("The VM samples the written curve"), SampleWithVM(*DataInterface, 0.5f), 2.0f, 0.01f);
	});

	It(TEXT("Samples the curve after the lookup table is turned on through the property path"), [this]()
	{
		DataInterface->bUseLUT = false;
		DataInterface->Curve = MakeLinearCurve();
		TestEqual(TEXT("Fixture: without the lookup table the VM evaluates the keys"), SampleWithVM(*DataInterface, 0.5f), 2.0f, 0.01f);

		FProperty* UseLUTProperty = FindFProperty<FProperty>(UNiagaraDataInterfaceCurveBase::StaticClass(), TEXT("bUseLUT"));
		DataInterface->PreEditChange(UseLUTProperty);
		DataInterface->bUseLUT = true;
		FPropertyChangedEvent Event(UseLUTProperty, EPropertyChangeType::ValueSet);
		DataInterface->PostEditChangeProperty(Event);

		TestEqual(TEXT("The VM samples the curve through the lookup table"), SampleWithVM(*DataInterface, 0.5f), 2.0f, 0.01f);
	});

	// The cooker saves packages on worker threads, and delta serialization reads each object's archetype, which another worker may be cook saving.
	// SavePackage serializes every object twice (name harvesting, then the real save), so any divergence fails the save with "Name is not mapped".
	It(TEXT("Cook saves the same bytes while its archetype is cook saved on another thread"), [this]()
	{
		const ITargetPlatform* TargetPlatform = FindCookedGamePlatform();
		if (!TestNotNull(TEXT("Fixture: a target platform that cooks without editor data is available"), TargetPlatform))
		{
			return;
		}

		UNiagaraDataInterfaceCurve* Archetype = GetDefault<UNiagaraDataInterfaceCurveTestOwner>()->Curve;
		Archetype->Curve = MakeLinearCurve();
		Archetype->UpdateLUT();

		TStrongObjectPtr<UNiagaraDataInterfaceCurveTestOwner> Owner(NewObject<UNiagaraDataInterfaceCurveTestOwner>(GetTransientPackage(), NAME_None, RF_Transient));
		UNiagaraDataInterfaceCurve* Instance = Owner->Curve;
		if (!TestEqual(TEXT("Fixture: the instance's archetype is the class default's curve"), Instance->GetArchetype(), static_cast<UObject*>(Archetype)))
		{
			return;
		}

		const TArray<uint8> Expected = CookSave(*Instance, *TargetPlatform);

		std::atomic<bool> bStop = false;
		TFuture<int32> ArchetypeSaves = Async(EAsyncExecution::Thread, [Archetype, TargetPlatform, &bStop]()
		{
			int32 NumSaves = 0;
			while (!bStop.load())
			{
				CookSave(*Archetype, *TargetPlatform);
				++NumSaves;
				// Gives the instance saves a turn at the lock, which would otherwise rarely be released long enough.
				FPlatformProcess::Yield();
			}
			return NumSaves;
		});

		int32 NumSaves = 0;
		int32 NumDiverged = 0;
		const double EndTime = FPlatformTime::Seconds() + ArchetypeRaceSeconds;
		while (FPlatformTime::Seconds() < EndTime)
		{
			NumDiverged += CookSave(*Instance, *TargetPlatform) != Expected ? 1 : 0;
			++NumSaves;
		}
		bStop = true;
		const int32 NumArchetypeSaves = ArchetypeSaves.Get();

		AddInfo(FString::Printf(TEXT("%d instance saves against %d archetype saves, %d diverged"), NumSaves, NumArchetypeSaves, NumDiverged));
		TestTrue(TEXT("Fixture: both threads saved"), NumSaves > 0 && NumArchetypeSaves > 0);
		TestEqual(TEXT("Every cook save of the instance writes the same bytes"), NumDiverged, 0);

		Owner->MarkAsGarbage();
	});

	// RoutePresave checksums each archetype before and after PreSave with a saving archive that is not a cook archive, while workers cook save other packages.
	It(TEXT("Checksums the same value while its archetype is cook saved on another thread"), [this]()
	{
		const ITargetPlatform* TargetPlatform = FindCookedGamePlatform();
		if (!TestNotNull(TEXT("Fixture: a target platform that cooks without editor data is available"), TargetPlatform))
		{
			return;
		}

		UNiagaraDataInterfaceCurve* Archetype = GetDefault<UNiagaraDataInterfaceCurveTestOwner>()->Curve;
		Archetype->Curve = MakeLinearCurve();
		Archetype->UpdateLUT();

		TStrongObjectPtr<UNiagaraDataInterfaceCurveTestOwner> Owner(NewObject<UNiagaraDataInterfaceCurveTestOwner>(GetTransientPackage(), NAME_None, RF_Transient));
		UNiagaraDataInterfaceCurve* Instance = Owner->Curve;
		if (!TestEqual(TEXT("Fixture: the instance's archetype is the class default's curve"), Instance->GetArchetype(), static_cast<UObject*>(Archetype)))
		{
			return;
		}

		auto Checksum = [Instance]()
		{
			FArchiveObjectCrc32 CrcArchive;
			CrcArchive.ArIsFilterEditorOnly = true;
			return CrcArchive.Crc32(Instance);
		};

		// The checksum only takes the cook save lock in a cook process, which an automation run is not.
		TGuardValue<bool> CookLockingGuard(NiagaraDataInterfaceCurveBaseImpl::GetCookLockingForTestsOnThisThread(), true);
		const uint32 Expected = Checksum();

		std::atomic<bool> bStop = false;
		TFuture<int32> ArchetypeSaves = Async(EAsyncExecution::Thread, [Archetype, TargetPlatform, &bStop]()
		{
			int32 NumSaves = 0;
			while (!bStop.load())
			{
				CookSave(*Archetype, *TargetPlatform);
				++NumSaves;
				FPlatformProcess::Yield();
			}
			return NumSaves;
		});

		int32 NumChecksums = 0;
		int32 NumDiverged = 0;
		const double EndTime = FPlatformTime::Seconds() + ArchetypeRaceSeconds;
		while (FPlatformTime::Seconds() < EndTime)
		{
			NumDiverged += Checksum() != Expected ? 1 : 0;
			++NumChecksums;
		}
		bStop = true;
		const int32 NumArchetypeSaves = ArchetypeSaves.Get();

		AddInfo(FString::Printf(TEXT("%d instance checksums against %d archetype saves, %d diverged"), NumChecksums, NumArchetypeSaves, NumDiverged));
		TestTrue(TEXT("Fixture: both threads ran"), NumChecksums > 0 && NumArchetypeSaves > 0);
		TestEqual(TEXT("Every checksum of the instance is the same"), NumDiverged, 0);

		Owner->MarkAsGarbage();
	});
}

#endif
