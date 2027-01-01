// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/ToonProfile.h"
#include "MaterialEditor/MaterialEditorInstanceConstant.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialToonProfiles.h"
#include "RenderUtils.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

// The material instance editor edits a copy of the instance. Opening and applying it keeps the instance's own toon profiles.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialEditorInstanceToonProfilesTest,
	"System.Engine.Materials.ToonProfiles.InstanceEditorKeepsThem",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMaterialEditorInstanceToonProfilesTest::RunTest(const FString& Parameters)
{
	if (!Substrate::IsSubstrateEnabled())
	{
		AddInfo(TEXT("Skipped: Substrate is disabled (r.Substrate=0)."));
		return true;
	}

	const FName ToonParameter(TEXT("TestToonProfile"));
	TStrongObjectPtr<UToonProfile> Toon(NewObject<UToonProfile>(GetTransientPackage(), NAME_None, RF_Transient));
	TStrongObjectPtr<UMaterial> Material(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient));
	TStrongObjectPtr<UMaterialInstanceConstant> Source(NewObject<UMaterialInstanceConstant>(GetTransientPackage(), NAME_None, RF_Transient));
	Source->Parent = Material.Get();
	TArray<FDefaultToonProfileEntry>& SourceProfiles = Source->GetPartial<FMaterialInterfaceEffectiveToonProfiles>().ToonProfiles;
	FDefaultToonProfileEntry& Entry = SourceProfiles.AddDefaulted_GetRef();
	Entry.ToonProfile = Toon.Get();
	Entry.ParameterName = ToonParameter;

	TStrongObjectPtr<UMaterialEditorInstanceConstant> Editor(NewObject<UMaterialEditorInstanceConstant>(GetTransientPackage(), NAME_None, RF_Transient));
	Editor->SetSourceInstance(Source.Get());
	UTEST_EQUAL(TEXT("The editor has the toon profiles of the instance"), Editor->ToonProfiles.Num(), 1);
	TestTrue(TEXT("It has the same profile"), Editor->ToonProfiles[0].ToonProfile == Toon.Get());
	TestEqual(TEXT("It has the same name"), Editor->ToonProfiles[0].ParameterName, ToonParameter);

	SourceProfiles.Empty();
	Editor->CopyToSourceInstance();
	UTEST_EQUAL(TEXT("Applying gives the instance the toon profiles of the editor"), SourceProfiles.Num(), 1);
	TestTrue(TEXT("The instance has the same profile"), SourceProfiles[0].ToonProfile == Toon.Get());
	TestEqual(TEXT("The instance has the same name"), SourceProfiles[0].ParameterName, ToonParameter);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
