// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "ImageCore.h"
#include "Misc/App.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "ResourceSource.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "StylizedTextureSynthesisConfig.h"
#include "TextureModel.h"
#include "TextureSynthesisConfig.h"
#include "TextureSynthesisTestModel.h"
#include "TextureSynthesisTestUtils.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

/**
 * Tests of the documented contracts of FTextureModel and UTextureSynthesisConfig that the end-to-end tests do not reach:
 * the strict config reader, the head mesh refusals, the picker pixel rule, the picker position of a color, the config reload
 * and its console command, the ownership of a started request, and Clear of a config asset. Only the request ownership test
 * renders.
 */
namespace UE::TextureSynthesis::Tests
{
	/** A new empty folder under Saved/TextureSynthesisContractTests for one test, deleted when the object goes. */
	struct FContractTestFolder
	{
		FString Path;

		FContractTestFolder()
			: Path(FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("TextureSynthesisContractTests") / FGuid::NewGuid().ToString()))
		{
			IFileManager::Get().MakeDirectory(*Path, true);
		}

		~FContractTestFolder()
		{
			IFileManager::Get().DeleteDirectory(*Path, false, true);
		}
	};

	/** The process config of the default model source as a JSON object. */
	static TSharedPtr<FJsonObject> ReadBundledConfig(FString& OutError)
	{
		const TSharedPtr<const IResourceSource> Source = GetDefaultResourceSource(OutError);
		FString Text;
		if (!Source.IsValid() || !ReadResourceText(*Source, TEXT("Config/texture_synthesis.json"), Text, OutError))
		{
			return nullptr;
		}
		TSharedPtr<FJsonObject> Root;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid())
		{
			OutError = TEXT("The bundled process config is not JSON.");
			return nullptr;
		}
		return Root;
	}

	static bool WriteConfig(const TSharedRef<FJsonObject>& Root, const FString& Path)
	{
		FString Json;
		FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&Json));
		return FFileHelper::SaveStringToFile(Json, *Path);
	}

	/** A copy of a JSON object, so that each case changes its own config. */
	static TSharedRef<FJsonObject> CopyJson(const TSharedRef<FJsonObject>& Root)
	{
		FString Json;
		FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&Json));
		TSharedPtr<FJsonObject> Copy;
		FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Copy);
		return Copy.ToSharedRef();
	}
}

