// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/**
 * The API test suite of UE::TextureSynthesis::FLinearModel (LinearModel.h) and its golden corpus. No RHI is needed;
 * every test passes with -nullrhi.
 *
 *   TextureSynthesis.LinearModel.PickerToVUi        corners, edge midpoints, center, the rounding of 1 - y in double,
 *                                                  values outside 0 to 1 and non-finite values
 *   TextureSynthesis.LinearModel.Versions           GetRequiredModelVersion, IsSupportedModelVersion, GetModelVersion
 *   TextureSynthesis.LinearModel.Accessors          IsValid, GetNumCharacters, GetCharacterName, GetTextureSize,
 *                                                  GetAllocatedSize before and after Init
 *   TextureSynthesis.LinearModel.BGRAToUnitRGB      every byte value, the channel order, empty input
 *   TextureSynthesis.LinearModel.UseBeforeInit      SynthesizeAlbedo and GetSkinTone on a model without Init
 *   TextureSynthesis.LinearModel.InitErrors         missing files, NumPy files and model shapes that Init rejects (the
 *                                                  cases TextureSynthesis.Core.ModelFileValidation does not hold),
 *                                                  ts_params.json errors, re-Init
 *   TextureSynthesis.LinearModel.SynthesizeErrors   HF index, v_ui and output size checks, the order of the checks,
 *                                                  models that Init rejects because they would fail at synthesis
 *   TextureSynthesis.LinearModel.SkinTone           GetSkinTone over the corpus grid, the v_ui contract, the axis
 *                                                  transforms of a synthetic model
 *   TextureSynthesis.LinearModel.Determinism        NumThreads 0, 1, 3 and 8 and both Init overloads give the same bytes;
 *                                                  repeated calls give the same bytes
 *   TextureSynthesis.LinearModel.Corpus             the golden corpus (see below)
 *
 * The corpus: SynthesizeAlbedo of the neutral albedo for every character of the bundled model at the 25 points of
 * CorpusGrid (4 corners, 4 edge midpoints, the center and 16 seeded points), special points (v1_ranges row boundaries,
 * signed zero, a denormal, the character's v_ui_chr_0), GetSkinTone at the same points, and the same requests on a
 * synthetic 4 x 4 model built in memory (all four v_ui axis transforms). Each result is hashed with Sha256Hex (albedo:
 * the BGRA bytes; skin tone: the three float32 values, little-endian) and compared with the goldens of the running
 * platform: Engine/Plugins/MetaHuman/TextureSynthesis/Tests/LinearModel/Goldens_<IniPlatformName>.txt, for example
 * Goldens_Linux.txt or Goldens_Windows.txt, one "<case id> <sha256>" line per case, '#' lines are comments. Without a
 * goldens file for the platform the test warns and runs only the checks that need no hash.
 *
 * Regenerating the goldens (for example the first run on a new platform, or an accepted change of the results):
 *   -TSWriteLinearModelGoldens          writes Goldens_<platform>.txt into the plugin's Tests/LinearModel folder
 *   -TSWriteLinearModelGoldens=<dir>    writes it into <dir> instead (when the source tree is read-only for the editor)
 * With either switch the corpus test does not compare. Review the diff before committing the file.
 *
 * -TSLinearModelOutDir=<dir> writes the goldens of the run (Goldens_<platform>.txt, whatever the comparison gives) and
 * PNGs of 12 corpus cases (PngCases) to <dir>, as a diff aid.
 */

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/Set.h"
#include "Containers/StringConv.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProperties.h"
#include "HAL/PlatformTime.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "LinearModel.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "ResourceSource.h"
#include "Sha256.h"
#include "Templates/TypeCompatibleBytes.h"
#include "Tests/TextureSynthesisTestModel.h"
#include "LinearModelTests/LinearModelTestUtils.h"

#include <limits>

DEFINE_LOG_CATEGORY_STATIC(LogTextureSynthesisLinearModelTest, Log, All);

namespace UE::TextureSynthesis::LinearModelTests
{
	using LinearModel::Tests::BundledNumCharacters;
	using LinearModel::Tests::BundledTextureSize;
	using LinearModel::Tests::FloatBytes;
	using LinearModel::Tests::FMemoryResourceSource;
	using LinearModel::Tests::FSyntheticOptions;
	using LinearModel::Tests::HashPixels;
	using LinearModel::Tests::MakeNpy;
	using LinearModel::Tests::MakeNpyFromData;
	using LinearModel::Tests::MakeSyntheticModel;

	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	struct FNamedPoint
	{
		const TCHAR* Id;
		FVector2f VUi;
	};

	float FloatFromBits(uint32 Bits)
	{
		return BitCast<float>(Bits);
	}

	uint32 BitsOfFloat(float Value)
	{
		return BitCast<uint32>(Value);
	}

	/** Value moved by Ulps units in the last place (positive values only). */
	float AddUlps(float Value, int32 Ulps)
	{
		return FloatFromBits(static_cast<uint32>(static_cast<int64>(BitsOfFloat(Value)) + Ulps));
	}

	/**
	 * The corpus grid. p09 to p24 are fixed: the first 32 outputs of the LCG s = s * 6364136223846793005 +
	 * 1442695040888963407 (mod 2^64) from s = 20261124, each (s >> 40) / 2^24, so that every value is exact in float.
	 */
	TArray<FNamedPoint> MakeCorpusGrid()
	{
		constexpr float Scale = 1.0f / 16777216.0f;
		const int32 Seeded[16][2] = {
			{5248509, 4621605}, {13139569, 13044029}, {534567, 2472884}, {8402605, 950535},
			{3858324, 3278620}, {16657351, 6564059}, {3041574, 11394739}, {10558952, 14196614},
			{9949906, 15895644}, {12858778, 9460405}, {902999, 13753152}, {4281422, 6447443},
			{13859159, 8589327}, {10838850, 1801726}, {6646651, 15985492}, {16687270, 12520253},
		};
		static const TCHAR* const SeededIds[16] = {
			TEXT("p09"), TEXT("p10"), TEXT("p11"), TEXT("p12"), TEXT("p13"), TEXT("p14"), TEXT("p15"), TEXT("p16"),
			TEXT("p17"), TEXT("p18"), TEXT("p19"), TEXT("p20"), TEXT("p21"), TEXT("p22"), TEXT("p23"), TEXT("p24"),
		};
		TArray<FNamedPoint> Grid = {
			{TEXT("p00"), FVector2f(0.0f, 0.0f)},
			{TEXT("p01"), FVector2f(1.0f, 0.0f)},
			{TEXT("p02"), FVector2f(0.0f, 1.0f)},
			{TEXT("p03"), FVector2f(1.0f, 1.0f)},
			{TEXT("p04"), FVector2f(0.5f, 0.0f)},
			{TEXT("p05"), FVector2f(1.0f, 0.5f)},
			{TEXT("p06"), FVector2f(0.5f, 1.0f)},
			{TEXT("p07"), FVector2f(0.0f, 0.5f)},
			{TEXT("p08"), FVector2f(0.5f, 0.5f)},
		};
		for (int32 Index = 0; Index < 16; ++Index)
		{
			Grid.Add({SeededIds[Index], FVector2f(Seeded[Index][0] * Scale, Seeded[Index][1] * Scale)});
		}
		return Grid;
	}

	/**
	 * Points where the arithmetic has edges. The bundled model has 875 rows in v1_ranges and the model picks row
	 * int(874.0 * v_ui[0]), so s02/s03, s04/p08 and s05/s06 are the largest float below and the smallest float
	 * at a row boundary.
	 */
	TArray<FNamedPoint> MakeSpecialPoints()
	{
		return {
			{TEXT("s00"), FVector2f(-0.0f, 0.5f)},
			{TEXT("s01"), FVector2f(FloatFromBits(0x00000001), 0.5f)},
			{TEXT("s02"), FVector2f(FloatFromBits(0x3a95f7cc), 0.5f)},
			{TEXT("s03"), FVector2f(FloatFromBits(0x3a95f7cd), 0.5f)},
			{TEXT("s04"), FVector2f(FloatFromBits(0x3effffff), 0.5f)},
			{TEXT("s05"), FVector2f(FloatFromBits(0x3f7fb504), 0.25f)},
			{TEXT("s06"), FVector2f(FloatFromBits(0x3f7fb505), 0.25f)},
			{TEXT("s07"), FVector2f(FloatFromBits(0x3f7fffff), FloatFromBits(0x3f7fffff))},
			{TEXT("s08"), FVector2f(0.5f, -0.0f)},
		};
	}

	/** The HF indices that get the special points: chr_0001, chr_0006 (v_ui_chr_0 = 0) and chr_0082 (v_ui_chr_0 = 1). */
	const int32 SpecialHFIndices[] = {0, 5, 81};

	/**
	 * Points around v_ui_chr_0 of chr_0001 (0.09618183970451355 in ts_params.json): the calibration takes the
	 * baseline when |x - v_ui_chr_0| < FLT_EPSILON (16 units in the last place here).
	 */
	TArray<FNamedPoint> MakeCharacter0Points()
	{
		const float Chr0 = FloatFromBits(0x3dc4fafc);
		return {
			{TEXT("c00"), FVector2f(Chr0, 0.5f)},
			{TEXT("c01"), FVector2f(AddUlps(Chr0, 13), 0.5f)},
			{TEXT("c02"), FVector2f(AddUlps(Chr0, 34), 0.5f)},
			{TEXT("c03"), FVector2f(AddUlps(Chr0, -34), 0.5f)},
		};
	}

	/** The 12 corpus cases written as PNGs with -TSLinearModelOutDir: HF index and grid point index. */
	const int32 PngCases[12][2] = {
		{0, 0}, {14, 1}, {28, 2}, {41, 3}, {55, 4}, {69, 5}, {82, 6}, {96, 7}, {110, 8}, {124, 12}, {138, 17}, {152, 23},
	};

	FString HashSkinTone(const FLinearColor& SkinTone)
	{
		const float Values[3] = {SkinTone.R, SkinTone.G, SkinTone.B};
		return Sha256Hex(Values, sizeof(Values));
	}

	FString DescribeSkinTone(const FLinearColor& SkinTone)
	{
		return FString::Printf(TEXT("%.9g %.9g %.9g (0x%08x 0x%08x 0x%08x)"), SkinTone.R, SkinTone.G, SkinTone.B,
			BitsOfFloat(SkinTone.R), BitsOfFloat(SkinTone.G), BitsOfFloat(SkinTone.B));
	}

	bool AllPixelsEqual(TConstArrayView<FColor> Pixels, FColor Value)
	{
		for (const FColor& Pixel : Pixels)
		{
			if (Pixel != Value)
			{
				return false;
			}
		}
		return true;
	}

	/** The folder of the goldens files, or empty when the plugin's folder is not found. */
	FString GetGoldensDirectory()
	{
		const FString TestsDirectory = Tests::GetPluginTestsDirectory();
		return TestsDirectory.IsEmpty() ? FString() : FPaths::Combine(TestsDirectory, TEXT("LinearModel"));
	}

	FString GetGoldensFileName()
	{
		return FString::Printf(TEXT("Goldens_%s.txt"), StringCast<TCHAR>(FPlatformProperties::IniPlatformName()).Get());
	}

	/** The cases of one corpus run, in the order of the file. */
	struct FGoldenCases
	{
		TArray<TPair<FString, FString>> Cases;
		TArray<FString> Lines;

		void Add(const FString& Id, const FString& Hash)
		{
			Cases.Emplace(Id, Hash);
			Lines.Add(Id + TEXT(" ") + Hash);
		}

		void AddComment(const FString& Comment)
		{
			Lines.Add(TEXT("# ") + Comment);
		}
	};

	/** Reads "<id> <sha256>" lines; '#' lines and empty lines are skipped. */
	bool ReadGoldens(const FString& Path, TMap<FString, FString>& OutGoldens, FString& OutError)
	{
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path))
		{
			OutError = FString::Printf(TEXT("cannot read %s"), *Path);
			return false;
		}
		TArray<FString> Lines;
		Text.ParseIntoArrayLines(Lines);
		for (const FString& Line : Lines)
		{
			const FString Trimmed = Line.TrimStartAndEnd();
			if (Trimmed.IsEmpty() || Trimmed.StartsWith(TEXT("#")))
			{
				continue;
			}
			FString Id;
			FString Hash;
			if (!Trimmed.Split(TEXT(" "), &Id, &Hash) || Hash.Len() != 64 || OutGoldens.Contains(Id))
			{
				OutError = FString::Printf(TEXT("%s: invalid or repeated line '%s'"), *Path, *Trimmed);
				return false;
			}
			OutGoldens.Add(Id, Hash);
		}
		return true;
	}

	bool WriteLines(const FString& Path, const TArray<FString>& Lines)
	{
		return FFileHelper::SaveStringToFile(FString::Join(Lines, TEXT("\n")) + TEXT("\n"), *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}

	/** Synthesizes into a buffer of the model's size; false with a test error when the call fails. */
	bool Synthesize(FAutomationTestBase& Test, const FLinearModel& Model, int32 HFIndex, const FVector2f& VUi, TArray<FColor>& OutPixels, const FString& What)
	{
		const int32 Size = Model.GetTextureSize();
		OutPixels.SetNumUninitialized(Size * Size);
		FString Error;
		const bool bSynthesized = Model.SynthesizeAlbedo(HFIndex, VUi, OutPixels, Error);
		if (!bSynthesized)
		{
			Test.AddError(FString::Printf(TEXT("%s: SynthesizeAlbedo(%d, (%.9g, %.9g)) failed: %s"), *What, HFIndex, VUi.X, VUi.Y, *Error));
		}
		return bSynthesized;
	}

	/**
	 * Init of the bundled model from the default TS config asset, read as loose files are (MakeLooseFileAllocationSource);
	 * false with a test error when the asset gives no model.
	 */
	bool LoadBundledModel(FAutomationTestBase& Test, FLinearModel& Model, int32 NumThreads = 0)
	{
		FString Error;
		const TSharedPtr<const IResourceSource> Source = Tests::GetDefaultModelSource(Error);
		if (!Source.IsValid())
		{
			Test.AddError(Error);
			return false;
		}
		const bool bLoaded = Model.Init(*LinearModel::Tests::MakeLooseFileAllocationSource(Source.ToSharedRef()), Tests::BundledLinearModelFolder, Error, NumThreads);
		return Test.TestTrue(FString::Printf(TEXT("The bundled model loads from %s with %d threads: %s"), *Source->GetDescription(), NumThreads, *Error), bLoaded);
	}

	bool InitSynthetic(FLinearModel& Model, const FSyntheticOptions& Options, FString& OutError, int32 NumThreads = 0)
	{
		FMemoryResourceSource Source;
		MakeSyntheticModel(Source, Options);
		return Model.Init(Source, FString(), OutError, NumThreads);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisLinearModelPickerTest, "TextureSynthesis.LinearModel.PickerToVUi", UE::TextureSynthesis::LinearModelTests::TestFlags)

bool FTextureSynthesisLinearModelPickerTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::LinearModelTests;

	struct FAccepted
	{
		const TCHAR* Name;
		double X;
		double Y;
		uint32 ExpectedXBits;
		uint32 ExpectedYBits;
	};
	// The expected values are bit patterns, so that the conversion is pinned and not recomputed by the test.
	const FAccepted Accepted[] = {
		{TEXT("corner (0, 0)"), 0.0, 0.0, 0x00000000, 0x3f800000},
		{TEXT("corner (1, 0)"), 1.0, 0.0, 0x3f800000, 0x3f800000},
		{TEXT("corner (0, 1)"), 0.0, 1.0, 0x00000000, 0x00000000},
		{TEXT("corner (1, 1)"), 1.0, 1.0, 0x3f800000, 0x00000000},
		{TEXT("edge midpoint (0.5, 0)"), 0.5, 0.0, 0x3f000000, 0x3f800000},
		{TEXT("edge midpoint (1, 0.5)"), 1.0, 0.5, 0x3f800000, 0x3f000000},
		{TEXT("edge midpoint (0.5, 1)"), 0.5, 1.0, 0x3f000000, 0x00000000},
		{TEXT("edge midpoint (0, 0.5)"), 0.0, 0.5, 0x00000000, 0x3f000000},
		{TEXT("center"), 0.5, 0.5, 0x3f000000, 0x3f000000},
		// 1 - y in double, then to float: float(1 - 0.6) is 0x3ecccccd, 1.0f - float(0.6) would be 0x3ecccccc.
		{TEXT("y = 0.6 rounds 1 - y in double"), 0.25, 0.6, 0x3e800000, 0x3ecccccd},
		{TEXT("y = 0.9 rounds 1 - y in double"), 0.1, 0.9, 0x3dcccccd, 0x3dcccccd},
		{TEXT("y = 0.987654321 rounds 1 - y in double"), 0.75, 0.987654321, 0x3f400000, 0x3c4a4588},
		{TEXT("y = 0.7"), 0.5, 0.7, 0x3f000000, 0x3e99999a},
		{TEXT("x just below 1 rounds to 1"), 1.0 - 1.0e-12, 0.5, 0x3f800000, 0x3f000000},
		{TEXT("y just above 0 gives v_ui 1"), 0.5, 1.0e-12, 0x3f000000, 0x3f800000},
		{TEXT("x below the smallest float denormal gives 0"), 1.0e-50, 0.5, 0x00000000, 0x3f000000},
		{TEXT("x as a float denormal"), 1.0e-40, 0.5, 0x000116c2, 0x3f000000},
		// -0.0 is not below 0, so it is accepted and keeps its sign in v_ui[0]; y = -0.0 gives 1 - (-0) = 1.
		{TEXT("x = -0.0 is accepted and stays -0.0f"), -0.0, 0.5, 0x80000000, 0x3f000000},
		{TEXT("y = -0.0 is accepted"), 0.5, -0.0, 0x3f000000, 0x3f800000},
	};
	for (const FAccepted& Case : Accepted)
	{
		FVector2f VUi(-7.0f, -7.0f);
		const bool bAccepted = FLinearModel::PickerToVUi(Case.X, Case.Y, VUi);
		TestTrue(FString::Printf(TEXT("PickerToVUi accepts the %s"), Case.Name), bAccepted);
		TestEqual(FString::Printf(TEXT("PickerToVUi %s: v_ui[0] bits"), Case.Name), FString::Printf(TEXT("0x%08x"), BitsOfFloat(VUi.X)), FString::Printf(TEXT("0x%08x"), Case.ExpectedXBits));
		TestEqual(FString::Printf(TEXT("PickerToVUi %s: v_ui[1] bits"), Case.Name), FString::Printf(TEXT("0x%08x"), BitsOfFloat(VUi.Y)), FString::Printf(TEXT("0x%08x"), Case.ExpectedYBits));
	}

	struct FRejected
	{
		const TCHAR* Name;
		double X;
		double Y;
	};
	constexpr double NaN = std::numeric_limits<double>::quiet_NaN();
	constexpr double Infinity = std::numeric_limits<double>::infinity();
	const FRejected Rejected[] = {
		{TEXT("x slightly below 0"), -1.0e-9, 0.5},
		{TEXT("x as the smallest negative denormal"), -std::numeric_limits<double>::denorm_min(), 0.5},
		{TEXT("x slightly above 1"), 1.0 + 1.0e-9, 0.5},
		{TEXT("x one double above 1"), 1.0 + std::numeric_limits<double>::epsilon(), 0.5},
		{TEXT("y slightly below 0"), 0.5, -1.0e-9},
		{TEXT("y slightly above 1"), 0.5, 1.0 + 1.0e-9},
		{TEXT("x = 2"), 2.0, 0.5},
		{TEXT("y = -1"), 0.5, -1.0},
		{TEXT("x NaN"), NaN, 0.5},
		{TEXT("y NaN"), 0.5, NaN},
		{TEXT("x +infinity"), Infinity, 0.5},
		{TEXT("x -infinity"), -Infinity, 0.5},
		{TEXT("y +infinity"), 0.5, Infinity},
		{TEXT("y -infinity"), 0.5, -Infinity},
	};
	for (const FRejected& Case : Rejected)
	{
		FVector2f VUi(-7.0f, -7.0f);
		TestFalse(FString::Printf(TEXT("PickerToVUi rejects %s"), Case.Name), FLinearModel::PickerToVUi(Case.X, Case.Y, VUi));
		TestTrue(FString::Printf(TEXT("PickerToVUi leaves the output unchanged for %s"), Case.Name), VUi == FVector2f(-7.0f, -7.0f));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisLinearModelVersionsTest, "TextureSynthesis.LinearModel.Versions", UE::TextureSynthesis::LinearModelTests::TestFlags)

bool FTextureSynthesisLinearModelVersionsTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::LinearModelTests;

	TestEqual(TEXT("The required model version"), FLinearModel::GetRequiredModelVersion(), TEXT("1.3"));

	struct FVersionCase
	{
		const TCHAR* Version;
		bool bSupported;
	};
	const FVersionCase Cases[] = {
		{TEXT("1.3-F"), true},
		{TEXT("1.3-"), true},
		{TEXT("1.3-F-extra"), true},
		{TEXT("1.3--"), true},
		{TEXT("1.3"), false},
		{TEXT("1.30-F"), false},
		{TEXT("1.2-F"), false},
		{TEXT(" 1.3-F"), false},
		{TEXT("1.3 -F"), false},
		{TEXT("-1.3"), false},
		{TEXT("-"), false},
		{TEXT(""), false},
	};
	for (const FVersionCase& Case : Cases)
	{
		TestEqual(FString::Printf(TEXT("IsSupportedModelVersion('%s')"), Case.Version), FLinearModel::IsSupportedModelVersion(Case.Version), Case.bSupported);
	}

	FLinearModel Unloaded;
	TestEqual(TEXT("No model version before Init"), Unloaded.GetModelVersion(), FString());

	FLinearModel Synthetic;
	FString Error;
	const bool bSyntheticLoaded = InitSynthetic(Synthetic, FSyntheticOptions(), Error);
	if (TestTrue(FString::Printf(TEXT("The synthetic model loads: %s"), *Error), bSyntheticLoaded))
	{
		TestEqual(TEXT("The synthetic model's version"), Synthetic.GetModelVersion(), TEXT("1.3-T"));
	}
	FSyntheticOptions Suffixed;
	Suffixed.Version = TEXT("1.3-F-extra");
	FLinearModel SuffixedModel;
	const bool bSuffixedLoaded = InitSynthetic(SuffixedModel, Suffixed, Error);
	if (TestTrue(FString::Printf(TEXT("A version with two dashes loads: %s"), *Error), bSuffixedLoaded))
	{
		TestEqual(TEXT("The version with two dashes is reported whole"), SuffixedModel.GetModelVersion(), TEXT("1.3-F-extra"));
	}

	FLinearModel Bundled;
	if (LoadBundledModel(*this, Bundled))
	{
		TestEqual(TEXT("The bundled model's version"), Bundled.GetModelVersion(), TEXT("1.3-F"));
		TestTrue(TEXT("The bundled model's version is supported"), FLinearModel::IsSupportedModelVersion(Bundled.GetModelVersion()));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisLinearModelAccessorsTest, "TextureSynthesis.LinearModel.Accessors", UE::TextureSynthesis::LinearModelTests::TestFlags)

bool FTextureSynthesisLinearModelAccessorsTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::LinearModelTests;

	FLinearModel Unloaded;
	TestFalse(TEXT("Before Init: not valid"), Unloaded.IsValid());
	TestEqual(TEXT("Before Init: no characters"), Unloaded.GetNumCharacters(), 0);
	TestEqual(TEXT("Before Init: no character name"), Unloaded.GetCharacterName(0), FString());
	TestEqual(TEXT("Before Init: no texture size"), Unloaded.GetTextureSize(), 0);
	TestEqual(TEXT("Before Init: nothing allocated"), Unloaded.GetAllocatedSize(), static_cast<int64>(0));

	FLinearModel Synthetic;
	FString Error;
	const bool bSyntheticLoaded = InitSynthetic(Synthetic, FSyntheticOptions(), Error);
	if (TestTrue(FString::Printf(TEXT("The synthetic model loads: %s"), *Error), bSyntheticLoaded))
	{
		TestTrue(TEXT("Synthetic: valid"), Synthetic.IsValid());
		TestEqual(TEXT("Synthetic: characters"), Synthetic.GetNumCharacters(), 2);
		TestEqual(TEXT("Synthetic: texture size"), Synthetic.GetTextureSize(), 4);
		TestEqual(TEXT("Synthetic: second character name"), Synthetic.GetCharacterName(1), TEXT("chr_0002"));
		TestEqual(TEXT("Synthetic: no name for index 2"), Synthetic.GetCharacterName(2), FString());
		TestTrue(TEXT("Synthetic: holds its files"), Synthetic.GetAllocatedSize() > 0);
	}

	FLinearModel Model;
	if (!LoadBundledModel(*this, Model))
	{
		return false;
	}
	TestTrue(TEXT("Valid after Init"), Model.IsValid());
	TestEqual(TEXT("Characters"), Model.GetNumCharacters(), BundledNumCharacters);
	TestEqual(TEXT("Texture size"), Model.GetTextureSize(), BundledTextureSize);
	for (int32 HFIndex = 0; HFIndex < Model.GetNumCharacters(); ++HFIndex)
	{
		const FString Expected = FString::Printf(TEXT("chr_%04d"), HFIndex + 1);
		if (Model.GetCharacterName(HFIndex) != Expected)
		{
			AddError(FString::Printf(TEXT("GetCharacterName(%d) is '%s', expected '%s'"), HFIndex, *Model.GetCharacterName(HFIndex), *Expected));
		}
	}
	TestEqual(TEXT("Last character name"), Model.GetCharacterName(BundledNumCharacters - 1), FString::Printf(TEXT("chr_%04d"), BundledNumCharacters));
	TestEqual(TEXT("No name for -1"), Model.GetCharacterName(-1), FString());
	TestEqual(TEXT("No name past the last character"), Model.GetCharacterName(BundledNumCharacters), FString());
	TestEqual(TEXT("No name for INT32_MAX"), Model.GetCharacterName(TNumericLimits<int32>::Max()), FString());
	TestEqual(TEXT("No name for INT32_MIN"), Model.GetCharacterName(TNumericLimits<int32>::Min()), FString());

	// The model holds the eight array files in memory (ts_params.json is parsed, not held).
	const TSharedPtr<const IResourceSource> Source = Tests::GetDefaultModelSource(Error);
	if (!TestTrue(FString::Printf(TEXT("The default TS config asset gives its source: %s"), *Error), Source.IsValid()))
	{
		return false;
	}
	const TCHAR* const ArrayFiles[] = {
		TEXT("albedo_HF_0.npy"), TEXT("albedo_LF_0.npy"), TEXT("albedo_LF_model.npy"), TEXT("skin_tones_pca_mu.npy"),
		TEXT("skin_tones_pca_S.npy"), TEXT("skin_tones_pca_T.npy"), TEXT("v1_ranges.npy"), TEXT("yellow_mask.npy"),
	};
	int64 FileBytes = 0;
	for (const TCHAR* File : ArrayFiles)
	{
		TArray<uint8> Bytes;
		const bool bRead = Source->Read(CombineResourcePath(Tests::BundledLinearModelFolder, File), Bytes, Error);
		TestTrue(FString::Printf(TEXT("%s reads: %s"), File, *Error), bRead);
		FileBytes += Bytes.Num();
	}
	const int64 Allocated = Model.GetAllocatedSize();
	TestTrue(FString::Printf(TEXT("GetAllocatedSize (%lld) holds at least the array files (%lld bytes)"), Allocated, FileBytes), Allocated >= FileBytes);
	TestTrue(FString::Printf(TEXT("GetAllocatedSize (%lld) is within 1%% of the array files (%lld bytes)"), Allocated, FileBytes), Allocated <= FileBytes + FileBytes / 100);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisLinearModelBGRAToUnitRGBTest, "TextureSynthesis.LinearModel.BGRAToUnitRGB", UE::TextureSynthesis::LinearModelTests::TestFlags)

