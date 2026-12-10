// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_CEF3

#include "CEF/CEFCapturedFrame.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "CoreTypes.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Templates/UniquePtr.h"
#include "Textures/SlateTextureData.h"

namespace UE::WebBrowser::Private::CapturedFrameTest
{
	constexpr int32 BytesPerPixel = 4;

	/**
	 * A BGRA frame whose pixels encode their own coordinates and Seed, so a frame the capture kept can be told apart
	 * from one it replaced.
	 *
	 * @param FirstPixelAlpha the alpha of the top-left pixel, which is what the capture samples to spot a frame CEF
	 *		  stretched inside a larger buffer while resizing
	 */
	TArray<uint8> MakeFrame(const FIntPoint& Size, uint8 Seed, uint8 FirstPixelAlpha = 0xFF)
	{
		TArray<uint8> Frame;
		Frame.SetNumUninitialized(Size.X * Size.Y * BytesPerPixel);
		for (int32 Y = 0; Y < Size.Y; ++Y)
		{
			for (int32 X = 0; X < Size.X; ++X)
			{
				uint8* Pixel = Frame.GetData() + (Y * Size.X + X) * BytesPerPixel;
				Pixel[0] = static_cast<uint8>(Seed + X);
				Pixel[1] = static_cast<uint8>(Seed + Y);
				Pixel[2] = Seed;
				Pixel[3] = 0xFF;
			}
		}
		Frame[3] = FirstPixelAlpha;
		return Frame;
	}

	/** Pixel (X, Y) of a Width-wide BGRA buffer, as an FColor so a mismatch reads as a color. */
	FColor GetPixel(TConstArrayView<uint8> Frame, int32 Width, int32 X, int32 Y)
	{
		const int32 Offset = (Y * Width + X) * BytesPerPixel;
		return FColor(Frame[Offset + 2], Frame[Offset + 1], Frame[Offset], Frame[Offset + 3]);
	}

	/** What the capture would hand Slate for a texture of Size. The capture only ever reads back this way. */
	TArray<uint8> GetTextureBytes(const FCEFCapturedFrame& Frame, const FIntPoint& Size)
	{
		const TUniquePtr<FSlateTextureData> TextureData(Frame.CreateSlateTextureData(Size));
		return TextureData->GetRawBytes();
	}
}

