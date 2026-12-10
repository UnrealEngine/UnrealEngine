// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "NiagaraConstants.h"
#include "NiagaraDataInterfaceCurve.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraTypes.h"

namespace NiagaraNamespaceModifierTests
{
	TArray<FName> GetModifiers(FName ParameterName, const FNiagaraTypeDefinition& Type, FNiagaraParameterUtilities::EParameterContext Context)
	{
		TArray<FName> Modifiers;
		FNiagaraParameterUtilities::GetOptionalNamespaceModifiers(ParameterName, Type, Context, Modifiers);
		return Modifiers;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNiagaraNamespaceModifierTypeTest, "Niagara.Editor.Parameters.NamespaceModifiersForType", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNiagaraNamespaceModifierTypeTest::RunTest(const FString& Parameters)
{
	using namespace NiagaraNamespaceModifierTests;
	using EParameterContext = FNiagaraParameterUtilities::EParameterContext;

	const FNiagaraTypeDefinition DataInterfaceType(UNiagaraDataInterfaceCurve::StaticClass());
	const FNiagaraTypeDefinition StaticIntType = FNiagaraTypeDefinition::GetIntDef().ToStaticDef();

	for (EParameterContext Context : { EParameterContext::Script, EParameterContext::System })
	{
		const TCHAR* ContextName = Context == EParameterContext::Script ? TEXT("script") : TEXT("system");
		for (const TCHAR* Namespace : { TEXT("Particles"), TEXT("Emitter"), TEXT("System") })
		{
			const FName ParameterName(FString::Printf(TEXT("%s.MyValue"), Namespace));

			const TArray<FName> FloatModifiers = GetModifiers(ParameterName, FNiagaraTypeDefinition::GetFloatDef(), Context);
			TestTrue(FString::Printf(TEXT("%s float in a %s offers Initial"), Namespace, ContextName), FloatModifiers.Contains(FNiagaraConstants::InitialNamespace));
			TestTrue(FString::Printf(TEXT("%s float in a %s offers Previous"), Namespace, ContextName), FloatModifiers.Contains(FNiagaraConstants::PreviousNamespace));

			for (const TPair<const TCHAR*, FNiagaraTypeDefinition>& Case : { TPair<const TCHAR*, FNiagaraTypeDefinition>(TEXT("data interface"), DataInterfaceType), TPair<const TCHAR*, FNiagaraTypeDefinition>(TEXT("static int"), StaticIntType) })
			{
				const TArray<FName> Modifiers = GetModifiers(ParameterName, Case.Value, Context);
				TestFalse(FString::Printf(TEXT("%s %s in a %s offers no Initial"), Namespace, Case.Key, ContextName), Modifiers.Contains(FNiagaraConstants::InitialNamespace));
				TestFalse(FString::Printf(TEXT("%s %s in a %s offers no Previous"), Namespace, Case.Key, ContextName), Modifiers.Contains(FNiagaraConstants::PreviousNamespace));
				// Only the history modifiers are dropped
				for (FName Modifier : FloatModifiers)
				{
					if (Modifier != FNiagaraConstants::InitialNamespace && Modifier != FNiagaraConstants::PreviousNamespace)
					{
						TestTrue(FString::Printf(TEXT("%s %s in a %s still offers %s"), Namespace, Case.Key, ContextName, *Modifier.ToString()), Modifiers.Contains(Modifier));
					}
				}
			}
		}
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
