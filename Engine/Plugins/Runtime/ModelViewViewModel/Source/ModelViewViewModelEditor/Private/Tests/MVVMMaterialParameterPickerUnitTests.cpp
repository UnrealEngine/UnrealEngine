// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "MVVMBlueprintViewCompilerInterface.h"
#include "MVVMDeveloperProjectSettings.h"
#include "MVVMPropertyPath.h"
#include "Validation/MVVMMaterialParameterValidator.h"

#if WITH_AUTOMATION_WORKER

#define LOCTEXT_NAMESPACE "MVVMMaterialParameterPickerUnitTests"

namespace UE::MVVM
{

using namespace UE::MVVM::MaterialParameterValidator;

// Data-driven sweep of the (Scenario, GlobalMode) -> (Severity, bEmit) matrix.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMVVMMaterialParameterPickerPolicyMatrixTest,
	"System.Plugins.MVVM.MaterialParameterPicker.Unit.PolicyMatrix",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMVVMMaterialParameterPickerPolicyMatrixTest::RunTest(const FString& /*Parameters*/)
{
	struct FCase
	{
		EEdgeCaseScenario      Scenario;
		EMVVMMaterialParameterValidationMode        GlobalMode;
		Compiler::EMessageType  ExpectedSeverity;
		bool                   bExpectedEmit;
		const TCHAR*           Description;
	};

	const FCase Cases[] =
	{
		// --- GlobalMode = Error: scenario defaults applied verbatim ---
		{ EEdgeCaseScenario::Scenario_TypoOnResolvedMaterial, EMVVMMaterialParameterValidationMode::Error, Compiler::EMessageType::Error,   true,  TEXT("typo + Error: Error") },
		{ EEdgeCaseScenario::Scenario_NullResourceObject,     EMVVMMaterialParameterValidationMode::Error, Compiler::EMessageType::Warning, true,  TEXT("null resource + Error: Warning") },
		{ EEdgeCaseScenario::Scenario_ChainedEmptyPath,       EMVVMMaterialParameterValidationMode::Error, Compiler::EMessageType::Warning, true,  TEXT("chained empty + Error: Warning") },
		{ EEdgeCaseScenario::Scenario_ViewModelSourced,       EMVVMMaterialParameterValidationMode::Error, Compiler::EMessageType::Info,    false, TEXT("viewmodel + Error: Silent") },
		{ EEdgeCaseScenario::Scenario_NonMaterialResource,    EMVVMMaterialParameterValidationMode::Error, Compiler::EMessageType::Error,   true,  TEXT("non-material + Error: Error") },
		{ EEdgeCaseScenario::Scenario_CrossModeSwap,          EMVVMMaterialParameterValidationMode::Error, Compiler::EMessageType::Error,   true,  TEXT("cross-mode + Error: Error") },
		{ EEdgeCaseScenario::Scenario_AssetLoadFailed,        EMVVMMaterialParameterValidationMode::Error, Compiler::EMessageType::Warning, true,  TEXT("asset load fail + Error: Warning") },

		// --- GlobalMode = Warn: Error scenarios demote, Warning unchanged, Silent unchanged ---
		{ EEdgeCaseScenario::Scenario_TypoOnResolvedMaterial, EMVVMMaterialParameterValidationMode::Warn,  Compiler::EMessageType::Warning, true,  TEXT("typo + Warn: Warning") },
		{ EEdgeCaseScenario::Scenario_NullResourceObject,     EMVVMMaterialParameterValidationMode::Warn,  Compiler::EMessageType::Warning, true,  TEXT("null resource + Warn: Warning") },
		{ EEdgeCaseScenario::Scenario_ViewModelSourced,       EMVVMMaterialParameterValidationMode::Warn,  Compiler::EMessageType::Info,    false, TEXT("viewmodel + Warn: Silent") },
		{ EEdgeCaseScenario::Scenario_NonMaterialResource,    EMVVMMaterialParameterValidationMode::Warn,  Compiler::EMessageType::Warning, true,  TEXT("non-material + Warn: Warning") },
		{ EEdgeCaseScenario::Scenario_CrossModeSwap,          EMVVMMaterialParameterValidationMode::Warn,  Compiler::EMessageType::Warning, true,  TEXT("cross-mode + Warn: Warning") },
		{ EEdgeCaseScenario::Scenario_AssetLoadFailed,        EMVVMMaterialParameterValidationMode::Warn,  Compiler::EMessageType::Warning, true,  TEXT("asset load fail + Warn: Warning") },

		// --- GlobalMode = Off: helper emits nothing regardless of scenario ---
		{ EEdgeCaseScenario::Scenario_TypoOnResolvedMaterial, EMVVMMaterialParameterValidationMode::Off,   Compiler::EMessageType::Info,    false, TEXT("typo + Off: Silent") },
		{ EEdgeCaseScenario::Scenario_NullResourceObject,     EMVVMMaterialParameterValidationMode::Off,   Compiler::EMessageType::Info,    false, TEXT("null resource + Off: Silent") },
		{ EEdgeCaseScenario::Scenario_CrossModeSwap,          EMVVMMaterialParameterValidationMode::Off,   Compiler::EMessageType::Info,    false, TEXT("cross-mode + Off: Silent") },
	};

	for (const FCase& Case : Cases)
	{
		const FValidationOutcome Outcome = ComputeOutcome(Case.Scenario, Case.GlobalMode);
		TestEqual(FString::Printf(TEXT("Severity (%s)"), Case.Description), Outcome.Severity, Case.ExpectedSeverity);
		TestEqual(FString::Printf(TEXT("Emit (%s)"),     Case.Description), Outcome.bEmit,    Case.bExpectedEmit);
		TestEqual(FString::Printf(TEXT("Scenario (%s)"), Case.Description), Outcome.Scenario, Case.Scenario);
	}

	return true;
}


// ClassifyResolution null-input fallbacks.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FMVVMMaterialParameterPickerClassifyResolutionTest,
	"System.Plugins.MVVM.MaterialParameterPicker.Unit.ClassifyResolution",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FMVVMMaterialParameterPickerClassifyResolutionTest::RunTest(const FString& /*Parameters*/)
{
	// Null UFUNCTION classifies defensively.
	{
		FMVVMBlueprintPropertyPath EmptyPath;
		const EEdgeCaseScenario Got = ClassifyResolution(
			/*Function*/       nullptr,
			EmptyPath,
			/*MaterialArgPin*/ nullptr,
			/*WidgetTree*/     nullptr,
			/*SelfContext*/    nullptr,
			/*Blueprint*/      nullptr);
		TestEqual(TEXT("null function -> Scenario_NonMaterialResource"), Got, EEdgeCaseScenario::Scenario_NonMaterialResource);
	}

	return true;
}

} // namespace UE::MVVM

#undef LOCTEXT_NAMESPACE

#endif // WITH_AUTOMATION_WORKER