bool FTextureSynthesisLinearModelBGRAToUnitRGBTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;

	// Every byte value in every channel: pixel i has R = i, G = 255 - i, B = (i * 7) mod 256, A = 13.
	TArray<FColor> Pixels;
	for (int32 Index = 0; Index < 256; ++Index)
	{
		Pixels.Add(FColor(static_cast<uint8>(Index), static_cast<uint8>(255 - Index), static_cast<uint8>((Index * 7) & 0xff), 13));
	}
	TArray<float> Unit;
	Unit.Init(-1.0f, 5);
	FLinearModel::BGRAToUnitRGB(Pixels, Unit);
	if (TestEqual(TEXT("Three floats per pixel"), Unit.Num(), 3 * Pixels.Num()))
	{
		int32 NumWrong = 0;
		for (int32 Index = 0; Index < Pixels.Num(); ++Index)
		{
			const float Expected[3] = {Pixels[Index].R / 255.0f, Pixels[Index].G / 255.0f, Pixels[Index].B / 255.0f};
			for (int32 Channel = 0; Channel < 3; ++Channel)
			{
				if (BitCast<uint32>(Unit[3 * Index + Channel]) != BitCast<uint32>(Expected[Channel]))
				{
					++NumWrong;
				}
			}
		}
		TestEqual(TEXT("Each value is the float32 division byte / 255 in the order R, G, B"), NumWrong, 0);
		TestEqual(TEXT("Byte 0 gives 0"), Unit[0], 0.0f);
		TestEqual(TEXT("Byte 255 gives exactly 1"), BitCast<uint32>(Unit[3 * 255]), BitCast<uint32>(1.0f));
	}

	TArray<float> Empty;
	Empty.Init(1.0f, 4);
	FLinearModel::BGRAToUnitRGB(TConstArrayView<FColor>(), Empty);
	TestEqual(TEXT("An empty image gives no values"), Empty.Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisLinearModelUseBeforeInitTest, "TextureSynthesis.LinearModel.UseBeforeInit", UE::TextureSynthesis::LinearModelTests::TestFlags)

