// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"
#include "PlayCheckDeckTexture.h"
#include "PlayCheckGlyphAtlas.h"
#include "PlayCheckInputBurnIn.h"
#include "TextureResource.h"
#include "UnrealClient.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace PlayCheckBurnInTest
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter;
	// The glyph atlas is rendered by Slate, so its tests need an RHI.
	constexpr EAutomationTestFlags RenderingFlags = Flags | EAutomationTestFlags::NonNullRHI;

	FPlayCheckInputChannelFrame MakeChannel(const int32 InputIndex)
	{
		FPlayCheckInputChannelFrame Channel;
		Channel.InputIndex = InputIndex;
		return Channel;
	}

	FPlayCheckDeckImage MakeImage(const int32 Width, const int32 Height, const FColor Color)
	{
		FPlayCheckDeckImage Image;
		Image.Size = FIntPoint(Width, Height);
		Image.Pixels.Init(Color, Width * Height);
		return Image;
	}

	// A Deck of one control per input, each showing that input alone.
	FPlayCheckBurnedDeck MakeDeck(const TArray<int32>& InputIndices)
	{
		FPlayCheckBurnedDeck Deck;
		for (const int32 InputIndex : InputIndices)
		{
			Deck.Controls.AddDefaulted();
			Deck.InputsByControl.Add({ FPlayCheckBurnedInput{ InputIndex, FString() } });
		}
		return Deck;
	}

	FPlayCheckRecordedInputDesc MakeInput(const TCHAR* const Name, const TCHAR* const Path, const TCHAR* const Source, const EPlayCheckInputValueType ValueType,
		const int32 DeclarationIndex)
	{
		FPlayCheckRecordedInputDesc Input;
		Input.Name = Name;
		Input.Path = Path;
		Input.Source = Source;
		Input.ValueType = ValueType;
		Input.DeclarationIndex = DeclarationIndex;
		return Input;
	}

	FPlayCheckInputChannelFrame MakeHeldChannel(const int32 InputIndex, const FVector& Value)
	{
		FPlayCheckInputChannelFrame Channel = MakeChannel(InputIndex);
		Channel.bHeld = true;
		Channel.HeldValue = Value;
		return Channel;
	}
}

// A fresh press strikes and a fresh release starts the after-effect; the after-effect falls over AfterEffectFrames saved
// frames and is gone past them; a carried tap is held at its press value and between; an unregistered frame says so; an
// input with nothing on the frame is idle.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckBurnedViewStateTest, "PlayCheck.Input.BurnedViewState", PlayCheckBurnInTest::Flags)

bool FPlayCheckBurnedViewStateTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckBurnInTest;
	constexpr int32 AfterEffectFrames = 3;
	const FPlayCheckBurnedDeck Deck = MakeDeck({ 4, 7 });

	FPlayCheckInputFrameState Pressed;
	Pressed.EngineFrame = 100;
	FPlayCheckInputChannelFrame& Press = Pressed.Channels.Add_GetRef(MakeChannel(4));
	Press.bHeld = true;
	Press.HeldValue = FVector(0.0, 1.0, 0.0);
	Press.FreshEvents.Add(FPlayCheckInputShownEvent{ EPlayCheckInputEventKind::Press, 100, FVector(0.0, 1.0, 0.0), false });
	Press.SavedFramesSinceEvent = 0;
	const FPlayCheckDeckViewState PressedState = UE::PlayCheck::MakeBurnedViewState(Deck, Pressed, AfterEffectFrames);
	TestEqual(TEXT("one control per used input"), PressedState.Controls.Num(), 2);
	TestEqual(TEXT("a fresh press strikes"), PressedState.Controls[0].Strike, 1.0f);
	TestTrue(TEXT("held at its value"), PressedState.Controls[0].bHeld && PressedState.Controls[0].Value.Equals(FVector(0.0, 1.0, 0.0)));
	TestEqual(TEXT("no after-effect on the strike frame"), PressedState.Controls[0].AfterEffect, 0.0f);
	TestTrue(TEXT("an input with nothing on the frame is idle"), !PressedState.Controls[1].bHeld && PressedState.Controls[1].Strike == 0.0f
		&& PressedState.Controls[1].AfterEffect == 0.0f);

	float PreviousAfterEffect = 1.0f;
	for (int32 Age = 1; Age <= AfterEffectFrames; ++Age)
	{
		FPlayCheckInputFrameState Later;
		Later.EngineFrame = 100 + Age;
		FPlayCheckInputChannelFrame& Channel = Later.Channels.Add_GetRef(MakeChannel(4));
		Channel.SavedFramesSinceEvent = Age;
		const float AfterEffect = UE::PlayCheck::MakeBurnedViewState(Deck, Later, AfterEffectFrames).Controls[0].AfterEffect;
		TestTrue(*FString::Printf(TEXT("age %d: after-effect %f strictly between 0 and 1 and falling"), Age, AfterEffect),
			AfterEffect > 0.0f && AfterEffect < 1.0f && AfterEffect < PreviousAfterEffect);
		TestEqual(*FString::Printf(TEXT("age %d: no strike"), Age), UE::PlayCheck::MakeBurnedViewState(Deck, Later, AfterEffectFrames).Controls[0].Strike, 0.0f);
		PreviousAfterEffect = AfterEffect;
	}
	FPlayCheckInputFrameState Past;
	Past.EngineFrame = 110;
	Past.Channels.Add_GetRef(MakeChannel(4)).SavedFramesSinceEvent = AfterEffectFrames + 1;
	TestEqual(TEXT("past the after-effect: nothing"), UE::PlayCheck::MakeBurnedViewState(Deck, Past, AfterEffectFrames).Controls[0].AfterEffect, 0.0f);

	FPlayCheckInputFrameState Released;
	Released.EngineFrame = 112;
	FPlayCheckInputChannelFrame& Release = Released.Channels.Add_GetRef(MakeChannel(4));
	Release.FreshEvents.Add(FPlayCheckInputShownEvent{ EPlayCheckInputEventKind::Release, 112, FVector(0.0, 1.0, 0.0), false });
	Release.SavedFramesSinceEvent = 0;
	const FPlayCheckDeckControlState ReleaseState = UE::PlayCheck::MakeBurnedViewState(Deck, Released, AfterEffectFrames).Controls[0];
	TestTrue(TEXT("a fresh release does not strike: its after-effect starts at full"), !ReleaseState.bHeld && ReleaseState.Strike == 0.0f
		&& ReleaseState.AfterEffect == 1.0f);

	FPlayCheckInputFrameState Tapped;
	Tapped.EngineFrame = 120;
	FPlayCheckInputChannelFrame& Tap = Tapped.Channels.Add_GetRef(MakeChannel(7));
	Tap.FreshEvents.Add(FPlayCheckInputShownEvent{ EPlayCheckInputEventKind::Press, 118, FVector(1.0, 0.0, 0.0), true });
	Tap.FreshEvents.Add(FPlayCheckInputShownEvent{ EPlayCheckInputEventKind::Release, 119, FVector(1.0, 0.0, 0.0), true });
	Tap.bCarriedTap = true;
	Tap.SavedFramesSinceEvent = 0;
	Tap.bUnregistered = true;
	const FPlayCheckDeckControlState TapState = UE::PlayCheck::MakeBurnedViewState(Deck, Tapped, AfterEffectFrames).Controls[1];
	TestTrue(TEXT("a carried tap is held at its press value"), TapState.bHeld && TapState.Value.Equals(FVector(1.0, 0.0, 0.0)));
	TestTrue(TEXT("a carried tap strikes, between"), TapState.Strike == 1.0f && TapState.bBetween);
	TestTrue(TEXT("unregistered from the frame"), TapState.bUnregistered);
	return true;
}

// The burn-in folds as live: a driven key that reaches an action has no control and captions that action, which shows the
// game's reading; a key that reaches nothing keeps a control of its own.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckBurnedFoldTest, "PlayCheck.Input.BurnedFold", PlayCheckBurnInTest::Flags)

bool FPlayCheckBurnedFoldTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckBurnInTest;
	const TCHAR* const MovePath = TEXT("/Game/Input/IA_Move.IA_Move");
	FPlayCheckPlayerInputRecord Record;
	Record.Inputs.Add(MakeInput(TEXT("IA_Move"), MovePath, TEXT("enhanced_input"), EPlayCheckInputValueType::Axis2D, 0));
	FPlayCheckRecordedInputDesc& KeyW = Record.Inputs.Add_GetRef(MakeInput(TEXT("W"), TEXT(""), UE::PlayCheck::KeySource, EPlayCheckInputValueType::Boolean, 20));
	KeyW.ReachedActionPaths.Add(MovePath);
	FPlayCheckRecordedInputDesc& ReadingW = Record.Inputs.Add_GetRef(MakeInput(TEXT("IA_Move"), MovePath, UE::PlayCheck::KeyReachSource, EPlayCheckInputValueType::Axis2D, 0));
	ReadingW.ReachingKey = TEXT("W");
	Record.Inputs.Add(MakeInput(TEXT("F6"), TEXT(""), UE::PlayCheck::KeySource, EPlayCheckInputValueType::Boolean, 20));

	const FPlayCheckBurnedDeck Deck = UE::PlayCheck::MakeBurnedDeck(Record, { 0, 1, 2, 3 }, EPlayCheckInputLabelStyle::Name);
	if (!TestEqual(TEXT("two controls"), Deck.Controls.Num(), 2) || !TestEqual(TEXT("inputs per control"), Deck.InputsByControl.Num(), 2))
	{
		return false;
	}
	TestEqual(TEXT("the action's control"), Deck.Controls[0].Label, FString(TEXT("Move")));
	TestEqual(TEXT("the unreached key's control"), Deck.Controls[1].Label, FString(TEXT("F6")));
	TestTrue(TEXT("Move folds the injection and the reading"), Deck.InputsByControl[0].Num() == 2 && Deck.InputsByControl[0][0].InputIndex == 0
		&& Deck.InputsByControl[0][1].InputIndex == 2 && Deck.InputsByControl[0][1].ReachingKey == TEXT("W"));
	TestTrue(TEXT("F6 shows itself"), Deck.InputsByControl[1].Num() == 1 && Deck.InputsByControl[1][0].InputIndex == 3);

	FPlayCheckInputFrameState Driven;
	Driven.EngineFrame = 50;
	Driven.Channels.Add(MakeHeldChannel(0, FVector(0.0, 0.3, 0.0)));
	Driven.Channels.Add(MakeHeldChannel(1, FVector(1.0, 0.0, 0.0)));
	Driven.Channels.Add(MakeHeldChannel(2, FVector(0.0, 1.0, 0.0)));
	const FPlayCheckDeckViewState DrivenState = UE::PlayCheck::MakeBurnedViewState(Deck, Driven, 3);
	TestTrue(TEXT("Move is held at the reading's value"), DrivenState.Controls[0].bHeld && DrivenState.Controls[0].Value.Equals(FVector(0.0, 1.0, 0.0)));
	TestEqual(TEXT("Move is captioned with the key"), DrivenState.Controls[0].KeyCaption, FString(TEXT("W")));
	TestTrue(TEXT("F6 is idle with no caption"), !DrivenState.Controls[1].bHeld && DrivenState.Controls[1].KeyCaption.IsEmpty());

	FPlayCheckInputFrameState Pressed;
	Pressed.EngineFrame = 60;
	Pressed.Channels.Add(MakeHeldChannel(3, FVector(1.0, 0.0, 0.0)));
	const FPlayCheckDeckViewState PressedState = UE::PlayCheck::MakeBurnedViewState(Deck, Pressed, 3);
	TestTrue(TEXT("F6 alone is held, with no caption"), PressedState.Controls[1].bHeld && PressedState.Controls[1].KeyCaption.IsEmpty());
	TestFalse(TEXT("Move is idle while F6 alone is held"), PressedState.Controls[0].bHeld);
	return true;
}

// Premultiplied over, clipped on every edge.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckDeckCompositeTest, "PlayCheck.Input.DeckComposite", PlayCheckBurnInTest::Flags)

bool FPlayCheckDeckCompositeTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckBurnInTest;
	const FColor Background(100, 50, 200, 255);
	TArray<FColor> Frame;
	Frame.Init(Background, 8 * 6);

	UE::PlayCheck::CompositeDeckImage(Frame, 8, 6, MakeImage(2, 2, FColor(10, 20, 30, 255)), FIntPoint(1, 1));
	TestEqual(TEXT("an opaque source replaces the destination"), Frame[1 * 8 + 1], FColor(10, 20, 30, 255));
	TestEqual(TEXT("outside the image is untouched"), Frame[0], Background);

	UE::PlayCheck::CompositeDeckImage(Frame, 8, 6, MakeImage(1, 1, FColor(0, 0, 0, 0)), FIntPoint(4, 4));
	TestEqual(TEXT("a zero-alpha source leaves the destination"), Frame[4 * 8 + 4], Background);

	UE::PlayCheck::CompositeDeckImage(Frame, 8, 6, MakeImage(1, 1, FColor(60, 60, 60, 128)), FIntPoint(5, 4));
	const FColor Half = Frame[4 * 8 + 5];
	TestTrue(*FString::Printf(TEXT("half alpha: source + destination / 2 (%s)"), *Half.ToString()),
		FMath::Abs(Half.R - (60 + 50)) <= 1 && FMath::Abs(Half.G - (60 + 25)) <= 1 && FMath::Abs(Half.B - (60 + 100)) <= 1);

	for (const FIntPoint Origin : { FIntPoint(-2, -2), FIntPoint(6, -1), FIntPoint(-1, 4), FIntPoint(7, 5), FIntPoint(20, 20), FIntPoint(-20, 0) })
	{
		TArray<FColor> Clipped;
		Clipped.Init(Background, 8 * 6);
		UE::PlayCheck::CompositeDeckImage(Clipped, 8, 6, MakeImage(3, 3, FColor(255, 255, 255, 255)), Origin);
		int32 Written = 0;
		for (int32 PixelY = 0; PixelY < 6; ++PixelY)
		{
			for (int32 PixelX = 0; PixelX < 8; ++PixelX)
			{
				const bool bInside = PixelX >= Origin.X && PixelX < Origin.X + 3 && PixelY >= Origin.Y && PixelY < Origin.Y + 3;
				const bool bWritten = Clipped[PixelY * 8 + PixelX] != Background;
				Written += bWritten ? 1 : 0;
				TestEqual(*FString::Printf(TEXT("origin %s: pixel %d,%d written only inside the image"), *Origin.ToString(), PixelX, PixelY), bWritten, bInside);
			}
		}
		const int32 ExpectedWidth = FMath::Max(0, FMath::Min(8, Origin.X + 3) - FMath::Max(0, Origin.X));
		const int32 ExpectedHeight = FMath::Max(0, FMath::Min(6, Origin.Y + 3) - FMath::Max(0, Origin.Y));
		TestEqual(*FString::Printf(TEXT("origin %s: pixels written"), *Origin.ToString()), Written, ExpectedWidth * ExpectedHeight);
	}
	return true;
}

// Equal states hash equal; a different strike or after-effect hashes differently and compares different.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckViewStateHashTest, "PlayCheck.Input.ViewStateHash", PlayCheckBurnInTest::Flags)

