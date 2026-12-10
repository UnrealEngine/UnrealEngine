// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_VERSE_COMPILER && WITH_EDITORONLY_DATA

#include "AssetRegistry/AssetData.h"
#include "Interfaces/IPluginManager.h"
#include "ISolarisModule.h"
#include "Materials/Material.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceConstantBuildData.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopedCVar.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseMaterialInstanceDeprecatedOverrideTest,
	"System.Verse.Material.InstanceOverrideOmitsDeprecated",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
	/** The text after the first From up to the next To, or empty when either is missing. */
	FString TextBetween(const FString& Text, const TCHAR* From, const TCHAR* To)
	{
		const int32 FromIndex = Text.Find(From, ESearchCase::CaseSensitive);
		if (FromIndex == INDEX_NONE)
		{
			return FString();
		}
		const int32 ToIndex = Text.Find(To, ESearchCase::CaseSensitive, ESearchDir::FromStart, FromIndex);
		if (ToIndex == INDEX_NONE)
		{
			return FString();
		}
		return Text.Mid(FromIndex, ToIndex - FromIndex);
	}
}

bool FVerseMaterialInstanceDeprecatedOverrideTest::RunTest(const FString& Parameters)
{
	// The assets are built under the fixture plugin's mount point so one manifest holds both the parent and the instance.
	if (!IPluginManager::Get().FindEnabledPlugin(TEXT("VerseAssetTests")).IsValid())
	{
		return true;
	}

	FScopedCVar<bool> DisableMaterialReflectionCache(TEXT("Verse.MaterialReflection.UseReflectionCache"), false);
	FScopedCVar<bool> DisableAssetReflectionCache(TEXT("Verse.AssetReflection.UseReflectionCache"), false);
	FScopedCVar<bool> DisableManifestDDC(TEXT("Valkyrie.EnableVerseAssetReflectionDDC"), false);

	UPackage* ParentPackage = CreatePackage(TEXT("/VerseAssetTests/Materials/M_DeprecatedOverrideParent"));
	ParentPackage->SetFlags(RF_Transient);
	UMaterial* Parent = NewObject<UMaterial>(ParentPackage, TEXT("M_DeprecatedOverrideParent"), RF_Public | RF_Standalone);

	// A parameter read from custom primitive data is reflected as @deprecated.
	UMaterialExpressionScalarParameter* Parameter = NewObject<UMaterialExpressionScalarParameter>(Parent, NAME_None, RF_Transient);
	Parameter->Material = Parent;
	Parameter->ParameterName = TEXT("Fade");
	Parameter->ExpressionGUID = FGuid::NewGuid();
	Parameter->bUseCustomPrimitiveData = true;
	Parent->GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Parameter);
	Parent->UpdateCachedExpressionData();

	UPackage* ChildPackage = CreatePackage(TEXT("/VerseAssetTests/Materials/MI_DeprecatedOverrideChild"));
	ChildPackage->SetFlags(RF_Transient);
	UMaterialInstanceConstant* Child = NewObject<UMaterialInstanceConstant>(ChildPackage, TEXT("MI_DeprecatedOverrideChild"), RF_Public | RF_Standalone);
	Child->GetPartial<FMaterialInstanceConstantBuildData>().SetParentEditorOnly(Parent, /*RecacheShader*/ false);
	// An instance only declares the parameters it overrides.
	Child->GetPartial<FMaterialInstanceConstantBuildData>().SetScalarParameterValueEditorOnly(FMaterialParameterInfo(TEXT("Fade")), 0.5f);

	ON_SCOPE_EXIT
	{
		for (UObject* Object : { static_cast<UObject*>(Child), static_cast<UObject*>(Parent), static_cast<UObject*>(ChildPackage), static_cast<UObject*>(ParentPackage) })
		{
			Object->ClearFlags(RF_Public | RF_Standalone);
			Object->MarkAsGarbage();
		}
	};

	const FAssetData Assets[] =
	{
		FAssetData(Parent, FAssetData::ECreationFlags::SkipAssetRegistryTagsGathering),
		FAssetData(Child, FAssetData::ECreationFlags::SkipAssetRegistryTagsGathering),
	};
	const TOptional<ISolarisModule::FAssetManifestResult> Result = ISolarisModule::Get().GenerateAssetManifest(MakeConstArrayView(Assets));
	if (!TestTrue(TEXT("manifest generated for the parent material and its instance"), Result.IsSet()))
	{
		return false;
	}
	const FString Manifest(UTF8_TO_TCHAR(Result->Manifest.AsCString()));

	const FString ParentFade = TextBetween(Manifest, TEXT("M_DeprecatedOverrideParent<"), TEXT("Fade<"));
	TestTrue(TEXT("parent class declares Fade"), !ParentFade.IsEmpty());
	TestTrue(TEXT("parent class marks Fade @deprecated"), ParentFade.Contains(TEXT("@deprecated"), ESearchCase::CaseSensitive));

	const FString ChildHeader = TextBetween(Manifest, TEXT("MI_DeprecatedOverrideChild<"), TEXT("\n"));
	TestTrue(TEXT("instance class derives the parent class"), ChildHeader.Contains(TEXT("M_DeprecatedOverrideParent"), ESearchCase::CaseSensitive));

	const FString ChildFade = TextBetween(Manifest, TEXT("MI_DeprecatedOverrideChild<"), TEXT("Fade<override>"));
	TestTrue(TEXT("instance class overrides Fade"), !ChildFade.IsEmpty());
	TestFalse(TEXT("instance class leaves @deprecated to the parent"), ChildFade.Contains(TEXT("@deprecated"), ESearchCase::CaseSensitive));

	if (HasAnyErrors())
	{
		AddInfo(FString::Printf(TEXT("Generated manifest:\n%s\nDigest notes:\n%s"), *Manifest, UTF8_TO_TCHAR(Result->DigestNotes.AsCString())));
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_VERSE_COMPILER && WITH_EDITORONLY_DATA