bool FTextureSynthesisLinearModelUseBeforeInitTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::LinearModelTests;

	const FColor Sentinel(1, 2, 3, 4);
	FLinearModel Unloaded;
	FString Error;
	TArray<FColor> Pixels;
	Pixels.Init(Sentinel, BundledTextureSize * BundledTextureSize);
	const FString NotInitializedError = TEXT("The linear model is not initialized");
	TestFalse(TEXT("SynthesizeAlbedo before Init fails"), Unloaded.SynthesizeAlbedo(0, FVector2f(0.5f, 0.5f), Pixels, Error));
	TestEqual(TEXT("The error of SynthesizeAlbedo before Init"), Error, NotInitializedError);
	TestTrue(TEXT("SynthesizeAlbedo before Init leaves the output unchanged"), AllPixelsEqual(Pixels, Sentinel));
	Error.Reset();
	TestFalse(TEXT("SynthesizeAlbedo before Init fails with an empty output"), Unloaded.SynthesizeAlbedo(0, FVector2f(0.5f, 0.5f), TArrayView<FColor>(), Error));
	TestEqual(TEXT("The error of SynthesizeAlbedo before Init with an empty output"), Error, NotInitializedError);

	FLinearColor SkinTone(-1.0f, -2.0f, -3.0f, -4.0f);
	TestFalse(TEXT("GetSkinTone before Init fails"), Unloaded.GetSkinTone(FVector2f(0.5f, 0.5f), SkinTone));
	TestTrue(TEXT("GetSkinTone before Init leaves the output unchanged"), SkinTone == FLinearColor(-1.0f, -2.0f, -3.0f, -4.0f));

	// A failed Init leaves the model as before Init.
	FLinearModel Failed;
	TestFalse(TEXT("Init of a missing folder fails"), Failed.Init(FPaths::ProjectIntermediateDir() / TEXT("NoSuchLinearModelFolder"), Error));
	TestFalse(TEXT("SynthesizeAlbedo after a failed Init fails"), Failed.SynthesizeAlbedo(0, FVector2f(0.5f, 0.5f), Pixels, Error));
	TestEqual(TEXT("The error of SynthesizeAlbedo after a failed Init"), Error, NotInitializedError);
	TestFalse(TEXT("GetSkinTone after a failed Init fails"), Failed.GetSkinTone(FVector2f(0.5f, 0.5f), SkinTone));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisLinearModelInitErrorsTest, "TextureSynthesis.LinearModel.InitErrors", UE::TextureSynthesis::LinearModelTests::TestFlags)