bool FPlayCheckViewStateHashTest::RunTest(const FString& Parameters)
{
	FPlayCheckDeckViewState First;
	FPlayCheckDeckControlState& Control = First.Controls.AddDefaulted_GetRef();
	Control.bHeld = true;
	Control.Value = FVector(0.0, 1.0, 0.0);
	First.Controls.AddDefaulted();
	FPlayCheckDeckViewState Same = First;
	Same.Controls[0].Value.Y += 1.0e-5;
	TestEqual(TEXT("equal states hash equal"), UE::PlayCheck::HashDeckViewState(First), UE::PlayCheck::HashDeckViewState(Same));
	TestTrue(TEXT("equal states compare equal"), UE::PlayCheck::IsSameDeckViewState(First, Same));

	FPlayCheckDeckViewState Struck = First;
	Struck.Controls[0].Strike = 1.0f;
	TestNotEqual(TEXT("a strike changes the hash"), UE::PlayCheck::HashDeckViewState(First), UE::PlayCheck::HashDeckViewState(Struck));
	TestFalse(TEXT("a strike changes the state"), UE::PlayCheck::IsSameDeckViewState(First, Struck));

	FPlayCheckDeckViewState Fading = First;
	Fading.Controls[1].AfterEffect = 0.5f;
	FPlayCheckDeckViewState Fainter = First;
	Fainter.Controls[1].AfterEffect = 0.25f;
	TestNotEqual(TEXT("an after-effect changes the hash"), UE::PlayCheck::HashDeckViewState(First), UE::PlayCheck::HashDeckViewState(Fading));
	TestNotEqual(TEXT("a different after-effect changes the hash"), UE::PlayCheck::HashDeckViewState(Fading), UE::PlayCheck::HashDeckViewState(Fainter));

	FPlayCheckDeckViewState CaptionedW = First;
	CaptionedW.Controls[0].KeyCaption = TEXT("W");
	FPlayCheckDeckViewState CaptionedD = First;
	CaptionedD.Controls[0].KeyCaption = TEXT("D");
	TestNotEqual(TEXT("a caption changes the hash"), UE::PlayCheck::HashDeckViewState(First), UE::PlayCheck::HashDeckViewState(CaptionedW));
	TestFalse(TEXT("a caption changes the state"), UE::PlayCheck::IsSameDeckViewState(First, CaptionedW));
	TestNotEqual(TEXT("a different caption changes the hash"), UE::PlayCheck::HashDeckViewState(CaptionedW), UE::PlayCheck::HashDeckViewState(CaptionedD));
	TestFalse(TEXT("a different caption changes the state"), UE::PlayCheck::IsSameDeckViewState(CaptionedW, CaptionedD));
	return true;
}

// Every scale's cells are exactly the 5x7 font's cell metrics, and every printable character but space has ink.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckGlyphAtlasTest, "PlayCheck.Input.GlyphAtlas", PlayCheckBurnInTest::RenderingFlags)

bool FPlayCheckGlyphAtlasTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckTimecodeFont;
	const TSharedPtr<const FPlayCheckGlyphAtlas> Atlas = FPlayCheckGlyphAtlas::GetOrBuild(GlyphWidth + 1, GlyphHeight + 3);
	if (!TestTrue(TEXT("the editor renders the glyph atlas"), Atlas.IsValid()))
	{
		return false;
	}
	for (int32 Scale = 1; Scale <= FPlayCheckGlyphAtlas::MaxScale; ++Scale)
	{
		const FIntPoint CellSize = Atlas->GetCellSize(Scale);
		TestEqual(*FString::Printf(TEXT("scale %d cell"), Scale), CellSize, FIntPoint((GlyphWidth + 1) * Scale, (GlyphHeight + 3) * Scale));
		TArray<TCHAR> Blank;
		for (TCHAR Character = FPlayCheckGlyphAtlas::FirstCharacter + 1; Character <= FPlayCheckGlyphAtlas::LastCharacter; ++Character)
		{
			const uint8* const Coverage = Atlas->FindCoverage(Character, Scale);
			int32 Ink = 0;
			for (int32 PixelIndex = 0; PixelIndex < CellSize.X * CellSize.Y; ++PixelIndex)
			{
				Ink += Coverage[PixelIndex];
			}
			if (Ink == 0)
			{
				Blank.Add(Character);
			}
		}
		TestTrue(*FString::Printf(TEXT("scale %d: every printable character but space has ink (blank: '%s')"), Scale, *FString::ConstructFromPtrSize(Blank.GetData(), Blank.Num())),
			Blank.IsEmpty());
	}
	TestNull(TEXT("a character outside printable ASCII has no cell"), Atlas->FindCoverage(static_cast<TCHAR>(0x00E9), 1));
	return true;
}

// With and without the atlas, DrawText darkens the same box; the atlas renders all of printable ASCII and reports a
// character outside it as the 5x7 path does.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckGlyphTextMetricsTest, "PlayCheck.Input.GlyphTextMetrics", PlayCheckBurnInTest::RenderingFlags)

