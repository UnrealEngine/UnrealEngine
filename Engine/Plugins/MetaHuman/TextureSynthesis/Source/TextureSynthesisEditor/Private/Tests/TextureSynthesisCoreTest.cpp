// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "LinearModel.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ResourceSource.h"
#include "Sha256.h"
#include "TextureSynthesisTestModel.h"
#include "LinearModelTests/LinearModelTestUtils.h"

#include <limits>

/**
 * Contract tests of TextureSynthesisCore that need no RHI: the SHA-256 against the FIPS 180-4 vectors and the padding
 * boundaries, the resource path helpers, the picker and version helpers, the rejection of malformed NumPy files and
 * model shapes by FLinearModel::Init, and the failure paths of SynthesizeAlbedo and GetSkinTone.
 * TextureSynthesisLinearModelTest.cpp holds the rest of the FLinearModel contract and the golden corpus.
 */

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisCoreSha256Test,
	"TextureSynthesis.Core.Sha256", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisCoreSha256Test::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;

	// FIPS 180-4 examples (the NIST "SHA256.pdf" and "SHA2_Additional.pdf" vectors).
	const auto Text = [](const ANSICHAR* Value)
	{
		return TConstArrayView<uint8>(reinterpret_cast<const uint8*>(Value), FCStringAnsi::Strlen(Value));
	};
	TestEqual(TEXT("SHA-256 of the empty message"), Sha256Hex(TConstArrayView<uint8>()), TEXT("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
	TestEqual(TEXT("SHA-256 of \"abc\""), Sha256Hex(Text("abc")), TEXT("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
	TestEqual(TEXT("SHA-256 of the 448-bit message"), Sha256Hex(Text("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")),
		TEXT("248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
	TestEqual(TEXT("SHA-256 of the 896-bit message"),
		Sha256Hex(Text("abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu")),
		TEXT("cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1"));
	TArray<uint8> Million;
	Million.Init('a', 1000000);
	TestEqual(TEXT("SHA-256 of one million 'a'"), Sha256Hex(Million), TEXT("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));

	// The padding boundaries: 55 bytes fit one block with the length, 56 and 63 need a second block, 64 is one full
	// block, 119 the last size whose padding fits the second block. Byte i is (7 i + 3) mod 256; the reference values
	// come from Python's hashlib.
	struct FBoundary
	{
		int32 Size;
		const TCHAR* Digest;
	};
	const FBoundary Boundaries[] = {
		{55, TEXT("e7313d333c272e639f790978283f9eb392e843d0f29b7016828bb1daa4aac70b")},
		{56, TEXT("4324d65f3c103567f5589c710bc08f8523f929a9272e3af36fc968e52abc6c27")},
		{63, TEXT("81c80242132f230c3bd41b3e63bbcff16107339549214a99614ff26664625055")},
		{64, TEXT("39e3d7b6b5d075d37d053ad89b24b41bef4f3c29760c84447cab3f3be1882241")},
		{119, TEXT("9ce7368e4daf32341631b492e80359dc9f594b48453cd0dd5bf0b19279cc177e")},
	};
	for (const FBoundary& Boundary : Boundaries)
	{
		TArray<uint8> Bytes;
		Bytes.SetNumUninitialized(Boundary.Size);
		for (int32 Index = 0; Index < Boundary.Size; ++Index)
		{
			Bytes[Index] = static_cast<uint8>((Index * 7 + 3) & 0xff);
		}
		TestEqual(FString::Printf(TEXT("SHA-256 of %d bytes"), Boundary.Size), Sha256Hex(Bytes), Boundary.Digest);
		TestEqual(FString::Printf(TEXT("SHA-256 of %d bytes through the pointer overload"), Boundary.Size), Sha256Hex(Bytes.GetData(), Bytes.Num()), Boundary.Digest);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisCoreHelpersTest,
	"TextureSynthesis.Core.Helpers", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisCoreHelpersTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;

	TestEqual(TEXT("CombineResourcePath joins with a slash"), CombineResourcePath(TEXT("LinearModel/HT_F_512"), TEXT("ts_params.json")), TEXT("LinearModel/HT_F_512/ts_params.json"));
	TestEqual(TEXT("CombineResourcePath with an empty folder"), CombineResourcePath(FString(), TEXT("ts_params.json")), TEXT("ts_params.json"));
	TestEqual(TEXT("GetResourceDirectory of a nested file"), GetResourceDirectory(TEXT("A/B/c.json")), TEXT("A/B"));
	TestEqual(TEXT("GetResourceDirectory of a file at the root"), GetResourceDirectory(TEXT("c.json")), FString());

	// Picker positions: 0 and 1 are inside, anything else and non-finite values are not; y is flipped in double.
	FVector2f VUi(-1.0f, -1.0f);
	TestTrue(TEXT("PickerToVUi accepts (0, 0)"), FLinearModel::PickerToVUi(0.0, 0.0, VUi) && VUi == FVector2f(0.0f, 1.0f));
	TestTrue(TEXT("PickerToVUi accepts (1, 1)"), FLinearModel::PickerToVUi(1.0, 1.0, VUi) && VUi == FVector2f(1.0f, 0.0f));
	TestTrue(TEXT("PickerToVUi rounds 1 - y in double"), FLinearModel::PickerToVUi(0.25, 0.7, VUi) && VUi == FVector2f(0.25f, static_cast<float>(1.0 - 0.7)));
	TestFalse(TEXT("PickerToVUi rejects x below 0"), FLinearModel::PickerToVUi(-1.0e-9, 0.5, VUi));
	TestFalse(TEXT("PickerToVUi rejects y above 1"), FLinearModel::PickerToVUi(0.5, 1.0 + 1.0e-9, VUi));
	TestFalse(TEXT("PickerToVUi rejects NaN"), FLinearModel::PickerToVUi(std::numeric_limits<double>::quiet_NaN(), 0.5, VUi));
	TestFalse(TEXT("PickerToVUi rejects infinity"), FLinearModel::PickerToVUi(0.5, std::numeric_limits<double>::infinity(), VUi));

	// Model versions: titan reads ts_version "<required>-<suffix>".
	const FString Required = FLinearModel::GetRequiredModelVersion();
	TestFalse(TEXT("The required model version is known"), Required.IsEmpty());
	TestTrue(TEXT("A version with the required part and a suffix is supported"), FLinearModel::IsSupportedModelVersion(Required + TEXT("-F")));
	TestFalse(TEXT("A version without a dash is not supported"), FLinearModel::IsSupportedModelVersion(Required));
	TestFalse(TEXT("A version with another part before the dash is not supported"), FLinearModel::IsSupportedModelVersion(TEXT("0") + Required + TEXT("-F")));
	TestFalse(TEXT("An empty version is not supported"), FLinearModel::IsSupportedModelVersion(FString()));

	// A folder source: a folder exists when it holds a file, as in a config asset's table; an empty folder does not.
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("TextureSynthesisCoreTests") / FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Root, /*RequireExists*/ false, /*Tree*/ true);
	};
	const bool bMade = IFileManager::Get().MakeDirectory(*(Root / TEXT("Empty/Nested")), /*Tree*/ true)
		&& FFileHelper::SaveStringToFile(TEXT("x"), *(Root / TEXT("Full/Sub/file.txt")));
	if (TestTrue(TEXT("The test folders are made"), bMade))
	{
		const TSharedRef<const IResourceSource> Folder = MakeFolderResourceSource(Root);
		TestTrue(TEXT("The root of a folder with a file exists"), Folder->Exists(FString()));
		TestTrue(TEXT("A file exists"), Folder->Exists(TEXT("Full/Sub/file.txt")));
		TestTrue(TEXT("A folder with a file below it exists"), Folder->Exists(TEXT("Full")));
		TestFalse(TEXT("A folder without a file does not exist"), Folder->Exists(TEXT("Empty")));
		TestFalse(TEXT("A missing path does not exist"), Folder->Exists(TEXT("Missing")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisCoreModelFilesTest,
	"TextureSynthesis.Core.ModelFileValidation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisCoreModelFilesTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::LinearModel::Tests;

	// The tiny model passes the file and shape checks and fails only at ts_params.json, which it lacks.
	{
		FMemoryResourceSource Source;
		MakeTinyModel(Source, /*bWithParams*/ false);
		FLinearModel Model;
		FString Error;
		TestFalse(TEXT("The tiny model has no ts_params.json"), Model.Init(Source, FString(), Error));
		TestTrue(FString::Printf(TEXT("The tiny model passes the shape checks (%s)"), *Error), !Error.StartsWith(TEXT("Invalid linear model")));
		TestFalse(TEXT("A failed Init leaves the model invalid"), Model.IsValid());
	}

	struct FCase
	{
		const TCHAR* Name;
		const TCHAR* File;
		TArray<uint8> Bytes;
		const TCHAR* ExpectedError;
	};
	TArray<uint8> Truncated = MakeNpy(TEXT("<f4"), TEXT("(5, 2)"), 5 * 2 * 4);
	Truncated.SetNum(9);
	TArray<uint8> ShortHeader = MakeNpy(TEXT("<f4"), TEXT("(5, 2)"), 5 * 2 * 4);
	ShortHeader.SetNum(40);
	TArray<uint8> NotNpy = MakeNpy(TEXT("<f4"), TEXT("(5, 2)"), 5 * 2 * 4);
	NotNpy[1] = 'X';
	TArray<FCase> Cases;
	Cases.Add({TEXT("a file shorter than the NumPy pre-header"), TEXT("v1_ranges.npy"), Truncated, TEXT("not a NumPy file")});
	Cases.Add({TEXT("a truncated NumPy header"), TEXT("v1_ranges.npy"), ShortHeader, TEXT("truncated NumPy header")});
	Cases.Add({TEXT("a wrong magic string"), TEXT("v1_ranges.npy"), NotNpy, TEXT("not a NumPy file")});
	Cases.Add({TEXT("a Fortran-order array"), TEXT("v1_ranges.npy"), MakeNpy(TEXT("<f4"), TEXT("(5, 2)"), 5 * 2 * 4, true), TEXT("Fortran-order")});
	Cases.Add({TEXT("an unsupported element type"), TEXT("v1_ranges.npy"), MakeNpy(TEXT("<f8"), TEXT("(5, 2)"), 5 * 2 * 8), TEXT("unsupported NumPy element type")});
	Cases.Add({TEXT("missing data bytes"), TEXT("v1_ranges.npy"), MakeNpy(TEXT("<f4"), TEXT("(5, 2)"), 5 * 2 * 4 - 1), TEXT("does not match the shape")});
	Cases.Add({TEXT("a three-dimensional array that is not flattened"), TEXT("v1_ranges.npy"), MakeNpy(TEXT("<f4"), TEXT("(5, 2, 1)"), 5 * 2 * 4), TEXT("rank")});
	Cases.Add({TEXT("a three-dimensional shape whose product overflows"), TEXT("yellow_mask.npy"), MakeNpy(TEXT("<f4"), TEXT("(2000000000, 2000000000, 4)"), 16), TEXT("does not match the shape")});
	Cases.Add({TEXT("a wrong element type of a known file"), TEXT("v1_ranges.npy"), MakeNpy(TEXT("|u1"), TEXT("(5, 2)"), 5 * 2), TEXT("unexpected element type")});
	Cases.Add({TEXT("v1_ranges with one column"), TEXT("v1_ranges.npy"), MakeNpy(TEXT("<f4"), TEXT("(5, 1)"), 5 * 4), TEXT("v1_ranges.npy must hold")});
	Cases.Add({TEXT("skin_tones_pca_mu with two values"), TEXT("skin_tones_pca_mu.npy"), MakeNpy(TEXT("<f4"), TEXT("(2,)"), 2 * 4), TEXT("skin_tones_pca_mu.npy must hold")});
	Cases.Add({TEXT("skin_tones_pca_S with three values"), TEXT("skin_tones_pca_S.npy"), MakeNpy(TEXT("<f4"), TEXT("(3,)"), 3 * 4), TEXT("skin_tones_pca_S.npy must hold")});
	Cases.Add({TEXT("skin_tones_pca_T as 2 x 3"), TEXT("skin_tones_pca_T.npy"), MakeNpy(TEXT("<f4"), TEXT("(2, 3)"), 6 * 4), TEXT("skin_tones_pca_T.npy must be")});
	Cases.Add({TEXT("an LF model of another resolution"), TEXT("albedo_LF_model.npy"), MakeNpy(TEXT("<f4"), TEXT("(3, 48)"), 3 * 48 * 4), TEXT("does not match the LF resolution")});
	Cases.Add({TEXT("HF rows that are not square RGB images"), TEXT("albedo_HF_0.npy"), MakeNpy(TEXT("|u1"), TEXT("(2, 50)"), 2 * 50), TEXT("square RGB images")});
	for (const FCase& Case : Cases)
	{
		FMemoryResourceSource Source;
		MakeTinyModel(Source, /*bWithParams*/ false);
		Source.Files.Add(Case.File, Case.Bytes);
		FLinearModel Model;
		FString Error;
		const bool bInit = Model.Init(Source, FString(), Error);
		TestTrue(FString::Printf(TEXT("Init rejects %s in %s with '%s' (%s)"), Case.Name, Case.File, Case.ExpectedError, *Error), !bInit && Error.Contains(Case.ExpectedError));
	}
	{
		FMemoryResourceSource Source;
		MakeTinyModel(Source, /*bWithParams*/ false);
		Source.Files.Remove(TEXT("yellow_mask.npy"));
		FLinearModel Model;
		FString Error;
		const bool bInit = Model.Init(Source, FString(), Error);
		TestTrue(FString::Printf(TEXT("Init rejects a missing file (%s)"), *Error), !bInit && Error.Contains(TEXT("yellow_mask.npy")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTextureSynthesisCoreLinearModelTest,
	"TextureSynthesis.Core.LinearModelCalls", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTextureSynthesisCoreLinearModelTest::RunTest(const FString& Parameters)
{
	using namespace UE::TextureSynthesis;
	using namespace UE::TextureSynthesis::LinearModel::Tests;

	FLinearModel Unloaded;
	TArray<FColor> Pixels;
	FString Error;
	TestFalse(TEXT("An uninitialized model is not valid"), Unloaded.IsValid());
	TestFalse(TEXT("An uninitialized model does not synthesize"), Unloaded.SynthesizeAlbedo(0, FVector2f(0.5f, 0.5f), Pixels, Error));
	TestEqual(TEXT("An uninitialized model has no texture size"), Unloaded.GetTextureSize(), 0);

	const TSharedPtr<const IResourceSource> Source = Tests::GetDefaultModelSourceOrSkip(*this);
	if (!Source.IsValid())
	{
		return true;
	}
	FLinearModel Model;
	const bool bLoaded = Model.Init(*Source, Tests::BundledLinearModelFolder, Error);
	if (!TestTrue(FString::Printf(TEXT("The bundled model loads from %s: %s"), *Source->GetDescription(), *Error), bLoaded))
	{
		return false;
	}
	TestTrue(TEXT("The loaded model version is supported"), FLinearModel::IsSupportedModelVersion(Model.GetModelVersion()));
	TestTrue(TEXT("The model has characters"), Model.GetNumCharacters() > 0);
	TestEqual(TEXT("The first character's name"), Model.GetCharacterName(0), TEXT("chr_0001"));
	TestEqual(TEXT("No name outside the HF range"), Model.GetCharacterName(Model.GetNumCharacters()), FString());
	const int32 Size = Model.GetTextureSize();
	Pixels.SetNumZeroed(Size * Size);

	const bool bSynthesized = Model.SynthesizeAlbedo(0, FVector2f(0.42f, 0.61f), Pixels, Error);
	TestTrue(FString::Printf(TEXT("A valid request synthesizes: %s"), *Error), bSynthesized);
	TestFalse(TEXT("HF index -1 is rejected"), Model.SynthesizeAlbedo(-1, FVector2f(0.5f, 0.5f), Pixels, Error));
	TestFalse(TEXT("The HF index after the last character is rejected"), Model.SynthesizeAlbedo(Model.GetNumCharacters(), FVector2f(0.5f, 0.5f), Pixels, Error));
	TestFalse(TEXT("v_ui above 1 is rejected"), Model.SynthesizeAlbedo(0, FVector2f(1.0001f, 0.5f), Pixels, Error));
	TestFalse(TEXT("v_ui below 0 is rejected"), Model.SynthesizeAlbedo(0, FVector2f(0.5f, -0.0001f), Pixels, Error));
	TestFalse(TEXT("A NaN v_ui is rejected"), Model.SynthesizeAlbedo(0, FVector2f(std::numeric_limits<float>::quiet_NaN(), 0.5f), Pixels, Error));
	TArray<FColor> Small;
	Small.SetNumZeroed(Size * Size - 1);
	TestFalse(TEXT("An output of the wrong size is rejected"), Model.SynthesizeAlbedo(0, FVector2f(0.5f, 0.5f), Small, Error));

	FLinearColor SkinTone;
	TestTrue(TEXT("GetSkinTone of a valid v_ui"), Model.GetSkinTone(FVector2f(0.5f, 0.5f), SkinTone));
	TestFalse(TEXT("GetSkinTone rejects v_ui outside 0 to 1"), Model.GetSkinTone(FVector2f(0.5f, 1.5f), SkinTone));
	TestTrue(TEXT("The model holds its files"), Model.GetAllocatedSize() > 0);
	return true;
}

#endif
