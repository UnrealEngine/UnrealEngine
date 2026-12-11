// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Containers/UnrealString.h"
#include "PixelFormat.h"

/** What the media texture code relies on from the pixel format table (GPixelFormats). Reads the table only, so it needs no GPU. */
BEGIN_DEFINE_SPEC(FMediaTextureAssumptionSpec, "Media.Texture.Assumption", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FMediaTextureAssumptionSpec)

void FMediaTextureAssumptionSpec::Define()
{
	struct FExpectedLayout
	{
		EPixelFormat Format;
		int32 BlockSizeX;
		int32 BlockSizeY;
		int32 BlockBytes;
	};

	Describe(TEXT("PixelFormats"), [this]()
	{
		It(TEXT("CpuUploadFormatsKeepTheirBlockLayout"), [this]()
		{
			// FMediaTextureResource sizes the rows of CPU frames it uploads from these entries, and NV12 / P010 frames are
			// read through G8 + R8G8 and G16 + G16R16 views of their planes.
			const FExpectedLayout Expected[] =
			{
				{ PF_B8G8R8A8, 1, 1, 4 },
				{ PF_R8G8B8A8, 1, 1, 4 },
				{ PF_A2B10G10R10, 1, 1, 4 },
				{ PF_FloatRGB, 1, 1, 4 },
				{ PF_FloatRGBA, 1, 1, 8 },
				{ PF_R16F, 1, 1, 2 },
				{ PF_R32_FLOAT, 1, 1, 4 },
				{ PF_R32_UINT, 1, 1, 4 },
				{ PF_A16B16G16R16, 1, 1, 8 },
				{ PF_R16G16B16A16_UNORM, 1, 1, 8 },
				{ PF_R16G16B16A16_UINT, 1, 1, 8 },
				{ PF_A32B32G32R32F, 1, 1, 16 },
				{ PF_G8, 1, 1, 1 },
				{ PF_R8G8, 1, 1, 2 },
				{ PF_G16, 1, 1, 2 },
				{ PF_G16R16, 1, 1, 4 },
				{ PF_DXT1, 4, 4, 8 },
				{ PF_DXT5, 4, 4, 16 },
				{ PF_BC4, 4, 4, 8 },
				{ PF_BC6H, 4, 4, 16 },
			};
			for (const FExpectedLayout& Layout : Expected)
			{
				const FPixelFormatInfo& Info = GPixelFormats[Layout.Format];
				const FString Name(Info.Name);
				TestEqual(*FString::Printf(TEXT("%s blocks are %d pixels wide"), *Name, Layout.BlockSizeX), static_cast<int32>(Info.BlockSizeX), Layout.BlockSizeX);
				TestEqual(*FString::Printf(TEXT("%s blocks are %d pixels high"), *Name, Layout.BlockSizeY), static_cast<int32>(Info.BlockSizeY), Layout.BlockSizeY);
				TestEqual(*FString::Printf(TEXT("%s blocks are %d bytes"), *Name, Layout.BlockBytes), static_cast<int32>(Info.BlockBytes), Layout.BlockBytes);
			}
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