bool FPlayCheckGlyphTextMetricsTest::RunTest(const FString& Parameters)
{
	using namespace PlayCheckTimecodeFont;
	const TSharedPtr<const FPlayCheckGlyphAtlas> Atlas = FPlayCheckGlyphAtlas::GetOrBuild(GlyphWidth + 1, GlyphHeight + 3);
	if (!TestTrue(TEXT("the editor renders the glyph atlas"), Atlas.IsValid()))
	{
		return false;
	}
	constexpr int32 Width = 320;
	constexpr int32 Height = 80;
	const FColor Grey(200, 200, 200, 255);
	const auto ChangedBox = [Width, Height, &Grey](const TArray<FColor>& Pixels)
	{
		FIntRect Box(Width, Height, -1, -1);
		for (int32 PixelY = 0; PixelY < Height; ++PixelY)
		{
			for (int32 PixelX = 0; PixelX < Width; ++PixelX)
			{
				if (Pixels[PixelY * Width + PixelX] != Grey)
				{
					Box.Min = FIntPoint(FMath::Min(Box.Min.X, PixelX), FMath::Min(Box.Min.Y, PixelY));
					Box.Max = FIntPoint(FMath::Max(Box.Max.X, PixelX), FMath::Max(Box.Max.Y, PixelY));
				}
			}
		}
		return Box;
	};
	for (const FString& Text : { FString(TEXT("F0001  TICK 12")), FString(TEXT("WORLD 1.2500S  D+33.3MS")), FString(TEXT("client 2 {x}")) })
	{
		for (int32 Scale = 1; Scale <= 3; ++Scale)
		{
			TArray<FColor> Bitmap;
			Bitmap.Init(Grey, Width * Height);
			TArray<FColor> Smooth = Bitmap;
			DrawText(Bitmap, Width, Height, 4, 5, Text, Scale, nullptr);
			const FString Missing = DrawText(Smooth, Width, Height, 4, 5, Text, Scale, Atlas.Get());
			const FIntRect BitmapBox = ChangedBox(Bitmap);
			const FIntRect SmoothBox = ChangedBox(Smooth);
			TestEqual(*FString::Printf(TEXT("'%s' at scale %d: the same backing box (%s vs %s)"), *Text, Scale, *BitmapBox.ToString(), *SmoothBox.ToString()),
				SmoothBox, BitmapBox);
			TestTrue(*FString::Printf(TEXT("'%s' at scale %d: every character rendered"), *Text, Scale), Missing.IsEmpty());
			TestTrue(*FString::Printf(TEXT("'%s' at scale %d: ink drawn"), *Text, Scale), Smooth.ContainsByPredicate(
				[](const FColor& Pixel) { return Pixel.R > 200; }));
		}
	}

	FString Printable;
	for (TCHAR Character = FPlayCheckGlyphAtlas::FirstCharacter; Character <= FPlayCheckGlyphAtlas::LastCharacter; ++Character)
	{
		Printable.AppendChar(Character);
	}
	TArray<FColor> Wide;
	Wide.Init(Grey, 1200 * 20);
	TestTrue(TEXT("all of printable ASCII renders, lowercase included"), DrawText(Wide, 1200, 20, 0, 0, Printable, 1, Atlas.Get()).IsEmpty());

	const TCHAR Accented = static_cast<TCHAR>(0x00E9);
	const FString Outside = FString(TEXT("A")) + FString::Chr(Accented) + TEXT("B");
	TArray<FColor> BitmapOutside;
	BitmapOutside.Init(Grey, Width * Height);
	TArray<FColor> SmoothOutside = BitmapOutside;
	const FString BitmapMissing = DrawText(BitmapOutside, Width, Height, 0, 0, Outside, 2, nullptr);
	const FString SmoothMissing = DrawText(SmoothOutside, Width, Height, 0, 0, Outside, 2, Atlas.Get());
	TestEqual(TEXT("a character outside printable ASCII is reported as the 5x7 path reports it"), SmoothMissing, BitmapMissing);
	TestEqual(TEXT("the reported character"), SmoothMissing, FString::Chr(Accented));
	return true;
}

// The Deck a render-target Realtime frame blends in (drawn on the GPU, never read back in a capture) has the Fixed burn-in's
// size and place and inks the same pixels for the same controls and view state; it is redrawn only when the view state
// changes. Its colours are Slate's, drawn as Slate draws the live display into the window (a probe matched the two to within a
// few code values), so they are reported against the CPU image, which is drawn in linear space, rather than held to it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlayCheckDeckTextureMatchesBurnInTest, "PlayCheck.Input.DeckTextureMatchesBurnIn", PlayCheckBurnInTest::RenderingFlags)

