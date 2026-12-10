// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Assets/AssetTypes.h"
#include "Assets/VerseMaterialReflection.h"
#include "HAL/IConsoleManager.h"
#include "MaterialDomain.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Math/Color.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopedCVar.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#include "VerseVM/VVMNames.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseMaterialPreserveColorAlphaTest,
	"System.Verse.Material.PreserveColorAlpha",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FVerseMaterialPreserveColorAlphaTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("Verse.Material.PreserveColorAlpha exists"), IConsoleManager::Get().FindConsoleVariable(TEXT("Verse.Material.PreserveColorAlpha"))))
	{
		return false;
	}

	// The RepNotify functions that material reflection names for a color, by content version and reflection path.
	const auto PreservesColorAlphaWithRepNotify = [](FName RepNotifyFunc)
	{
		FIntProperty Property(FFieldVariant(), FName("VerseColorAlphaTestProperty"));
		Property.SetRepNotifyFunc(RepNotifyFunc);
		return verse::MaterialReflection::ShouldPreserveColorAlpha(&Property);
	};
	TestTrue(TEXT("Newer content, plain var"), PreservesColorAlphaWithRepNotify(GET_FUNCTION_NAME_CHECKED(UVerseAssetPtr, OnRep_GroupedVerseAssetPropertyPreserveColorAlpha)));
	TestTrue(TEXT("Newer content, getter/setter storage var"), PreservesColorAlphaWithRepNotify(Verse::Names::VerseFuncToUEFName(TEXT("OnRep___verse_0x1234_Color__Internal__PreserveColorAlpha"))));
	TestTrue(TEXT("Newer content, decal"), PreservesColorAlphaWithRepNotify(Verse::Names::VerseFuncToUEFName(TEXT("OnRep_Color__PreserveColorAlpha"))));
	TestTrue(TEXT("Newer content, qualified OnRep"), PreservesColorAlphaWithRepNotify(Verse::Names::VerseFuncToUEFName(TEXT("(/Test/Assets/my_material_decal:)OnRep_Color__PreserveColorAlpha"))));
	TestFalse(TEXT("Suffix without its leading underscores"), PreservesColorAlphaWithRepNotify(Verse::Names::VerseFuncToUEFName(TEXT("OnRep_ColorPreserveColorAlpha"))));
	TestFalse(TEXT("Older content, plain var"), PreservesColorAlphaWithRepNotify(GET_FUNCTION_NAME_CHECKED(UVerseAssetPtr, OnRep_GroupedVerseAssetProperty)));
	TestFalse(TEXT("Older content, getter/setter storage var"), PreservesColorAlphaWithRepNotify(Verse::Names::VerseFuncToUEFName(TEXT("OnRep___verse_0x1234_Color__Internal"))));
	TestFalse(TEXT("Older content, decal"), PreservesColorAlphaWithRepNotify(Verse::Names::VerseFuncToUEFName(TEXT("___PropertyInterface_On_Color_Changed"))));
	TestFalse(TEXT("No RepNotify"), PreservesColorAlphaWithRepNotify(NAME_None));

	UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(UMaterial::GetDefaultMaterial(MD_Surface), GetTransientPackage());
	const FName ParameterName("VerseColorAlphaTestParameter");
	Material->SetVectorParameterValue(ParameterName, FLinearColor(0.1f, 0.2f, 0.3f, 0.25f));

	// ToFLinearColor output: a Verse color has no alpha and always converts with alpha 1.
	const FLinearColor VerseColor(0.5f, 0.6f, 0.7f, 1.0f);

	// bMaterialPreservesColorAlpha stands for ShouldPreserveColorAlpha, or the setter that generated getter/setter classes call.
	const auto SetAlphaFromMaterial = [Material, &VerseColor](bool bMaterialPreservesColorAlpha, FName Name)
	{
		FLinearColor Color = VerseColor;
		verse::MaterialReflection::ConditionallySetColorAlphaFromMaterial(Material, bMaterialPreservesColorAlpha, Name, Color);
		return Color;
	};

	// FScopedCVar sets at ECVF_SetByTemp and unsets on scope exit, restoring both the previous value and its SetBy priority
	// so ini, device profile and hotfix values still apply after the test.
	{
		FScopedCVar<bool> PreserveColorAlphaOn(TEXT("Verse.Material.PreserveColorAlpha"), true);
		TestEqual(TEXT("Older content: alpha is 1"), SetAlphaFromMaterial(false, ParameterName), VerseColor);
		TestEqual(TEXT("Newer content: the parameter's current alpha is kept"), SetAlphaFromMaterial(true, ParameterName), FLinearColor(0.5f, 0.6f, 0.7f, 0.25f));
		TestEqual(TEXT("Newer content: an unknown parameter keeps alpha 1"), SetAlphaFromMaterial(true, FName("VerseColorAlphaTestUnknownParameter")), VerseColor);
	}

	{
		FScopedCVar<bool> PreserveColorAlphaOff(TEXT("Verse.Material.PreserveColorAlpha"), false);
		TestEqual(TEXT("Cvar off, newer content: alpha is 1"), SetAlphaFromMaterial(true, ParameterName), VerseColor);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
