// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraSystemAssetOperations.h"
#include "EditApi/NiagaraEditApiLightweight.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraSystem.h"
#include "NiagaraTypes.h"
#include "Stateless/NiagaraStatelessDistribution.h"
#include "Stateless/NiagaraStatelessEmitter.h"
#include "Stateless/NiagaraStatelessModule.h"
#include "Stateless/NiagaraStatelessSpawnInfo.h"
#include "UObject/StrongObjectPtr.h"

#include <limits>

namespace NiagaraEditApiLightweightTestsPrivate
{

const FNiagaraEmitterHandle* FindHandleByName(const UNiagaraSystem& System, FName Name)
{
	return System.GetEmitterHandles().FindByPredicate([Name](const FNiagaraEmitterHandle& Handle) { return Handle.GetName() == Name; });
}

UNiagaraStatelessEmitter* FindStatelessEmitter(const UNiagaraSystem& System, FName Name)
{
	const FNiagaraEmitterHandle* Handle = FindHandleByName(System, Name);
	return Handle ? Handle->GetStatelessEmitter() : nullptr;
}

/** Reads the runtime side of a range distribution, which GetDistribution does not report. */
FNiagaraStatelessRangeFloat GetRuntimeRange(const UObject& Object, FName PropertyName)
{
	const FStructProperty* Property = FindFProperty<FStructProperty>(Object.GetClass(), PropertyName);
	return Property ? Property->ContainerPtrToValuePtr<FNiagaraDistributionRangeFloat>(&Object)->CalculateRange() : FNiagaraStatelessRangeFloat(-1.0f, -1.0f);
}

}

