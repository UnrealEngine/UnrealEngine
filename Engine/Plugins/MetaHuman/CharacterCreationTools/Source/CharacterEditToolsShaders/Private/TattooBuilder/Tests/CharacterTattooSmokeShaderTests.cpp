// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

// Core
#include "Misc/AutomationTest.h"

// RenderCore
#include "RenderGraphBuilder.h"
#include "RenderingThread.h"

// RHI
#include "DynamicRHI.h"
#include "RHICommandList.h"

// CharacterEditToolsShaders
#include "TattooBuilder/CharacterTattooBuilderShaderSupport.h"
#include "TattooBuilder/CharacterTattooSmokeShader.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCharacterTattooSmokeShaderTest, "CharacterCreationTools.TattooBuilder.ShaderSmoke",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FCharacterTattooSmokeShaderTest::RunTest(const FString& Parameters)
{
	using namespace UE::CharacterEditTools::Shaders;

	if (!IsTattooSmokeShaderAvailable())
	{
		// The null RHI and feature levels below SM5 cannot run compute shaders: a visible skip, never a silent pass. On a real
		// SM5 RHI the shader must be there: its absence fails the test.
		if (Private::CanRunTattooShaders())
		{
			AddError(FString::Printf(TEXT("The smoke compute shader is missing on a real RHI (%s, SM5+); the compute path cannot be verified."), GDynamicRHI->GetName()));
			return false;
		}
		AddWarning(TEXT("Skipped: unsupported platform for the smoke compute shader (null RHI, no rendering or below SM5); the compute path is NOT verified."));
		return true;
	}

	constexpr int32 Size = 64;
	FTattooSmokeParameters SmokeParameters;
	SmokeParameters.LeftColor = FLinearColor(1.0f, 0.0f, 0.0f, 1.0f);
	SmokeParameters.RightColor = FLinearColor(0.0f, 0.0f, 1.0f, 1.0f);

	TArray<FColor> Pixels;
	ENQUEUE_RENDER_COMMAND(CharacterTattooSmokeShaderTest)([&Pixels, SmokeParameters](FRHICommandListImmediate& InRHICmdList)
	{
		TRefCountPtr<IPooledRenderTarget> RenderTarget;
		{
			FRDGBuilder GraphBuilder(InRHICmdList, RDG_EVENT_NAME("CharacterTattooSmokeShaderTest"));
			const FRDGTextureDesc Desc = FRDGTextureDesc::Create2D(FIntPoint(Size, Size), PF_R8G8B8A8, FClearValueBinding::Black,
				TexCreate_ShaderResource | TexCreate_UAV | TexCreate_RenderTargetable);
			const FRDGTextureRef Texture = GraphBuilder.CreateTexture(Desc, TEXT("CharacterTattooSmoke.Output"));
			AddTattooSmokePass(GraphBuilder, Texture, SmokeParameters);
			GraphBuilder.QueueTextureExtraction(Texture, &RenderTarget, ERHIAccess::CopySrc);
			GraphBuilder.Execute();
		}
		InRHICmdList.ReadSurfaceData(RenderTarget->GetRHI(), FIntRect(0, 0, Size, Size), Pixels, FReadSurfaceDataFlags());
	});
	FlushRenderingCommands();

	if (!TestEqual(TEXT("Read back one pixel per texel"), Pixels.Num(), Size * Size))
	{
		return false;
	}

	// Color(x) = lerp(Left, Right, (x + 0.5) / Size), quantised to 8 bits.
	constexpr int32 Tolerance = 1;
	int32 Mismatches = 0;
	for (int32 Y = 0; Y < Size; ++Y)
	{
		for (int32 X = 0; X < Size; ++X)
		{
			const float Alpha = (X + 0.5f) / Size;
			const FColor Expected = FMath::Lerp(SmokeParameters.LeftColor, SmokeParameters.RightColor, Alpha).QuantizeRound();
			const FColor Actual = Pixels[Y * Size + X];
			const bool bMatches = FMath::Abs(Actual.R - Expected.R) <= Tolerance && FMath::Abs(Actual.G - Expected.G) <= Tolerance
				&& FMath::Abs(Actual.B - Expected.B) <= Tolerance && FMath::Abs(Actual.A - Expected.A) <= Tolerance;
			if (!bMatches && ++Mismatches <= 8)
			{
				AddError(FString::Printf(TEXT("Pixel (%d, %d): expected %s, got %s"), X, Y, *Expected.ToString(), *Actual.ToString()));
			}
		}
	}
	TestEqual(TEXT("Mismatching pixels"), Mismatches, 0);

	// Spot checks, so a uniform fill cannot pass by accident.
	TestTrue(TEXT("Left edge is red"), Pixels[0].R > 250 && Pixels[0].B < 5);
	TestTrue(TEXT("Right edge is blue"), Pixels[Size - 1].B > 250 && Pixels[Size - 1].R < 5);
	AddInfo(FString::Printf(TEXT("Tattoo smoke shader: %dx%d pixels read back, %d mismatches; (0,0)=%s (32,32)=%s (63,63)=%s"),
		Size, Size, Mismatches, *Pixels[0].ToString(), *Pixels[32 * Size + 32].ToString(), *Pixels[Size * Size - 1].ToString()));
	return Mismatches == 0;
}

#endif // WITH_DEV_AUTOMATION_TESTS
