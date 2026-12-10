// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetOperations/NiagaraSystemAssetOperations.h"
#include "NiagaraEditorTestUtilities.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraSystem.h"
#include "UObject/StrongObjectPtr.h"
#include "ViewModels/NiagaraEmitterHandleViewModel.h"
#include "ViewModels/NiagaraSystemViewModel.h"

BEGIN_DEFINE_SPEC(FNiagaraEmitterNameHlslKeywordSpec, "Niagara.Editor.AssetOperations.EmitterNameHlslKeywords",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraEmitter> Emitter;
	TStrongObjectPtr<UNiagaraSystem> System;
	TSharedPtr<FNiagaraSystemViewModel> Model;
	FGuid EmitterId;

	const FNiagaraEmitterHandle* FindHandle(const FGuid& Id) const
	{
		return System->GetEmitterHandles().FindByPredicate([&Id](const FNiagaraEmitterHandle& Handle) { return Handle.GetId() == Id; });
	}

	bool IsAllowedHandle(const FGuid& Id)
	{
		FText Reason;
		const FNiagaraEmitterHandle* Handle = FindHandle(Id);
		return Handle != nullptr && UE::Niagara::AssetOperations::ValidateEmitterName(Handle->GetName(), Reason);
	}
END_DEFINE_SPEC(FNiagaraEmitterNameHlslKeywordSpec)

void FNiagaraEmitterNameHlslKeywordSpec::Define()
{
	using namespace UE::Niagara::AssetOperations;

	BeforeEach([this]()
	{
		Emitter.Reset(FNiagaraEditorTestUtilities::CreateEmptyTestEmitter());
		System.Reset(FNiagaraEditorTestUtilities::CreateTestSystemForEmitter(Emitter.Get()));
		EmitterId = System->GetEmitterHandle(0).GetId();
	});

	AfterEach([this]()
	{
		if (Model.IsValid())
		{
			Model->GetSystem().KillAllActiveCompilations();
			Model->Cleanup();
			Model.Reset();
		}
		System->KillAllActiveCompilations();
		System.Reset();
		Emitter.Reset();
	});

	It("Validation refuses HLSL keywords and attribute macros and accepts normal names", [this]()
	{
		for (const TCHAR* Keyword : {TEXT("loop"), TEXT("branch"), TEXT("flatten"), TEXT("unroll"), TEXT("if"), TEXT("return"), TEXT("struct"), TEXT("float"),
			TEXT("inout"), TEXT("discard"), TEXT("LOOP"), TEXT("BRANCH"), TEXT("float3"), TEXT("float4x4"), TEXT("min16float4"), TEXT("IOS"), TEXT("loop_0")})
		{
			FText Reason;
			TestFalse(FString::Printf(TEXT("'%s' fails validation"), Keyword), ValidateEmitterName(FString(Keyword), Reason));
			TestFalse(FString::Printf(TEXT("'%s' gives a reason"), Keyword), Reason.IsEmpty());
		}
		for (const TCHAR* Allowed : {TEXT("Sparks"), TEXT("Loopy"), TEXT("LoopSmoke"), TEXT("float5"), TEXT("Iffy"), TEXT("Branch"), TEXT("Default"), TEXT("Sample"), TEXT("Texture"), TEXT("Float3")})
		{
			FText Reason;
			TestTrue(FString::Printf(TEXT("'%s' passes validation"), Allowed), ValidateEmitterName(FString(Allowed), Reason));
		}
	});

	It("The rename UI refuses a keyword and accepts a normal name", [this]()
	{
		FNiagaraSystemViewModelOptions Options;
		Options.bCanAutoCompile = false;
		Options.bCanSimulate = false;
		Options.bCompileForEdit = false;
		Model = MakeShared<FNiagaraSystemViewModel>();
		Model->Initialize(*System, Options);
		TSharedRef<FNiagaraEmitterHandleViewModel> Handle = Model->GetEmitterHandleViewModels()[0];

		FText Message;
		TestFalse(TEXT("UI refuses loop"), Handle->VerifyNameTextChanged(FText::FromString(TEXT("loop")), Message));
		TestTrue(TEXT("UI explains the refusal"), Message.ToString().Contains(TEXT("HLSL")));
		TestTrue(TEXT("UI accepts Sparks"), Handle->VerifyNameTextChanged(FText::FromString(TEXT("Sparks")), Message));
	});

	It("Renaming from code refuses a keyword", [this]()
	{
		const FName OriginalName = System->GetEmitterHandle(0).GetName();
		TestFalse(TEXT("Rename to unroll is refused"), RenameEmitter(*System, System->GetEmitterHandle(0), TEXT("unroll"), false));
		TestEqual(TEXT("Refused rename keeps the name"), System->GetEmitterHandle(0).GetName(), OriginalName);
		TestFalse(TEXT("Lightweight add refuses branch"), AddStatelessEmitter(*System, TEXT("branch"), false).IsValid());
		TestFalse(TEXT("Copy refuses flatten"), CopyEmitterHandle(*System, System->GetEmitterHandle(0), *System, TEXT("flatten"), false).IsValid());
		TestTrue(TEXT("Rename to Sparks is accepted"), RenameEmitter(*System, System->GetEmitterHandle(0), TEXT("Sparks"), false));
	});

	It("Names picked for the caller are made safe instead of failing", [this]()
	{
		TestEqual(TEXT("A keyword is suffixed"), MakeAllowedEmitterName(TEXT("loop")), FName(TEXT("loop_Emitter")));

		TStrongObjectPtr<UNiagaraEmitter> KeywordAsset(DuplicateObject<UNiagaraEmitter>(Emitter.Get(), GetTransientPackage(), TEXT("loop")));
		const FGuid AddedId = AddEmitter(*System, *KeywordAsset, KeywordAsset->GetExposedVersion().VersionGuid, true, false);
		TestTrue(TEXT("Adding an emitter asset named loop picks an allowed name"), IsAllowedHandle(AddedId));

		System->GetEmitterHandles()[0].SetName(TEXT("branch"), *System);
		const FGuid CopiedId = CopyEmitterHandle(*System, System->GetEmitterHandle(0), *System, NAME_None, false);
		TestTrue(TEXT("Duplicating a legacy keyword-named emitter picks an allowed name"), IsAllowedHandle(CopiedId));
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
