// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ScreenshotCaptureTests.h"

#include "MTFScreenshotComparison.h"
#include "MTFScreenshotOps.h"

#include "E2E/MTFEnv.h"
#include "E2E/MTFRoles.h"

#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, ModularTestScreenshotTests)

namespace
{
	bool SaveSolidColourPng(const FString& Path, const FColor& Colour)
	{
		TArray<FColor> Pixels;
		Pixels.Init(Colour, 4);

		const FImageView Image(Pixels.GetData(), 2, 2);

		return FImageUtils::SaveImageByExtension(*Path, Image);
	}

	FString TransientPath(const TCHAR* Name)
	{
		return FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / Name);
	}

	// A capture writes a fixed path, so a name reused across runs lets a stale file satisfy a test
	// that never captured anything.
	FString UniqueBaseName(const TCHAR* Prefix)
	{
		return FString::Printf(TEXT("%ls_%ls"), Prefix, *FGuid::NewGuid().ToString(EGuidFormats::Short));
	}

	bool HasMoreThanOneColour(const FImage& Image)
	{
		FImage AsColours;
		Image.CopyTo(AsColours, ERawImageFormat::BGRA8, EGammaSpace::sRGB);

		const TArrayView64<const FColor> Colours = AsColours.AsBGRA8();

		for (const FColor& Colour : Colours)
		{
			if (Colour != Colours[0])
			{
				return true;
			}
		}

		return false;
	}
}

void UMTFShot_Suite::DeclareTopology(FMTFEnvBuilder& Builder)
{
	Builder.RequireServer();
	Builder.RequireClient().WithRendering();
}

void UMTFShot_ComparisonSuite::DeclareTopology(FMTFEnvBuilder& Builder)
{
	Builder.RequireServer();
	Builder.RequireClient();
}

TSubclassOf<UModularTestSuite> UMTFShot_TestBase::GetTestSuite_Implementation() const
{
	return UMTFShot_Suite::StaticClass();
}

void UMTFShot_CaptureWritesFile::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFScreenshotClientOps* Shots = RequireClientOps<UMTFScreenshotClientOps>(Client);

	if (HasFatalFailure())
	{
		return;
	}

	const FMTFScreenshotResult Result = Shots->CaptureScreenshot(UniqueBaseName(TEXT("MTFShot_CaptureWritesFile")));

	TEST_ASSERT_EQUAL_STRING(TEXT("Capture reported no error"), Result.ErrorText, FString());
	TEST_REQUIRE_TRUE(TEXT("Capture returned a path"), !Result.FilePath.IsEmpty());
	TEST_REQUIRE_TRUE(TEXT("Captured file exists on disk"), IFileManager::Get().FileExists(*Result.FilePath));

	TEST_ASSERT_GT_INT(TEXT("Captured file has content"), IFileManager::Get().FileSize(*Result.FilePath), 0);
}

void UMTFShot_CaptureIsTheClientViewport::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFScreenshotClientOps* Shots = RequireClientOps<UMTFScreenshotClientOps>(Client);

	if (HasFatalFailure())
	{
		return;
	}

	const FMTFScreenshotResult Result = Shots->CaptureScreenshot(UniqueBaseName(TEXT("MTFShot_ClientViewport")));
	TEST_REQUIRE_TRUE(*FString::Printf(TEXT("Capture produced an image (%ls)"), *Result.ErrorText), Result.IsValid());

	TEST_ASSERT_GT_INT(TEXT("The client reported a viewport width"), Result.Width, 0);
	TEST_ASSERT_GT_INT(TEXT("The client reported a viewport height"), Result.Height, 0);

	FImage Decoded;
	TEST_REQUIRE_TRUE(TEXT("The captured PNG decodes"), FImageUtils::LoadImage(*Result.FilePath, Decoded));

	// A capture routed through the process-global request would be the editor's viewport instead,
	// and would not match the size this client reported.
	TEST_ASSERT_EQUAL_INT(TEXT("Image width is the client viewport width"), Decoded.SizeX, Result.Width);
	TEST_ASSERT_EQUAL_INT(TEXT("Image height is the client viewport height"), Decoded.SizeY, Result.Height);

	// A read-back of all-zero pixels still writes a correctly sized, fully opaque image.
	TEST_ASSERT_TRUE(TEXT("The image is a rendered scene, not one flat colour"), HasMoreThanOneColour(Decoded));
}

