// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Editor.h"
#include "Editor/Transactor.h"
#include "Engine/Texture2D.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "MeshPaintScriptingSubsystem.h"
#include "MeshPaintWorldChannelStroke.h"
#include "Misc/AutomationTest.h"
#include "Tests/ScopedTestTransactionBuffer.h"
#include "UObject/Package.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MeshPaintingCore::Tests
{
	/** 64 texels, 100 world units per texel. The clamp rect is texels 0 to 31 on both axes, world -1600 to 1600. */
	static constexpr int32 WorldChannelTextureSize = 64;

	static FMeshPaintWorldChannelMapping MakeTestMapping()
	{
		FMeshPaintWorldChannelMapping Mapping;
		Mapping.UVToWorldScale = FVector2D(6400.0, 6400.0);
		Mapping.WorldToUVBias = FVector2D(0.25, 0.25);
		Mapping.ClampUVMin = FVector2D(0.0, 0.0);
		Mapping.ClampUVMax = FVector2D(0.5, 0.5);
		Mapping.bWriteGreen = true;
		return Mapping;
	}

	static FMeshPaintBrush MakeTestBrush(const float InRadius = 300.0f)
	{
		FMeshPaintBrush Brush;
		Brush.Radius = InRadius;
		Brush.Strength = 1.0f;
		Brush.Falloff = 1.0f;
		return Brush;
	}

	/** World position of the centre of a texel. */
	static FVector TexelCentre(const int32 InX, const int32 InY)
	{
		return FVector((InX + 0.5) * 100.0 - 1600.0, (InY + 0.5) * 100.0 - 1600.0, 0.0);
	}

	/** Only the source is read and written, so the texture is never built. Value 0 everywhere unless InLeftHalfGreen. */
	static UTexture2D* MakeWorldChannelTexture(const ETextureSourceFormat InFormat = TSF_BGRA8, const bool bInLeftHalfGreen = false)
	{
		UTexture2D* Texture = NewObject<UTexture2D>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional);
		Texture->SRGB = false;
		FTextureSource& Source = Texture->GetPartial<FTextureBuildData>().Source;
		Source.Init(WorldChannelTextureSize, WorldChannelTextureSize, 1, 1, InFormat);
		uint8* Data = Source.LockMip(0);
		const int64 Size = Source.CalcMipSize(0);
		FMemory::Memzero(Data, Size);
		if (bInLeftHalfGreen && InFormat == TSF_BGRA8)
		{
			for (int32 Y = 0; Y < WorldChannelTextureSize; ++Y)
			{
				for (int32 X = 0; X < 16; ++X)
				{
					Data[(Y * WorldChannelTextureSize + X) * 4 + 1] = 255;
				}
			}
		}
		Source.UnlockMip(0);
		return Texture;
	}

	static TArray64<uint8> GetSourceBytes(UTexture2D* InTexture)
	{
		TArray64<uint8> Bytes;
		InTexture->GetPartial<FTextureBuildData>().Source.GetMipData(Bytes, 0);
		return Bytes;
	}

	static FMeshPaintDab MakeDab(FVector const& InLocation, const bool bInErase = false)
	{
		FMeshPaintDab Dab;
		Dab.Location = InLocation;
		Dab.Normal = FVector::UpVector;
		Dab.bErase = bInErase;
		return Dab;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintWorldChannelStrokePaintWriteMaskTest, "Editor.MeshPainting.Core.WorldChannel.Stroke.PaintWriteMask", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintWorldChannelStrokePaintWriteMaskTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingCore;
	using namespace UE::MeshPaintingCore::Tests;
	UTexture2D* Texture = MakeWorldChannelTexture();
	FMeshPaintWorldChannelStroke Stroke(Texture, MakeTestMapping(), MakeTestBrush(), INVTEXT("Test"), nullptr);
	TestTrue(TEXT("The texture is paintable"), Stroke.GetSupport() == ETextureAssetPaintSupport::Paintable);

	const FVector Centre = TexelCentre(16, 16);
	Stroke.ApplyDabs({ MakeDab(Centre) }, EMeshPaintWorldChannelOp::Paint);
	TestEqual(TEXT("Green is 1 at the centre"), Stroke.Sample(Centre, 1), 1.0f, 1.e-4f);
	TestEqual(TEXT("Red is untouched"), Stroke.Sample(Centre, 0), 0.0f, 1.e-4f);
	TestEqual(TEXT("Blue is untouched"), Stroke.Sample(Centre, 2), 0.0f, 1.e-4f);
	TestEqual(TEXT("Alpha is untouched"), Stroke.Sample(Centre, 3), 0.0f, 1.e-4f);
	TestEqual(TEXT("Outside the brush is untouched"), Stroke.Sample(TexelCentre(2, 2), 1), 0.0f, 1.e-4f);
	Stroke.Cancel();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintWorldChannelStrokeSmallBrushTest, "Editor.MeshPainting.Core.WorldChannel.Stroke.SmallBrushPaintsCentreTexel", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintWorldChannelStrokeSmallBrushTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingCore;
	using namespace UE::MeshPaintingCore::Tests;
	UTexture2D* Texture = MakeWorldChannelTexture();
	FMeshPaintWorldChannelStroke Stroke(Texture, MakeTestMapping(), MakeTestBrush(1.0f), INVTEXT("Test"), nullptr);
	const FVector OffCentre = TexelCentre(16, 16) + FVector(30.0, -20.0, 0.0);
	Stroke.ApplyDabs({ MakeDab(OffCentre) }, EMeshPaintWorldChannelOp::Paint);
	TestTrue(TEXT("A brush smaller than a texel paints the texel under it"), Stroke.Sample(TexelCentre(16, 16), 1) > 0.0f);
	TestEqual(TEXT("and only that texel"), Stroke.Sample(TexelCentre(17, 16), 1), 0.0f, 1.e-4f);
	Stroke.Cancel();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintWorldChannelStrokeClampEdgeTest, "Editor.MeshPainting.Core.WorldChannel.Stroke.ClampEdgeLeavesNeighbourQuadrant", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintWorldChannelStrokeClampEdgeTest::RunTest(const FString& Parameters)
{
	// Transactions go to a private buffer, so the undo history of the user running the test is kept.
	const FScopedTestTransactionBuffer Transactions;
	if (!TestTrue(TEXT("The test transactions are kept out of the editor history"), Transactions.IsActive()))
	{
		return false;
	}
	using namespace UE::MeshPaintingCore;
	using namespace UE::MeshPaintingCore::Tests;
	UTexture2D* Texture = MakeWorldChannelTexture();
	const TArray64<uint8> Before = GetSourceBytes(Texture);
	{
		FMeshPaintWorldChannelStroke Stroke(Texture, MakeTestMapping(), MakeTestBrush(), INVTEXT("Test"), nullptr);
		Stroke.ApplyDabs({ MakeDab(FVector(1600.0, 0.0, 0.0)) }, EMeshPaintWorldChannelOp::Paint);
		TestTrue(TEXT("The last texel before the edge is painted"), Stroke.Sample(TexelCentre(31, 16), 1) > 0.0f);
		Stroke.End();
	}
	const TArray64<uint8> After = GetSourceBytes(Texture);
	bool bNeighbourUntouched = After.Num() == Before.Num();
	for (int32 Y = 0; bNeighbourUntouched && Y < WorldChannelTextureSize; ++Y)
	{
		for (int32 X = 32; X < WorldChannelTextureSize; ++X)
		{
			const int64 Index = (Y * WorldChannelTextureSize + X) * 4;
			if (FMemory::Memcmp(&After[Index], &Before[Index], 4) != 0)
			{
				bNeighbourUntouched = false;
				break;
			}
		}
	}
	TestTrue(TEXT("No texel of the next quadrant changed"), bNeighbourUntouched);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintWorldChannelStrokeEraseTest, "Editor.MeshPainting.Core.WorldChannel.Stroke.EraseAndShift", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintWorldChannelStrokeEraseTest::RunTest(const FString& Parameters)
{
	// Transactions go to a private buffer, so the undo history of the user running the test is kept.
	const FScopedTestTransactionBuffer Transactions;
	if (!TestTrue(TEXT("The test transactions are kept out of the editor history"), Transactions.IsActive()))
	{
		return false;
	}
	using namespace UE::MeshPaintingCore;
	using namespace UE::MeshPaintingCore::Tests;
	UTexture2D* Texture = MakeWorldChannelTexture();
	const FVector Centre = TexelCentre(16, 16);
	{
		FMeshPaintWorldChannelStroke Stroke(Texture, MakeTestMapping(), MakeTestBrush(), INVTEXT("Test"), nullptr);
		Stroke.ApplyDabs({ MakeDab(Centre) }, EMeshPaintWorldChannelOp::Paint);
		Stroke.End();
	}
	FMeshPaintWorldChannelStroke Stroke(Texture, MakeTestMapping(), MakeTestBrush(), INVTEXT("Test"), nullptr);
	TestEqual(TEXT("The second stroke starts from the painted texture"), Stroke.Sample(Centre, 1), 1.0f, 1.e-4f);
	Stroke.ApplyDabs({ MakeDab(Centre, true) }, EMeshPaintWorldChannelOp::Paint);
	TestEqual(TEXT("An erase dab clears the channel"), Stroke.Sample(Centre, 1), 0.0f, 1.e-4f);
	Stroke.Cancel();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintWorldChannelStrokeFillTest, "Editor.MeshPainting.Core.WorldChannel.Stroke.FillCoversClampRect", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintWorldChannelStrokeFillTest::RunTest(const FString& Parameters)
{
	// Transactions go to a private buffer, so the undo history of the user running the test is kept.
	const FScopedTestTransactionBuffer Transactions;
	if (!TestTrue(TEXT("The test transactions are kept out of the editor history"), Transactions.IsActive()))
	{
		return false;
	}
	using namespace UE::MeshPaintingCore;
	using namespace UE::MeshPaintingCore::Tests;
	UTexture2D* Texture = MakeWorldChannelTexture();
	{
		FMeshPaintWorldChannelStroke Stroke(Texture, MakeTestMapping(), MakeTestBrush(), INVTEXT("Test"), nullptr);
		Stroke.Fill(1.0f);
		Stroke.End();
	}
	const TArray64<uint8> After = GetSourceBytes(Texture);
	int32 NumWrongInside = 0;
	int32 NumWrongOutside = 0;
	for (int32 Y = 0; Y < WorldChannelTextureSize; ++Y)
	{
		for (int32 X = 0; X < WorldChannelTextureSize; ++X)
		{
			const int64 Index = (Y * WorldChannelTextureSize + X) * 4;
			const bool bInside = X < 32 && Y < 32;
			const uint8 ExpectedGreen = bInside ? 255 : 0;
			if (After[Index + 1] != ExpectedGreen || After[Index] != 0 || After[Index + 2] != 0 || After[Index + 3] != 0)
			{
				++(bInside ? NumWrongInside : NumWrongOutside);
			}
		}
	}
	TestEqual(TEXT("Every texel of the clamp rect is filled on green only"), NumWrongInside, 0);
	TestEqual(TEXT("No texel outside the clamp rect changed"), NumWrongOutside, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintWorldChannelStrokeSmoothTest, "Editor.MeshPainting.Core.WorldChannel.Stroke.SmoothFlattensStep", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintWorldChannelStrokeSmoothTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingCore;
	using namespace UE::MeshPaintingCore::Tests;
	{
		UTexture2D* Texture = MakeWorldChannelTexture(TSF_BGRA8, true);
		FMeshPaintWorldChannelStroke Stroke(Texture, MakeTestMapping(), MakeTestBrush(), INVTEXT("Test"), nullptr);
		Stroke.ApplyDabs({ MakeDab(FVector(0.0, 50.0, 0.0)) }, EMeshPaintWorldChannelOp::Smooth);
		const float Left = Stroke.Sample(TexelCentre(15, 16), 1);
		const float Right = Stroke.Sample(TexelCentre(16, 16), 1);
		TestTrue(TEXT("The painted side of the step drops"), Left < 1.0f && Left > 0.0f);
		TestTrue(TEXT("The unpainted side of the step rises"), Right > 0.0f && Right < 1.0f);
		TestEqual(TEXT("Smooth does not touch red"), Stroke.Sample(TexelCentre(15, 16), 0), 0.0f, 1.e-4f);
		Stroke.Cancel();
	}
	{
		UTexture2D* Texture = MakeWorldChannelTexture();
		FMeshPaintWorldChannelStroke Stroke(Texture, MakeTestMapping(), MakeTestBrush(), INVTEXT("Test"), nullptr);
		Stroke.Fill(1.0f);
		Stroke.ApplyDabs({ MakeDab(TexelCentre(16, 16)), MakeDab(TexelCentre(31, 16)) }, EMeshPaintWorldChannelOp::Smooth);
		TestEqual(TEXT("A constant field stays constant"), Stroke.Sample(TexelCentre(16, 16), 1), 1.0f, 1.e-4f);
		TestEqual(TEXT("A constant field stays constant at the clamp edge"), Stroke.Sample(TexelCentre(31, 16), 1), 1.0f, 1.e-4f);
		Stroke.Cancel();
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintWorldChannelStrokeFormatTest, "Editor.MeshPainting.Core.WorldChannel.Stroke.CommitKeepsFormat", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintWorldChannelStrokeFormatTest::RunTest(const FString& Parameters)
{
	// Transactions go to a private buffer, so the undo history of the user running the test is kept.
	const FScopedTestTransactionBuffer Transactions;
	if (!TestTrue(TEXT("The test transactions are kept out of the editor history"), Transactions.IsActive()))
	{
		return false;
	}
	using namespace UE::MeshPaintingCore;
	using namespace UE::MeshPaintingCore::Tests;
	for (const ETextureSourceFormat Format : { TSF_BGRA8, TSF_G16 })
	{
		UTexture2D* Texture = MakeWorldChannelTexture(Format);
		const TArray64<uint8> Before = GetSourceBytes(Texture);
		{
			// The mapping writes green. A single channel source takes the paint in its one channel.
			FMeshPaintWorldChannelStroke Stroke(Texture, MakeTestMapping(), MakeTestBrush(), INVTEXT("Test"), nullptr);
			Stroke.ApplyDabs({ MakeDab(TexelCentre(16, 16)) }, EMeshPaintWorldChannelOp::Paint);
			TestTrue(FString::Printf(TEXT("Format %d: the stroke has paint to write"), (int32)Format), Stroke.HasChanges());
			Stroke.End();
		}
		TestEqual(TEXT("The source format is kept"), Texture->GetPartial<FTextureBuildData>().Source.GetFormat(), Format);
		TestFalse(FString::Printf(TEXT("Format %d: the paint is written to the source"), (int32)Format), GetSourceBytes(Texture) == Before);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintWorldChannelStrokeCancelTest, "Editor.MeshPainting.Core.WorldChannel.Stroke.CancelRestores", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintWorldChannelStrokeCancelTest::RunTest(const FString& Parameters)
{
	// Transactions go to a private buffer, so the undo history of the user running the test is kept.
	const FScopedTestTransactionBuffer Transactions;
	if (!TestTrue(TEXT("The test transactions are kept out of the editor history"), Transactions.IsActive()))
	{
		return false;
	}
	using namespace UE::MeshPaintingCore;
	using namespace UE::MeshPaintingCore::Tests;
	UTexture2D* Texture = MakeWorldChannelTexture();
	const TArray64<uint8> Before = GetSourceBytes(Texture);
	const int32 QueueLength = GEditor->Trans->GetQueueLength();
	{
		FMeshPaintWorldChannelStroke Stroke(Texture, MakeTestMapping(), MakeTestBrush(), INVTEXT("Test"), nullptr);
		Stroke.ApplyDabs({ MakeDab(TexelCentre(16, 16)) }, EMeshPaintWorldChannelOp::Paint);
		Stroke.Cancel();
	}
	TestTrue(TEXT("The source is unchanged"), GetSourceBytes(Texture) == Before);
	TestEqual(TEXT("No undo entry"), GEditor->Trans->GetQueueLength(), QueueLength);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintWorldChannelStrokeUndoTest, "Editor.MeshPainting.Core.WorldChannel.Stroke.UndoRestores", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintWorldChannelStrokeUndoTest::RunTest(const FString& Parameters)
{
	// Transactions go to a private buffer, so the undo history of the user running the test is kept.
	const FScopedTestTransactionBuffer Transactions;
	if (!TestTrue(TEXT("The test transactions are kept out of the editor history"), Transactions.IsActive()))
	{
		return false;
	}
	using namespace UE::MeshPaintingCore;
	using namespace UE::MeshPaintingCore::Tests;
	UTexture2D* Texture = MakeWorldChannelTexture();
	const TArray64<uint8> Before = GetSourceBytes(Texture);
	const int32 QueueLength = GEditor->Trans->GetQueueLength();
	{
		FMeshPaintWorldChannelStroke Stroke(Texture, MakeTestMapping(), MakeTestBrush(), INVTEXT("Test"), nullptr);
		Stroke.ApplyDabs({ MakeDab(TexelCentre(16, 16)) }, EMeshPaintWorldChannelOp::Paint);
		Stroke.End();
	}
	TestFalse(TEXT("The source changed"), GetSourceBytes(Texture) == Before);
	if (!TestEqual(TEXT("One undo entry"), GEditor->Trans->GetQueueLength(), QueueLength + 1))
	{
		return false;
	}
	GEditor->UndoTransaction();
	TestTrue(TEXT("Undo restores the source"), GetSourceBytes(Texture) == Before);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintWorldChannelStrokeUnpaintableTest, "Editor.MeshPainting.Core.WorldChannel.Stroke.UnpaintableTextureRefused", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintWorldChannelStrokeUnpaintableTest::RunTest(const FString& Parameters)
{
	// Transactions go to a private buffer, so the undo history of the user running the test is kept.
	const FScopedTestTransactionBuffer Transactions;
	if (!TestTrue(TEXT("The test transactions are kept out of the editor history"), Transactions.IsActive()))
	{
		return false;
	}
	using namespace UE::MeshPaintingCore;
	using namespace UE::MeshPaintingCore::Tests;
	{
		FMeshPaintWorldChannelStroke Stroke(nullptr, MakeTestMapping(), MakeTestBrush(), INVTEXT("Test"), nullptr);
		TestTrue(TEXT("No texture is refused"), Stroke.GetSupport() == ETextureAssetPaintSupport::NoTexture);
		Stroke.ApplyDabs({ MakeDab(TexelCentre(16, 16)) }, EMeshPaintWorldChannelOp::Paint);
		Stroke.Fill(1.0f);
		Stroke.UpdatePreview();
		TestEqual(TEXT("Nothing is painted"), Stroke.Sample(TexelCentre(16, 16), 1), 0.0f);
		Stroke.End();
	}
	{
		UTexture2D* Texture = MakeWorldChannelTexture();
		Texture->CompressionSettings = TC_Normalmap;
		const TArray64<uint8> Before = GetSourceBytes(Texture);
		FMeshPaintWorldChannelStroke Stroke(Texture, MakeTestMapping(), MakeTestBrush(), INVTEXT("Test"), nullptr);
		TestTrue(TEXT("A normal map is refused"), Stroke.GetSupport() == ETextureAssetPaintSupport::NormalMap);
		Stroke.ApplyDabs({ MakeDab(TexelCentre(16, 16)) }, EMeshPaintWorldChannelOp::Paint);
		Stroke.End();
		TestTrue(TEXT("A refused texture is unchanged"), GetSourceBytes(Texture) == Before);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintWorldChannelStrokeExternalEditTest, "Editor.MeshPainting.Core.WorldChannel.Stroke.KeepsEditsMadeDuringStroke", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintWorldChannelStrokeExternalEditTest::RunTest(const FString& Parameters)
{
	// Transactions go to a private buffer, so the undo history of the user running the test is kept.
	const FScopedTestTransactionBuffer Transactions;
	if (!TestTrue(TEXT("The test transactions are kept out of the editor history"), Transactions.IsActive()))
	{
		return false;
	}
	using namespace UE::MeshPaintingCore;
	using namespace UE::MeshPaintingCore::Tests;
	UTexture2D* Texture = MakeWorldChannelTexture();
	FMeshPaintWorldChannelStroke Stroke(Texture, MakeTestMapping(), MakeTestBrush(), INVTEXT("Test"), nullptr);
	Stroke.ApplyDabs({ MakeDab(TexelCentre(16, 16)) }, EMeshPaintWorldChannelOp::Paint);

	// Something else writes the texture during the stroke: red under the dab, and a texel the stroke never touches.
	{
		FTextureSource& Source = Texture->GetPartial<FTextureBuildData>().Source;
		uint8* Data = Source.LockMip(0);
		Data[(16 * WorldChannelTextureSize + 16) * 4 + 2] = 200;
		Data[(2 * WorldChannelTextureSize + 2) * 4 + 1] = 100;
		Source.UnlockMip(0);
	}
	Stroke.End();

	const TArray64<uint8> After = GetSourceBytes(Texture);
	TestEqual(TEXT("The painted channel is written"), (int32)After[(16 * WorldChannelTextureSize + 16) * 4 + 1], 255);
	TestEqual(TEXT("A channel the stroke does not write keeps the other edit"), (int32)After[(16 * WorldChannelTextureSize + 16) * 4 + 2], 200);
	TestEqual(TEXT("A texel the stroke does not touch keeps the other edit"), (int32)After[(2 * WorldChannelTextureSize + 2) * 4 + 1], 100);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintWorldChannelStrokeFlowTest, "Editor.MeshPainting.Core.WorldChannel.Stroke.SmoothFollowsFlow", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintWorldChannelStrokeFlowTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingCore;
	using namespace UE::MeshPaintingCore::Tests;
	FMeshPaintBrush HalfFlowBrush = MakeTestBrush();
	HalfFlowBrush.Flow = 0.5f;
	{
		UTexture2D* FullTexture = MakeWorldChannelTexture(TSF_BGRA8, true);
		FMeshPaintWorldChannelStroke FullStroke(FullTexture, MakeTestMapping(), MakeTestBrush(), INVTEXT("Test"), nullptr);
		FullStroke.ApplyDabs({ MakeDab(FVector(0.0, 50.0, 0.0)) }, EMeshPaintWorldChannelOp::Smooth);
		const float FullDrop = 1.0f - FullStroke.Sample(TexelCentre(15, 16), 1);
		FullStroke.Cancel();

		UTexture2D* HalfTexture = MakeWorldChannelTexture(TSF_BGRA8, true);
		FMeshPaintWorldChannelStroke HalfStroke(HalfTexture, MakeTestMapping(), HalfFlowBrush, INVTEXT("Test"), nullptr);
		HalfStroke.ApplyDabs({ MakeDab(FVector(0.0, 50.0, 0.0)) }, EMeshPaintWorldChannelOp::Smooth);
		const float HalfDrop = 1.0f - HalfStroke.Sample(TexelCentre(15, 16), 1);
		HalfStroke.Cancel();

		TestTrue(TEXT("Smooth moves the step"), FullDrop > 0.01f);
		TestEqual(TEXT("Smooth at half flow moves half as far"), HalfDrop, FullDrop * 0.5f, 1.e-3f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintWorldChannelStrokeSmoothFillTest, "Editor.MeshPainting.Core.WorldChannel.Stroke.SmoothFillBlursClampRect", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintWorldChannelStrokeSmoothFillTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingCore;
	using namespace UE::MeshPaintingCore::Tests;
	UTexture2D* Texture = MakeWorldChannelTexture(TSF_BGRA8, true);
	FMeshPaintWorldChannelStroke Stroke(Texture, MakeTestMapping(), MakeTestBrush(), INVTEXT("Test"), nullptr);
	Stroke.SmoothFill();
	const float Left = Stroke.Sample(TexelCentre(15, 3), 1);
	const float Right = Stroke.Sample(TexelCentre(16, 28), 1);
	TestTrue(TEXT("The painted side of the step drops everywhere along it"), Left < 1.0f && Left > 0.0f);
	TestTrue(TEXT("The unpainted side of the step rises everywhere along it"), Right > 0.0f && Right < 1.0f);
	TestEqual(TEXT("Inside the painted side stays"), Stroke.Sample(TexelCentre(5, 16), 1), 1.0f, 1.e-4f);
	TestEqual(TEXT("Smooth fill does not touch red"), Stroke.Sample(TexelCentre(15, 3), 0), 0.0f, 1.e-4f);
	TestTrue(TEXT("The whole clamp rect is painted"), Stroke.GetPaintedTexelRect() == FIntRect(0, 0, 32, 32));
	Stroke.Cancel();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintWorldChannelStrokeTargetValueTest, "Editor.MeshPainting.Core.WorldChannel.Stroke.PaintMovesTowardPaintColor", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintWorldChannelStrokeTargetValueTest::RunTest(const FString& Parameters)
{
	using namespace UE::MeshPaintingCore;
	using namespace UE::MeshPaintingCore::Tests;
	FMeshPaintBrush Brush = MakeTestBrush();
	Brush.PaintColor = FLinearColor(0.5f, 0.5f, 0.5f, 0.5f);
	UTexture2D* Texture = MakeWorldChannelTexture(TSF_BGRA8, true);
	FMeshPaintWorldChannelStroke Stroke(Texture, MakeTestMapping(), Brush, INVTEXT("Test"), nullptr);
	Stroke.ApplyDabs({ MakeDab(TexelCentre(5, 16)), MakeDab(TexelCentre(25, 16)) }, EMeshPaintWorldChannelOp::Paint);
	TestEqual(TEXT("Paint lowers a channel above the target to it"), Stroke.Sample(TexelCentre(5, 16), 1), 0.5f, 1.e-3f);
	TestEqual(TEXT("Paint raises a channel below the target to it"), Stroke.Sample(TexelCentre(25, 16), 1), 0.5f, 1.e-3f);
	// A texel this stroke has not reached yet. One already painted at full coverage keeps its layer for the rest of the stroke.
	Stroke.ApplyDabs({ MakeDab(TexelCentre(15, 16)) }, EMeshPaintWorldChannelOp::Erase);
	TestEqual(TEXT("Erase still goes to the erase color"), Stroke.Sample(TexelCentre(15, 16), 1), 0.0f, 1.e-3f);
	Stroke.Cancel();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeshPaintWorldChannelScriptingTest, "Editor.MeshPainting.Core.WorldChannel.Scripting", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMeshPaintWorldChannelScriptingTest::RunTest(const FString& Parameters)
{
	// Transactions go to a private buffer, so the undo history of the user running the test is kept.
	const FScopedTestTransactionBuffer Transactions;
	if (!TestTrue(TEXT("The test transactions are kept out of the editor history"), Transactions.IsActive()))
	{
		return false;
	}
	using namespace UE::MeshPaintingCore;
	using namespace UE::MeshPaintingCore::Tests;

	UMeshPaintScriptingSubsystem* Scripting = GEditor->GetEditorSubsystem<UMeshPaintScriptingSubsystem>();
	if (!TestNotNull(TEXT("The scripting subsystem"), Scripting))
	{
		return false;
	}

	UTexture2D* Texture = MakeWorldChannelTexture();
	const FMeshPaintWorldChannelMapping Mapping = MakeTestMapping();
	FMeshPaintWorldChannelTarget Channel;
	Channel.Texture = Texture;
	Channel.UVToWorldScale = Mapping.UVToWorldScale;
	Channel.WorldToUVBias = Mapping.WorldToUVBias;
	Channel.ClampUVMin = Mapping.ClampUVMin;
	Channel.ClampUVMax = Mapping.ClampUVMax;
	Channel.bWriteGreen = true;

	const FVector Painted = TexelCentre(5, 5);
	const FVector Far = TexelCentre(25, 25);
	const FVector Outside = TexelCentre(40, 40);
	const TArray<FVector> Locations = { Painted, Far, Outside };
	const TArray64<uint8> Start = GetSourceBytes(Texture);

	{
		// Paint moves the green channel toward the paint color, the other channels stay.
		TestTrue(TEXT("PaintWorldChannelStroke reaches the channel"), Scripting->PaintWorldChannelStroke(Channel, MakeTestBrush(), { MakeDab(Painted) }));
		const TArray<FMeshPaintSample> Samples = Scripting->SampleWorldChannel(Channel, Locations);
		if (TestEqual(TEXT("SampleWorldChannel: one sample per location"), Samples.Num(), 3))
		{
			TestTrue(TEXT("SampleWorldChannel: the painted texel is valid"), Samples[0].bValid);
			TestEqual(TEXT("SampleWorldChannel: the painted texel is green"), Samples[0].Color.G, 1.0f, 0.01f);
			TestEqual(TEXT("SampleWorldChannel: red is not written"), Samples[0].Color.R, 0.0f, 0.01f);
			TestEqual(TEXT("SampleWorldChannel: a texel out of the dab is unpainted"), Samples[1].Color.G, 0.0f, 0.01f);
			TestFalse(TEXT("SampleWorldChannel: a location outside the clamp rect is not valid"), Samples[2].bValid);
		}
		TestEqual(TEXT("PaintWorldChannelStroke: the undo entry has the default name"), GEditor->Trans->GetUndoContext().Title.ToString(), FString(TEXT("Paint World Channel")));
		GEditor->UndoTransaction();
		TestTrue(TEXT("PaintWorldChannelStroke: one undo restores the texture"), GetSourceBytes(Texture) == Start);
	}

	{
		// Fill sets the whole clamp rect, smooth then leaves a constant field as it is.
		TestTrue(TEXT("FillWorldChannel reaches the channel"), Scripting->FillWorldChannel(Channel, 0.5f, INVTEXT("Scripted Fill")));
		TestEqual(TEXT("FillWorldChannel: the undo entry has the name given"), GEditor->Trans->GetUndoContext().Title.ToString(), FString(TEXT("Scripted Fill")));
		TArray<FMeshPaintSample> Samples = Scripting->SampleWorldChannel(Channel, Locations);
		TestEqual(TEXT("FillWorldChannel: a texel is the fill value"), Samples[0].Color.G, 0.5f, 0.01f);
		TestEqual(TEXT("FillWorldChannel: another texel is the fill value"), Samples[1].Color.G, 0.5f, 0.01f);

		TestTrue(TEXT("SmoothWorldChannel reaches the channel"), Scripting->SmoothWorldChannel(Channel, MakeTestBrush()));
		Samples = Scripting->SampleWorldChannel(Channel, Locations);
		TestEqual(TEXT("SmoothWorldChannel: a constant field stays constant"), Samples[1].Color.G, 0.5f, 0.01f);

		GEditor->UndoTransaction();
		GEditor->UndoTransaction();
		TestTrue(TEXT("FillWorldChannel and SmoothWorldChannel: two undos restore the texture"), GetSourceBytes(Texture) == Start);
	}

	{
		// A smooth stroke blurs the edge of a painted dab outward.
		Scripting->PaintWorldChannelStroke(Channel, MakeTestBrush(), { MakeDab(Painted) });
		const FVector Edge = TexelCentre(8, 5);
		const float Before = Scripting->SampleWorldChannel(Channel, { Edge })[0].Color.G;
		TestTrue(TEXT("PaintWorldChannelStroke with bSmooth reaches the channel"), Scripting->PaintWorldChannelStroke(Channel, MakeTestBrush(), { MakeDab(Edge) }, true));
		TestTrue(TEXT("PaintWorldChannelStroke with bSmooth: the texel past the dab edge takes some of its paint"), Scripting->SampleWorldChannel(Channel, { Edge })[0].Color.G > Before + 0.01f);
		GEditor->UndoTransaction();
		GEditor->UndoTransaction();
		TestTrue(TEXT("PaintWorldChannelStroke with bSmooth: two undos restore the texture"), GetSourceBytes(Texture) == Start);
	}

	// RaiseScriptError only reports from inside a script frame, as Python calls run.
	const auto CaptureScriptErrors = [](TFunction<void()>&& InCall) -> FString
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext(MoveTemp(InCall));
		return Capture.GetCapturedMessage();
	};

	FMeshPaintWorldChannelTarget NoWrites = Channel;
	NoWrites.bWriteGreen = false;
	AddExpectedError(TEXT("channel writes no color channel"), EAutomationExpectedErrorFlags::Contains, 1, false);
	bool bPainted = true;
	FString Errors = CaptureScriptErrors([Scripting, &NoWrites, &bPainted]()
	{
		bPainted = Scripting->FillWorldChannel(NoWrites, 1.0f);
	});
	TestFalse(TEXT("FillWorldChannel on a channel that writes nothing paints nothing"), bPainted);
	TestTrue(TEXT("FillWorldChannel on a channel that writes nothing raises a script error"), Errors.Contains(TEXT("channel writes no color channel")));

	FMeshPaintWorldChannelTarget NoTexture = Channel;
	NoTexture.Texture = nullptr;
	AddExpectedError(TEXT("texture is None."), EAutomationExpectedErrorFlags::Contains, 1, false);
	TArray<FMeshPaintSample> NoTextureSamples;
	Errors = CaptureScriptErrors([Scripting, &NoTexture, &Locations, &NoTextureSamples]()
	{
		NoTextureSamples = Scripting->SampleWorldChannel(NoTexture, Locations);
	});
	TestTrue(TEXT("SampleWorldChannel without a texture returns no sample"), NoTextureSamples.IsEmpty());
	TestTrue(TEXT("SampleWorldChannel without a texture raises a script error"), Errors.Contains(TEXT("texture is None.")));

	FMeshPaintWorldChannelTarget EmptyClamp = Channel;
	EmptyClamp.ClampUVMax = EmptyClamp.ClampUVMin;
	AddExpectedError(TEXT("channel.clamp_uv_min must be below channel.clamp_uv_max"), EAutomationExpectedErrorFlags::Contains, 1, false);
	Errors = CaptureScriptErrors([Scripting, &EmptyClamp, &bPainted]()
	{
		bPainted = Scripting->PaintWorldChannelStroke(EmptyClamp, MakeTestBrush(), { MakeDab(TexelCentre(5, 5)) });
	});
	TestFalse(TEXT("PaintWorldChannelStroke with an empty clamp rect paints nothing"), bPainted);
	TestTrue(TEXT("PaintWorldChannelStroke with an empty clamp rect raises a script error"), Errors.Contains(TEXT("channel.clamp_uv_min must be below channel.clamp_uv_max")));
	TestTrue(TEXT("No failed call changed the texture"), GetSourceBytes(Texture) == Start);
	return true;
}

#endif
