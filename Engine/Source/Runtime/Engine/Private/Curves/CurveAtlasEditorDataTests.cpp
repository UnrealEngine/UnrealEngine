// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Curves/CurveAtlasEditorData.h"
#include "Curves/CurveLinearColor.h"
#include "Curves/CurveLinearColorAtlas.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "RenderCooker/TextureBuildData.h"
#include "UObject/Linker.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectHash.h"

namespace UE::Engine::CurveAtlasTests
{

static void SetConstantColor(UCurveLinearColor& Curve, const FLinearColor& Color)
{
	for (FRichCurve& Channel : Curve.FloatCurves)
	{
		Channel.Reset();
	}
	Curve.FloatCurves[0].AddKey(0.0f, Color.R);
	Curve.FloatCurves[1].AddKey(0.0f, Color.G);
	Curve.FloatCurves[2].AddKey(0.0f, Color.B);
	Curve.FloatCurves[3].AddKey(0.0f, Color.A);
}

static bool RowHasColor(UCurveLinearColorAtlas& Atlas, int32 Row, const FLinearColor& Color)
{
	FTextureSource& Source = Atlas.GetPartial<FTextureBuildData>().Source;
	const int32 Width = Source.GetSizeX();
	const FFloat16Color* Pixels = reinterpret_cast<const FFloat16Color*>(Source.LockMipReadOnly(0));
	if (Pixels == nullptr)
	{
		return false;
	}
	bool bMatches = Row < Source.GetSizeY();
	for (int32 X = 0; bMatches && X < Width; ++X)
	{
		bMatches = Pixels[Row * Width + X].GetFloats().Equals(Color, 0.01f);
	}
	Source.UnlockMip(0);
	return bMatches;
}

static void NotifyPropertyChanged(UObject& Object, FName PropertyName)
{
	FPropertyChangedEvent Event(FindFProperty<FProperty>(Object.GetClass(), PropertyName));
	Object.PostEditChangeProperty(Event);
}

} // namespace UE::Engine::CurveAtlasTests