bool FTextureSynthesisLinearModelInitErrorsTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::LinearModelTests;

	FString Error;
	{
		FLinearModel Model;
		const bool bLoaded = InitSynthetic(Model, FSyntheticOptions(), Error);
		TestTrue(FString::Printf(TEXT("The synthetic model loads: %s"), *Error), bLoaded);
		TestTrue(TEXT("The synthetic model is valid"), Model.IsValid());
	}

	// A missing folder: the first file is reported.
	{
		FLinearModel Model;
		const FString Missing = FPaths::ProjectIntermediateDir() / TEXT("NoSuchLinearModelFolder");
		const bool bInit = Model.Init(Missing, Error);
		const TSharedRef<const IResourceSource> MissingSource = MakeFolderResourceSource(Missing);
		const FString FirstFile = TEXT("albedo_HF_0.npy");
		TestFalse(TEXT("Init of a missing folder fails"), bInit);
		TestEqual(TEXT("Init of a missing folder names its first file"), Error, FString::Printf(TEXT("Cannot read the linear model file %s: Cannot read %s"),
			*MissingSource->DescribeFile(FirstFile), *MissingSource->GetLocalFilePath(FirstFile)));
		TestFalse(TEXT("The model stays invalid"), Model.IsValid());
	}

	// Each missing file of a complete model is reported by name.
	const TCHAR* const ModelFiles[] = {
		TEXT("albedo_HF_0.npy"), TEXT("albedo_LF_0.npy"), TEXT("albedo_LF_model.npy"), TEXT("skin_tones_pca_mu.npy"),
		TEXT("skin_tones_pca_S.npy"), TEXT("skin_tones_pca_T.npy"), TEXT("v1_ranges.npy"), TEXT("yellow_mask.npy"),
	};
	for (const TCHAR* File : ModelFiles)
	{
		FMemoryResourceSource Source;
		MakeSyntheticModel(Source);
		Source.Files.Remove(File);
		FLinearModel Model;
		Error.Reset();
		const bool bInit = Model.Init(Source, FString(), Error);
		TestFalse(FString::Printf(TEXT("Init without %s fails"), File), bInit);
		TestEqual(FString::Printf(TEXT("The error of Init without %s"), File), Error, FString::Printf(TEXT("Cannot read the linear model file memory:%s: No file %s"), File, File));
	}
	{
		FMemoryResourceSource Source;
		MakeSyntheticModel(Source);
		Source.Files.Remove(TEXT("ts_params.json"));
		FLinearModel Model;
		Error.Reset();
		const bool bInit = Model.Init(Source, FString(), Error);
		TestFalse(TEXT("Init without ts_params.json fails"), bInit);
		TestEqual(TEXT("The error of Init without ts_params.json"), Error, FString::Printf(TEXT("Could not load the linear model parameters memory:ts_params.json: No file ts_params.json (model version , required %s)"),
			*FLinearModel::GetRequiredModelVersion()));
	}
	// The model folder argument is the prefix of every file.
	{
		FMemoryResourceSource Flat;
		MakeSyntheticModel(Flat);
		FMemoryResourceSource Nested;
		for (const TPair<FString, TArray<uint8>>& File : Flat.Files)
		{
			Nested.Files.Add(TEXT("LinearModel/Synthetic/") + File.Key, File.Value);
		}
		FLinearModel Model;
		const bool bNested = Model.Init(Nested, TEXT("LinearModel/Synthetic"), Error);
		TestTrue(FString::Printf(TEXT("Init reads the files under the model folder: %s"), *Error), bNested);
		FLinearModel Wrong;
		TestFalse(TEXT("Init with the wrong model folder fails"), Wrong.Init(Nested, TEXT("LinearModel/Other"), Error));
	}

	// NumPy files and shapes that Init rejects, beyond TextureSynthesis.Core.ModelFileValidation.
	struct FNpyCase
	{
		const TCHAR* Name;
		const TCHAR* File;
		TArray<uint8> Bytes;
		const TCHAR* ExpectedError;
	};
	TArray<uint8> Version2 = MakeNpy(TEXT("<f4"), TEXT("(5, 2)"), 5 * 2 * 4);
	Version2[6] = 2;
	TArray<uint8> Version11 = MakeNpy(TEXT("<f4"), TEXT("(5, 2)"), 5 * 2 * 4);
	Version11[7] = 1;
	TArray<uint8> NotADictionary = MakeNpy(TEXT("<f4"), TEXT("(5, 2)"), 5 * 2 * 4);
	for (int32 Index = 10; Index < 20; ++Index)
	{
		NotADictionary[Index] = 'x';
	}
	TArray<FNpyCase> NpyCases;
	NpyCases.Add({TEXT("an empty file"), TEXT("v1_ranges.npy"), TArray<uint8>(), TEXT("not a NumPy file")});
	NpyCases.Add({TEXT("NumPy format version 2.0"), TEXT("v1_ranges.npy"), Version2, TEXT("unsupported NumPy file version")});
	NpyCases.Add({TEXT("NumPy format version 1.1"), TEXT("v1_ranges.npy"), Version11, TEXT("unsupported NumPy file version")});
	NpyCases.Add({TEXT("a header that is not a dictionary"), TEXT("v1_ranges.npy"), NotADictionary, TEXT("v1_ranges.npy")});
	NpyCases.Add({TEXT("big-endian float32"), TEXT("v1_ranges.npy"), MakeNpy(TEXT(">f4"), TEXT("(5, 2)"), 5 * 2 * 4), TEXT("unsupported NumPy element type")});
	NpyCases.Add({TEXT("int32"), TEXT("v1_ranges.npy"), MakeNpy(TEXT("<i4"), TEXT("(5, 2)"), 5 * 2 * 4), TEXT("unsupported NumPy element type")});
	NpyCases.Add({TEXT("big-endian uint16"), TEXT("albedo_LF_0.npy"), MakeNpy(TEXT(">u2"), TEXT("(2, 12)"), 2 * 12 * 2), TEXT("unsupported NumPy element type")});
	NpyCases.Add({TEXT("a Fortran-order HF array"), TEXT("albedo_HF_0.npy"), MakeNpy(TEXT("|u1"), TEXT("(2, 48)"), 2 * 48, true), TEXT("Fortran-order")});
	NpyCases.Add({TEXT("a zero dimension"), TEXT("v1_ranges.npy"), MakeNpy(TEXT("<f4"), TEXT("(0, 2)"), 0), TEXT("does not match the shape")});
	NpyCases.Add({TEXT("a zero-dimensional array"), TEXT("skin_tones_pca_S.npy"), MakeNpy(TEXT("<f4"), TEXT("()"), 4), TEXT("skin_tones_pca_S.npy")});
	NpyCases.Add({TEXT("uint8 LF data"), TEXT("albedo_LF_0.npy"), MakeNpy(TEXT("|u1"), TEXT("(2, 12)"), 2 * 12), TEXT("unexpected element type in albedo_LF_0.npy")});
	NpyCases.Add({TEXT("uint16 HF data"), TEXT("albedo_HF_0.npy"), MakeNpy(TEXT("<u2"), TEXT("(2, 48)"), 2 * 48 * 2), TEXT("unexpected element type in albedo_HF_0.npy")});
	NpyCases.Add({TEXT("float32 HF data"), TEXT("albedo_HF_0.npy"), MakeNpy(TEXT("<f4"), TEXT("(2, 48)"), 2 * 48 * 4), TEXT("unexpected element type in albedo_HF_0.npy")});
	NpyCases.Add({TEXT("LF rows of three characters"), TEXT("albedo_LF_0.npy"), MakeNpy(TEXT("<u2"), TEXT("(3, 12)"), 3 * 12 * 2), TEXT("different character counts")});
	NpyCases.Add({TEXT("LF rows that are not square RGB images"), TEXT("albedo_LF_0.npy"), MakeNpy(TEXT("<u2"), TEXT("(2, 15)"), 2 * 15 * 2), TEXT("square RGB images")});
	NpyCases.Add({TEXT("a yellow mask of 13 values"), TEXT("yellow_mask.npy"), MakeNpy(TEXT("<f4"), TEXT("(13,)"), 13 * 4), TEXT("does not match the LF resolution")});
	NpyCases.Add({TEXT("an LF model of two rows"), TEXT("albedo_LF_model.npy"), MakeNpy(TEXT("<f4"), TEXT("(2, 12)"), 2 * 12 * 4), TEXT("does not match the LF resolution")});
	NpyCases.Add({TEXT("a three-dimensional T"), TEXT("skin_tones_pca_T.npy"), MakeNpy(TEXT("<f4"), TEXT("(3, 2, 1)"), 6 * 4), TEXT("rank")});
	NpyCases.Add({TEXT("T as 3 x 3"), TEXT("skin_tones_pca_T.npy"), MakeNpy(TEXT("<f4"), TEXT("(3, 3)"), 9 * 4), TEXT("skin_tones_pca_T.npy must be")});
	NpyCases.Add({TEXT("v1_ranges with three columns"), TEXT("v1_ranges.npy"), MakeNpy(TEXT("<f4"), TEXT("(5, 3)"), 15 * 4), TEXT("v1_ranges.npy must hold")});
	NpyCases.Add({TEXT("v1_ranges as one dimension"), TEXT("v1_ranges.npy"), MakeNpy(TEXT("<f4"), TEXT("(10,)"), 10 * 4), TEXT("v1_ranges.npy must hold")});
	for (const FNpyCase& Case : NpyCases)
	{
		FMemoryResourceSource Source;
		MakeSyntheticModel(Source);
		Source.Files.Add(Case.File, Case.Bytes);
		FLinearModel Model;
		Error.Reset();
		const bool bInit = Model.Init(Source, FString(), Error);
		TestTrue(FString::Printf(TEXT("Init rejects %s in %s with '%s' ('%s')"), Case.Name, Case.File, Case.ExpectedError, *Error), !bInit && Error.Contains(Case.ExpectedError));
		TestFalse(FString::Printf(TEXT("The model stays invalid after %s"), Case.Name), Model.IsValid());
	}

	// Layouts that Init accepts: the same bytes in other shapes, uint8 declared as '<u1'.
	struct FAcceptedCase
	{
		const TCHAR* Name;
		const TCHAR* File;
		const TCHAR* Descr;
		const TCHAR* Shape;
	};
	const FAcceptedCase AcceptedCases[] = {
		{TEXT("HF data declared '<u1'"), TEXT("albedo_HF_0.npy"), TEXT("<u1"), TEXT("(2, 48)")},
		{TEXT("a yellow mask stored as an image"), TEXT("yellow_mask.npy"), TEXT("<f4"), TEXT("(2, 2, 3)")},
		{TEXT("a yellow mask stored as a column"), TEXT("yellow_mask.npy"), TEXT("<f4"), TEXT("(12, 1)")},
		{TEXT("a yellow mask stored as a row"), TEXT("yellow_mask.npy"), TEXT("<f4"), TEXT("(1, 12)")},
		{TEXT("mu as one dimension"), TEXT("skin_tones_pca_mu.npy"), TEXT("<f4"), TEXT("(3,)")},
		{TEXT("S as a column"), TEXT("skin_tones_pca_S.npy"), TEXT("<f4"), TEXT("(2, 1)")},
	};
	for (const FAcceptedCase& Case : AcceptedCases)
	{
		FMemoryResourceSource Source;
		MakeSyntheticModel(Source);
		// Keep the bytes of the synthetic file, only the header changes.
		const TArray<uint8>& Original = Source.Files[Case.File];
		const int32 DataOffset = 10 + (Original[8] | (Original[9] << 8));
		const TArray<uint8> Data(Original.GetData() + DataOffset, Original.Num() - DataOffset);
		Source.Files.Add(Case.File, MakeNpyFromData(Case.Descr, Case.Shape, Data));
		FLinearModel Model;
		Error.Reset();
		const bool bInit = Model.Init(Source, FString(), Error);
		TestTrue(FString::Printf(TEXT("Init accepts %s: %s"), Case.Name, *Error), bInit);
	}

	// ts_params.json errors. The messages are not part of the contract (TextureSynthesis.Native.InitErrors checks them); the
	// failure and, for a version, the version are.
	struct FParamsCase
	{
		const TCHAR* Name;
		FSyntheticOptions Options;
		const TCHAR* ExpectedError;
	};
	TArray<FParamsCase> ParamsCases;
	{
		FParamsCase Case{TEXT("ts_version 1.2-T"), FSyntheticOptions(), TEXT("1.2-T")};
		Case.Options.Version = TEXT("1.2-T");
		ParamsCases.Add(Case);
	}
	{
		FParamsCase Case{TEXT("ts_version 1.3 without a dash"), FSyntheticOptions(), TEXT("1.3")};
		Case.Options.Version = TEXT("1.3");
		ParamsCases.Add(Case);
	}
	{
		FParamsCase Case{TEXT("ts_version 1.30-T"), FSyntheticOptions(), TEXT("1.30-T")};
		Case.Options.Version = TEXT("1.30-T");
		ParamsCases.Add(Case);
	}
	{
		FParamsCase Case{TEXT("one character in ts_params.json, two in the arrays"), FSyntheticOptions(), TEXT("characters")};
		Case.Options.NumCharactersInParams = 1;
		Case.Options.NumCharacterEntries = 1;
		ParamsCases.Add(Case);
	}
	{
		FParamsCase Case{TEXT("three characters in ts_params.json, two in the arrays"), FSyntheticOptions(), TEXT("characters")};
		Case.Options.NumCharactersInParams = 3;
		Case.Options.NumCharacterEntries = 3;
		ParamsCases.Add(Case);
	}
	{
		FParamsCase Case{TEXT("n_characters 2 with only chr_0001"), FSyntheticOptions(), TEXT("ts_params.json")};
		Case.Options.NumCharacterEntries = 1;
		ParamsCases.Add(Case);
	}
	{
		FParamsCase Case{TEXT("resolution_LF 4 for LF arrays of 2 x 2"), FSyntheticOptions(), TEXT("ts_params.json")};
		Case.Options.ResolutionLF = 4;
		ParamsCases.Add(Case);
	}
	{
		FParamsCase Case{TEXT("malformed JSON"), FSyntheticOptions(), TEXT("ts_params.json")};
		Case.Options.ParamsText = TEXT("{\"model\": {\"ts_version\": ");
		ParamsCases.Add(Case);
	}
	{
		FParamsCase Case{TEXT("a JSON array"), FSyntheticOptions(), TEXT("ts_params.json")};
		Case.Options.ParamsText = TEXT("[1, 2, 3]");
		ParamsCases.Add(Case);
	}
	{
		FParamsCase Case{TEXT("no characters object"), FSyntheticOptions(), TEXT("ts_params.json")};
		Case.Options.ParamsText = TEXT("{\"model\": {\"ts_version\": \"1.3-T\", \"resolution_LF\": 2, \"n_characters\": 2, \"n_textures_of_type_per_chr\": {\"albedo\": 1}, \"v_ui_axis_transform\": 0, \"v0_range\": [\"-0.25\", \"0.5\"]}}");
		ParamsCases.Add(Case);
	}
	{
		FParamsCase Case{TEXT("a model without v0_range"), FSyntheticOptions(), TEXT("ts_params.json")};
		Case.Options.ParamsText = TEXT("{\"model\": {\"ts_version\": \"1.3-T\", \"resolution_LF\": 2, \"n_characters\": 0, \"n_textures_of_type_per_chr\": {\"albedo\": 1}, \"v_ui_axis_transform\": 0}, \"characters\": {}}");
		ParamsCases.Add(Case);
	}
	{
		FParamsCase Case{TEXT("n_characters as a string"), FSyntheticOptions(), TEXT("ts_params.json")};
		Case.Options.ParamsText = TEXT("{\"model\": {\"ts_version\": \"1.3-T\", \"resolution_LF\": 2, \"n_characters\": \"2\", \"n_textures_of_type_per_chr\": {\"albedo\": 1}, \"v_ui_axis_transform\": 0, \"v0_range\": [\"-0.25\", \"0.5\"]}, \"characters\": {}}");
		ParamsCases.Add(Case);
	}
	for (const FParamsCase& Case : ParamsCases)
	{
		FLinearModel Model;
		Error.Reset();
		const bool bInit = InitSynthetic(Model, Case.Options, Error);
		TestTrue(FString::Printf(TEXT("Init rejects %s, the error holds '%s' ('%s')"), Case.Name, Case.ExpectedError, *Error), !bInit && Error.Contains(Case.ExpectedError));
		TestFalse(FString::Printf(TEXT("The model stays invalid after %s"), Case.Name), Model.IsValid());
		TestEqual(FString::Printf(TEXT("No texture size after %s"), Case.Name), Model.GetTextureSize(), 0);
	}

	// Init releases the previous model first: a failed re-Init leaves the model invalid, a later Init works again.
	{
		FLinearModel Model;
		const bool bFirstInit = InitSynthetic(Model, FSyntheticOptions(), Error);
		TestTrue(FString::Printf(TEXT("First Init: %s"), *Error), bFirstInit);
		FSyntheticOptions Bad;
		Bad.Version = TEXT("1.2-T");
		TestFalse(TEXT("A failing re-Init fails"), InitSynthetic(Model, Bad, Error));
		TestFalse(TEXT("A failing re-Init leaves the model invalid"), Model.IsValid());
		TestEqual(TEXT("A failing re-Init leaves no characters"), Model.GetNumCharacters(), 0);
		TestEqual(TEXT("A failing re-Init leaves no model version"), Model.GetModelVersion(), FString());
		TestEqual(TEXT("A failing re-Init releases the files"), Model.GetAllocatedSize(), static_cast<int64>(0));
		const bool bInitAgain = InitSynthetic(Model, FSyntheticOptions(), Error);
		TestTrue(FString::Printf(TEXT("Init after a failed Init: %s"), *Error), bInitAgain);
		TestTrue(TEXT("The model is valid again"), Model.IsValid());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisLinearModelSynthesizeErrorsTest, "TextureSynthesis.LinearModel.SynthesizeErrors", UE::TextureSynthesis::LinearModelTests::TestFlags)