void UMTFShot_SelfComparisonMatches::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFScreenshotClientOps* Shots = RequireClientOps<UMTFScreenshotClientOps>(Client);

	if (HasFatalFailure())
	{
		return;
	}

	const FMTFScreenshotResult Result = Shots->CaptureScreenshot(UniqueBaseName(TEXT("MTFShot_SelfComparison")));
	TEST_REQUIRE_TRUE(*FString::Printf(TEXT("Capture produced an image (%ls)"), *Result.ErrorText), Result.IsValid());

	const FMTFScreenshotComparison Comparison = UE::MTF::Screenshot::CompareAgainstApproved(Result.FilePath, Result.FilePath);

	TEST_ASSERT_EQUAL_STRING(TEXT("Self comparison reported no error"), Comparison.ErrorText, FString());
	TEST_ASSERT_TRUE(TEXT("An image matches itself"), Comparison.bMatched);
}

void UMTFShot_MissingApprovedIsNotMatch::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	UMTFScreenshotClientOps* Shots = RequireClientOps<UMTFScreenshotClientOps>(Client);

	if (HasFatalFailure())
	{
		return;
	}

	const FMTFScreenshotResult Result = Shots->CaptureScreenshot(UniqueBaseName(TEXT("MTFShot_MissingApproved")));
	TEST_REQUIRE_TRUE(*FString::Printf(TEXT("Capture produced an image (%ls)"), *Result.ErrorText), Result.IsValid());

	const FString AbsentApproved = Result.FilePath + TEXT(".no_such_baseline.png");
	const FMTFScreenshotComparison Comparison = UE::MTF::Screenshot::CompareAgainstApproved(AbsentApproved, Result.FilePath);

	TEST_ASSERT_FALSE(TEXT("A missing approved image is not a match"), Comparison.bMatched);
	TEST_ASSERT_TRUE(TEXT("The error names the missing approved image"), Comparison.ErrorText.Contains(AbsentApproved));
}

TSubclassOf<UModularTestSuite> UMTFShot_DifferentImagesDoNotMatch::GetTestSuite_Implementation() const
{
	return UMTFShot_ComparisonSuite::StaticClass();
}

void UMTFShot_DifferentImagesDoNotMatch::RunTest_E2E_Implementation(UMTFEnv* Env, UMTFServerRole* Server, UMTFClientRole* Client)
{
	const FString Approved = TransientPath(*(UniqueBaseName(TEXT("MTFShot_Black")) + TEXT(".png")));
	const FString IncomingSame = TransientPath(*(UniqueBaseName(TEXT("MTFShot_BlackCopy")) + TEXT(".png")));
	const FString IncomingDifferent = TransientPath(*(UniqueBaseName(TEXT("MTFShot_White")) + TEXT(".png")));

	TEST_REQUIRE_TRUE(TEXT("Wrote the approved image"), SaveSolidColourPng(Approved, FColor::Black));
	TEST_REQUIRE_TRUE(TEXT("Wrote an identical image"), SaveSolidColourPng(IncomingSame, FColor::Black));
	TEST_REQUIRE_TRUE(TEXT("Wrote a different image"), SaveSolidColourPng(IncomingDifferent, FColor::White));

	const FMTFScreenshotComparison SameComparison = UE::MTF::Screenshot::CompareAgainstApproved(Approved, IncomingSame);
	TEST_ASSERT_TRUE(TEXT("Identical images match"), SameComparison.bMatched);

	const FMTFScreenshotComparison DifferentComparison = UE::MTF::Screenshot::CompareAgainstApproved(Approved, IncomingDifferent, /*bPublishReport*/ false);
	TEST_ASSERT_FALSE(TEXT("Black does not match white"), DifferentComparison.bMatched);
	TEST_ASSERT_TRUE(TEXT("A mismatch says why"), !DifferentComparison.ErrorText.IsEmpty());
}

void UMTFShot_SuiteRendering_Spec::Define()
{
	using namespace UE::MTF::E2E;

	Describe(TEXT("Shot suite rendering"), [this]()
	{
		It(TEXT("needs a renderer for the capture suite and none for the comparison suite"), [this]()
		{
			TEST_ASSERT_TRUE(TEXT("The capture suite requires a renderer"), DoesSuiteRequireRendering(GetDefault<UMTFShot_Suite>()));
			TEST_ASSERT_FALSE(TEXT("The comparison suite requires no renderer"), DoesSuiteRequireRendering(GetDefault<UMTFShot_ComparisonSuite>()));
		});

		It(TEXT("keeps the comparator negative control out of the rendering suite"), [this]()
		{
			const TSubclassOf<UModularTestSuite> ResolvedSuite = GetDefault<UMTFShot_DifferentImagesDoNotMatch>()->GetTestSuite();

			TEST_ASSERT_TRUE(TEXT("The comparator negative control runs in the comparison suite"), ResolvedSuite == UMTFShot_ComparisonSuite::StaticClass());
		});
	});
}