bool FPlayCheckDeckTextureMatchesBurnInTest::RunTest(const FString& Parameters)
{
	const auto MakeControl = [](const TCHAR* const Name, const EPlayCheckInputValueType ValueType, const bool bTriggerAxis, const int32 DeclarationIndex)
	{
		FPlayCheckDeckControl Control;
		Control.InputName = Name;
		Control.Label = Name;
		Control.ValueType = ValueType;
		Control.bTriggerAxis = bTriggerAxis;
		Control.DeclarationIndex = DeclarationIndex;
		return Control;
	};
	const TArray<FPlayCheckDeckControl> Controls = {
		MakeControl(TEXT("Move"), EPlayCheckInputValueType::Axis2D, false, 0),
		MakeControl(TEXT("Throttle"), EPlayCheckInputValueType::Axis1D, true, 1),
		MakeControl(TEXT("Jump"), EPlayCheckInputValueType::Boolean, false, 2),
		MakeControl(TEXT("Crouch"), EPlayCheckInputValueType::Boolean, false, 3),
		MakeControl(TEXT("Interact"), EPlayCheckInputValueType::Boolean, false, 4),
	};
	FPlayCheckDeckViewState ViewState;
	ViewState.Controls.SetNum(Controls.Num());
	ViewState.Controls[0].Value = FVector(0.7, -0.3, 0.0);
	ViewState.Controls[0].bHeld = true;
	ViewState.Controls[0].KeyCaption = TEXT("W+D");
	ViewState.Controls[1].Value = FVector(0.5, 0.0, 0.0);
	ViewState.Controls[1].bHeld = true;
	ViewState.Controls[2].Value = FVector(1.0, 0.0, 0.0);
	ViewState.Controls[2].bHeld = true;
	ViewState.Controls[2].Strike = 1.0f;
	ViewState.Controls[2].KeyCaption = TEXT("Space");
	ViewState.Controls[3].AfterEffect = 0.5f;

	const FPlayCheckDeckSettings Settings;
	const FIntPoint FrameSize(1920, 1080);
	const FPlayCheckDeckLayout Layout = UE::PlayCheck::BuildDeckLayout(Controls, FVector2f(FrameSize), Settings);
	const TUniquePtr<FPlayCheckDeckRenderer> CpuRenderer = FPlayCheckDeckRenderer::Create(Layout, Controls, Settings);
	const TUniquePtr<FPlayCheckDeckTexture> DeckTexture = FPlayCheckDeckTexture::Create();
	if (!CpuRenderer.IsValid() || !DeckTexture.IsValid())
	{
		AddInfo(TEXT("nothing can render the Deck here, so its GPU and CPU images are not compared"));
		return true;
	}

	const FPlayCheckDeckImage CpuImage = CpuRenderer->Render(ViewState);
	TestTrue(TEXT("the first update draws"), DeckTexture->Update(Controls, Settings, ViewState, FrameSize));
	TestEqual(TEXT("the GPU Deck is the burn-in's size"), DeckTexture->GetSize(), CpuImage.Size);
	const FVector2f ExpectedOrigin = UE::PlayCheck::ComputeDeckOrigin(Settings.Anchor, Settings.Offset, FVector2f(CpuImage.Size), FVector2f(FrameSize));
	TestEqual(TEXT("the GPU Deck sits where the stamp pass places the burn-in"), DeckTexture->GetOrigin(),
		FIntPoint(FMath::RoundToInt32(ExpectedOrigin.X), FMath::RoundToInt32(ExpectedOrigin.Y)));

	FTextureRenderTargetResource* const Resource = DeckTexture->GetResource();
	if (!TestNotNull(TEXT("the GPU Deck has a target"), Resource))
	{
		return false;
	}
	// The bytes as Slate left them: no range compression and no gamma applied on the way out.
	FReadSurfaceDataFlags ReadFlags(RCM_UNorm);
	ReadFlags.SetLinearToGamma(false);
	TArray<FColor> GpuPixels;
	const bool bRead = Resource->ReadPixels(GpuPixels, ReadFlags);
	if (!TestTrue(TEXT("the GPU Deck reads back"), bRead && GpuPixels.Num() == CpuImage.Pixels.Num()))
	{
		return false;
	}

	int32 CpuInked = 0;
	int32 GpuInked = 0;
	int32 InkMismatchCount = 0;
	int32 CloseCount = 0;
	int32 OpaqueCount = 0;
	int32 OpaqueCloseCount = 0;
	int32 WorstOpaqueDifference = 0;
	int32 WorstOpaquePixelIndex = 0;
	for (int32 PixelIndex = 0; PixelIndex < GpuPixels.Num(); ++PixelIndex)
	{
		const FColor& Cpu = CpuImage.Pixels[PixelIndex];
		const FColor& Gpu = GpuPixels[PixelIndex];
		CpuInked += Cpu.A > 0 ? 1 : 0;
		GpuInked += Gpu.A > 0 ? 1 : 0;
		InkMismatchCount += (Cpu.A > 0) != (Gpu.A > 0) ? 1 : 0;
		const int32 Difference = FMath::Max(FMath::Max(FMath::Abs(Cpu.R - Gpu.R), FMath::Abs(Cpu.G - Gpu.G)),
			FMath::Max(FMath::Abs(Cpu.B - Gpu.B), FMath::Abs(Cpu.A - Gpu.A)));
		CloseCount += Difference <= 3 ? 1 : 0;
		if (Cpu.A >= 250 && Gpu.A >= 250)
		{
			++OpaqueCount;
			OpaqueCloseCount += Difference <= 3 ? 1 : 0;
			if (Difference > WorstOpaqueDifference)
			{
				WorstOpaqueDifference = Difference;
				WorstOpaquePixelIndex = PixelIndex;
			}
		}
	}
	const int32 Width = CpuImage.Size.X;
	AddInfo(FString::Printf(TEXT("%dx%d Deck: %d of %d pixels within 3 code values; %d opaque in both, %d of them within 3, worst %d at (%d,%d), CPU %s, GPU %s; %d pixels inked in one only"),
		CpuImage.Size.X, CpuImage.Size.Y, CloseCount, GpuPixels.Num(), OpaqueCount, OpaqueCloseCount, WorstOpaqueDifference,
		WorstOpaquePixelIndex % Width, WorstOpaquePixelIndex / Width, *CpuImage.Pixels[WorstOpaquePixelIndex].ToString(),
		*GpuPixels[WorstOpaquePixelIndex].ToString(), InkMismatchCount));
	TestTrue(*FString::Printf(TEXT("the CPU Deck has ink (%d pixels)"), CpuInked), CpuInked >= 1000);
	TestTrue(*FString::Printf(TEXT("the GPU Deck has ink (%d pixels)"), GpuInked), GpuInked >= 1000);
	TestTrue(*FString::Printf(TEXT("both inked the same pixels, to 1%% (%d differ)"), InkMismatchCount),
		static_cast<int64>(InkMismatchCount) * 100 <= static_cast<int64>(GpuPixels.Num()));
	// Most opaque pixels agree (nine in ten when this was written); an sRGB-typed target, which encodes Slate's already
	// gamma-corrected output a second time (128 reads back as 188), would move nearly every one of them.
	TestTrue(*FString::Printf(TEXT("at least 80%% of the pixels opaque in both within 3 code values (%d of %d)"), OpaqueCloseCount, OpaqueCount),
		OpaqueCount > 0 && static_cast<int64>(OpaqueCloseCount) * 100 >= static_cast<int64>(OpaqueCount) * 80);

	TestFalse(TEXT("the same view state is not drawn again"), DeckTexture->Update(Controls, Settings, ViewState, FrameSize));
	FPlayCheckDeckViewState Released = ViewState;
	Released.Controls[2].bHeld = false;
	Released.Controls[2].Strike = 0.0f;
	Released.Controls[2].AfterEffect = 1.0f;
	TestTrue(TEXT("a changed view state is drawn"), DeckTexture->Update(Controls, Settings, Released, FrameSize));
	return true;
}

#endif