bool FTextureSynthesisLinearModelSynthesizeErrorsTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::LinearModelTests;

	FLinearModel Model;
	if (!LoadBundledModel(*this, Model))
	{
		return false;
	}
	const int32 Size = Model.GetTextureSize();
	const FColor Sentinel(1, 2, 3, 4);
	constexpr float NaN = std::numeric_limits<float>::quiet_NaN();
	constexpr float Infinity = std::numeric_limits<float>::infinity();

	struct FCase
	{
		const TCHAR* Name;
		int32 HFIndex;
		FVector2f VUi;
		int32 NumPixels;
		FString ExpectedError;
	};
	const int32 N = Size * Size;
	const int32 NumCharacters = Model.GetNumCharacters();
	const int32 LastIndex = NumCharacters - 1;
	const FVector2f Center(0.5f, 0.5f);
	auto IndexError = [LastIndex](int32 HFIndex)
	{
		return FString::Printf(TEXT("HF index %d is outside 0 to %d"), HFIndex, LastIndex);
	};
	const FString VUiError = TEXT("The skin tone picker coordinates must be finite values from 0 to 1");
	auto SizeError = [N](int32 NumPixels)
	{
		return FString::Printf(TEXT("The output holds %d pixels, the model gives %d"), NumPixels, N);
	};
	const FCase Cases[] = {
		{TEXT("HF index -1"), -1, Center, N, IndexError(-1)},
		{TEXT("HF index past the last character"), NumCharacters, Center, N, IndexError(NumCharacters)},
		{TEXT("HF index INT32_MIN"), TNumericLimits<int32>::Min(), Center, N, IndexError(TNumericLimits<int32>::Min())},
		{TEXT("HF index INT32_MAX"), TNumericLimits<int32>::Max(), Center, N, IndexError(TNumericLimits<int32>::Max())},
		{TEXT("v_ui[0] one float below 0"), 0, FVector2f(-FloatFromBits(0x00000001), 0.5f), N, VUiError},
		{TEXT("v_ui[0] -1e-7"), 0, FVector2f(-1.0e-7f, 0.5f), N, VUiError},
		{TEXT("v_ui[0] one float above 1"), 0, FVector2f(FloatFromBits(0x3f800001), 0.5f), N, VUiError},
		{TEXT("v_ui[1] one float below 0"), 0, FVector2f(0.5f, -FloatFromBits(0x00000001)), N, VUiError},
		{TEXT("v_ui[1] one float above 1"), 0, FVector2f(0.5f, FloatFromBits(0x3f800001)), N, VUiError},
		{TEXT("v_ui[0] NaN"), 0, FVector2f(NaN, 0.5f), N, VUiError},
		{TEXT("v_ui[1] NaN"), 0, FVector2f(0.5f, NaN), N, VUiError},
		{TEXT("v_ui[0] +infinity"), 0, FVector2f(Infinity, 0.5f), N, VUiError},
		{TEXT("v_ui[1] -infinity"), 0, FVector2f(0.5f, -Infinity), N, VUiError},
		{TEXT("an empty output"), 0, Center, 0, SizeError(0)},
		{TEXT("an output one pixel short"), 0, Center, N - 1, SizeError(N - 1)},
		{TEXT("an output one pixel long"), 0, Center, N + 1, SizeError(N + 1)},
		{TEXT("an output of a quarter of the size"), 0, Center, N / 4, SizeError(N / 4)},
		// The checks run in the order HF index, v_ui, output size.
		{TEXT("a bad HF index, v_ui and size: the HF index is reported"), NumCharacters, FVector2f(2.0f, 0.5f), 1, IndexError(NumCharacters)},
		{TEXT("a bad v_ui and size: v_ui is reported"), 0, FVector2f(2.0f, 0.5f), 1, VUiError},
	};
	for (const FCase& Case : Cases)
	{
		TArray<FColor> Pixels;
		Pixels.Init(Sentinel, Case.NumPixels);
		FString Error;
		const bool bSynthesized = Model.SynthesizeAlbedo(Case.HFIndex, Case.VUi, Pixels, Error);
		TestFalse(FString::Printf(TEXT("SynthesizeAlbedo rejects %s"), Case.Name), bSynthesized);
		TestEqual(FString::Printf(TEXT("The error of %s"), Case.Name), Error, Case.ExpectedError);
		TestTrue(FString::Printf(TEXT("SynthesizeAlbedo leaves the output unchanged for %s"), Case.Name), AllPixelsEqual(Pixels, Sentinel));
	}

	// Accepted edges: signed zero gives the bytes of +0 (v_ui[0] is compared to 0 with a tolerance, and int(-0.0) is 0).
	TArray<FColor> Positive;
	TArray<FColor> Negative;
	if (Synthesize(*this, Model, 0, FVector2f(0.0f, 0.5f), Positive, TEXT("v_ui (0, 0.5)"))
		&& Synthesize(*this, Model, 0, FVector2f(-0.0f, 0.5f), Negative, TEXT("v_ui (-0, 0.5)")))
	{
		TestTrue(TEXT("v_ui[0] = -0.0 gives the bytes of +0.0"), Positive == Negative);
	}
	if (Synthesize(*this, Model, 0, FVector2f(0.5f, 0.0f), Positive, TEXT("v_ui (0.5, 0)"))
		&& Synthesize(*this, Model, 0, FVector2f(0.5f, -0.0f), Negative, TEXT("v_ui (0.5, -0)")))
	{
		TestTrue(TEXT("v_ui[1] = -0.0 gives the bytes of +0.0"), Positive == Negative);
	}
	if (Synthesize(*this, Model, 0, Center, Positive, TEXT("center")))
	{
		bool bAlphaOpaque = true;
		for (const FColor& Pixel : Positive)
		{
			bAlphaOpaque &= Pixel.A == 255;
		}
		TestTrue(TEXT("Every output pixel has alpha 255"), bAlphaOpaque);
	}

	// Models that pass the checks above and that would fail only when they synthesize (synthetic models): Init rejects
	// them with the reason in the error, and the model stays invalid.
	struct FMalformedCase
	{
		FString Name;
		FSyntheticOptions Options;
		FString ExpectedError;
	};
	TArray<FMalformedCase> MalformedCases;
	{
		FMalformedCase Case{TEXT("A model that declares no albedo map"), FSyntheticOptions(),
			TEXT("Could not load the linear model parameters memory:ts_params.json: model.n_textures_of_type_per_chr declares 0 albedo maps; the neutral albedo needs at least one (model version 1.3-T, required 1.3)")};
		Case.Options.NumAlbedoMaps = 0;
		MalformedCases.Add(Case);
	}
	{
		FMalformedCase Case{TEXT("A model without HF color ranges for its resolution"), FSyntheticOptions(),
			TEXT("Could not load the linear model parameters memory:ts_params.json: characters.chr_0001.colour_ranges.HF has no entry \"4\" for the model resolution (model version 1.3-T, required 1.3)")};
		Case.Options.HFRangeKey = TEXT("8");
		MalformedCases.Add(Case);
	}
	for (const int32 AxisTransform : {-1, 4})
	{
		FMalformedCase Case{FString::Printf(TEXT("A model with v_ui_axis_transform %d"), AxisTransform), FSyntheticOptions(),
			FString::Printf(TEXT("Could not load the linear model parameters memory:ts_params.json: model.v_ui_axis_transform is %d; it must be 0, 1, 2 or 3 (model version 1.3-T, required 1.3)"), AxisTransform)};
		Case.Options.AxisTransform = AxisTransform;
		MalformedCases.Add(Case);
	}
	for (const FMalformedCase& Case : MalformedCases)
	{
		FLinearModel Malformed;
		FString Error;
		const bool bInit = InitSynthetic(Malformed, Case.Options, Error);
		TestFalse(FString::Printf(TEXT("%s is rejected at Init"), *Case.Name), bInit);
		TestEqual(FString::Printf(TEXT("The Init error of %s"), *Case.Name), Error, Case.ExpectedError);
		TestFalse(FString::Printf(TEXT("%s leaves the model invalid"), *Case.Name), Malformed.IsValid());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisLinearModelSkinToneTest, "TextureSynthesis.LinearModel.SkinTone", UE::TextureSynthesis::LinearModelTests::TestFlags)