BEGIN_DEFINE_SPEC(FNiagaraEditApiLightweightSpec, "Niagara.Editor.EditApi.Lightweight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraEmitter> Emitter;
	TStrongObjectPtr<UNiagaraSystem> System;
	TStrongObjectPtr<UNiagaraSystem> OtherSystem;
	TStrongObjectPtr<UTransactor> OriginalTransactor;
	TStrongObjectPtr<UTransBuffer> Transactions;
	UNiagaraStatelessEmitter* Stateless = nullptr;
	FName LightweightName;

	UNiagaraStatelessModule* FindModule(const TCHAR* ModuleName) const
	{
		const FString ClassName = FString(TEXT("NiagaraStatelessModule_")) + ModuleName;
		for (UNiagaraStatelessModule* Module : Stateless->GetModules())
		{
			if (Module && Module->GetClass()->GetName() == ClassName)
			{
				return Module;
			}
		}
		return nullptr;
	}

	void TestRefused(const TCHAR* What, const FString& Error, const TCHAR* Needle)
	{
		TestTrue(FString::Printf(TEXT("%s is refused mentioning '%s': %s"), What, Needle, *Error), !Error.IsEmpty() && Error.Contains(Needle));
	}

	FNiagaraStatelessSpawnInfo CopySpawnInfo(const FGuid& SourceId) const
	{
		const FNiagaraStatelessSpawnInfo* Found = Stateless->FindSpawnInfoBySourceId(SourceId);
		return Found ? *Found : FNiagaraStatelessSpawnInfo();
	}
END_DEFINE_SPEC(FNiagaraEditApiLightweightSpec)

void FNiagaraEditApiLightweightSpec::Define()
{
	using namespace NiagaraEditApiLightweightTestsPrivate;

	BeforeEach([this]()
	{
		// Keep editor undo callbacks while isolating history from existing editor transactions.
		OriginalTransactor.Reset(GEditor->Trans.Get());
		Transactions.Reset(CastChecked<UTransBuffer>(GEditor->CreateTrans()));
		GEditor->Trans = Transactions.Get();
		Emitter.Reset(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
		System.Reset(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Emitter.Get()));
		OtherSystem.Reset(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Emitter.Get()));
		FString Error;
		LightweightName = UNiagaraEditApiLightweight::CreateLightweightEmitter(System.Get(), TEXT("Sparks"), Error);
		Stateless = FindStatelessEmitter(*System, LightweightName);
	});

	AfterEach([this]()
	{
		Stateless = nullptr;
		System->KillAllActiveCompilations();
		OtherSystem->KillAllActiveCompilations();
		System.Reset();
		OtherSystem.Reset();
		Emitter.Reset();
		GEditor->Trans = OriginalTransactor.Get();
		Transactions.Reset();
		OriginalTransactor.Reset();
	});

	Describe("Emitters", [this]()
	{
		It("Creating names the emitter and gives it one spawn entry and its modules", [this]()
		{
			TestEqual(TEXT("The requested name is used"), LightweightName, FName(TEXT("Sparks")));
			if (TestNotNull(TEXT("The handle holds a stateless emitter"), Stateless))
			{
				TestEqual(TEXT("One spawn entry"), UNiagaraEditApiLightweight::GetSpawnInfoIds(Stateless).Num(), 1);
				TestTrue(TEXT("The template's modules are instantiated"), Stateless->GetModules().Num() > 0);
			}
		});

		It("Creating makes a taken name unique and refuses an invalid one", [this]()
		{
			FString Error;
			const FName Second = UNiagaraEditApiLightweight::CreateLightweightEmitter(System.Get(), TEXT("Sparks"), Error);
			TestTrue(TEXT("A taken name is made unique"), Error.IsEmpty() && !Second.IsNone() && Second != LightweightName);

			const int32 NumHandles = System->GetEmitterHandles().Num();
			TestTrue(TEXT("A reserved name gives no emitter"), UNiagaraEditApiLightweight::CreateLightweightEmitter(System.Get(), TEXT("Particles"), Error).IsNone());
			TestRefused(TEXT("A reserved name"), Error, TEXT("reserved"));
			TestTrue(TEXT("A null system gives no emitter"), UNiagaraEditApiLightweight::CreateLightweightEmitter(nullptr, TEXT("Sparks"), Error).IsNone());
			TestRefused(TEXT("A null system"), Error, TEXT("null"));
			TestEqual(TEXT("Refused creates add nothing"), System->GetEmitterHandles().Num(), NumHandles);
		});

		It("Copying keeps the lightweight mode and its spawn entries", [this]()
		{
			FString Error;
			UNiagaraEditApiLightweight::AddSpawnInfo(Stateless, ENiagaraStatelessSpawnInfoType::Rate, Error);
			const FGuid SourceHandleId = FindHandleByName(*System, LightweightName)->GetId();
			const FName CopiedName = UNiagaraEditApiLightweight::CopyEmitterHandle(System.Get(), SourceHandleId, OtherSystem.Get(), TEXT("Copied"), Error);
			TestTrue(TEXT("The copy is named as requested"), Error.IsEmpty() && CopiedName == FName(TEXT("Copied")));
			const FNiagaraEmitterHandle* Copied = FindHandleByName(*OtherSystem, CopiedName);
			if (TestNotNull(TEXT("The copy is on the target system"), Copied))
			{
				TestEqual(TEXT("The copy is lightweight"), Copied->GetEmitterMode(), ENiagaraEmitterMode::Stateless);
				TestEqual(TEXT("The copy has the same spawn entries"), UNiagaraEditApiLightweight::GetSpawnInfoIds(Copied->GetStatelessEmitter()).Num(), 2);
			}
		});

		It("Copying refuses an unknown handle, a null system and an invalid name", [this]()
		{
			FString Error;
			TestTrue(TEXT("An unknown handle gives no copy"), UNiagaraEditApiLightweight::CopyEmitterHandle(System.Get(), FGuid::NewGuid(), OtherSystem.Get(), NAME_None, Error).IsNone());
			TestRefused(TEXT("An unknown handle"), Error, TEXT("No emitter handle"));
			const FGuid SourceHandleId = FindHandleByName(*System, LightweightName)->GetId();
			TestTrue(TEXT("A null target gives no copy"), UNiagaraEditApiLightweight::CopyEmitterHandle(System.Get(), SourceHandleId, nullptr, NAME_None, Error).IsNone());
			TestRefused(TEXT("A null target"), Error, TEXT("valid"));
			TestTrue(TEXT("A reserved name gives no copy"), UNiagaraEditApiLightweight::CopyEmitterHandle(System.Get(), SourceHandleId, OtherSystem.Get(), TEXT("System"), Error).IsNone());
			TestRefused(TEXT("A reserved copy name"), Error, TEXT("reserved"));
		});
	});

	Describe("Modules", [this]()
	{
		It("A mandatory module can't be disabled", [this]()
		{
			UNiagaraStatelessModule* Initialize = FindModule(TEXT("InitializeParticle"));
			if (TestNotNull(TEXT("InitializeParticle exists"), Initialize))
			{
				TestFalse(TEXT("InitializeParticle reports it can't be disabled"), UNiagaraEditApiLightweight::CanDisableModule(Initialize));
				TestRefused(TEXT("Disabling InitializeParticle"), UNiagaraEditApiLightweight::SetModuleEnabled(Initialize, false), TEXT("mandatory"));
				TestTrue(TEXT("InitializeParticle stays enabled"), Initialize->IsModuleEnabled());
			}
			TestRefused(TEXT("A null module"), UNiagaraEditApiLightweight::SetModuleEnabled(nullptr, true), TEXT("null"));
			TestFalse(TEXT("A null module can't be disabled"), UNiagaraEditApiLightweight::CanDisableModule(nullptr));
		});

		It("An optional module toggles in one undoable step", [this]()
		{
			UNiagaraStatelessModule* Drag = FindModule(TEXT("Drag"));
			if (!TestNotNull(TEXT("Drag exists"), Drag))
			{
				return;
			}
			TestTrue(TEXT("Drag can be disabled"), UNiagaraEditApiLightweight::CanDisableModule(Drag));
			const bool bWasEnabled = Drag->IsModuleEnabled();
			const int32 QueueLength = Transactions->GetQueueLength();
			TestTrue(TEXT("Setting the current state is accepted"), UNiagaraEditApiLightweight::SetModuleEnabled(Drag, bWasEnabled).IsEmpty());
			TestEqual(TEXT("Setting the current state records nothing"), Transactions->GetQueueLength(), QueueLength);
			TestTrue(TEXT("Toggling is accepted"), UNiagaraEditApiLightweight::SetModuleEnabled(Drag, !bWasEnabled).IsEmpty());
			TestEqual(TEXT("Drag is toggled"), Drag->IsModuleEnabled(), !bWasEnabled);
			TestEqual(TEXT("Toggling records one undo entry"), Transactions->GetQueueLength(), QueueLength + 1);
			TestTrue(TEXT("The toggle can be undone"), GEditor->UndoTransaction());
			TestEqual(TEXT("Undo restores the state"), Drag->IsModuleEnabled(), bWasEnabled);
		});
	});

	Describe("Distributions", [this]()
	{
		It("Paths include nested distributions", [this]()
		{
			TestTrue(TEXT("InitializeParticle lists LifetimeDistribution"), UNiagaraEditApiLightweight::GetDistributionPaths(FindModule(TEXT("InitializeParticle"))).Contains(FName(TEXT("LifetimeDistribution"))));
			TestTrue(TEXT("DynamicMaterialParameters lists a dotted path"), UNiagaraEditApiLightweight::GetDistributionPaths(FindModule(TEXT("DynamicMaterialParameters"))).Contains(FName(TEXT("Parameter0.XChannelDistribution"))));
			TestEqual(TEXT("A null object has no paths"), UNiagaraEditApiLightweight::GetDistributionPaths(nullptr).Num(), 0);
		});

		It("Constants and ranges write the authored and runtime sides together", [this]()
		{
			UNiagaraStatelessModule* Initialize = FindModule(TEXT("InitializeParticle"));
			TestTrue(TEXT("A constant is accepted"), UNiagaraEditApiLightweight::SetDistributionConstant(Initialize, TEXT("LifetimeDistribution"), { 2.0f }).IsEmpty());
			FNiagaraEditApiDistributionInfo Info = UNiagaraEditApiLightweight::GetDistribution(Initialize, TEXT("LifetimeDistribution"));
			TestTrue(TEXT("The constant reads back"), Info.bIsValid && Info.Mode == ENiagaraDistributionMode::UniformConstant && Info.FloatValues == TArray<float>({ 2.0f }));
			TestEqual(TEXT("The runtime side follows the constant"), GetRuntimeRange(*Initialize, TEXT("LifetimeDistribution")).Max, 2.0f);

			TestTrue(TEXT("A range is accepted"), UNiagaraEditApiLightweight::SetDistributionRange(Initialize, TEXT("LifetimeDistribution"), { 1.0f }, { 3.0f }).IsEmpty());
			Info = UNiagaraEditApiLightweight::GetDistribution(Initialize, TEXT("LifetimeDistribution"));
			TestTrue(TEXT("The range reads back"), Info.Mode == ENiagaraDistributionMode::UniformRange && Info.FloatValues == TArray<float>({ 1.0f, 3.0f }));
			const FNiagaraStatelessRangeFloat Runtime = GetRuntimeRange(*Initialize, TEXT("LifetimeDistribution"));
			TestTrue(TEXT("The runtime side follows the range"), Runtime.Min == 1.0f && Runtime.Max == 3.0f);
		});

		It("Per-channel values are interleaved by channel", [this]()
		{
			UNiagaraStatelessModule* Initialize = FindModule(TEXT("InitializeParticle"));
			TestTrue(TEXT("A per-channel range is accepted"), UNiagaraEditApiLightweight::SetDistributionRange(Initialize, TEXT("SpriteSizeDistribution"), { 1.0f, 2.0f }, { 3.0f, 4.0f }).IsEmpty());
			const FNiagaraEditApiDistributionInfo Info = UNiagaraEditApiLightweight::GetDistribution(Initialize, TEXT("SpriteSizeDistribution"));
			TestEqual(TEXT("Sprite size has two channels"), Info.NumChannels, 2);
			TestTrue(TEXT("The per-channel range reads back"), Info.Mode == ENiagaraDistributionMode::NonUniformRange && Info.FloatValues == TArray<float>({ 1.0f, 2.0f, 3.0f, 4.0f }));
			TestRefused(TEXT("A wrong channel count"), UNiagaraEditApiLightweight::SetDistributionConstant(Initialize, TEXT("SpriteSizeDistribution"), { 1.0f, 2.0f, 3.0f }), TEXT("expects 1 or 2"));
		});

		It("Bad values, paths and modes are refused without a transaction", [this]()
		{
			UNiagaraStatelessModule* Initialize = FindModule(TEXT("InitializeParticle"));
			const FNiagaraEditApiDistributionInfo Before = UNiagaraEditApiLightweight::GetDistribution(Initialize, TEXT("LifetimeDistribution"));
			const int32 QueueLength = Transactions->GetQueueLength();
			TestRefused(TEXT("NaN"), UNiagaraEditApiLightweight::SetDistributionConstant(Initialize, TEXT("LifetimeDistribution"), { std::numeric_limits<float>::quiet_NaN() }), TEXT("finite"));
			TestRefused(TEXT("A reversed range"), UNiagaraEditApiLightweight::SetDistributionRange(Initialize, TEXT("LifetimeDistribution"), { 3.0f }, { 1.0f }), TEXT("Min cannot exceed Max"));
			TestRefused(TEXT("An unknown path"), UNiagaraEditApiLightweight::SetDistributionConstant(Initialize, TEXT("Nope"), { 1.0f }), TEXT("has no distribution"));
			TestRefused(TEXT("An empty path"), UNiagaraEditApiLightweight::SetDistributionConstant(Initialize, TEXT("."), { 1.0f }), TEXT("has no distribution"));
			TestRefused(TEXT("A curve on a range-only distribution"), UNiagaraEditApiLightweight::SetDistributionCurve(Initialize, TEXT("LifetimeDistribution"), { 0.0f, 1.0f }, { 1.0f, 2.0f }, NAME_None), TEXT("does not accept"));
			TestRefused(TEXT("A null object"), UNiagaraEditApiLightweight::SetDistributionConstant(nullptr, TEXT("LifetimeDistribution"), { 1.0f }), TEXT("null"));
			TestFalse(TEXT("Reading an unknown path is invalid"), UNiagaraEditApiLightweight::GetDistribution(Initialize, TEXT("Nope")).bIsValid);
			TestTrue(TEXT("Refusals leave the value"), UNiagaraEditApiLightweight::GetDistribution(Initialize, TEXT("LifetimeDistribution")).FloatValues == Before.FloatValues);
			TestEqual(TEXT("Refusals record nothing"), Transactions->GetQueueLength(), QueueLength);
		});

		It("Integer distributions take only the int setters", [this]()
		{
			UNiagaraStatelessModule* MeshIndex = FindModule(TEXT("MeshIndex"));
			TestRefused(TEXT("A float constant on an int"), UNiagaraEditApiLightweight::SetDistributionConstant(MeshIndex, TEXT("MeshIndex"), { 1.0f }), TEXT("integer distribution"));
			TestTrue(TEXT("An int range is accepted"), UNiagaraEditApiLightweight::SetIntDistributionRange(MeshIndex, TEXT("MeshIndex"), 1, 3).IsEmpty());
			FNiagaraEditApiDistributionInfo Info = UNiagaraEditApiLightweight::GetDistribution(MeshIndex, TEXT("MeshIndex"));
			TestTrue(TEXT("The int range reads back exactly"), Info.bIsInteger && Info.Mode == ENiagaraDistributionMode::UniformRange && Info.IntValues == TArray<int32>({ 1, 3 }) && Info.FloatValues.IsEmpty());
			// A float holds whole numbers exactly only to 16777216.
			TestTrue(TEXT("A large int constant is accepted"), UNiagaraEditApiLightweight::SetIntDistributionConstant(MeshIndex, TEXT("MeshIndex"), 16777217).IsEmpty());
			Info = UNiagaraEditApiLightweight::GetDistribution(MeshIndex, TEXT("MeshIndex"));
			TestTrue(TEXT("A large int constant reads back exactly"), Info.Mode == ENiagaraDistributionMode::UniformConstant && Info.IntValues == TArray<int32>({ 16777217, 16777217 }));
			TestRefused(TEXT("A reversed int range"), UNiagaraEditApiLightweight::SetIntDistributionRange(MeshIndex, TEXT("MeshIndex"), 3, 1), TEXT("Min cannot exceed Max"));
			TestRefused(TEXT("An int range on a float"), UNiagaraEditApiLightweight::SetIntDistributionRange(FindModule(TEXT("InitializeParticle")), TEXT("LifetimeDistribution"), 1, 2), TEXT("not an integer distribution"));
		});

		It("Arrays write values, lookup and interpolation", [this]()
		{
			UNiagaraStatelessModule* Initialize = FindModule(TEXT("InitializeParticle"));
			const TArray<float> Palette = { 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f };
			TestTrue(TEXT("An array is accepted"), UNiagaraEditApiLightweight::SetDistributionArray(Initialize, TEXT("ColorDistribution"), Palette, TEXT("UniqueID"), ENiagaraDistributionAddressMode::Clamp, ENiagaraDistributionInterpolationMode::None).IsEmpty());
			const FNiagaraEditApiDistributionInfo Info = UNiagaraEditApiLightweight::GetDistribution(Initialize, TEXT("ColorDistribution"));
			TestTrue(TEXT("The array reads back"), Info.Mode == ENiagaraDistributionMode::Array && Info.FloatValues == Palette);
			TestEqual(TEXT("The lookup reads back"), Info.LookupValue, FName(TEXT("UniqueID")));
			TestEqual(TEXT("The interpolation reads back"), Info.InterpolationMode, ENiagaraDistributionInterpolationMode::None);
			TestTrue(TEXT("Allowed lookups are listed"), Info.AllowedLookupValues.Contains(FName(TEXT("Random"))));
			TestRefused(TEXT("A partial entry"), UNiagaraEditApiLightweight::SetDistributionArray(Initialize, TEXT("ColorDistribution"), { 1.0f, 0.0f, 0.0f, 1.0f, 0.0f }, NAME_None, ENiagaraDistributionAddressMode::Clamp, ENiagaraDistributionInterpolationMode::None), TEXT("non-empty multiple of 4"));
			TestRefused(TEXT("An unknown lookup"), UNiagaraEditApiLightweight::SetDistributionArray(Initialize, TEXT("ColorDistribution"), Palette, TEXT("Nope"), ENiagaraDistributionAddressMode::Clamp, ENiagaraDistributionInterpolationMode::None), TEXT("not a valid lookup value"));
		});

		It("Curves write their keys", [this]()
		{
			UNiagaraStatelessModule* CameraOffset = FindModule(TEXT("CameraOffset"));
			TestTrue(TEXT("A curve is accepted"), UNiagaraEditApiLightweight::SetDistributionCurve(CameraOffset, TEXT("CameraOffsetDistribution"), { 0.0f, 1.0f }, { 0.0f, 10.0f }, NAME_None).IsEmpty());
			const FNiagaraEditApiDistributionInfo Info = UNiagaraEditApiLightweight::GetDistribution(CameraOffset, TEXT("CameraOffsetDistribution"));
			TestTrue(TEXT("The curve reads back"), Info.Mode == ENiagaraDistributionMode::UniformCurve && Info.CurveTimes == TArray<float>({ 0.0f, 1.0f }) && Info.CurveValues == TArray<float>({ 0.0f, 10.0f }));
			TestRefused(TEXT("A one-key curve"), UNiagaraEditApiLightweight::SetDistributionCurve(CameraOffset, TEXT("CameraOffsetDistribution"), { 0.0f }, { 1.0f }, NAME_None), TEXT("at least two keys"));
			TestRefused(TEXT("Decreasing times"), UNiagaraEditApiLightweight::SetDistributionCurve(CameraOffset, TEXT("CameraOffsetDistribution"), { 1.0f, 0.0f }, { 1.0f, 2.0f }, NAME_None), TEXT("must increase"));
			TestRefused(TEXT("A value count matching neither form"), UNiagaraEditApiLightweight::SetDistributionCurve(CameraOffset, TEXT("CameraOffsetDistribution"), { 0.0f, 1.0f }, { 1.0f, 2.0f, 3.0f }, NAME_None), TEXT("Values must hold"));
		});

		It("Each write is one undoable transaction", [this]()
		{
			UNiagaraStatelessModule* Initialize = FindModule(TEXT("InitializeParticle"));
			const TArray<float> Before = UNiagaraEditApiLightweight::GetDistribution(Initialize, TEXT("LifetimeDistribution")).FloatValues;
			const int32 QueueLength = Transactions->GetQueueLength();
			TestTrue(TEXT("A constant is accepted"), UNiagaraEditApiLightweight::SetDistributionConstant(Initialize, TEXT("LifetimeDistribution"), { 5.0f }).IsEmpty());
			TestEqual(TEXT("The write records one undo entry"), Transactions->GetQueueLength(), QueueLength + 1);
			TestTrue(TEXT("The write can be undone"), GEditor->UndoTransaction());
			TestTrue(TEXT("Undo restores the authored values"), UNiagaraEditApiLightweight::GetDistribution(Initialize, TEXT("LifetimeDistribution")).FloatValues == Before);
		});
	});

	Describe("Bindings", [this]()
	{
		BeforeEach([this]()
		{
			UE::Niagara::AssetOperations::AddUserParameter(*System, FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.Speed")), false);
			UE::Niagara::AssetOperations::AddUserParameter(*System, FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec3Def(), TEXT("User.Direction")), false);
		});

		It("Binding to a matching user parameter succeeds", [this]()
		{
			UNiagaraStatelessModule* CameraOffset = FindModule(TEXT("CameraOffset"));
			TestTrue(TEXT("The check accepts a matching parameter"), UNiagaraEditApiLightweight::CanBindDistribution(CameraOffset, TEXT("CameraOffsetDistribution"), TEXT("User.Speed")).IsEmpty());
			TestTrue(TEXT("The binding is accepted"), UNiagaraEditApiLightweight::SetDistributionBinding(CameraOffset, TEXT("CameraOffsetDistribution"), TEXT("User.Speed")).IsEmpty());
			const FNiagaraEditApiDistributionInfo Info = UNiagaraEditApiLightweight::GetDistribution(CameraOffset, TEXT("CameraOffsetDistribution"));
			TestTrue(TEXT("The binding reads back"), Info.Mode == ENiagaraDistributionMode::Binding && Info.Binding == TEXT("User.Speed"));
			TestTrue(TEXT("The bound emitter has no unresolved bindings"), UNiagaraEditApiLightweight::GetUnresolvedBindings(Stateless).IsEmpty());
		});

		It("Unknown, mistyped and integer bindings are refused the same way the check reports", [this]()
		{
			UNiagaraStatelessModule* CameraOffset = FindModule(TEXT("CameraOffset"));
			const FString Missing = UNiagaraEditApiLightweight::CanBindDistribution(CameraOffset, TEXT("CameraOffsetDistribution"), TEXT("User.Missing"));
			TestRefused(TEXT("An unknown parameter"), Missing, TEXT("no user parameter"));
			TestEqual(TEXT("The setter gives the check's answer"), UNiagaraEditApiLightweight::SetDistributionBinding(CameraOffset, TEXT("CameraOffsetDistribution"), TEXT("User.Missing")), Missing);
			TestRefused(TEXT("A mistyped parameter"), UNiagaraEditApiLightweight::CanBindDistribution(CameraOffset, TEXT("CameraOffsetDistribution"), TEXT("User.Direction")), TEXT("but this distribution binds"));
			TestRefused(TEXT("Binding an int"), UNiagaraEditApiLightweight::CanBindDistribution(FindModule(TEXT("MeshIndex")), TEXT("MeshIndex"), TEXT("User.Speed")), TEXT("integer distribution"));
			TestNotEqual(TEXT("Refused bindings leave the mode"), UNiagaraEditApiLightweight::GetDistribution(CameraOffset, TEXT("CameraOffsetDistribution")).Mode, ENiagaraDistributionMode::Binding);
		});

		It("A copy to a system without the parameter reports it unresolved", [this]()
		{
			UNiagaraEditApiLightweight::SetDistributionBinding(FindModule(TEXT("CameraOffset")), TEXT("CameraOffsetDistribution"), TEXT("User.Speed"));
			FString Error;
			const FName CopiedName = UNiagaraEditApiLightweight::CopyEmitterHandle(System.Get(), FindHandleByName(*System, LightweightName)->GetId(), OtherSystem.Get(), NAME_None, Error);
			UNiagaraStatelessEmitter* Copied = FindStatelessEmitter(*OtherSystem, CopiedName);
			if (TestNotNull(TEXT("The copy is lightweight"), Copied))
			{
				TestEqual(TEXT("The copy reports the missing parameter"), UNiagaraEditApiLightweight::GetUnresolvedBindings(Copied), TArray<FName>({ TEXT("User.Speed") }));
			}
			TestTrue(TEXT("The original resolves"), UNiagaraEditApiLightweight::GetUnresolvedBindings(Stateless).IsEmpty());
		});
	});

	Describe("Emitter state", [this]()
	{
		It("A state write lands and re-derives its ranges", [this]()
		{
			const int32 OriginalLoopCount = Stateless->GetEmitterState().LoopCount;
			FNiagaraEmitterStateData State = Stateless->GetEmitterState();
			State.LoopBehavior = ENiagaraLoopBehavior::Multiple;
			State.LoopCount = 3;
			State.LoopDuration.InitRange(2.0f, 4.0f);
			State.bRecalculateDurationEachLoop = true;
			const int32 QueueLength = Transactions->GetQueueLength();
			TestTrue(TEXT("The state is accepted"), UNiagaraEditApiLightweight::SetEmitterState(Stateless, State).IsEmpty());
			const FNiagaraEmitterStateData& Written = Stateless->GetEmitterState();
			TestTrue(TEXT("The loop settings read back"), Written.LoopBehavior == ENiagaraLoopBehavior::Multiple && Written.LoopCount == 3 && Written.bRecalculateDurationEachLoop);
			TestTrue(TEXT("The duration reads back on both sides"), Written.LoopDuration.Min == 2.0f && Written.LoopDuration.Max == 4.0f && Written.LoopDuration.ChannelConstantsAndRanges == TArray<float>({ 2.0f, 4.0f }));
			TestEqual(TEXT("The write records one undo entry"), Transactions->GetQueueLength(), QueueLength + 1);
			TestTrue(TEXT("The write can be undone"), GEditor->UndoTransaction());
			TestEqual(TEXT("Undo restores the loop count"), Stateless->GetEmitterState().LoopCount, OriginalLoopCount);
			TestTrue(TEXT("An unchanged state is accepted"), UNiagaraEditApiLightweight::SetEmitterState(Stateless, Stateless->GetEmitterState()).IsEmpty());
		});

		It("A bad state is refused without a change or a transaction", [this]()
		{
			const FNiagaraEmitterStateData Original = Stateless->GetEmitterState();
			const int32 QueueLength = Transactions->GetQueueLength();
			FNiagaraEmitterStateData State = Original;
			State.LoopCount = 0;
			TestRefused(TEXT("Loop count 0"), UNiagaraEditApiLightweight::SetEmitterState(Stateless, State), TEXT("LoopCount must be at least 1"));
			State = Original;
			State.LoopDuration.InitConstant(-1.0f);
			TestRefused(TEXT("A negative duration"), UNiagaraEditApiLightweight::SetEmitterState(Stateless, State), TEXT("it must be at least 0"));
			State = Original;
			State.LoopDelay.InitRange(3.0f, 1.0f);
			TestRefused(TEXT("A reversed delay"), UNiagaraEditApiLightweight::SetEmitterState(Stateless, State), TEXT("above Max"));
			State = Original;
			State.LoopDuration.InitConstant(2.0f);
			State.LoopDuration.ChannelConstantsAndRanges.Reset();
			TestRefused(TEXT("A constant with no authored value"), UNiagaraEditApiLightweight::SetEmitterState(Stateless, State), TEXT("0 of the 1 values it needs"));
			State = Original;
			State.MaxDistance = std::numeric_limits<float>::quiet_NaN();
			TestRefused(TEXT("A NaN culling distance"), UNiagaraEditApiLightweight::SetEmitterState(Stateless, State), TEXT("finite"));
			State = Original;
			State.LoopDuration.InitRange(2.0f, 4.0f);
			State.LoopDuration.Min = 3.0f;
			TestRefused(TEXT("A runtime-only duration"), UNiagaraEditApiLightweight::SetEmitterState(Stateless, State), TEXT("Write the authored values too"));
			TestRefused(TEXT("A null emitter"), UNiagaraEditApiLightweight::SetEmitterState(nullptr, Original), TEXT("null"));
			TestEqual(TEXT("Refusals leave the loop count"), Stateless->GetEmitterState().LoopCount, Original.LoopCount);
			TestEqual(TEXT("Refusals record nothing"), Transactions->GetQueueLength(), QueueLength);
		});
	});

	Describe("Spawn infos", [this]()
	{
		It("Adding returns an id listed in SpawnInfos order", [this]()
		{
			const FGuid FirstId = UNiagaraEditApiLightweight::GetSpawnInfoIds(Stateless)[0];
			FString Error;
			const FGuid AddedId = UNiagaraEditApiLightweight::AddSpawnInfo(Stateless, ENiagaraStatelessSpawnInfoType::Rate, Error);
			TestTrue(TEXT("Adding returns a valid id"), Error.IsEmpty() && AddedId.IsValid());
			TestEqual(TEXT("The ids follow SpawnInfos order"), UNiagaraEditApiLightweight::GetSpawnInfoIds(Stateless), TArray<FGuid>({ FirstId, AddedId }));
			TestEqual(TEXT("The added entry has the requested type"), CopySpawnInfo(AddedId).Type, ENiagaraStatelessSpawnInfoType::Rate);
			TestFalse(TEXT("A null emitter gives no id"), UNiagaraEditApiLightweight::AddSpawnInfo(nullptr, ENiagaraStatelessSpawnInfoType::Rate, Error).IsValid());
			TestRefused(TEXT("Adding to a null emitter"), Error, TEXT("null"));
			TestEqual(TEXT("A null emitter has no ids"), UNiagaraEditApiLightweight::GetSpawnInfoIds(nullptr).Num(), 0);
		});

		It("A write keeps the target's SourceId and re-derives its ranges", [this]()
		{
			const TArray<FGuid> Ids = UNiagaraEditApiLightweight::GetSpawnInfoIds(Stateless);
			FNiagaraStatelessSpawnInfo Entry = CopySpawnInfo(Ids[0]);
			Entry.SourceId = FGuid::NewGuid();
			Entry.Type = ENiagaraStatelessSpawnInfoType::Rate;
			Entry.Rate.InitRange(10.0f, 20.0f);
			Entry.bSpawnProbabilityEnabled = true;
			Entry.SpawnProbability.InitConstant(0.5f);
			const int32 QueueLength = Transactions->GetQueueLength();
			TestTrue(TEXT("The rate entry is accepted"), UNiagaraEditApiLightweight::SetSpawnInfo(Stateless, Ids[0], Entry).IsEmpty());
			TestEqual(TEXT("The write records one undo entry"), Transactions->GetQueueLength(), QueueLength + 1);
			TestEqual(TEXT("The target keeps its SourceId"), UNiagaraEditApiLightweight::GetSpawnInfoIds(Stateless), Ids);
			const FNiagaraStatelessSpawnInfo Written = CopySpawnInfo(Ids[0]);
			TestTrue(TEXT("The rate reads back"), Written.Type == ENiagaraStatelessSpawnInfoType::Rate && Written.Rate.Min == 10.0f && Written.Rate.Max == 20.0f);
			TestTrue(TEXT("The probability reads back"), Written.bSpawnProbabilityEnabled && Written.SpawnProbability.Min == 0.5f);
			TestTrue(TEXT("An unchanged entry is accepted"), UNiagaraEditApiLightweight::SetSpawnInfo(Stateless, Ids[0], Written).IsEmpty());

			FNiagaraStatelessSpawnInfo Burst = Written;
			Burst.Type = ENiagaraStatelessSpawnInfoType::Burst;
			Burst.Amount.Mode = ENiagaraDistributionMode::UniformRange;
			Burst.Amount.Min = 5;
			Burst.Amount.Max = 9;
			Burst.SpawnTime = 0.25f;
			TestTrue(TEXT("A burst entry is accepted"), UNiagaraEditApiLightweight::SetSpawnInfo(Stateless, Ids[0], Burst).IsEmpty());
			const FNiagaraStatelessSpawnInfo WrittenBurst = CopySpawnInfo(Ids[0]);
			TestTrue(TEXT("The burst reads back"), WrittenBurst.Amount.Min == 5 && WrittenBurst.Amount.Max == 9 && WrittenBurst.SpawnTime == 0.25f);
		});

		It("A bad entry is refused without a change or a transaction", [this]()
		{
			const FGuid Id = UNiagaraEditApiLightweight::GetSpawnInfoIds(Stateless)[0];
			FNiagaraStatelessSpawnInfo Valid = CopySpawnInfo(Id);
			Valid.Rate.InitRange(10.0f, 20.0f);
			UNiagaraEditApiLightweight::SetSpawnInfo(Stateless, Id, Valid);
			const int32 QueueLength = Transactions->GetQueueLength();

			FNiagaraStatelessSpawnInfo Entry = Valid;
			Entry.Rate.Min = 1.0f;
			Entry.Rate.Max = 2.0f;
			TestRefused(TEXT("A runtime-only rate"), UNiagaraEditApiLightweight::SetSpawnInfo(Stateless, Id, Entry), TEXT("Write the authored values too"));
			Entry = Valid;
			Entry.SpawnProbability.InitRange(0.2f, 1.5f);
			TestRefused(TEXT("A probability above 1"), UNiagaraEditApiLightweight::SetSpawnInfo(Stateless, Id, Entry), TEXT("within 0.0 to 1.0"));
			Entry = Valid;
			Entry.Rate.InitRange(30.0f, 10.0f);
			TestRefused(TEXT("A reversed rate"), UNiagaraEditApiLightweight::SetSpawnInfo(Stateless, Id, Entry), TEXT("above Max"));
			Entry = Valid;
			Entry.Amount.InitConstant(-3);
			TestRefused(TEXT("A negative amount"), UNiagaraEditApiLightweight::SetSpawnInfo(Stateless, Id, Entry), TEXT("Amount is -3 to -3"));
			Entry = Valid;
			Entry.SpawnTime = std::numeric_limits<float>::quiet_NaN();
			TestRefused(TEXT("A NaN spawn time"), UNiagaraEditApiLightweight::SetSpawnInfo(Stateless, Id, Entry), TEXT("SpawnTime"));
			Entry = Valid;
			Entry.LoopCountLimit.InitConstant(0);
			TestRefused(TEXT("A loop count limit of 0"), UNiagaraEditApiLightweight::SetSpawnInfo(Stateless, Id, Entry), TEXT("LoopCountLimit"));
			Entry = Valid;
			Entry.Rate.ChannelConstantsAndRanges = { 1.0f };
			Entry.Rate.Min = 1.0f;
			Entry.Rate.Max = 2.0f;
			TestRefused(TEXT("A range with one authored value"), UNiagaraEditApiLightweight::SetSpawnInfo(Stateless, Id, Entry), TEXT("1 of the 2 values it needs"));
			Entry = Valid;
			Entry.Rate.Mode = ENiagaraDistributionMode::Binding;
			Entry.Rate.ParameterBinding = FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("User.Missing"));
			TestRefused(TEXT("An unknown rate binding"), UNiagaraEditApiLightweight::SetSpawnInfo(Stateless, Id, Entry), TEXT("no user parameter"));
			TestRefused(TEXT("An invalid SourceId"), UNiagaraEditApiLightweight::SetSpawnInfo(Stateless, FGuid(), Valid), TEXT("SourceId is invalid"));
			TestRefused(TEXT("An unknown SourceId"), UNiagaraEditApiLightweight::SetSpawnInfo(Stateless, FGuid::NewGuid(), Valid), TEXT("re-read GetSpawnInfoIds"));
			TestRefused(TEXT("A null emitter"), UNiagaraEditApiLightweight::SetSpawnInfo(nullptr, Id, Valid), TEXT("null"));

			const FNiagaraStatelessSpawnInfo After = CopySpawnInfo(Id);
			TestTrue(TEXT("Refusals leave the entry"), After.Rate.Min == 10.0f && After.Rate.Max == 20.0f && After.Amount.Min == Valid.Amount.Min);
			TestEqual(TEXT("Refusals record nothing"), Transactions->GetQueueLength(), QueueLength);
		});

		It("An entry saved without a SourceId gets one and can be written and removed", [this]()
		{
			FString Error;
			UNiagaraEditApiLightweight::AddSpawnInfo(Stateless, ENiagaraStatelessSpawnInfoType::Burst, Error);
			Stateless->GetSpawnInfoByIndex(0)->SourceId.Invalidate();
			const int32 QueueLength = Transactions->GetQueueLength();
			const TArray<FGuid> Ids = UNiagaraEditApiLightweight::GetSpawnInfoIds(Stateless);
			TestTrue(TEXT("Every entry is listed with a valid id"), Ids.Num() == 2 && Ids[0].IsValid() && Ids[1].IsValid());
			TestEqual(TEXT("Listing ids again returns the same ids"), UNiagaraEditApiLightweight::GetSpawnInfoIds(Stateless), Ids);
			TestEqual(TEXT("Assigning an id records nothing"), Transactions->GetQueueLength(), QueueLength);
			FNiagaraStatelessSpawnInfo Entry = CopySpawnInfo(Ids[0]);
			Entry.SpawnTime = 0.5f;
			TestTrue(TEXT("The entry can be written"), UNiagaraEditApiLightweight::SetSpawnInfo(Stateless, Ids[0], Entry).IsEmpty());
			TestEqual(TEXT("The write lands"), CopySpawnInfo(Ids[0]).SpawnTime, 0.5f);
			TestTrue(TEXT("The entry can be removed"), UNiagaraEditApiLightweight::RemoveSpawnInfo(Stateless, Ids[0]).IsEmpty());
			TestEqual(TEXT("Only the other entry remains"), UNiagaraEditApiLightweight::GetSpawnInfoIds(Stateless), TArray<FGuid>({ Ids[1] }));
		});

		It("Removing by id is undoable and a removed id is refused", [this]()
		{
			FString Error;
			const FGuid AddedId = UNiagaraEditApiLightweight::AddSpawnInfo(Stateless, ENiagaraStatelessSpawnInfoType::Burst, Error);
			const TArray<FGuid> Ids = UNiagaraEditApiLightweight::GetSpawnInfoIds(Stateless);
			TestTrue(TEXT("Removing is accepted"), UNiagaraEditApiLightweight::RemoveSpawnInfo(Stateless, AddedId).IsEmpty());
			TestEqual(TEXT("The entry is gone"), UNiagaraEditApiLightweight::GetSpawnInfoIds(Stateless), TArray<FGuid>({ Ids[0] }));
			TestRefused(TEXT("Removing a removed id"), UNiagaraEditApiLightweight::RemoveSpawnInfo(Stateless, AddedId), TEXT("No spawn entry"));
			TestRefused(TEXT("Removing an invalid id"), UNiagaraEditApiLightweight::RemoveSpawnInfo(Stateless, FGuid()), TEXT("SourceId is invalid"));
			TestRefused(TEXT("Removing from a null emitter"), UNiagaraEditApiLightweight::RemoveSpawnInfo(nullptr, AddedId), TEXT("null"));
			TestTrue(TEXT("The removal can be undone"), GEditor->UndoTransaction());
			TestEqual(TEXT("Undo restores the entry and its id"), UNiagaraEditApiLightweight::GetSpawnInfoIds(Stateless), Ids);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
