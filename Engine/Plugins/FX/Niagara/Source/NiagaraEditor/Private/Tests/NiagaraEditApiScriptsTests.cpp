// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Blueprint/ScriptExceptionCapture.h"
#include "EditApi/NiagaraEditApiScripts.h"
#include "EdGraph/EdGraph.h"
#include "Logging/LogScopedVerbosityOverride.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraScript.h"
#include "NiagaraScriptFactoryNew.h"
#include "NiagaraScriptSource.h"
#include "Templates/UniquePtr.h"
#include "Tests/NiagaraEditorTestUtilities.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

BEGIN_DEFINE_SPEC(FNiagaraEditApiScriptsSpec, "Niagara.Editor.EditApi.Scripts", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TUniquePtr<FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer> Transactions;
	TStrongObjectPtr<UNiagaraEditApiScripts> Api;
	TStrongObjectPtr<UNiagaraScript> Asset;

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
END_DEFINE_SPEC(FNiagaraEditApiScriptsSpec)

void FNiagaraEditApiScriptsSpec::Define()
{
	BeforeEach([this]()
	{
		Transactions = MakeUnique<FNiagaraEditorTestUtilities::FScopedTestTransactionBuffer>();
		Api.Reset(NewObject<UNiagaraEditApiScripts>());
		UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/NiagaraEditApiScripts_%s"), *FGuid::NewGuid().ToString()));
		Asset.Reset(NewObject<UNiagaraScript>(Package, TEXT("Module"), RF_Public | RF_Transactional));
		Asset->SetUsage(ENiagaraScriptUsage::Module);
		UNiagaraScriptFactoryNew::InitializeScript(Asset.Get());
	});

	AfterEach([this]()
	{
		Asset.Reset();
		Api.Reset();
		Transactions.Reset();
	});

	It("enables, adds, exposes and deletes versions of a script asset, raising why it refuses", [this]()
	{
		UNiagaraScript* Script = Asset.Get();
		TestRaised(TEXT("A null script"), [this]() { Api->EnableVersioning(nullptr); }, TEXT("Niagara script asset"));
		TStrongObjectPtr<UNiagaraScript> NotAsset(NewObject<UNiagaraScript>(GetTransientPackage(), NAME_None, RF_Transactional));
		TestRaised(TEXT("A script that is not an asset"), [this, &NotAsset]() { Api->EnableVersioning(NotAsset.Get()); }, TEXT("Niagara script asset"));
		TestRaised(TEXT("Adding a version before versioning is on"), [this, Script]() { Api->AddVersion(Script, 2, 0); }, TEXT("does not have versioning enabled"));
		TestNotRaised(TEXT("Enabling versioning"), [this, Script]() { Api->EnableVersioning(Script); });
		TestRaised(TEXT("Enabling versioning again"), [this, Script]() { Api->EnableVersioning(Script); }, TEXT("already has versioning enabled"));
		const FNiagaraApiScriptVersionId First(Script->GetExposedVersion().VersionGuid);
		TestRaised(TEXT("Adding 1.0"), [this, Script]() { Api->AddVersion(Script, 1, 0); }, TEXT("is not a version to add"));
		FNiagaraApiScriptVersionId Second;
		TestNotRaised(TEXT("Adding 2.0"), [this, Script, &Second]() { Second = Api->AddVersion(Script, 2, 0); });
		TestTrue(TEXT("Adding 2.0 returns its id"), Second.GetGuid().IsValid() && Script->FindVersionData(Second.GetGuid()) != nullptr);
		TestEqual(TEXT("Adding a version keeps the exposed one"), Script->GetExposedVersion().VersionGuid, First.GetGuid());
		TestRaised(TEXT("Exposing an unknown version"), [this, Script]() { Api->ExposeVersion(Script, FNiagaraApiScriptVersionId(FGuid::NewGuid())); }, TEXT("has no version"));
		TestNotRaised(TEXT("Exposing 2.0"), [this, Script, &Second]() { Api->ExposeVersion(Script, Second); });
		TestEqual(TEXT("2.0 is exposed"), Script->GetExposedVersion().VersionGuid, Second.GetGuid());
		TestRaised(TEXT("Deleting the exposed version"), [this, Script, &Second]() { Api->DeleteVersion(Script, Second); }, TEXT("cannot be deleted"));
		TestNotRaised(TEXT("Exposing 1.0"), [this, Script, &First]() { Api->ExposeVersion(Script, First); });
		TestNotRaised(TEXT("Deleting 2.0"), [this, Script, &Second]() { Api->DeleteVersion(Script, Second); });
		TestEqual(TEXT("Only 1.0 remains"), Script->GetAllAvailableVersions().Num(), 1);
	});

	It("moves a loaded call off a version it deletes, as applying the script editor does", [this]()
	{
		UNiagaraScript* Script = Asset.Get();
		Api->EnableVersioning(Script);
		const FNiagaraApiScriptVersionId Second = Api->AddVersion(Script, 2, 0);
		TStrongObjectPtr<UNiagaraScript> Caller(NewObject<UNiagaraScript>(GetTransientPackage(), NAME_None, RF_Transactional));
		Caller->SetUsage(ENiagaraScriptUsage::Module);
		UNiagaraScriptFactoryNew::InitializeScript(Caller.Get());
		UNiagaraScriptSource* CallerSource = Cast<UNiagaraScriptSource>(Caller->GetLatestSource());
		if (CallerSource == nullptr || CallerSource->NodeGraph == nullptr)
		{
			AddError(TEXT("The calling module has no graph"));
			return;
		}
		FGraphNodeCreator<UNiagaraNodeFunctionCall> Creator(*CallerSource->NodeGraph);
		UNiagaraNodeFunctionCall* Call = Creator.CreateNode();
		Call->FunctionScript = Script;
		Call->SelectedScriptVersion = Second.GetGuid();
		Creator.Finalize();
		TestNotRaised(TEXT("Deleting 2.0"), [this, Script, &Second]() { Api->DeleteVersion(Script, Second); });
		TestNotNull(TEXT("The call resolves a version that exists"), Call->GetScriptData());
		TestNotEqual(TEXT("Not the deleted one"), Call->SelectedScriptVersion, Second.GetGuid());
	});
}

#endif