bool FTextureSynthesisLinearModelSkinToneTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::LinearModelTests;

	FLinearModel Model;
	if (!LoadBundledModel(*this, Model))
	{
		return false;
	}

	TArray<FNamedPoint> Points = MakeCorpusGrid();
	Points.Append(MakeSpecialPoints());
	Points.Append(MakeCharacter0Points());
	for (const FNamedPoint& Point : Points)
	{
		FLinearColor First(-1.0f, -1.0f, -1.0f, -1.0f);
		FLinearColor Second(-2.0f, -2.0f, -2.0f, -2.0f);
		const bool bFirst = Model.GetSkinTone(Point.VUi, First);
		const bool bSecond = Model.GetSkinTone(Point.VUi, Second);
		if (!TestTrue(FString::Printf(TEXT("GetSkinTone at %s (%.9g, %.9g)"), Point.Id, Point.VUi.X, Point.VUi.Y), bFirst && bSecond))
		{
			continue;
		}
		TestTrue(FString::Printf(TEXT("GetSkinTone at %s is finite: %s"), Point.Id, *DescribeSkinTone(First)),
			FMath::IsFinite(First.R) && FMath::IsFinite(First.G) && FMath::IsFinite(First.B));
		TestEqual(FString::Printf(TEXT("GetSkinTone at %s has alpha 1"), Point.Id), First.A, 1.0f);
		TestEqual(FString::Printf(TEXT("GetSkinTone at %s is repeatable"), Point.Id), HashSkinTone(First), HashSkinTone(Second));
	}

	FLinearColor Positive;
	FLinearColor Negative;
	if (Model.GetSkinTone(FVector2f(0.0f, 0.25f), Positive) && Model.GetSkinTone(FVector2f(-0.0f, 0.25f), Negative))
	{
		TestEqual(TEXT("v_ui[0] = -0.0 gives the skin tone of +0.0"), HashSkinTone(Negative), HashSkinTone(Positive));
	}

	// Outside 0 to 1 and non-finite values are rejected, the output stays as it was.
	constexpr float NaN = std::numeric_limits<float>::quiet_NaN();
	constexpr float Infinity = std::numeric_limits<float>::infinity();
	const FVector2f Rejected[] = {
		FVector2f(-1.0e-7f, 0.5f), FVector2f(0.5f, -1.0e-7f), FVector2f(FloatFromBits(0x3f800001), 0.5f), FVector2f(0.5f, FloatFromBits(0x3f800001)),
		FVector2f(-FloatFromBits(0x00000001), 0.5f), FVector2f(NaN, 0.5f), FVector2f(0.5f, NaN), FVector2f(Infinity, 0.5f), FVector2f(0.5f, -Infinity),
		FVector2f(2.0f, 2.0f),
	};
	for (const FVector2f& VUi : Rejected)
	{
		FLinearColor SkinTone(-1.0f, -2.0f, -3.0f, -4.0f);
		TestFalse(FString::Printf(TEXT("GetSkinTone rejects (%.9g, %.9g)"), VUi.X, VUi.Y), Model.GetSkinTone(VUi, SkinTone));
		TestTrue(FString::Printf(TEXT("GetSkinTone leaves the output unchanged for (%.9g, %.9g)"), VUi.X, VUi.Y), SkinTone == FLinearColor(-1.0f, -2.0f, -3.0f, -4.0f));
	}

	// The skin tone takes the model's v_ui_axis_transform before everything else: on a synthetic model, transform 1 at
	// (x, y) equals transform 0 at (1 - x, y), transform 2 at (x, 1 - y), transform 3 at (1 - x, 1 - y), bit for bit.
	FLinearModel Transforms[4];
	bool bAllLoaded = true;
	for (int32 AxisTransform = 0; AxisTransform < 4; ++AxisTransform)
	{
		FSyntheticOptions Options;
		Options.AxisTransform = AxisTransform;
		FString Error;
		const bool bLoaded = InitSynthetic(Transforms[AxisTransform], Options, Error);
		bAllLoaded &= TestTrue(FString::Printf(TEXT("The synthetic model with v_ui_axis_transform %d loads: %s"), AxisTransform, *Error), bLoaded);
	}
	if (bAllLoaded)
	{
		for (const FNamedPoint& Point : MakeCorpusGrid())
		{
			const float X = Point.VUi.X;
			const float Y = Point.VUi.Y;
			const FVector2f Equivalent[4] = {FVector2f(X, Y), FVector2f(1.0f - X, Y), FVector2f(X, 1.0f - Y), FVector2f(1.0f - X, 1.0f - Y)};
			for (int32 AxisTransform = 1; AxisTransform < 4; ++AxisTransform)
			{
				FLinearColor Transformed;
				FLinearColor Reference;
				if (Transforms[AxisTransform].GetSkinTone(Point.VUi, Transformed) && Transforms[0].GetSkinTone(Equivalent[AxisTransform], Reference))
				{
					TestEqual(FString::Printf(TEXT("v_ui_axis_transform %d at %s"), AxisTransform, Point.Id), HashSkinTone(Transformed), HashSkinTone(Reference));
				}
				else
				{
					AddError(FString::Printf(TEXT("GetSkinTone failed for v_ui_axis_transform %d at %s"), AxisTransform, Point.Id));
				}
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisLinearModelDeterminismTest, "TextureSynthesis.LinearModel.Determinism", UE::TextureSynthesis::LinearModelTests::TestFlags)

bool FTextureSynthesisLinearModelDeterminismTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::LinearModelTests;

	const TArray<FNamedPoint> Grid = MakeCorpusGrid();
	const TArray<FNamedPoint> Special = MakeSpecialPoints();

	// The requests: the PNG cases and the special points of chr_0001.
	struct FRequest
	{
		int32 HFIndex;
		FVector2f VUi;
		FString Id;
	};
	TArray<FRequest> Requests;
	for (const int32 (&Case)[2] : PngCases)
	{
		Requests.Add({Case[0], Grid[Case[1]].VUi, FString::Printf(TEXT("chr_%04d.%s"), Case[0] + 1, Grid[Case[1]].Id)});
	}
	for (const FNamedPoint& Point : Special)
	{
		Requests.Add({0, Point.VUi, FString::Printf(TEXT("chr_0001.%s"), Point.Id)});
	}

	FLinearModel Reference;
	if (!LoadBundledModel(*this, Reference, 0))
	{
		return false;
	}
	TArray<FString> ReferenceHashes;
	for (const FRequest& Request : Requests)
	{
		TArray<FColor> Pixels;
		ReferenceHashes.Add(Synthesize(*this, Reference, Request.HFIndex, Request.VUi, Pixels, Request.Id) ? HashPixels(Pixels) : FString());
	}
	// Repeated calls in reverse order on the same model.
	for (int32 Index = Requests.Num() - 1; Index >= 0; --Index)
	{
		TArray<FColor> Pixels;
		if (Synthesize(*this, Reference, Requests[Index].HFIndex, Requests[Index].VUi, Pixels, Requests[Index].Id))
		{
			TestEqual(FString::Printf(TEXT("A repeated call gives the same bytes: %s"), *Requests[Index].Id), HashPixels(Pixels), ReferenceHashes[Index]);
		}
	}

	for (const int32 NumThreads : {1, 3, 8})
	{
		FLinearModel Threaded;
		if (!LoadBundledModel(*this, Threaded, NumThreads))
		{
			continue;
		}
		for (int32 Index = 0; Index < Requests.Num(); ++Index)
		{
			TArray<FColor> Pixels;
			if (Synthesize(*this, Threaded, Requests[Index].HFIndex, Requests[Index].VUi, Pixels, Requests[Index].Id))
			{
				TestEqual(FString::Printf(TEXT("NumThreads %d gives the bytes of NumThreads 0: %s"), NumThreads, *Requests[Index].Id), HashPixels(Pixels), ReferenceHashes[Index]);
			}
		}
	}

	// Init of a model folder on disk (the export of the default asset) gives the model of Init through the asset's source.
	{
		const FString Exported = Tests::ExportDefaultModelToTemp(*this);
		FLinearModel FromFolder;
		FString Error;
		const bool bLoaded = !Exported.IsEmpty() && FromFolder.Init(FPaths::Combine(Exported, Tests::BundledLinearModelFolder), Error, 4);
		if (TestTrue(FString::Printf(TEXT("Init from the exported model folder: %s"), *Error), bLoaded))
		{
			TestEqual(TEXT("Same characters through both Init overloads"), FromFolder.GetNumCharacters(), Reference.GetNumCharacters());
			TestEqual(TEXT("Same version through both Init overloads"), FromFolder.GetModelVersion(), Reference.GetModelVersion());
			TestEqual(TEXT("Same allocation through both Init overloads"), FromFolder.GetAllocatedSize(), Reference.GetAllocatedSize());
			for (int32 Index = 0; Index < Requests.Num(); ++Index)
			{
				TArray<FColor> Pixels;
				if (Synthesize(*this, FromFolder, Requests[Index].HFIndex, Requests[Index].VUi, Pixels, Requests[Index].Id))
				{
					TestEqual(FString::Printf(TEXT("Init(Folder) gives the bytes of Init(Source, ModelFolder): %s"), *Requests[Index].Id), HashPixels(Pixels), ReferenceHashes[Index]);
				}
			}
		}
	}

	// The synthetic model: every grid point of both characters, 0 and 4 threads.
	FLinearModel Synthetic;
	FLinearModel SyntheticThreaded;
	FString Error;
	const bool bSyntheticLoaded = InitSynthetic(Synthetic, FSyntheticOptions(), Error, 0);
	TestTrue(FString::Printf(TEXT("Synthetic model, 0 threads: %s"), *Error), bSyntheticLoaded);
	const bool bThreadedLoaded = InitSynthetic(SyntheticThreaded, FSyntheticOptions(), Error, 4);
	TestTrue(FString::Printf(TEXT("Synthetic model, 4 threads: %s"), *Error), bThreadedLoaded);
	if (bSyntheticLoaded && bThreadedLoaded)
	{
		for (int32 HFIndex = 0; HFIndex < 2; ++HFIndex)
		{
			for (const FNamedPoint& Point : Grid)
			{
				TArray<FColor> Single;
				TArray<FColor> Threaded;
				const FString Id = FString::Printf(TEXT("synthetic chr_%04d.%s"), HFIndex + 1, Point.Id);
				if (Synthesize(*this, Synthetic, HFIndex, Point.VUi, Single, Id) && Synthesize(*this, SyntheticThreaded, HFIndex, Point.VUi, Threaded, Id))
				{
					TestTrue(FString::Printf(TEXT("4 threads give the bytes of 0 threads: %s"), *Id), Single == Threaded);
				}
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisLinearModelCorpusTest, "TextureSynthesis.LinearModel.Corpus", UE::TextureSynthesis::LinearModelTests::TestFlags)

bool FTextureSynthesisLinearModelCorpusTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::LinearModelTests;

	FString WriteDirectory;
	const bool bWriteGoldens = FParse::Param(FCommandLine::Get(), TEXT("TSWriteLinearModelGoldens"))
		|| FParse::Value(FCommandLine::Get(), TEXT("TSWriteLinearModelGoldens="), WriteDirectory);
	if (bWriteGoldens && WriteDirectory.IsEmpty())
	{
		WriteDirectory = GetGoldensDirectory();
	}
	FString OutDirectory;
	FParse::Value(FCommandLine::Get(), TEXT("TSLinearModelOutDir="), OutDirectory);

	const double LoadStart = FPlatformTime::Seconds();
	FLinearModel Model;
	if (!LoadBundledModel(*this, Model, 0))
	{
		return false;
	}
	const double LoadSeconds = FPlatformTime::Seconds() - LoadStart;

	const TArray<FNamedPoint> Grid = MakeCorpusGrid();
	const TArray<FNamedPoint> Special = MakeSpecialPoints();
	const TArray<FNamedPoint> Character0 = MakeCharacter0Points();
	const int32 Size = Model.GetTextureSize();

	FGoldenCases Goldens;
	Goldens.AddComment(FString::Printf(TEXT("TextureSynthesis.LinearModel goldens for %s: SHA-256 of FLinearModel results, \"<case id> <sha256>\"."), StringCast<TCHAR>(FPlatformProperties::IniPlatformName()).Get()));
	Goldens.AddComment(TEXT("Written by TextureSynthesisLinearModelTest.cpp (TextureSynthesis.LinearModel.Corpus) with -TSWriteLinearModelGoldens."));
	Goldens.AddComment(FString::Printf(TEXT("Bundled model %s: %d characters, %d x %d. Albedo: BGRA bytes; skin tone: R, G, B float32 little-endian."),
		*Model.GetModelVersion(), Model.GetNumCharacters(), Size, Size));
	Goldens.AddComment(TEXT("Points p00-p24: corpus grid, s00-s08: special points, c00-c03: around v_ui_chr_0 of chr_0001 (see the test source)."));

	TMap<FString, TArray<FColor>> PngPixels;
	TSet<FString> PngIds;
	for (const int32 (&Case)[2] : PngCases)
	{
		PngIds.Add(FString::Printf(TEXT("albedo.%s.%s"), *Model.GetCharacterName(Case[0]), Grid[Case[1]].Id));
	}

	// The corpus: every character at every grid point, single-threaded.
	const double CorpusStart = FPlatformTime::Seconds();
	int32 NumSyntheses = 0;
	bool bAllSynthesized = true;
	const auto AddAlbedo = [&](const FLinearModel& FromModel, const FString& Prefix, int32 HFIndex, const FNamedPoint& Point)
	{
		const FString Id = FString::Printf(TEXT("%s.%s.%s"), *Prefix, *FromModel.GetCharacterName(HFIndex), Point.Id);
		TArray<FColor> CasePixels;
		if (!Synthesize(*this, FromModel, HFIndex, Point.VUi, CasePixels, Id))
		{
			bAllSynthesized = false;
			return;
		}
		++NumSyntheses;
		Goldens.Add(Id, HashPixels(CasePixels));
		if (PngIds.Contains(Id))
		{
			PngPixels.Add(Id, MoveTemp(CasePixels));
		}
	};
	for (int32 HFIndex = 0; HFIndex < Model.GetNumCharacters(); ++HFIndex)
	{
		for (const FNamedPoint& Point : Grid)
		{
			AddAlbedo(Model, TEXT("albedo"), HFIndex, Point);
		}
	}
	const double GridSeconds = FPlatformTime::Seconds() - CorpusStart;
	const int32 NumGridSyntheses = NumSyntheses;
	for (const int32 HFIndex : SpecialHFIndices)
	{
		for (const FNamedPoint& Point : Special)
		{
			AddAlbedo(Model, TEXT("albedo"), HFIndex, Point);
		}
	}
	for (const FNamedPoint& Point : Character0)
	{
		AddAlbedo(Model, TEXT("albedo"), 0, Point);
	}

	const auto AddSkinTones = [&](const FLinearModel& FromModel, const FString& Prefix, TConstArrayView<FNamedPoint> Points)
	{
		for (const FNamedPoint& Point : Points)
		{
			const FString Id = FString::Printf(TEXT("%s.%s"), *Prefix, Point.Id);
			FLinearColor SkinTone;
			if (!TestTrue(FString::Printf(TEXT("GetSkinTone %s"), *Id), FromModel.GetSkinTone(Point.VUi, SkinTone)))
			{
				bAllSynthesized = false;
				continue;
			}
			Goldens.AddComment(FString::Printf(TEXT("%s = %s"), *Id, *DescribeSkinTone(SkinTone)));
			Goldens.Add(Id, HashSkinTone(SkinTone));
		}
	};
	AddSkinTones(Model, TEXT("skintone"), Grid);
	AddSkinTones(Model, TEXT("skintone"), Special);
	AddSkinTones(Model, TEXT("skintone"), Character0);

	// The synthetic model with each v_ui axis transform. The calibration of a character interpolates the raw v_ui[0]
	// and the LF model the transformed one, so the albedo of transform 1 at (x, y) is not that of transform 0 at (1 - x, y).
	for (int32 AxisTransform = 0; AxisTransform < 4; ++AxisTransform)
	{
		FSyntheticOptions Options;
		Options.AxisTransform = AxisTransform;
		FLinearModel Synthetic;
		FString Error;
		const bool bLoaded = InitSynthetic(Synthetic, Options, Error);
		if (!TestTrue(FString::Printf(TEXT("The synthetic model with v_ui_axis_transform %d loads: %s"), AxisTransform, *Error), bLoaded))
		{
			bAllSynthesized = false;
			continue;
		}
		const FString Prefix = FString::Printf(TEXT("synthetic.t%d.albedo"), AxisTransform);
		for (int32 HFIndex = 0; HFIndex < Synthetic.GetNumCharacters(); ++HFIndex)
		{
			for (const FNamedPoint& Point : Grid)
			{
				AddAlbedo(Synthetic, Prefix, HFIndex, Point);
			}
			for (const FNamedPoint& Point : Special)
			{
				AddAlbedo(Synthetic, Prefix, HFIndex, Point);
			}
		}
		AddSkinTones(Synthetic, FString::Printf(TEXT("synthetic.t%d.skintone"), AxisTransform), Grid);
	}
	const double TotalSeconds = FPlatformTime::Seconds() - CorpusStart;

	const FString Timing = FString::Printf(TEXT("LinearModel corpus: %d cases, %d syntheses (%d of %d x %d on the bundled grid in %.1f s, %.1f ms each), total %.1f s, model load %.1f s"),
		Goldens.Cases.Num(), NumSyntheses, NumGridSyntheses, Size, Size, GridSeconds, NumGridSyntheses > 0 ? 1000.0 * GridSeconds / NumGridSyntheses : 0.0, TotalSeconds, LoadSeconds);
	AddInfo(Timing);
	UE_LOGF(LogTextureSynthesisLinearModelTest, Display, "%ls", *Timing);

	const FString FileName = GetGoldensFileName();
	if (!OutDirectory.IsEmpty())
	{
		IFileManager::Get().MakeDirectory(*OutDirectory, true);
		TestTrue(FString::Printf(TEXT("The goldens of this run are written to %s"), *OutDirectory), WriteLines(OutDirectory / FileName, Goldens.Lines));
		for (const TPair<FString, TArray<FColor>>& Png : PngPixels)
		{
			const FString PngPath = OutDirectory / (Png.Key.Replace(TEXT("."), TEXT("_")) + TEXT(".png"));
			TestTrue(FString::Printf(TEXT("PNG written: %s"), *PngPath), FImageUtils::SaveImageByExtension(*PngPath, FImageView(Png.Value.GetData(), Size, Size, EGammaSpace::sRGB)));
		}
	}

	if (bWriteGoldens)
	{
		if (!bAllSynthesized)
		{
			AddError(TEXT("Not every corpus case succeeded; the goldens are not written"));
			return false;
		}
		IFileManager::Get().MakeDirectory(*WriteDirectory, true);
		const FString Path = WriteDirectory / FileName;
		if (TestTrue(FString::Printf(TEXT("The goldens are written to %s"), *Path), WriteLines(Path, Goldens.Lines)))
		{
			AddInfo(FString::Printf(TEXT("Wrote %d golden cases to %s; the comparison is skipped."), Goldens.Cases.Num(), *Path));
		}
		return true;
	}

	const FString GoldensPath = GetGoldensDirectory() / FileName;
	if (GetGoldensDirectory().IsEmpty() || !IFileManager::Get().FileExists(*GoldensPath))
	{
		AddWarning(FString::Printf(TEXT("No LinearModel goldens for %s (%s); only the checks without hashes ran. Record them with -TSWriteLinearModelGoldens."),
			StringCast<TCHAR>(FPlatformProperties::IniPlatformName()).Get(), *GoldensPath));
		return true;
	}
	TMap<FString, FString> Expected;
	FString Error;
	const bool bGoldensRead = ReadGoldens(GoldensPath, Expected, Error);
	if (!TestTrue(FString::Printf(TEXT("The goldens file reads: %s"), *Error), bGoldensRead))
	{
		return false;
	}

	constexpr int32 MaxReported = 20;
	int32 NumMismatches = 0;
	int32 NumMissing = 0;
	TSet<FString> Produced;
	for (const TPair<FString, FString>& Case : Goldens.Cases)
	{
		Produced.Add(Case.Key);
		const FString* Golden = Expected.Find(Case.Key);
		if (!Golden)
		{
			if (++NumMissing <= MaxReported)
			{
				AddError(FString::Printf(TEXT("Case %s is not in %s"), *Case.Key, *GoldensPath));
			}
		}
		else if (*Golden != Case.Value)
		{
			if (++NumMismatches <= MaxReported)
			{
				AddError(FString::Printf(TEXT("Case %s: %s, golden %s"), *Case.Key, *Case.Value, **Golden));
			}
		}
	}
	int32 NumStale = 0;
	for (const TPair<FString, FString>& Golden : Expected)
	{
		if (!Produced.Contains(Golden.Key) && ++NumStale <= MaxReported)
		{
			AddError(FString::Printf(TEXT("Golden case %s was not produced"), *Golden.Key));
		}
	}
	TestEqual(TEXT("Cases that differ from the goldens"), NumMismatches, 0);
	TestEqual(TEXT("Cases missing in the goldens"), NumMissing, 0);
	TestEqual(TEXT("Golden cases not produced"), NumStale, 0);
	TestTrue(TEXT("Every corpus case succeeded"), bAllSynthesized);
	AddInfo(FString::Printf(TEXT("%d cases compared with %s: %d differ, %d missing, %d not produced."), Goldens.Cases.Num(), *GoldensPath, NumMismatches, NumMissing, NumStale));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