/** A buffer the capture cannot use at all is rejected, and drops whatever was captured before it. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWebBrowserCapturedFrameRejectsUnusableFrameTest, "System.Engine.WebBrowser.CapturedFrame.RejectsUnusableFrame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWebBrowserCapturedFrameRejectsUnusableFrameTest::RunTest(const FString&)
{
	using namespace UE::WebBrowser::Private::CapturedFrameTest;

	FCEFCapturedFrame Frame;
	const TArray<uint8> Pixels = MakeFrame({ 4, 4 }, 0x10);

	TestTrue(TEXT("a capture starts out empty"), Frame.IsEmpty());
	TestFalse(TEXT("a null buffer is rejected"), Frame.SetBufferAsB8G8R8A8(nullptr, 4, 4, false));
	TestFalse(TEXT("a zero width is rejected"), Frame.SetBufferAsB8G8R8A8(Pixels.GetData(), 0, 4, false));
	TestFalse(TEXT("a negative height is rejected"), Frame.SetBufferAsB8G8R8A8(Pixels.GetData(), 4, -4, false));
	TestTrue(TEXT("a rejected buffer leaves the capture empty"), Frame.IsEmpty());

	TestTrue(TEXT("a usable frame is captured"), Frame.SetBufferAsB8G8R8A8(Pixels.GetData(), 4, 4, false));
	TestFalse(TEXT("the capture holds the frame"), Frame.IsEmpty());

	// Unlike a frame the transparency test turns down, an unusable buffer means the captured frame is worth nothing.
	TestFalse(TEXT("a null buffer is still rejected once a frame is held"), Frame.SetBufferAsB8G8R8A8(nullptr, 4, 4, false));
	TestTrue(TEXT("a null buffer clears the captured frame"), Frame.IsEmpty());

	return true;
}

/**
 * While CEF resizes, it can send a frame whose contents are stretched inside the buffer and surrounded by transparent
 * bars. Such a frame is turned down, but the one already captured has to survive, because it is what the resize draws.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWebBrowserCapturedFrameSkipsStretchedFrameTest, "System.Engine.WebBrowser.CapturedFrame.SkipsStretchedFrame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWebBrowserCapturedFrameSkipsStretchedFrameTest::RunTest(const FString&)
{
	using namespace UE::WebBrowser::Private::CapturedFrameTest;

	const TArray<uint8> Good = MakeFrame({ 4, 4 }, 0x10);
	const TArray<uint8> Stretched = MakeFrame({ 8, 4 }, 0x40, 0x00);

	FCEFCapturedFrame Frame;
	TestFalse(TEXT("a frame whose first pixel is transparent is turned down"), Frame.SetBufferAsB8G8R8A8(Stretched.GetData(), 8, 4, false));
	TestTrue(TEXT("a frame that was turned down is not captured"), Frame.IsEmpty());

	TestTrue(TEXT("the same frame is taken when the transparency test is skipped"), Frame.SetBufferAsB8G8R8A8(Stretched.GetData(), 8, 4, true));
	TestFalse(TEXT("a frame taken without the transparency test is captured"), Frame.IsEmpty());

	FCEFCapturedFrame HoldingFrame;
	TestTrue(TEXT("a good frame is captured"), HoldingFrame.SetBufferAsB8G8R8A8(Good.GetData(), 4, 4, false));
	TestFalse(TEXT("a stretched frame of another size is turned down"), HoldingFrame.SetBufferAsB8G8R8A8(Stretched.GetData(), 8, 4, false));
	TestFalse(TEXT("a frame that was turned down leaves the captured one in place"), HoldingFrame.IsEmpty());

	const TArray<uint8> Captured = GetTextureBytes(HoldingFrame, { 4, 4 });
	TestEqual(TEXT("the captured frame still has its own pixels"), GetPixel(Captured, 4, 0, 0), GetPixel(Good, 4, 0, 0));
	TestEqual(TEXT("the captured frame still has all of its own pixels"), GetPixel(Captured, 4, 2, 3), GetPixel(Good, 4, 2, 3));

	// Asked for at the turned-down frame's size, the capture pads rather than crops, so it is still only 4x4.
	const TArray<uint8> AtStretchedSize = GetTextureBytes(HoldingFrame, { 8, 4 });
	TestEqual(TEXT("the captured frame still has its own size"), GetPixel(AtStretchedSize, 8, 4, 0), FColor(0, 0, 0, 0));

	return true;
}

/**
 * The capture keeps the first frame it gets at a size and reports later ones as taken without storing them, so a
 * resize keeps drawing the frame from before CEF started sending stretched ones.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWebBrowserCapturedFrameKeepsFirstFrameOfSizeTest, "System.Engine.WebBrowser.CapturedFrame.KeepsFirstFrameOfSize",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWebBrowserCapturedFrameKeepsFirstFrameOfSizeTest::RunTest(const FString&)
{
	using namespace UE::WebBrowser::Private::CapturedFrameTest;

	const TArray<uint8> First = MakeFrame({ 4, 4 }, 0x10);
	const TArray<uint8> Second = MakeFrame({ 4, 4 }, 0x40);

	FCEFCapturedFrame Frame;
	TestTrue(TEXT("the first frame of a size is captured"), Frame.SetBufferAsB8G8R8A8(First.GetData(), 4, 4, false));
	TestTrue(TEXT("a later frame of the size already captured is taken"), Frame.SetBufferAsB8G8R8A8(Second.GetData(), 4, 4, false));

	const TArray<uint8> Captured = GetTextureBytes(Frame, { 4, 4 });
	TestTrue(TEXT("the capture holds the first frame of the size, not the latest"), Captured == First);
	TestEqual(TEXT("the first frame's top-left pixel is the one kept"), GetPixel(Captured, 4, 0, 0), GetPixel(First, 4, 0, 0));
	TestEqual(TEXT("the first frame's last pixel is the one kept"), GetPixel(Captured, 4, 3, 3), GetPixel(First, 4, 3, 3));

	return true;
}

/** A frame of a size the capture does not hold replaces it, and so does one of a size that was cleared. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWebBrowserCapturedFrameFollowsSizeChangesTest, "System.Engine.WebBrowser.CapturedFrame.FollowsSizeChanges",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWebBrowserCapturedFrameFollowsSizeChangesTest::RunTest(const FString&)
{
	using namespace UE::WebBrowser::Private::CapturedFrameTest;

	const TArray<uint8> Small = MakeFrame({ 4, 4 }, 0x10);
	const TArray<uint8> Wide = MakeFrame({ 8, 2 }, 0x40);
	const TArray<uint8> WideAgain = MakeFrame({ 8, 2 }, 0x70);

	FCEFCapturedFrame Frame;
	TestTrue(TEXT("a frame is captured"), Frame.SetBufferAsB8G8R8A8(Small.GetData(), 4, 4, false));
	TestTrue(TEXT("a frame of a new size is captured"), Frame.SetBufferAsB8G8R8A8(Wide.GetData(), 8, 2, false));
	TestTrue(TEXT("the new size replaces what the capture holds"), GetTextureBytes(Frame, { 8, 2 }) == Wide);

	TestTrue(TEXT("the capture clears"), Frame.ClearBuffer());
	TestTrue(TEXT("a cleared capture is empty"), Frame.IsEmpty());

	// Clearing forgets the size as well, so the next frame of it counts as the first again rather than being skipped.
	TestTrue(TEXT("a frame of the cleared size is captured"), Frame.SetBufferAsB8G8R8A8(WideAgain.GetData(), 8, 2, false));
	TestTrue(TEXT("the frame after a clear is the one the capture holds"), GetTextureBytes(Frame, { 8, 2 }) == WideAgain);

	return true;
}

/** Texture data for the captured frame's own size is the frame itself; a capture or a texture without area has none. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWebBrowserCapturedFrameTextureDataMatchesFrameTest, "System.Engine.WebBrowser.CapturedFrame.TextureDataMatchesFrame",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWebBrowserCapturedFrameTextureDataMatchesFrameTest::RunTest(const FString&)
{
	using namespace UE::WebBrowser::Private::CapturedFrameTest;

	FCEFCapturedFrame Frame;
	{
		const TUniquePtr<FSlateTextureData> FromEmpty(Frame.CreateSlateTextureData({ 4, 3 }));
		TestEqual(TEXT("an empty capture gives texture data with no width"), static_cast<int32>(FromEmpty->GetWidth()), 0);
		TestEqual(TEXT("an empty capture gives texture data with no height"), static_cast<int32>(FromEmpty->GetHeight()), 0);
		TestEqual(TEXT("an empty capture gives texture data with no bytes"), FromEmpty->GetRawBytes().Num(), 0);
		TestEqual(TEXT("texture data is BGRA8 whatever the capture holds"), static_cast<int32>(FromEmpty->GetBytesPerPixel()), BytesPerPixel);
	}

	const TArray<uint8> Pixels = MakeFrame({ 4, 3 }, 0x10);
	TestTrue(TEXT("a frame is captured"), Frame.SetBufferAsB8G8R8A8(Pixels.GetData(), 4, 3, false));

	const TUniquePtr<FSlateTextureData> TextureData(Frame.CreateSlateTextureData({ 4, 3 }));
	TestEqual(TEXT("texture data of the frame's own size has its width"), static_cast<int32>(TextureData->GetWidth()), 4);
	TestEqual(TEXT("texture data of the frame's own size has its height"), static_cast<int32>(TextureData->GetHeight()), 3);
	TestTrue(TEXT("texture data of the frame's own size is the frame unchanged"), TextureData->GetRawBytes() == Pixels);

	const TUniquePtr<FSlateTextureData> WithoutWidth(Frame.CreateSlateTextureData({ 0, 3 }));
	TestEqual(TEXT("a texture with no width gives texture data with no bytes"), WithoutWidth->GetRawBytes().Num(), 0);

	return true;
}

/**
 * A resize asks for texture data at the viewport's size while the captured frame is still CEF's old one, so the frame
 * is placed in the texture's top-left corner: cropped where the texture is smaller, and the rest left transparent
 * where it is larger.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWebBrowserCapturedFrameTextureDataCropsAndPadsTest, "System.Engine.WebBrowser.CapturedFrame.TextureDataCropsAndPads",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FWebBrowserCapturedFrameTextureDataCropsAndPadsTest::RunTest(const FString&)
{
	using namespace UE::WebBrowser::Private::CapturedFrameTest;

	const TArray<uint8> Pixels = MakeFrame({ 4, 4 }, 0x10);

	FCEFCapturedFrame Frame;
	TestTrue(TEXT("a frame is captured"), Frame.SetBufferAsB8G8R8A8(Pixels.GetData(), 4, 4, false));

	const TUniquePtr<FSlateTextureData> Cropped(Frame.CreateSlateTextureData({ 2, 2 }));
	TestEqual(TEXT("a smaller texture is sized to the request"), Cropped->GetRawBytes().Num(), 2 * 2 * BytesPerPixel);
	TestEqual(TEXT("a smaller texture keeps the frame's first pixel"), GetPixel(Cropped->GetRawBytes(), 2, 0, 0), GetPixel(Pixels, 4, 0, 0));
	TestEqual(TEXT("a smaller texture keeps the frame row by row, not run on"), GetPixel(Cropped->GetRawBytes(), 2, 1, 1), GetPixel(Pixels, 4, 1, 1));

	const TUniquePtr<FSlateTextureData> Padded(Frame.CreateSlateTextureData({ 6, 6 }));
	TestEqual(TEXT("a larger texture is sized to the request"), Padded->GetRawBytes().Num(), 6 * 6 * BytesPerPixel);
	TestEqual(TEXT("a larger texture keeps the frame's first pixel"), GetPixel(Padded->GetRawBytes(), 6, 0, 0), GetPixel(Pixels, 4, 0, 0));
	TestEqual(TEXT("a larger texture keeps the frame's last pixel"), GetPixel(Padded->GetRawBytes(), 6, 3, 3), GetPixel(Pixels, 4, 3, 3));
	TestEqual(TEXT("a larger texture leaves the columns past the frame transparent"), GetPixel(Padded->GetRawBytes(), 6, 4, 0), FColor(0, 0, 0, 0));
	TestEqual(TEXT("a larger texture leaves the rows past the frame transparent"), GetPixel(Padded->GetRawBytes(), 6, 0, 4), FColor(0, 0, 0, 0));

	return true;
}

#endif