/** The config reader refuses a file with an unknown field, a value of the wrong type or a value out of range, and the reason names the field. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisContractBrokenConfigTest,
	"TextureSynthesis.Contract.BrokenConfigIsRefused", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisContractBrokenConfigTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	FString Error;
	const TSharedPtr<FJsonObject> Bundled = ReadBundledConfig(Error);
	if (!TestTrueWithError(*this, TEXT("The bundled config reads"), Bundled.IsValid(), Error))
	{
		return false;
	}
	FContractTestFolder Folder;

	// The unchanged copy loads, so that each refusal below comes from the one change of its case.
	const FString ValidPath = Folder.Path / TEXT("valid.json");
	FTextureModel Model;
	if (!TestTrue(TEXT("The unchanged config is written"), WriteConfig(Bundled.ToSharedRef(), ValidPath))
		|| !TestTrueWithError(*this, TEXT("The unchanged config loads"), Model.Load(ValidPath, Error), Error))
	{
		return false;
	}

	struct FCase
	{
		const TCHAR* Name;
		const TCHAR* Field;
		TFunction<void(FJsonObject&)> Change;
	};
	const FCase Cases[] = {
		{ TEXT("an unknown field"), TEXT("unknown_contract_test_field"), [](FJsonObject& Root) { Root.SetNumberField(TEXT("unknown_contract_test_field"), 1.0); } },
		{ TEXT("a value of the wrong type"), TEXT("head_scale"), [](FJsonObject& Root) { Root.GetObjectField(TEXT("bake"))->SetStringField(TEXT("head_scale"), TEXT("large")); } },
		{ TEXT("a value out of range"), TEXT("samples_per_axis"), [](FJsonObject& Root) { Root.GetObjectField(TEXT("bake"))->SetNumberField(TEXT("samples_per_axis"), 1000000.0); } },
	};
	for (const FCase& Case : Cases)
	{
		const TSharedRef<FJsonObject> Broken = CopyJson(Bundled.ToSharedRef());
		Case.Change(*Broken);
		const FString Path = Folder.Path / FString::Printf(TEXT("broken_%s.json"), Case.Field);
		if (!TestTrue(FString::Printf(TEXT("The config with %s is written"), Case.Name), WriteConfig(Broken, Path)))
		{
			continue;
		}
		FTextureModel BrokenModel;
		FString LoadError;
		TestFalse(FString::Printf(TEXT("A config with %s does not load"), Case.Name), BrokenModel.Load(Path, LoadError));
		TestFalse(FString::Printf(TEXT("A config with %s leaves the object not valid"), Case.Name), BrokenModel.IsValid());
		TestTrue(FString::Printf(TEXT("The refusal of %s names the field %s: %s"), Case.Name, Case.Field, *LoadError), LoadError.Contains(Case.Field));
		AddInfo(FString::Printf(TEXT("TSContract config with %s: %s"), Case.Name, *LoadError));
	}
	return true;
}

/**
 * SetHeadMesh refuses a broken view (corners not a multiple of three, UVs that do not match the corners, a value that is
 * not finite), UVs of no known layout, and, with the test head, a mirrored UV set and a layout other than Expected. A
 * refusal changes nothing.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisContractHeadMeshRefusalsTest,
	"TextureSynthesis.Contract.HeadMeshRefusals", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisContractHeadMeshRefusalsTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	FTextureModel Model;
	FString Error;
	if (!TestTrueWithError(*this, TEXT("The model loads"), Model.Load(FString(), Error), Error))
	{
		return false;
	}

	// A small closed solid (a tetrahedron) whose UVs fill no known layout.
	const FVector3f A(0.0f, 0.0f, 0.0f), B(10.0f, 0.0f, 0.0f), C(0.0f, 10.0f, 0.0f), D(0.0f, 0.0f, 10.0f);
	const TArray<FVector3f> Positions = { A, C, B, A, B, D, A, D, C, B, C, D };
	TArray<FVector2f> UVs;
	for (int32 Index = 0; Index < Positions.Num(); ++Index)
	{
		UVs.Add(FVector2f(0.01f * static_cast<float>(Index % 3), 0.01f * static_cast<float>(Index / 3)));
	}
	TArray<FVector3f> NotFinite = Positions;
	NotFinite[4].Y = std::numeric_limits<float>::quiet_NaN();

	struct FCase
	{
		const TCHAR* Name;
		TConstArrayView<FVector3f> Positions;
		TConstArrayView<FVector2f> UVs;
	};
	const FCase Cases[] = {
		{ TEXT("an empty view"), {}, {} },
		{ TEXT("corners that are not a multiple of three"), TConstArrayView<FVector3f>(Positions).Left(4), TConstArrayView<FVector2f>(UVs).Left(4) },
		{ TEXT("fewer UVs than corners"), Positions, TConstArrayView<FVector2f>(UVs).Left(9) },
		{ TEXT("a position that is not finite"), NotFinite, UVs },
		{ TEXT("UVs of no known layout"), Positions, UVs },
	};
	for (const FCase& Case : Cases)
	{
		FHeadMeshView View;
		View.Positions = Case.Positions;
		View.UVs = Case.UVs;
		FString RefusalError;
		TestFalse(FString::Printf(TEXT("SetHeadMesh refuses %s"), Case.Name), Model.SetHeadMesh(View, EHeadLayout::Auto, RefusalError));
		TestFalse(FString::Printf(TEXT("The refusal of %s says why"), Case.Name), RefusalError.IsEmpty());
		TestFalse(FString::Printf(TEXT("After the refusal of %s there is no head"), Case.Name), Model.HasHeadMesh());
		AddInfo(FString::Printf(TEXT("TSContract head mesh with %s: %s"), Case.Name, *RefusalError));
	}

	FHeadMesh Head;
	const ETestHeadResult HeadResult = LoadTestHead(*this, Head);
	if (HeadResult != ETestHeadResult::Loaded)
	{
		return HeadResult == ETestHeadResult::Missing;
	}
	// The UVs of the second and third corner of every triangle swapped: the same islands, each mirrored.
	FHeadMesh Mirrored = Head;
	for (int32 Corner = 0; Corner + 2 < Mirrored.UVs.Num(); Corner += 3)
	{
		Swap(Mirrored.UVs[Corner + 1], Mirrored.UVs[Corner + 2]);
	}
	FString MirroredError;
	TestFalse(TEXT("SetHeadMesh refuses a mirrored UV set"), Model.SetHeadMesh(Mirrored.GetView(), EHeadLayout::Auto, MirroredError));
	TestEqual(FString::Printf(TEXT("The mirrored UV set is reported as such: %s"), *MirroredError), Model.GetHeadLayoutReport().Status, FString(TEXT("MirroredUV")));
	FString ExpectedError;
	TestFalse(TEXT("SetHeadMesh refuses the FNv1 head when FNv2 is expected"), Model.SetHeadMesh(Head.GetView(), EHeadLayout::FNv2, ExpectedError));
	TestTrue(FString::Printf(TEXT("The refusal names both layouts: %s"), *ExpectedError), ExpectedError.Contains(TEXT("FNv1")) && ExpectedError.Contains(TEXT("FNv2")));
	TestEqual(TEXT("The detection still reports FNv1"), Model.GetHeadLayoutReport().Layout, EHeadLayout::FNv1);
	TestFalse(TEXT("After the refusals there is no head"), Model.HasHeadMesh());
	return true;
}

/**
 * GetPickerColor evaluates the 512 slice with the app's pixel rule: column min(511, int(X * 512)), row round((1 - Y) * 511)
 * with halves to even. Its colors equal the pixels of GetPickerSlice at 512; GetPickerSliceForTint inverts
 * GetPickerSliceTint; a slice out of range is refused.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisContractPickerPixelRuleTest,
	"TextureSynthesis.Contract.PickerPixelRule", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisContractPickerPixelRuleTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	FTextureModel Model;
	FString Error;
	if (!TestTrueWithError(*this, TEXT("The model loads"), Model.Load(FString(), Error), Error))
	{
		return false;
	}
	const int32 NumSlices = Model.GetNumPickerSlices();
	TestEqual(TEXT("Each picker has 37 slices"), NumSlices, 37);
	constexpr int32 SliceSize = 512;
	const double Positions[] = { 0.0, 0.25, 0.5, 1.0 - 10.5 / 511.0, 0.999, 1.0 };
	int32 NumChecked = 0;
	for (const EColorPicker Picker : { EColorPicker::SkinTone, EColorPicker::LipColor })
	{
		const TCHAR* PickerName = Picker == EColorPicker::SkinTone ? TEXT("skin tone") : TEXT("lip color");
		for (const int32 Slice : { 0, 18, NumSlices - 1 })
		{
			TestEqual(FString::Printf(TEXT("The %s slice of the Tint of slice %d is slice %d"), PickerName, Slice, Slice),
				Model.GetPickerSliceForTint(Picker, Model.GetPickerSliceTint(Picker, Slice)), Slice);
			FImage Image;
			const bool bSlice = Model.GetPickerSlice(Picker, Slice, SliceSize, Image, Error);
			if (!TestTrueWithError(*this, FString::Printf(TEXT("The %s slice %d renders at %d"), PickerName, Slice, SliceSize), bSlice, Error)
				|| !TestTrue(TEXT("The slice is a BGRA8 image of the size"), Image.Format == ERawImageFormat::BGRA8 && Image.SizeX == SliceSize && Image.SizeY == SliceSize))
			{
				return false;
			}
			const TArrayView64<FColor> Pixels = Image.AsBGRA8();
			for (const double X : Positions)
			{
				for (const double Y : Positions)
				{
					FColor Color;
					const bool bColor = Model.GetPickerColor(Picker, Slice, X, Y, Color, Error);
					if (!TestTrueWithError(*this, FString::Printf(TEXT("The %s color of slice %d at (%g, %g)"), PickerName, Slice, X, Y), bColor, Error))
					{
						continue;
					}
					const int32 Column = FMath::Min(SliceSize - 1, static_cast<int32>(X * SliceSize));
					const int32 Row = static_cast<int32>(FMath::RoundHalfToEven((1.0 - Y) * (SliceSize - 1)));
					const FColor Expected = Pixels[static_cast<int64>(Row) * SliceSize + Column];
					TestTrue(FString::Printf(TEXT("The %s color of slice %d at (%g, %g) is the pixel (%d, %d) of the slice: %s against %s"), PickerName, Slice, X, Y,
						Column, Row, *Color.ToHex(), *Expected.ToHex()), Color.R == Expected.R && Color.G == Expected.G && Color.B == Expected.B && Color.A == 255);
					++NumChecked;
				}
			}
		}
		FColor Unused;
		FString RangeError;
		TestFalse(FString::Printf(TEXT("A %s slice out of range is refused"), PickerName), Model.GetPickerColor(Picker, NumSlices, 0.5, 0.5, Unused, RangeError));
	}
	AddInfo(FString::Printf(TEXT("TSContract picker pixel rule: %d positions checked"), NumChecked));
	return true;
}

namespace UE::TextureSynthesis::Tests
{
	static int32 SquaredByteDistance(const FColor& A, const FColor& B)
	{
		const int32 R = static_cast<int32>(A.R) - static_cast<int32>(B.R);
		const int32 G = static_cast<int32>(A.G) - static_cast<int32>(B.G);
		const int32 Bl = static_cast<int32>(A.B) - static_cast<int32>(B.B);
		return R * R + G * G + Bl * Bl;
	}

	static bool IsSamePosition(const FPickerPosition& A, const FPickerPosition& B)
	{
		return A.SliceIndex == B.SliceIndex && A.X == B.X && A.Y == B.Y && A.Color == B.Color && A.bExact == B.bExact && A.Distance == B.Distance;
	}

	static FString DescribePosition(const FPickerPosition& Position)
	{
		return FString::Printf(TEXT("slice %d at (%.6f, %.6f), color %02X%02X%02X, exact %s, distance %.6f"), Position.SliceIndex, Position.X, Position.Y,
			Position.Color.R, Position.Color.G, Position.Color.B, Position.bExact ? TEXT("yes") : TEXT("no"), Position.Distance);
	}
}

/**
 * GetPickerPosition inverts GetPickerColor: every color that GetPickerColor returns is found exactly, in its slice, at
 * a position whose color GetPickerColor returns again, and a repeated call gives the same position. For a color of the
 * picker or not, no pixel of the returned slice is nearer to the request than the returned color. An unloaded model
 * refuses, and the alpha of the request does not change the result.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisContractPickerPositionTest,
	"TextureSynthesis.Contract.PickerPosition", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisContractPickerPositionTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	FTextureModel Unloaded;
	FPickerPosition Refused;
	FString RefusalError;
	TestFalse(TEXT("An unloaded model refuses GetPickerPosition"), Unloaded.GetPickerPosition(EColorPicker::SkinTone, FColor(150, 100, 80), Refused, RefusalError));
	TestFalse(TEXT("The refusal of an unloaded model says why"), RefusalError.IsEmpty());

	FTextureModel Model;
	FString Error;
	if (!TestTrueWithError(*this, TEXT("The model loads"), Model.Load(FString(), Error), Error))
	{
		return false;
	}
	const int32 NumSlices = Model.GetNumPickerSlices();
	if (!TestEqual(TEXT("Each picker has 37 slices"), NumSlices, 37))
	{
		return false;
	}
	constexpr int32 SliceSize = 512;

	int32 NumCalls = 0;
	double TotalSeconds = 0.0;
	double LongestSeconds = 0.0;
	auto Locate = [&Model, &NumCalls, &TotalSeconds, &LongestSeconds](EColorPicker Picker, const FColor& Color, FPickerPosition& OutPosition, FString& OutError)
	{
		const double Start = FPlatformTime::Seconds();
		const bool bFound = Model.GetPickerPosition(Picker, Color, OutPosition, OutError);
		const double Seconds = FPlatformTime::Seconds() - Start;
		++NumCalls;
		TotalSeconds += Seconds;
		LongestSeconds = FMath::Max(LongestSeconds, Seconds);
		return bFound;
	};

	const int32 Slices[] = { 0, 1, 2, 5, 9, 17, 18, 19, 27, 34, 35, 36 };
	const double Grid[] = { 0.0, 0.02, 0.35, 0.65, 0.98, 1.0 };
	int32 NumRoundTrips = 0;
	int32 NumOtherSlice = 0;
	int32 LargestSliceDifference = 0;
	double LargestXDifference = 0.0;
	double LargestYDifference = 0.0;
	int32 NumSliceChecks = 0;
	int32 NumOutsideFixed = 0;
	int32 NumOutside = 0;
	for (const EColorPicker Picker : { EColorPicker::SkinTone, EColorPicker::LipColor })
	{
		const TCHAR* PickerName = Picker == EColorPicker::SkinTone ? TEXT("skin tone") : TEXT("lip color");

		// 1 and 2. Round trips from picker colors, and a repeated call on the returned color.
		for (const int32 Slice : Slices)
		{
			for (const double X : Grid)
			{
				for (const double Y : Grid)
				{
					FColor Color(0, 0, 0, 255);
					if (!TestTrueWithError(*this, FString::Printf(TEXT("The %s color of slice %d at (%g, %g)"), PickerName, Slice, X, Y),
						Model.GetPickerColor(Picker, Slice, X, Y, Color, Error), Error))
					{
						continue;
					}
					FPickerPosition Position;
					if (!TestTrueWithError(*this, FString::Printf(TEXT("The %s position of %s"), PickerName, *Color.ToHex()), Locate(Picker, Color, Position, Error), Error))
					{
						continue;
					}
					++NumRoundTrips;
					const FString Case = FString::Printf(TEXT("%s slice %d at (%g, %g), color %s -> %s"), PickerName, Slice, X, Y, *Color.ToHex(), *DescribePosition(Position));
					TestTrue(FString::Printf(TEXT("The position of a picker color is exact: %s"), *Case), Position.bExact && Position.Distance == 0.0 && Position.Color == Color);
					FColor Back(0, 0, 0, 255);
					const bool bBack = Model.GetPickerColor(Picker, Position.SliceIndex, Position.X, Position.Y, Back, Error);
					TestTrue(FString::Printf(TEXT("GetPickerColor at the returned position gives the color back: %s"), *Case), bBack && Back == Color);
					const int32 SliceDifference = FMath::Abs(Position.SliceIndex - Slice);
					TestTrue(FString::Printf(TEXT("The returned slice is the original slice: %s"), *Case), SliceDifference == 0);
					TestTrue(FString::Printf(TEXT("X and Y are in 0 to 1: %s"), *Case), Position.X >= 0.0 && Position.X <= 1.0 && Position.Y >= 0.0 && Position.Y <= 1.0);
					NumOtherSlice += SliceDifference != 0 ? 1 : 0;
					LargestSliceDifference = FMath::Max(LargestSliceDifference, SliceDifference);
					LargestXDifference = FMath::Max(LargestXDifference, FMath::Abs(Position.X - X));
					LargestYDifference = FMath::Max(LargestYDifference, FMath::Abs(Position.Y - Y));

					FPickerPosition Again;
					if (TestTrueWithError(*this, FString::Printf(TEXT("The %s position of the returned color %s"), PickerName, *Position.Color.ToHex()),
						Locate(Picker, Position.Color, Again, Error), Error))
					{
						TestTrue(FString::Printf(TEXT("The returned color gives the same position: %s, then %s"), *Case, *DescribePosition(Again)), IsSamePosition(Position, Again));
					}
				}
			}
		}

		// 3. The returned pixel is a nearest pixel of the returned slice, by the slice image.
		FColor Center(0, 0, 0, 255);
		FColor Low(0, 0, 0, 255);
		FColor High(0, 0, 0, 255);
		if (!TestTrueWithError(*this, FString::Printf(TEXT("The %s colors of the picker cases"), PickerName),
			Model.GetPickerColor(Picker, 18, 0.5, 0.5, Center, Error) && Model.GetPickerColor(Picker, 4, 0.2, 0.8, Low, Error)
				&& Model.GetPickerColor(Picker, 32, 0.8, 0.3, High, Error), Error))
		{
			continue;
		}
		FColor Moved = Center;
		Moved.G = static_cast<uint8>(Moved.G <= 215 ? Moved.G + 40 : Moved.G - 40);
		struct FColorCase
		{
			const TCHAR* Name;
			FColor Color;
			bool bInPicker;
		};
		const FColorCase ColorCases[] = {
			{ TEXT("pure green"), FColor(0, 255, 0), false },
			{ TEXT("black"), FColor(0, 0, 0), false },
			{ TEXT("white"), FColor(255, 255, 255), false },
			{ TEXT("mid grey"), FColor(128, 128, 128), false },
			{ TEXT("the center color with green moved 40 levels"), Moved, false },
			{ TEXT("the center color of slice 18"), Center, true },
			{ TEXT("the color of slice 4 at (0.2, 0.8)"), Low, true },
			{ TEXT("the color of slice 32 at (0.8, 0.3)"), High, true },
		};
		for (const FColorCase& ColorCase : ColorCases)
		{
			FPickerPosition Position;
			if (!TestTrueWithError(*this, FString::Printf(TEXT("The %s position of %s"), PickerName, ColorCase.Name), Locate(Picker, ColorCase.Color, Position, Error), Error))
			{
				continue;
			}
			const FString Case = FString::Printf(TEXT("%s %s %s -> %s"), PickerName, ColorCase.Name, *ColorCase.Color.ToHex(), *DescribePosition(Position));
			AddInfo(FString::Printf(TEXT("TSContract picker position: %s"), *Case));
			FImage Image;
			if (!TestTrueWithError(*this, FString::Printf(TEXT("The returned slice renders: %s"), *Case), Model.GetPickerSlice(Picker, Position.SliceIndex, SliceSize, Image, Error), Error)
				|| !TestTrue(TEXT("The slice is a BGRA8 image of the size"), Image.Format == ERawImageFormat::BGRA8 && Image.SizeX == SliceSize && Image.SizeY == SliceSize))
			{
				continue;
			}
			++NumSliceChecks;
			const TArrayView64<FColor> Pixels = Image.AsBGRA8();
			int32 Nearest = std::numeric_limits<int32>::max();
			for (const FColor& Pixel : Pixels)
			{
				Nearest = FMath::Min(Nearest, SquaredByteDistance(Pixel, ColorCase.Color));
			}
			const int32 Returned = SquaredByteDistance(Position.Color, ColorCase.Color);
			TestTrue(FString::Printf(TEXT("No pixel of the returned slice is nearer than the returned color (%d against %d): %s"), Nearest, Returned, *Case), Nearest >= Returned);
			const int32 Column = FMath::Min(SliceSize - 1, static_cast<int32>(Position.X * SliceSize));
			const int32 Row = static_cast<int32>(FMath::RoundHalfToEven((1.0 - Position.Y) * (SliceSize - 1)));
			const FColor AtPosition = Pixels[static_cast<int64>(Row) * SliceSize + Column];
			TestTrue(FString::Printf(TEXT("The slice pixel (%d, %d) at the returned position is the returned color (%s): %s"), Column, Row, *AtPosition.ToHex(), *Case),
				AtPosition == Position.Color);
			if (ColorCase.bInPicker)
			{
				TestTrue(FString::Printf(TEXT("A picker color is found exactly: %s"), *Case), Position.bExact && Position.Distance == 0.0 && Position.Color == ColorCase.Color);
				continue;
			}
			TestTrue(FString::Printf(TEXT("A color outside the picker is not exact: %s"), *Case), !Position.bExact && Position.Distance > 0.0);
			TestTrue(FString::Printf(TEXT("The distance is the root of the squared byte distance %d: %s"), Returned, *Case), Position.Distance == FMath::Sqrt(static_cast<double>(Returned)));

			// The returned color is a picker color, so it is found exactly; the rule does not promise the same position.
			FPickerPosition Again;
			if (TestTrueWithError(*this, FString::Printf(TEXT("The %s position of the returned color %s"), PickerName, *Position.Color.ToHex()),
				Locate(Picker, Position.Color, Again, Error), Error))
			{
				TestTrue(FString::Printf(TEXT("The returned color is found exactly: %s, then %s"), *Case, *DescribePosition(Again)), Again.bExact && Again.Color == Position.Color);
				++NumOutside;
				NumOutsideFixed += (Again.SliceIndex == Position.SliceIndex && Again.X == Position.X && Again.Y == Position.Y) ? 1 : 0;
			}
		}

		// 4. The alpha of the request does not change the result.
		FPickerPosition Opaque;
		FPickerPosition Transparent;
		FPickerPosition Translucent;
		FColor TransparentColor = Moved;
		TransparentColor.A = 0;
		FColor TranslucentColor = Moved;
		TranslucentColor.A = 128;
		if (TestTrueWithError(*this, FString::Printf(TEXT("The %s positions of one color with three alphas"), PickerName),
			Locate(Picker, Moved, Opaque, Error) && Locate(Picker, TransparentColor, Transparent, Error) && Locate(Picker, TranslucentColor, Translucent, Error), Error))
		{
			TestTrue(FString::Printf(TEXT("The %s alpha of the request does not change the result"), PickerName),
				IsSamePosition(Opaque, Transparent) && IsSamePosition(Opaque, Translucent));
		}
	}

	AddInfo(FString::Printf(TEXT("TSContract picker position: %d positions checked: %d round trips with a repeated call, %d colors against the whole returned slice"),
		NumRoundTrips + NumSliceChecks, NumRoundTrips, NumSliceChecks));
	AddInfo(FString::Printf(TEXT("TSContract picker position: the returned slice differs from the original slice in %d of %d round trips, by at most %d slices"),
		NumOtherSlice, NumRoundTrips, LargestSliceDifference));
	AddInfo(FString::Printf(TEXT("TSContract picker position: largest |X - x| %.6f and largest |Y - y| %.6f over the round trips"), LargestXDifference, LargestYDifference));
	AddInfo(FString::Printf(TEXT("TSContract picker position: the returned color of a color outside the picker gives the same position again in %d of %d cases"),
		NumOutsideFixed, NumOutside));
	AddInfo(FString::Printf(TEXT("TSContract picker position: one GetPickerPosition call takes %.3f ms on average and %.3f ms at most (%d calls)"),
		NumCalls > 0 ? 1000.0 * TotalSeconds / NumCalls : 0.0, 1000.0 * LongestSeconds, NumCalls));
	return true;
}

/**
 * GetPickerPosition against a second implementation of its rule, which searches the slices of the app's picker generator:
 * the slice, the pixel, the color and the squared byte distance of colors that the pickers hold and of colors that they do
 * not hold. Each case has one winner by a clear margin, so the rounding of the last bit does not decide it.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisContractPickerPositionReferenceTest,
	"TextureSynthesis.Contract.PickerPositionReference", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisContractPickerPositionReferenceTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	struct FReferenceCase
	{
		EColorPicker Picker;
		uint8 R;
		uint8 G;
		uint8 B;
		int32 Slice;
		int32 Column;
		int32 Row;
		uint8 FoundR;
		uint8 FoundG;
		uint8 FoundB;
		int32 SquaredByteDistance;
	};
	// Picker, requested R, G, B, then the expected slice, column, row, color R, G, B and squared byte distance.
	static const FReferenceCase Cases[] = {
		{ EColorPicker::SkinTone, 244, 168, 213, 0, 0, 511, 244, 168, 213, 0 },
		{ EColorPicker::SkinTone, 114, 11, 0, 0, 489, 21, 114, 11, 0, 0 },
		{ EColorPicker::SkinTone, 166, 78, 92, 1, 256, 255, 166, 78, 92, 0 },
		{ EColorPicker::SkinTone, 217, 114, 110, 2, 128, 129, 217, 114, 110, 0 },
		{ EColorPicker::SkinTone, 246, 146, 119, 9, 52, 51, 246, 146, 119, 0 },
		{ EColorPicker::SkinTone, 178, 116, 90, 17, 214, 197, 178, 116, 90, 0 },
		{ EColorPicker::SkinTone, 155, 103, 83, 18, 256, 260, 155, 103, 83, 0 },
		{ EColorPicker::SkinTone, 255, 169, 120, 18, 0, 2, 255, 169, 120, 0 },
		{ EColorPicker::SkinTone, 29, 17, 28, 18, 511, 511, 29, 17, 28, 0 },
		{ EColorPicker::SkinTone, 91, 61, 54, 19, 384, 384, 91, 61, 54, 0 },
		{ EColorPicker::SkinTone, 48, 46, 33, 27, 460, 460, 48, 46, 33, 0 },
		{ EColorPicker::SkinTone, 195, 162, 100, 34, 169, 174, 195, 162, 100, 0 },
		{ EColorPicker::SkinTone, 149, 132, 78, 35, 255, 260, 149, 132, 78, 0 },
		{ EColorPicker::SkinTone, 220, 218, 191, 36, 0, 507, 220, 218, 191, 0 },
		{ EColorPicker::SkinTone, 110, 81, 0, 36, 485, 22, 110, 81, 0, 0 },
		{ EColorPicker::SkinTone, 244, 183, 180, 15, 19, 355, 244, 183, 180, 0 },
		{ EColorPicker::SkinTone, 108, 64, 70, 13, 352, 391, 108, 64, 70, 0 },
		{ EColorPicker::SkinTone, 174, 84, 69, 7, 256, 110, 174, 84, 69, 0 },
		{ EColorPicker::SkinTone, 102, 36, 72, 0, 398, 423, 102, 36, 72, 0 },
		{ EColorPicker::SkinTone, 121, 56, 23, 16, 405, 109, 121, 56, 23, 0 },
		{ EColorPicker::SkinTone, 246, 144, 155, 0, 40, 226, 246, 144, 155, 0 },
		{ EColorPicker::SkinTone, 89, 48, 67, 10, 388, 454, 89, 48, 67, 0 },
		{ EColorPicker::SkinTone, 248, 156, 181, 0, 23, 340, 248, 156, 181, 0 },
		{ EColorPicker::SkinTone, 102, 29, 55, 0, 416, 342, 102, 29, 55, 0 },
		{ EColorPicker::SkinTone, 150, 140, 90, 36, 230, 313, 150, 140, 90, 0 },
		{ EColorPicker::SkinTone, 195, 147, 84, 30, 188, 95, 195, 147, 84, 0 },
		{ EColorPicker::SkinTone, 212, 147, 96, 23, 143, 81, 212, 147, 96, 0 },
		{ EColorPicker::SkinTone, 0, 255, 0, 36, 357, 473, 81, 95, 64, 36257 },
		{ EColorPicker::SkinTone, 0, 0, 0, 24, 511, 478, 28, 25, 20, 1809 },
		{ EColorPicker::SkinTone, 255, 255, 255, 33, 0, 511, 222, 214, 193, 6614 },
		{ EColorPicker::SkinTone, 128, 128, 128, 27, 226, 511, 136, 128, 120, 128 },
		{ EColorPicker::SkinTone, 255, 0, 0, 0, 316, 0, 170, 57, 43, 12323 },
		{ EColorPicker::SkinTone, 0, 0, 255, 0, 378, 511, 101, 43, 90, 39275 },
		{ EColorPicker::SkinTone, 164, 151, 91, 36, 211, 259, 166, 149, 92, 9 },
		{ EColorPicker::SkinTone, 124, 111, 91, 28, 276, 425, 124, 111, 91, 0 },
		{ EColorPicker::SkinTone, 164, 111, 131, 9, 203, 451, 164, 111, 131, 0 },
		{ EColorPicker::SkinTone, 189, 86, 66, 5, 239, 31, 189, 86, 66, 0 },
		{ EColorPicker::LipColor, 202, 129, 166, 0, 0, 511, 202, 129, 166, 0 },
		{ EColorPicker::LipColor, 75, 0, 44, 0, 508, 5, 75, 0, 44, 0 },
		{ EColorPicker::LipColor, 138, 65, 103, 1, 257, 261, 138, 65, 103, 0 },
		{ EColorPicker::LipColor, 185, 82, 126, 2, 129, 130, 185, 82, 126, 0 },
		{ EColorPicker::LipColor, 216, 99, 131, 9, 51, 54, 216, 99, 131, 0 },
		{ EColorPicker::LipColor, 160, 84, 89, 17, 215, 201, 160, 84, 89, 0 },
		{ EColorPicker::LipColor, 145, 80, 80, 18, 256, 249, 145, 80, 80, 0 },
		{ EColorPicker::LipColor, 238, 114, 128, 18, 0, 0, 238, 114, 128, 0 },
		{ EColorPicker::LipColor, 52, 47, 33, 18, 510, 509, 52, 47, 33, 0 },
		{ EColorPicker::LipColor, 98, 64, 55, 19, 385, 381, 98, 64, 55, 0 },
		{ EColorPicker::LipColor, 73, 62, 30, 27, 461, 463, 73, 62, 30, 0 },
		{ EColorPicker::LipColor, 182, 107, 75, 34, 168, 173, 182, 107, 75, 0 },
		{ EColorPicker::LipColor, 150, 96, 57, 35, 257, 259, 150, 96, 57, 0 },
		{ EColorPicker::LipColor, 215, 162, 118, 36, 0, 511, 215, 162, 118, 0 },
		{ EColorPicker::LipColor, 94, 36, 0, 36, 508, 0, 94, 36, 0, 0 },
		{ EColorPicker::LipColor, 221, 132, 101, 35, 42, 174, 221, 132, 101, 0 },
		{ EColorPicker::LipColor, 176, 108, 110, 17, 136, 346, 176, 108, 110, 0 },
		{ EColorPicker::LipColor, 150, 72, 45, 33, 298, 27, 150, 72, 45, 0 },
		{ EColorPicker::LipColor, 140, 60, 68, 17, 301, 86, 140, 60, 68, 0 },
		{ EColorPicker::LipColor, 182, 116, 119, 16, 106, 397, 182, 116, 119, 0 },
		{ EColorPicker::LipColor, 111, 70, 33, 33, 382, 257, 111, 70, 33, 0 },
		{ EColorPicker::LipColor, 174, 87, 76, 26, 203, 77, 174, 87, 76, 0 },
		{ EColorPicker::LipColor, 119, 83, 73, 19, 306, 440, 119, 83, 73, 0 },
		{ EColorPicker::LipColor, 137, 45, 79, 6, 309, 27, 137, 45, 79, 0 },
		{ EColorPicker::LipColor, 140, 67, 88, 9, 269, 210, 140, 67, 88, 0 },
		{ EColorPicker::LipColor, 214, 119, 154, 4, 5, 307, 214, 119, 154, 0 },
		{ EColorPicker::LipColor, 92, 58, 57, 15, 400, 385, 92, 58, 57, 0 },
		{ EColorPicker::LipColor, 0, 255, 0, 36, 412, 511, 88, 83, 30, 38228 },
		{ EColorPicker::LipColor, 0, 0, 0, 13, 511, 429, 54, 37, 37, 5654 },
		{ EColorPicker::LipColor, 255, 255, 255, 7, 0, 511, 205, 135, 157, 26504 },
		{ EColorPicker::LipColor, 128, 128, 128, 9, 179, 511, 150, 103, 116, 1253 },
		{ EColorPicker::LipColor, 255, 0, 0, 36, 265, 0, 166, 81, 49, 16883 },
		{ EColorPicker::LipColor, 0, 0, 255, 0, 377, 511, 86, 56, 86, 39093 },
		{ EColorPicker::LipColor, 141, 116, 76, 31, 231, 511, 142, 113, 75, 11 },
		{ EColorPicker::LipColor, 101, 76, 76, 13, 342, 511, 102, 75, 76, 2 },
		{ EColorPicker::LipColor, 141, 76, 116, 0, 224, 374, 141, 77, 115, 2 },
		{ EColorPicker::LipColor, 166, 51, 51, 26, 290, 0, 152, 65, 55, 408 },
	};

	FTextureModel Model;
	FString Error;
	if (!TestTrueWithError(*this, TEXT("The model loads"), Model.Load(FString(), Error), Error))
	{
		return false;
	}
	constexpr int32 SliceSize = 512;
	int32 NumEqual = 0;
	for (const FReferenceCase& Case : Cases)
	{
		const TCHAR* PickerName = Case.Picker == EColorPicker::SkinTone ? TEXT("skin tone") : TEXT("lip color");
		const FColor Request(Case.R, Case.G, Case.B, 255);
		FPickerPosition Position;
		if (!TestTrueWithError(*this, FString::Printf(TEXT("The %s position of %s"), PickerName, *Request.ToHex()), Model.GetPickerPosition(Case.Picker, Request, Position, Error), Error))
		{
			continue;
		}
		FPickerPosition Expected;
		Expected.SliceIndex = Case.Slice;
		Expected.X = (static_cast<double>(Case.Column) + 0.5) / static_cast<double>(SliceSize);
		Expected.Y = 1.0 - static_cast<double>(Case.Row) / static_cast<double>(SliceSize - 1);
		Expected.Color = FColor(Case.FoundR, Case.FoundG, Case.FoundB, 255);
		Expected.bExact = Case.SquaredByteDistance == 0;
		Expected.Distance = FMath::Sqrt(static_cast<double>(Case.SquaredByteDistance));
		const bool bEqual = IsSamePosition(Position, Expected);
		TestTrue(FString::Printf(TEXT("The %s position of %s is the reference position: %s against %s (column %d, row %d)"), PickerName, *Request.ToHex(),
			*DescribePosition(Position), *DescribePosition(Expected), Case.Column, Case.Row), bEqual);
		NumEqual += bEqual ? 1 : 0;
	}
	AddInfo(FString::Printf(TEXT("TSContract picker position reference: %d of %d positions equal the reference"), NumEqual, static_cast<int32>(UE_ARRAY_COUNT(Cases))));
	return true;
}

/**
 * The slices of both pickers at 512 against the slices that the app ships: the SHA-1 of the R, G, B bytes of each slice,
 * row 0 first. A slice that differs in one byte fails.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisContractPickerSlicesEqualAppTest,
	"TextureSynthesis.Contract.PickerSlicesEqualApp", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisContractPickerSlicesEqualAppTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	// The SHA-1 of the 512 x 512 x 3 bytes of each slice of the app, slice 0 first.
	static const TCHAR* const SkinHashes[] = {
		TEXT("2a65194089f7bed328d9835c07e7b54752f6f60f"), TEXT("85adfac3380b3fa4ddfd19bd0ef28b79b9215100"),
		TEXT("1e7b2b8f11ea09334a535eb744d9bd4444c6bee4"), TEXT("18518c7ed0b18b504527e91a5860b67130805366"),
		TEXT("a7f9a615104e38e4edf34384cae2ade79cf8a34c"), TEXT("986a47fc7abde709a4c9cbc5f979720129f7982f"),
		TEXT("f63e98851498da1d5947972f05e674f009ec6af3"), TEXT("0a76cd74f6a6eeb35832d26a0fec1ad4c97ab9fc"),
		TEXT("a6a73e43ea5c83c85cd7c57f5fbe1ade29a4daa2"), TEXT("9564005bf113b37c3ed9621d295303b6fb6f083b"),
		TEXT("bf890bd81c1aff81cf6193a4121aa24100c15bb2"), TEXT("aad7e2ab1429cb458de9d27463e021b1ebd5b1ae"),
		TEXT("dac44551b7e1cde30271373ac1d7292f64ceaaa1"), TEXT("e9f56c170f17f8450eaa18923064d4de08df2657"),
		TEXT("c65f54b9fb37a3fb32566e4ca641c118843b511f"), TEXT("82f692f5817deaa9e4efb2c09d61b308d499c969"),
		TEXT("8278528725bed25382f9d65b20dbb39e79cbcaff"), TEXT("ea4c8062918f6a3d3fc10108e123c26ce3dc9d44"),
		TEXT("7f5a4dc858b43586608201db6474ffdabe52ee24"), TEXT("fba8b8de27ecc962157f388d2bbdafe925ffb3d9"),
		TEXT("6860bbeb6e54ccce3a9fd5fa61264e152705c4f3"), TEXT("76bb32fe3f17f004ce8a85cccc4eb01473d3fccd"),
		TEXT("a3ec663bd075b8273b0e194fc57980020680972e"), TEXT("f55c77463b8b71bb226a727b2facf86f93dcc8e5"),
		TEXT("8acaef85704c92440dcd7b054cb08580b608fb03"), TEXT("f26ef418f8b92b734e52606c6f02e0c83b7c3994"),
		TEXT("7a92778c55881c1fcc031605e1f4eb8d03fe3ba8"), TEXT("e249c6b7714abe7b552d992c8502643128037ffd"),
		TEXT("4a4cf503f11f77a06fc48d50de353bb28c8a1723"), TEXT("b0d284d1bc1902a39f1220d12c5fb9154406c6b9"),
		TEXT("287d458359b2c98e2edcf7e17311fc0bd74943e6"), TEXT("9e43979765e741d6d7644a5aaf92592d674c66c7"),
		TEXT("274eef7b60d3858b09631f91950b86e45e5944c0"), TEXT("74306acfec0ac2705c4eb3c69a6701ce7bc56e1e"),
		TEXT("5143a1ab26c787ceadedae4e8eddc34126b71acd"), TEXT("10eab89f849d0714ea5128faaf0af590caa53e8d"),
		TEXT("733ed690ae23cec32aba8d74a5f13bd1f80b021e"),
	};
	static const TCHAR* const LipHashes[] = {
		TEXT("b28ef79096d54b4991b2325b145803dc56113145"), TEXT("8e1b6350af531982024779d9584d3a9f5d1c35c7"),
		TEXT("fa40fc2033243798ca99cb55472a1f36f8ad8c34"), TEXT("03c4aec78b4c021b53e47d0b1f6ec2b5a0219e73"),
		TEXT("34260eca3b93957a96951a97ec21d1e423148b2c"), TEXT("61b1a68f9ce96817fc4922f125cb7e69640e4f82"),
		TEXT("fc35aec7b82d15a82802d513141b25a498e03091"), TEXT("aba7dbd24b6e60bf6065e34f9edf4c23af9f1048"),
		TEXT("2e960703b458cd8346abe345540ce9188a2c21af"), TEXT("5bef686f6da29e8c61b3aded6c67072bbd40ec09"),
		TEXT("841fad8be9c9a58753e40261281e6d64d46464e5"), TEXT("09d9c5486bf4e2cba75b5d008a6d165fb4ddee78"),
		TEXT("4a4f2cb26087fe29270b2e2d7db96855d45c21bd"), TEXT("5dc7e9762c9d2f3b907455087571ca352943ec48"),
		TEXT("231274bb06774bbddf5a3a31a0f37380cf80bc4e"), TEXT("fb06e244700bf3eac84a1a4ae7657df9bfd1311b"),
		TEXT("f325d24a99364619c3a2a7fd61700f4823fe7afe"), TEXT("4361ad5f92b6228d9bf8ac1f11c989d87c079c3a"),
		TEXT("9baec98db6971df0f601351586b5ebfe4dd9666c"), TEXT("41a38a47f4b06699484342bb56d3677b8f56cd86"),
		TEXT("921dd4ddcc1c9078218fb754f1db648dba7e6aef"), TEXT("dd0e176b14b842a2d5a97b7a0df06a4e811df391"),
		TEXT("6710cfbc4867b1ab728774671c8188923d2d58b2"), TEXT("2e33815cd27861ef5bd9b6cc4eef44457dc4e976"),
		TEXT("e5a091aad54489890bf0601f1a5b5857a6f6b6f1"), TEXT("cfcde4814a2c7868fd867bb13b57006b1662eac5"),
		TEXT("24b99568b3ff93717f121e4f5b827d820adc28c6"), TEXT("61f378d6699ece7fc0f422bbf7fd5d39a7f7fe93"),
		TEXT("4495550f9abaf87c0d3acee806bc8bbd89b57ba0"), TEXT("67966065563e5beabd49319a4836d388a54d8847"),
		TEXT("235efed9b27506c7861d5ca46ca84d9af6ab98b8"), TEXT("7332d15ecebc364c43afcbe3481d8349122e5348"),
		TEXT("14a917ea40a7234645336ae4352af5ff28b2146d"), TEXT("eafcda7f0f6b39e6a56cf23c6ac160ae446ff973"),
		TEXT("04e5448ef6e4ab7058026b615da5d2341d1e1d67"), TEXT("7d9341432c429784719a79b64903a19c83bb66f3"),
		TEXT("64d7f8ab1ac65ca8f5435920428cbcfd614ee0a8"),
	};

	FTextureModel Model;
	FString Error;
	if (!TestTrueWithError(*this, TEXT("The model loads"), Model.Load(FString(), Error), Error))
	{
		return false;
	}
	constexpr int32 SliceSize = 512;
	int32 NumChecked = 0;
	int32 NumEqual = 0;
	for (const EColorPicker Picker : { EColorPicker::SkinTone, EColorPicker::LipColor })
	{
		const TCHAR* PickerName = Picker == EColorPicker::SkinTone ? TEXT("skin tone") : TEXT("lip color");
		const TConstArrayView<const TCHAR*> Hashes = Picker == EColorPicker::SkinTone ? MakeArrayView(SkinHashes) : MakeArrayView(LipHashes);
		if (!TestEqual(FString::Printf(TEXT("The %s picker has as many slices as the app"), PickerName), Model.GetNumPickerSlices(), Hashes.Num()))
		{
			continue;
		}
		TArray<uint8> Bytes;
		Bytes.Reserve(SliceSize * SliceSize * 3);
		for (int32 Slice = 0; Slice < Hashes.Num(); ++Slice)
		{
			FImage Image;
			const bool bSlice = Model.GetPickerSlice(Picker, Slice, SliceSize, Image, Error);
			if (!TestTrueWithError(*this, FString::Printf(TEXT("The %s slice %d renders at %d"), PickerName, Slice, SliceSize), bSlice, Error)
				|| !TestTrue(TEXT("The slice is a BGRA8 image of the size"), Image.Format == ERawImageFormat::BGRA8 && Image.SizeX == SliceSize && Image.SizeY == SliceSize))
			{
				continue;
			}
			Bytes.Reset();
			for (const FColor& Pixel : Image.AsBGRA8())
			{
				Bytes.Add(Pixel.R);
				Bytes.Add(Pixel.G);
				Bytes.Add(Pixel.B);
			}
			uint8 Digest[FSHA1::DigestSize];
			FSHA1::HashBuffer(Bytes.GetData(), Bytes.Num(), Digest);
			const FString Hash = BytesToHex(Digest, FSHA1::DigestSize).ToLower();
			const bool bEqual = Hash == Hashes[Slice];
			TestTrue(FString::Printf(TEXT("The %s slice %d equals the slice of the app: %s against %s"), PickerName, Slice, *Hash, Hashes[Slice]), bEqual);
			++NumChecked;
			NumEqual += bEqual ? 1 : 0;
		}
	}
	AddInfo(FString::Printf(TEXT("TSContract picker slices: %d of %d slices equal the slices of the app"), NumEqual, NumChecked));
	return true;
}

/**
 * The config reload of a loose config file: an unchanged time stamp is not read again; the console command
 * TextureSynthesis.ReloadConfig makes the next call read the file whatever its time stamp; a changed file that does not
 * load is refused once with the reason and then reported without reading it again, and the previous config stays.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisContractReloadConfigTest,
	"TextureSynthesis.Contract.ReloadConfig", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisContractReloadConfigTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	FString Error;
	const TSharedPtr<FJsonObject> Bundled = ReadBundledConfig(Error);
	if (!TestTrueWithError(*this, TEXT("The bundled config reads"), Bundled.IsValid(), Error))
	{
		return false;
	}
	FContractTestFolder Folder;
	const FString Path = Folder.Path / TEXT("texture_synthesis.json");
	FTextureModel Model;
	if (!TestTrue(TEXT("The config is written"), WriteConfig(Bundled.ToSharedRef(), Path))
		|| !TestTrueWithError(*this, TEXT("The model loads the loose config"), Model.Load(Path, Error), Error))
	{
		return false;
	}
	TestTrueWithError(*this, TEXT("An unchanged config does not need a reload"), Model.ReloadConfig(false, Error), Error);

	// The broken file keeps the time stamp of the loaded one, so only a forced reload reads it.
	const FDateTime LoadedStamp = IFileManager::Get().GetTimeStamp(*Path);
	if (!TestTrue(TEXT("The broken config is written"), FFileHelper::SaveStringToFile(TEXT("{ not json"), *Path))
		|| !TestTrue(TEXT("The time stamp is restored"), IFileManager::Get().SetTimeStamp(*Path, LoadedStamp)))
	{
		return false;
	}
	AddExpectedError(TEXT("Config reload failed, the previous config stays in use"), EAutomationExpectedErrorFlags::Contains, 0);
	TestTrueWithError(*this, TEXT("Without a changed time stamp the file is not read"), Model.ReloadConfig(false, Error), Error);

	IConsoleObject* const Command = IConsoleManager::Get().FindConsoleObject(TEXT("TextureSynthesis.ReloadConfig"));
	if (!TestTrue(TEXT("The console command TextureSynthesis.ReloadConfig exists"), Command && Command->AsCommand()))
	{
		return false;
	}
	Command->AsCommand()->Execute(TArray<FString>(), nullptr, *GLog);
	FString ForcedError;
	TestFalse(TEXT("After the console command the next call reads the file"), Model.ReloadConfig(false, ForcedError));
	TestTrue(FString::Printf(TEXT("The forced reload says the previous config stays: %s"), *ForcedError), ForcedError.Contains(TEXT("previous config stays")));
	TestTrueWithError(*this, TEXT("The command forces one reload only"), Model.ReloadConfig(false, Error), Error);
	TestTrue(TEXT("The previous config stays in use"), Model.IsValid() && Model.GetNumCharacters() > 0);

	// A changed broken file is refused once, then reported without reading it again.
	if (!TestTrue(TEXT("The time stamp changes"), IFileManager::Get().SetTimeStamp(*Path, LoadedStamp + FTimespan::FromSeconds(10.0))))
	{
		return false;
	}
	FString ChangedError;
	TestFalse(TEXT("A changed config that does not load is refused"), Model.ReloadConfig(false, ChangedError));
	FString RepeatError;
	TestFalse(TEXT("The same broken file is refused again"), Model.ReloadConfig(false, RepeatError));
	TestTrue(FString::Printf(TEXT("The second refusal does not read the file again: %s"), *RepeatError), RepeatError.Contains(TEXT("failed to load before")));

	// The valid file back with a new time stamp loads again.
	if (TestTrue(TEXT("The valid config is written again"), WriteConfig(Bundled.ToSharedRef(), Path))
		&& TestTrue(TEXT("Its time stamp changes"), IFileManager::Get().SetTimeStamp(*Path, LoadedStamp + FTimespan::FromSeconds(20.0))))
	{
		TestTrueWithError(*this, TEXT("The fixed config reloads"), Model.ReloadConfig(false, Error), Error);
	}
	return true;
}

/** FinishTexture takes the requests of its own object only; the request then still finishes on its own object. Needs a GPU and the test head. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisContractRequestOwnerTest,
	"TextureSynthesis.Contract.RequestBelongsToItsModel", EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisContractRequestOwnerTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("The texture request needs a GPU; skipping."));
		return true;
	}
	FHeadMesh Head;
	const ETestHeadResult HeadResult = LoadTestHead(*this, Head);
	if (HeadResult != ETestHeadResult::Loaded)
	{
		return HeadResult == ETestHeadResult::Missing;
	}
	const TSharedRef<FTextureModel> Owner = MakeShared<FTextureModel>();
	const TSharedRef<FTextureModel> Other = MakeShared<FTextureModel>();
	FString Error;
	if (!TestTrueWithError(*this, TEXT("The models load"), Owner->Load(FString(), Error, ETextureModelSharing::Shared) && Other->Load(FString(), Error, ETextureModelSharing::Shared), Error)
		|| !TestTrueWithError(*this, TEXT("SetHeadMesh"), Owner->SetHeadMesh(Head.GetView(), EHeadLayout::FNv1, Error) && Other->SetHeadMesh(Head.GetView(), EHeadLayout::FNv1, Error), Error))
	{
		return false;
	}
	FSynthesizeParams Params;
	Params.SkinColor = FColor(186, 97, 108);
	Params.LipColor = FColor(141, 70, 95);
	Params.HFIndex = 94;
	Params.Resolution = Owner->GetTextureSize();
	const TSharedPtr<FTextureRequestTask> Task = Owner->StartTexture(Params, Error);
	if (!TestTrueWithError(*this, TEXT("StartTexture"), Task.IsValid(), Error))
	{
		return false;
	}
	// Waited for one frame at a time: a wait here would block the game thread, or retract the task and run it here.
	ADD_LATENT_AUTOMATION_COMMAND(FUntilCommand([this, Owner, Other, Task, Params]()
	{
		if (!Task->IsDone())
		{
			return false;
		}
		FImage Image;
		FString OtherError;
		FString OwnerError;
		TestFalse(TEXT("Another model object refuses the request"), Other->FinishTexture(*Task, Image, OtherError));
		TestTrue(FString::Printf(TEXT("The refusal says why: %s"), *OtherError), OtherError.Contains(TEXT("another texture model")));
		TestFalse(TEXT("The refused request baked nothing into the other object"), Other->AreHeadMapsCurrent());
		TestTrueWithError(*this, TEXT("The owner finishes its request"), Owner->FinishTexture(*Task, Image, OwnerError), OwnerError);
		TestEqual(TEXT("The image has the texture size"), FIntPoint(Image.SizeX, Image.SizeY), Params.Resolution);
		return true;
	}, [this]()
	{
		AddError(TEXT("The request did not complete within 60 s."));
		return true;
	}, 60.0f));
	return true;
}

/**
 * Clear of a config asset: the asset holds no files and no model info, its source is refused with the reason, and a
 * source made before the Clear is stale and reads nothing.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisContractConfigClearTest,
	"TextureSynthesis.Contract.ConfigAssetClear", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisContractConfigClearTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::Tests;

	const FString Exported = ExportDefaultModelToTemp(*this);
	if (Exported.IsEmpty())
	{
		return false;
	}
	UTextureSynthesisConfig* Config = NewObject<UStylizedTextureSynthesisConfig>(GetTransientPackage(), NAME_None, RF_Transient);
	const TStrongObjectPtr<UTextureSynthesisConfig> Keep(Config);
	FString Error;
	TestFalse(TEXT("A new asset gives no source"), Config->GetResourceSource(Error).IsValid());
	if (!TestTrueWithError(*this, TEXT("The exported model imports"), Config->ImportModel(Exported, Error), Error))
	{
		return false;
	}
	const TSharedPtr<const IResourceSource> Before = Config->GetResourceSource(Error);
	if (!TestTrueWithError(*this, TEXT("The imported asset gives a source"), Before.IsValid(), Error))
	{
		return false;
	}
	Config->Clear();
	TestEqual(TEXT("Clear removes every entry"), Config->GetEntries().Num(), 0);
	TestTrue(TEXT("Clear removes the model version"), Config->GetModelVersion().IsEmpty());
	FString SourceError;
	TestFalse(TEXT("A cleared asset gives no source"), Config->GetResourceSource(SourceError).IsValid());
	TestTrue(FString::Printf(TEXT("A cleared asset says why: %s"), *SourceError), SourceError.Contains(TEXT("holds no model files")));
	TestFalse(TEXT("The source made before Clear is stale"), Before->IsCurrent());
	TArray<uint8> Bytes;
	FString ReadError;
	TestFalse(TEXT("The stale source reads nothing"), Before->Read(TEXT("Config/texture_synthesis.json"), Bytes, ReadError));
	TestTrue(FString::Printf(TEXT("The stale source says why: %s"), *ReadError), ReadError.Contains(TEXT("cleared")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