// What the editor does with an atlas: bake each curve into its row, bake again when a curve or the atlas is edited,
// keep the texture adjustments while they are disabled, and bake again on load.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCurveAtlasBakesCurvesAndFollowsEditsTest,
	"System.Engine.Curves.CurveAtlas.BakesCurvesAndFollowsEdits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCurveAtlasBakesCurvesAndFollowsEditsTest::RunTest(const FString& Parameters)
{
	using namespace UE::Engine::CurveAtlasTests;

	const FString PackageName = FString::Printf(TEXT("/Temp/CurveAtlasTests/Atlas_%s"), *FGuid::NewGuid().ToString());
	const FString Filename = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetAssetPackageExtension());

	UPackage* Package = CreatePackage(*PackageName);
	UCurveLinearColor* Red = NewObject<UCurveLinearColor>(Package, TEXT("Red"), RF_Public | RF_Standalone);
	UCurveLinearColor* Blue = NewObject<UCurveLinearColor>(Package, TEXT("Blue"), RF_Public | RF_Standalone);
	SetConstantColor(*Red, FLinearColor::Red);
	SetConstantColor(*Blue, FLinearColor::Blue);
	UCurveLinearColorAtlas* Atlas = NewObject<UCurveLinearColorAtlas>(Package, TEXT("Atlas"), RF_Public | RF_Standalone);
	FCurveAtlasEditorData& EditorData = Atlas->GetPartial<FCurveAtlasEditorData>();
	FTextureBuildData& BuildData = Atlas->GetPartial<FTextureBuildData>();

	const auto ReleasePackage = [](UPackage* PackageToRelease)
	{
		ForEachObjectWithPackage(PackageToRelease, [](UObject* Object)
			{
				Object->ClearFlags(RF_Public | RF_Standalone);
				return true;
			});
	};
	ON_SCOPE_EXIT
	{
		if (UPackage* LoadedPackage = FindPackage(nullptr, *PackageName))
		{
			ResetLoaders(LoadedPackage);
			ReleasePackage(LoadedPackage);
		}
		IFileManager::Get().Delete(*Filename, false, false, true);
	};

	// Each row is one curve, so mips would blend neighboring curves
	UTEST_EQUAL(TEXT("A new atlas has no mips"), BuildData.MipGenSettings.GetValue(), TMGS_NoMipmaps);
	UTEST_FALSE(TEXT("A new atlas applies its adjustments"), static_cast<bool>(EditorData.bDisableAllAdjustments));

	Atlas->TextureSize = 4;
	Atlas->GradientCurves = { Red, Blue };
	NotifyPropertyChanged(*Atlas, GET_MEMBER_NAME_CHECKED(UCurveLinearColorAtlas, GradientCurves));
	UTEST_EQUAL(TEXT("The source is one texture-width row per curve"), FIntPoint(BuildData.Source.GetSizeX(), BuildData.Source.GetSizeY()), FIntPoint(4, 2));
	UTEST_TRUE(TEXT("The first row is the first curve"), RowHasColor(*Atlas, 0, FLinearColor::Red));
	UTEST_TRUE(TEXT("The second row is the second curve"), RowHasColor(*Atlas, 1, FLinearColor::Blue));

	float Position = -1.0f;
	UTEST_TRUE(TEXT("The second curve is in the atlas"), Atlas->GetCurvePosition(Blue, Position));
	UTEST_EQUAL(TEXT("The position of a curve is its row"), Position, 1.0f);

	SetConstantColor(*Red, FLinearColor::Green);
	Red->OnUpdateCurve.Broadcast(Red, EPropertyChangeType::ValueSet);
	UTEST_TRUE(TEXT("Editing a curve bakes its row again"), RowHasColor(*Atlas, 0, FLinearColor::Green));

	BuildData.AdjustBrightness = 2.0f;
	EditorData.bDisableAllAdjustments = true;
	NotifyPropertyChanged(*Atlas, GET_MEMBER_NAME_CHECKED(FCurveAtlasEditorData, bDisableAllAdjustments));
	UTEST_EQUAL(TEXT("Disabling the adjustments resets them"), BuildData.AdjustBrightness, 1.0f);
	FProperty* AdjustBrightnessProperty = FindFProperty<FProperty>(UCurveLinearColorAtlas::StaticClass(), GET_MEMBER_NAME_CHECKED(FTextureBuildData, AdjustBrightness));
	UTEST_FALSE(TEXT("Disabled adjustments can't be edited"), Atlas->CanEditChange(AdjustBrightnessProperty));
	EditorData.bDisableAllAdjustments = false;
	NotifyPropertyChanged(*Atlas, GET_MEMBER_NAME_CHECKED(FCurveAtlasEditorData, bDisableAllAdjustments));
	UTEST_EQUAL(TEXT("Enabling the adjustments restores them"), BuildData.AdjustBrightness, 2.0f);
	UTEST_TRUE(TEXT("Enabled adjustments can be edited"), Atlas->CanEditChange(AdjustBrightnessProperty));

	Atlas->GradientCurves = { Blue };
	Red->OnUpdateCurve.Broadcast(Red, EPropertyChangeType::ValueSet);
	UTEST_FALSE(TEXT("A curve removed from the atlas stops notifying it"), Red->OnUpdateCurve.IsBoundToObject(Atlas));
	Atlas->GradientCurves = { Red, Blue };
	NotifyPropertyChanged(*Atlas, GET_MEMBER_NAME_CHECKED(UCurveLinearColorAtlas, GradientCurves));

	EditorData.bDisableAllAdjustments = true;
	NotifyPropertyChanged(*Atlas, GET_MEMBER_NAME_CHECKED(FCurveAtlasEditorData, bDisableAllAdjustments));
	// The saved texture source keeps the blue row, so only a bake on load shows the black curve
	SetConstantColor(*Blue, FLinearColor::Black);
	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Standalone;
	SaveArgs.SaveFlags = SAVE_NoError;
	const bool bSaved = UPackage::SavePackage(Package, nullptr, *Filename, SaveArgs);
	Package->Rename(*MakeUniqueObjectName(nullptr, UPackage::StaticClass(), FName(*(PackageName + TEXT("_Unloaded")))).ToString(), nullptr,
		REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
	ReleasePackage(Package);
	UTEST_TRUE(TEXT("The atlas package is saved"), bSaved);

	UCurveLinearColorAtlas* Loaded = LoadObject<UCurveLinearColorAtlas>(nullptr, *(PackageName + TEXT(".Atlas")));
	UTEST_NOT_NULL(TEXT("The atlas loads"), Loaded);
	UTEST_TRUE(TEXT("The disabled adjustments are saved"), static_cast<bool>(Loaded->GetPartial<FCurveAtlasEditorData>().bDisableAllAdjustments));
	UTEST_EQUAL(TEXT("The curves load with the atlas"), Loaded->GradientCurves.Num(), 2);
	UTEST_TRUE(TEXT("Loading bakes the first curve"), RowHasColor(*Loaded, 0, FLinearColor::Green));
	UTEST_TRUE(TEXT("Loading bakes the second curve"), RowHasColor(*Loaded, 1, FLinearColor::Black));

	UCurveLinearColor* LoadedBlue = Loaded->GradientCurves[1];
	SetConstantColor(*LoadedBlue, FLinearColor::White);
	LoadedBlue->OnUpdateCurve.Broadcast(LoadedBlue, EPropertyChangeType::ValueSet);
	UTEST_TRUE(TEXT("A loaded atlas follows the edits of its curves"), RowHasColor(*Loaded, 1, FLinearColor::White));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
