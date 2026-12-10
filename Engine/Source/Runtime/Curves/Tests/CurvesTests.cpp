// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Keys, evaluates, compresses, saves and loads a linear color curve and a float curve, in a process without Engine.

#if WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION

#include "Curves/CurveFloat.h"
#include "Curves/CurveLinearColor.h"
#include "Curves/RichCurve.h"
#include "HAL/FileManager.h"
#include "Math/InterpCurvePoint.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "TestHarness.h"
#include "UObject/Class.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include <catch2/catch_approx.hpp>

namespace UE::Curves::Tests
{

static constexpr float GTolerance = 1.e-4f;

static FRichCurve& GetChannel(UCurveLinearColor& Curve, int32 Channel)
{
	return *static_cast<FRichCurve*>(Curve.GetCurves()[Channel].CurveToEdit);
}

// The values every channel is expected to have, before and after the save
static void CheckChannels(UCurveLinearColor& Curve)
{
	const FRichCurve& Red = GetChannel(Curve, 0);
	const FRichCurve& Green = GetChannel(Curve, 1);
	const FRichCurve& Blue = GetChannel(Curve, 2);
	const FRichCurve& Alpha = GetChannel(Curve, 3);

	CHECK(Red.Eval(0.5f) == Catch::Approx(0.5f).margin(GTolerance));
	CHECK(Red.Eval(2.0f) == Catch::Approx(2.0f).margin(GTolerance));
	CHECK(Green.Eval(0.5f) == Catch::Approx(0.5f).margin(GTolerance));
	CHECK(Green.Eval(0.75f) == Catch::Approx(0.5f).margin(GTolerance));
	CHECK(Blue.GetKeyInterpMode(Blue.GetFirstKeyHandle()) == RCIM_Cubic);
	CHECK(Blue.GetKeyTangentMode(Blue.GetFirstKeyHandle()) == RCTM_Auto);
	CHECK(Blue.Eval(0.5f) == Catch::Approx(1.0f).margin(GTolerance));
	CHECK(Blue.Eval(0.25f) == Catch::Approx(Blue.Eval(0.75f)).margin(GTolerance));
	CHECK(Blue.Eval(-0.25f) == Catch::Approx(Blue.Eval(0.75f)).margin(GTolerance));
	CHECK(Alpha.Eval(0.3f) == Catch::Approx(1.0f).margin(GTolerance));

	const FLinearColor Mid = Curve.GetUnadjustedLinearColorValue(0.5f);
	CHECK(Mid.R == Catch::Approx(0.5f).margin(GTolerance));
	CHECK(Mid.B == Catch::Approx(1.0f).margin(GTolerance));
}

TEST_CASE("Curves::Linear color and float curves key, evaluate, compress, save and load", "[Curves]")
{
	const FString RootDir = FPaths::ProjectIntermediateDir() / TEXT("CurvesTests") / FGuid::NewGuid().ToString();
	const FString ContentDir = RootDir / TEXT("Content/");
	const TCHAR* MountPoint = TEXT("/CurvesTests/");
	FPackageName::RegisterMountPoint(MountPoint, ContentDir);
	ON_SCOPE_EXIT
	{
		FPackageName::UnRegisterMountPoint(MountPoint, ContentDir);
		IFileManager::Get().DeleteDirectory(*RootDir, false, true);
	};

	UPackage* Package = CreatePackage(TEXT("/CurvesTests/Gradient"));
	UCurveLinearColor* Curve = NewObject<UCurveLinearColor>(Package, TEXT("Gradient"), RF_Public | RF_Standalone);

	// Columns are time, then red, green, blue and alpha; every key comes in linear
	const TArray<FString> Problems = Curve->CreateCurveFromCSVString(TEXT("0,0,0.25,0,1\n0.5,0.5,0.5,1,1\n1,1,0.75,0,1\n"));
	CHECK(Problems.IsEmpty());

	FRichCurve& Red = GetChannel(*Curve, 0);
	FRichCurve& Green = GetChannel(*Curve, 1);
	FRichCurve& Blue = GetChannel(*Curve, 2);
	REQUIRE(Red.GetNumKeys() == 3);

	Red.PostInfinityExtrap = RCCE_Linear;
	for (auto It = Green.GetKeyHandleIterator(); It; ++It)
	{
		Green.SetKeyInterpMode(*It, RCIM_Constant);
	}
	for (auto It = Blue.GetKeyHandleIterator(); It; ++It)
	{
		Blue.SetKeyInterpMode(*It, RCIM_Cubic);
		Blue.SetKeyTangentMode(*It, RCTM_Auto, false);
	}
	Blue.AutoSetTangents();
	Blue.PreInfinityExtrap = RCCE_Cycle;

	float MinTime = 0.f, MaxTime = 0.f, MinValue = 0.f, MaxValue = 0.f;
	Curve->GetTimeRange(MinTime, MaxTime);
	Curve->GetValueRange(MinValue, MaxValue);
	CHECK(MinTime == 0.f);
	CHECK(MaxTime == 1.f);
	CHECK(MinValue == 0.f);
	CHECK(MaxValue == 1.f);

	// A key handle keeps naming its key after the key's time changes and the keys are re-sorted
	{
		const FKeyHandle Added = Red.AddKey(0.25f, 0.1f);
		CHECK(Red.GetNumKeys() == 4);
		CHECK(Red.GetKeyValue(Added) == Catch::Approx(0.1f));
		Red.SetKeyTime(Added, 0.75f);
		CHECK(Red.GetKeyTime(Added) == Catch::Approx(0.75f));
		CHECK(Red.Eval(0.75f) == Catch::Approx(0.1f).margin(GTolerance));
		Red.DeleteKey(Added);
		CHECK(Red.GetNumKeys() == 3);
		CHECK(!Red.IsKeyHandleValid(Added));
	}

	CheckChannels(*Curve);

	// Adjustments change the adjusted value only; brightness is scaled down, since values clamp at 1 when no key goes over 1
	Curve->AdjustBrightness = 0.5f;
	CHECK(Curve->GetLinearColorValue(0.5f) != Curve->GetUnadjustedLinearColorValue(0.5f));
	Curve->AdjustBrightness = 1.f;
	CHECK(Curve->GetLinearColorValue(0.5f).Equals(Curve->GetUnadjustedLinearColorValue(0.5f), GTolerance));

	// Cubic keys compress within the threshold
	{
		// The times checked fall on the 120 Hz samples the error is measured at
		constexpr float ErrorThreshold = 0.001f;
		FCompressedRichCurve Compressed;
		Blue.CompressCurve(Compressed, ErrorThreshold, 120.f);
		for (float Time = 0.f; Time <= 1.f; Time += 0.125f)
		{
			CHECK(Compressed.Eval(Time, 0.f) == Catch::Approx(Blue.Eval(Time)).margin(ErrorThreshold + GTolerance));
		}
	}

	// Weighted tangents solve for the Bezier parameter at a time: a handle a third of the way across matches the unweighted curve, and a longer one holds the start value longer
	{
		FRichCurve Weighted;
		const FKeyHandle Start = Weighted.AddKey(0.f, 0.f);
		const FKeyHandle End = Weighted.AddKey(1.f, 1.f);
		for (const FKeyHandle Key : { Start, End })
		{
			Weighted.SetKeyInterpMode(Key, RCIM_Cubic);
			Weighted.SetKeyTangentMode(Key, RCTM_User, false);
			Weighted.GetKey(Key).ArriveTangent = 0.f;
			Weighted.GetKey(Key).LeaveTangent = 0.f;
		}
		const float Unweighted = Weighted.Eval(0.25f);

		for (const FKeyHandle Key : { Start, End })
		{
			Weighted.SetKeyTangentWeightMode(Key, RCTWM_WeightedBoth, false);
			Weighted.GetKey(Key).ArriveTangentWeight = 1.f / 3.f;
			Weighted.GetKey(Key).LeaveTangentWeight = 1.f / 3.f;
		}
		CHECK(Weighted.Eval(0.25f) == Catch::Approx(Unweighted).margin(GTolerance));

		Weighted.GetKey(Start).LeaveTangentWeight = 0.9f;
		CHECK(Weighted.Eval(0.25f) < Unweighted - 0.01f);
		CHECK(Weighted.Eval(1.f) == Catch::Approx(1.f).margin(GTolerance));
	}

	// Keys converted from an interp curve point keep its time, value and interp mode, and shifting and scaling move them in time only
	{
		FInterpCurvePoint<float> Point(0.5f, 2.f);
		Point.InterpMode = CIM_Constant;
		FRichCurve Moved;
		Moved.Keys.Add(FRichCurveKey(Point));
		Moved.AddKey(1.f, 4.f);
		CHECK(Moved.Keys[0].InterpMode == RCIM_Constant);
		CHECK(Moved.Eval(0.75f) == Catch::Approx(2.f));

		Moved.ShiftCurve(1.f);
		CHECK(Moved.GetFirstKey().Time == Catch::Approx(1.5f));
		Moved.ScaleCurve(1.5f, 2.f);
		CHECK(Moved.GetLastKey().Time == Catch::Approx(2.5f));
		CHECK(Moved.Eval(2.f) == Catch::Approx(2.f));
		CHECK(Moved.Eval(2.5f) == Catch::Approx(4.f));
	}

	// A float curve asset in the same package; a runtime float curve evaluates its own data until it points at an asset
	UCurveFloat* Float = NewObject<UCurveFloat>(Package, TEXT("Falloff"), RF_Public | RF_Standalone);
	Float->FloatCurve.AddKey(0.f, 1.f);
	Float->FloatCurve.AddKey(1.f, 0.f);
	Float->bIsEventCurve = true;
	CHECK(Float->GetFloatValue(0.25f) == Catch::Approx(0.75f).margin(GTolerance));
	REQUIRE(Float->GetCurves().Num() == 1);
	CHECK(Float->IsValidCurve(Float->GetCurves()[0]));
	{
		FRuntimeFloatCurve Local;
		Local.EditorCurveData.AddKey(0.f, 2.f);
		CHECK(Local.GetRichCurveConst() == &Local.EditorCurveData);
		Local.ExternalCurve = Float;
		CHECK(Local.GetRichCurve() == &Float->FloatCurve);
	}

	const FString Filename = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
	FSavePackageArgs SaveArgs;
	SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
	REQUIRE(UPackage::SavePackage(Package, Curve, *Filename, SaveArgs));

	// The load below has to come from the file
	const TWeakObjectPtr<UCurveLinearColor> Saved = Curve;
	const TWeakObjectPtr<UCurveFloat> SavedFloat = Float;
	for (UObject* Object : { static_cast<UObject*>(Curve), static_cast<UObject*>(Float) })
	{
		Object->ClearFlags(RF_Public | RF_Standalone);
		Object->MarkAsGarbage();
	}
	Package->MarkAsGarbage();
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	REQUIRE(!Saved.IsValid());
	REQUIRE(!SavedFloat.IsValid());

	UPackage* LoadedPackage = LoadPackage(nullptr, TEXT("/CurvesTests/Gradient"), LOAD_None);
	REQUIRE(LoadedPackage);
	UCurveLinearColor* Loaded = FindObject<UCurveLinearColor>(LoadedPackage, TEXT("Gradient"));
	REQUIRE(Loaded);
	CheckChannels(*Loaded);

	// A runtime curve that points at the asset evaluates through it
	FRuntimeCurveLinearColor Runtime;
	Runtime.ExternalCurve = Loaded;
	CHECK(Runtime.GetLinearColorValue(0.5f).Equals(Loaded->GetLinearColorValue(0.5f), GTolerance));

	UCurveFloat* LoadedFloat = FindObject<UCurveFloat>(LoadedPackage, TEXT("Falloff"));
	REQUIRE(LoadedFloat);
	CHECK(LoadedFloat->bIsEventCurve);
	CHECK(LoadedFloat->GetFloatValue(0.25f) == Catch::Approx(0.75f).margin(GTolerance));
	{
		UCurveFloat* Copy = NewObject<UCurveFloat>();
		Copy->FloatCurve = LoadedFloat->FloatCurve;
		CHECK(!(*Copy == *LoadedFloat));
		Copy->bIsEventCurve = true;
		CHECK(*Copy == *LoadedFloat);
	}

	// Every reflected Curves type keeps the /Script/Engine path it had before it moved out of Engine (ScriptPackage=Engine),
	// so saved data, config and string lookups that name it need no redirects. Without Engine, Curves constructs that package.
	CHECK(Loaded->GetClass()->GetPathName() == TEXT("/Script/Engine.CurveLinearColor"));
	CHECK(LoadedFloat->GetClass()->GetPathName() == TEXT("/Script/Engine.CurveFloat"));
	const TCHAR* const MovedTypes[] =
	{
		TEXT("CurveBase"), TEXT("CurveLinearColor"), TEXT("CurveFloat"),
		TEXT("RuntimeCurveLinearColor"), TEXT("RuntimeFloatCurve"), TEXT("IndexedCurve"), TEXT("KeyHandleMap"), TEXT("KeyHandleLookupTable"),
		TEXT("RealCurve"), TEXT("RichCurveKey"), TEXT("RichCurve"), TEXT("CompressedRichCurve"),
		TEXT("ERichCurveInterpMode"), TEXT("ERichCurveExtrapolation"), TEXT("ERichCurveTangentMode"),
		TEXT("ERichCurveTangentWeightMode"), TEXT("ERichCurveCompressionFormat"), TEXT("ERichCurveKeyTimeCompressionFormat"),
	};
	for (const TCHAR* Type : MovedTypes)
	{
		INFO(Type);
		CHECK(FindObject<UField>(nullptr, *FString::Printf(TEXT("/Script/Engine.%s"), Type)) != nullptr);
		CHECK(FindObject<UField>(nullptr, *FString::Printf(TEXT("/Script/Curves.%s"), Type)) == nullptr);
	}
	CHECK(FindObject<UEnum>(nullptr, TEXT("/Script/Engine.ERichCurveInterpMode")) == StaticEnum<ERichCurveInterpMode>());
	CHECK(FindObject<UScriptStruct>(nullptr, TEXT("/Script/Engine.RichCurve")) == FRichCurve::StaticStruct());
}

} // namespace UE::Curves::Tests

#endif // WITH_LOW_LEVEL_TESTS && UE_LLT_WITH_OWN_TEST_INITIALIZATION
