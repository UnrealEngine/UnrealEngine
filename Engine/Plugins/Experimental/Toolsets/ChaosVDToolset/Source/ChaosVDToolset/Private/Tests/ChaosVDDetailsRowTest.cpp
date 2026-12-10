// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "ChaosVDNavigationToolset.h"
#include "ChaosVDTabsIDs.h"
#include "DataWrappers/ChaosVDProbeValues.h"
#include "IDetailsView.h"
#include "IStructureDetailsView.h"
#include "Misc/ScopeExit.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Framework/Docking/TabManager.h"
#include "Scripting/ChaosVDScriptingLibrary.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/StructOnScope.h"
#include "Widgets/Docking/SDockTab.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDDetailsRowMatchTest, "ChaosVDToolset.Navigation.Details.RowMatch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FChaosVDDetailsRowMatchTest::RunTest(const FString& Parameters)
{
	const TArray<FString> Paths = {
		TEXT("ParticleData"),
		TEXT("ParticleData.MParticleVelocities"),
		TEXT("ParticleData.MParticleVelocities.MV"),
		TEXT("ParticleData.MParticleVelocities.MW"),
		TEXT("Metadata.MV"),
		TEXT("Geometry.Shapes"),
		TEXT("Geometry.Shapes[0].bQuery"),
		TEXT("Geometry.Shapes[1].bQuery"),
	};

	TestEqual(TEXT("full path"), UChaosVDScriptingLibrary::FindDetailsRowIndex(Paths, TEXT("ParticleData.MParticleVelocities.MV")), 2);
	TestEqual(TEXT("case-insensitive suffix"), UChaosVDScriptingLibrary::FindDetailsRowIndex(Paths, TEXT("mparticlevelocities.mv")), 2);
	TestEqual(TEXT("shortest of several suffix matches"), UChaosVDScriptingLibrary::FindDetailsRowIndex(Paths, TEXT("MV")), 4);
	TestEqual(TEXT("array element"), UChaosVDScriptingLibrary::FindDetailsRowIndex(Paths, TEXT("Shapes[1].bQuery")), 7);
	TestEqual(TEXT("suffix must start at a name"), UChaosVDScriptingLibrary::FindDetailsRowIndex(Paths, TEXT("V")), INDEX_NONE);
	TestEqual(TEXT("partial name does not match"), UChaosVDScriptingLibrary::FindDetailsRowIndex(Paths, TEXT("Velocities")), INDEX_NONE);
	TestEqual(TEXT("empty request"), UChaosVDScriptingLibrary::FindDetailsRowIndex(Paths, TEXT("")), INDEX_NONE);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDDetailsShowPropertyErrorTest, "ChaosVDToolset.Navigation.Details.ShowPropertyError",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FChaosVDDetailsShowPropertyErrorTest::RunTest(const FString& Parameters)
{
	// Without a recording in the CVD window nothing is selected; with one, the call would highlight the user's selection.
	if (!UChaosVDScriptingLibrary::GetSolverTracks().IsEmpty())
	{
		AddInfo(TEXT("Skipped: the CVD window shows a recording."));
		return true;
	}
	TSharedPtr<FJsonObject> Result;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(UChaosVDNavigationToolset::CvdShowProperty(TEXT("MV"), /* bExpand = */ false)), Result);
	if (!TestTrue(TEXT("result parses"), Result.IsValid()))
	{
		return false;
	}
	TestTrue(TEXT("no selection is an error"), Result->HasField(TEXT("Error")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDDetailsClearHighlightTest, "ChaosVDToolset.Navigation.Details.ClearHighlight",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FChaosVDDetailsClearHighlightTest::RunTest(const FString& Parameters)
{
	// With a recording in the CVD window, clearing would remove the highlight the user is looking at.
	if (!UChaosVDScriptingLibrary::GetSolverTracks().IsEmpty())
	{
		AddInfo(TEXT("Skipped: the CVD window shows a recording."));
		return true;
	}

	TSharedPtr<FJsonObject> Result;
	FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(UChaosVDNavigationToolset::CvdShowProperty(TEXT(""), /* bExpand = */ false)), Result);
	if (!TestTrue(TEXT("result parses"), Result.IsValid()))
	{
		return false;
	}

	// Clearing needs a CVD window but no selection: a headless run may or may not have the tab live.
	const bool bWindowOpen = FGlobalTabmanager::Get()->FindExistingLiveTab(FChaosVDTabID::ChaosVisualDebuggerTab).IsValid();
	if (bWindowOpen)
	{
		TestTrue(TEXT("clearing with a window open succeeds even with nothing selected"), Result->HasTypedField<EJson::Boolean>(TEXT("bCleared")));
		TestFalse(TEXT("clearing is not an error"), Result->HasField(TEXT("Error")));
	}
	else
	{
		TestTrue(TEXT("clearing without a window is an error"), Result->HasField(TEXT("Error")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDDetailsMapKeyRowsTest, "ChaosVDToolset.Navigation.Details.MapKeyRows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FChaosVDDetailsMapKeyRowsTest::RunTest(const FString& Parameters)
{
	const TSharedRef<FStructOnScope> ProbeData = MakeShared<FStructOnScope>(FChaosVDProbeValues::StaticStruct());
	FChaosVDProbeValues& Probe = *reinterpret_cast<FChaosVDProbeValues*>(ProbeData->GetStructMemory());
	Probe.Add(TEXT("SpeedXY"), 12.5);
	Probe.Add(TEXT("bMoving"), true);

	FPropertyEditorModule& PropertyEditor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
	const TSharedRef<IStructureDetailsView> StructView = PropertyEditor.CreateStructureDetailView(FDetailsViewArgs(), FStructureDetailsViewArgs(), ProbeData);
	if (!TestNotNull(TEXT("details view"), StructView->GetDetailsView()))
	{
		return false;
	}

	TArray<FString> Paths;
	FString SpeedValue;
	for (const FChaosVDScriptingDetailsRow& Row : UChaosVDScriptingLibrary::GetDetailsRowsFromView(*StructView->GetDetailsView()))
	{
		Paths.Add(Row.Path);
		if (Row.Path.EndsWith(TEXT("Scalars.SpeedXY")))
		{
			SpeedValue = Row.Value;
		}
	}

	TestTrue(TEXT("map element rows are named by key"), UChaosVDScriptingLibrary::FindDetailsRowIndex(Paths, TEXT("Scalars.SpeedXY")) != INDEX_NONE);
	TestTrue(TEXT("bool map element by key"), UChaosVDScriptingLibrary::FindDetailsRowIndex(Paths, TEXT("bMoving")) != INDEX_NONE);
	TestTrue(TEXT("map element value is the mapped value"), SpeedValue.StartsWith(TEXT("12.5")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaosVDCameraToolsTest, "ChaosVDToolset.Navigation.Camera",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FChaosVDCameraToolsTest::RunTest(const FString& Parameters)
{
	auto Parse = [](const FString& Json)
	{
		TSharedPtr<FJsonObject> Object;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Object);
		return Object;
	};

	const TSharedPtr<FJsonObject> Same = Parse(UChaosVDNavigationToolset::CvdSetCamera(FVector(1, 2, 3), FVector(1, 2, 3)));
	TestTrue(TEXT("looking at the camera location is an error"), Same.IsValid() && Same->HasField(TEXT("Error")));

	const bool bWindowOpen = FGlobalTabmanager::Get()->FindExistingLiveTab(FChaosVDTabID::ChaosVisualDebuggerTab).IsValid();
	const TSharedPtr<FJsonObject> Get = Parse(UChaosVDNavigationToolset::CvdGetCamera());
	if (!TestTrue(TEXT("get parses"), Get.IsValid()))
	{
		return false;
	}
	if (!bWindowOpen)
	{
		TestTrue(TEXT("no window is an error"), Get->HasField(TEXT("Error")));
		return true;
	}

	// With a viewport, a set camera reads back: location as given, rotation pointing at LookAt. The camera the user had
	// is put back afterwards.
	FVector OriginalLocation = FVector::ZeroVector;
	FRotator OriginalRotation = FRotator::ZeroRotator;
	const bool bHasOriginal = UChaosVDScriptingLibrary::GetViewportCamera(OriginalLocation, OriginalRotation);
	ON_SCOPE_EXIT
	{
		if (bHasOriginal)
		{
			UChaosVDScriptingLibrary::SetViewportCamera(OriginalLocation, OriginalLocation + OriginalRotation.Vector() * 100.0);
		}
	};

	const TSharedPtr<FJsonObject> Set = Parse(UChaosVDNavigationToolset::CvdSetCamera(FVector(0, -500, 100), FVector(0, 0, 100)));
	if (!Set.IsValid() || Set->HasField(TEXT("Error")))
	{
		AddInfo(FString::Printf(TEXT("No CVD viewport in this run: %s"), Set.IsValid() ? *Set->GetStringField(TEXT("Error")) : TEXT("no result")));
		return true;
	}
	const TSharedPtr<FJsonObject> After = Parse(UChaosVDNavigationToolset::CvdGetCamera());
	const TArray<TSharedPtr<FJsonValue>>* Location = nullptr;
	const TSharedPtr<FJsonObject>* Rotation = nullptr;
	const bool bHasFields = After.IsValid() && After->TryGetArrayField(TEXT("Location"), Location) && Location->Num() == 3 && After->TryGetObjectField(TEXT("Rotation"), Rotation);
	TestTrue(TEXT("camera fields"), bHasFields);
	if (bHasFields)
	{
		TestEqual(TEXT("location Y"), (*Location)[1]->AsNumber(), -500.0, 0.01);
		TestEqual(TEXT("yaw looks along +Y"), (*Rotation)->GetNumberField(TEXT("Yaw")), 90.0, 0.01);
		TestEqual(TEXT("level pitch"), (*Rotation)->GetNumberField(TEXT("Pitch")), 0.0, 0.01);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
