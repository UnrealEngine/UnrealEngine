// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayCheckInputBurnIn.h"
#include "PlayCheckModule.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "TextureResource.h"
#include "UnrealClient.h"

namespace PlayCheckInputBurnIn
{
	TAutoConsoleVariable<int32> CVarBurnInRendersPerTick(
		TEXT("capture.InputDisplay.BurnInRendersPerTick"),
		8,
		TEXT("How many distinct input display images the burn-in renders per editor tick after a Fixed or Dilation capture ")
		TEXT("(1..64, default 8). Each render waits for the GPU, so fewer keep the editor responsive and more finish sooner."),
		ECVF_Default);

	int32 QuantiseUnit(const double Value)
	{
		return FMath::RoundToInt32(Value * 256.0);
	}

	// An input's value to the hundredth the Deck's caption prints, so a stick sweeping slowly does not make every saved frame
	// a state of its own to render and hold: values that close draw the same Deck to within a fraction of a pixel. A value
	// too large to count in hundredths is kept whole, after a marker no count of hundredths can equal.
	void AppendQuantisedValue(const double Value, TArray<int32, TInlineAllocator<64>>& OutKey)
	{
		const double Hundredths = Value * 100.0;
		if (FMath::Abs(Hundredths) < static_cast<double>(TNumericLimits<int32>::Max()))
		{
			OutKey.Add(FMath::RoundToInt32(Hundredths));
			return;
		}
		const uint64 Bits = BitCast<uint64>(Value);
		OutKey.Add(TNumericLimits<int32>::Lowest());
		OutKey.Add(static_cast<int32>(Bits >> 32));
		OutKey.Add(static_cast<int32>(Bits & 0xFFFFFFFFu));
	}

	// Every field of a control state, floats quantised: what the hash and the equality compare.
	void AppendQuantisedControl(const FPlayCheckDeckControlState& State, TArray<int32, TInlineAllocator<64>>& OutKey)
	{
		AppendQuantisedValue(State.Value.X, OutKey);
		AppendQuantisedValue(State.Value.Y, OutKey);
		AppendQuantisedValue(State.Value.Z, OutKey);
		OutKey.Add(QuantiseUnit(State.Strike));
		OutKey.Add(QuantiseUnit(State.AfterEffect));
		OutKey.Add((State.bHeld ? 1 : 0) | (State.bBetween ? 2 : 0) | (State.bUnregistered ? 4 : 0));
		OutKey.Add(State.KeyCaption.Len());
		for (const TCHAR Character : State.KeyCaption)
		{
			OutKey.Add(static_cast<int32>(Character));
		}
	}

	// One input's state on a saved frame, before it is folded into its control.
	FPlayCheckDeckControlState MakeBurnedInputState(const FPlayCheckInputChannelFrame& Channel, const int32 AfterEffectFrames)
	{
		FPlayCheckDeckControlState State;
		State.bHeld = Channel.bHeld;
		State.Value = Channel.HeldValue;
		if (Channel.bCarriedTap)
		{
			// A press and its release between saved frames: shown held at the pressed value, so the tap is seen at all.
			const FPlayCheckInputShownEvent* const Press = Channel.FreshEvents.FindByPredicate(
				[](const FPlayCheckInputShownEvent& Event) { return Event.Kind == EPlayCheckInputEventKind::Press; });
			check(Press);
			State.bHeld = true;
			State.Value = Press->Value;
		}
		// A press or a change strikes. A release, as live, shows no strike: its after-effect starts on the frame showing it.
		const bool bFreshStrike = Channel.FreshEvents.ContainsByPredicate(
			[](const FPlayCheckInputShownEvent& Event) { return Event.Kind != EPlayCheckInputEventKind::Release; });
		State.Strike = bFreshStrike ? 1.0f : 0.0f;
		const int32 Age = Channel.SavedFramesSinceEvent;
		if (!bFreshStrike && !Channel.FreshEvents.IsEmpty())
		{
			State.AfterEffect = 1.0f;
		}
		else if (Age >= 1 && Age <= AfterEffectFrames)
		{
			State.AfterEffect = 1.0f - static_cast<float>(Age) / static_cast<float>(AfterEffectFrames + 1);
		}
		State.bBetween = Channel.bCarriedTap
			|| Channel.FreshEvents.ContainsByPredicate([](const FPlayCheckInputShownEvent& Event) { return Event.bBetween; });
		State.bUnregistered = Channel.bUnregistered;
		return State;
	}

	TArray<int32, TInlineAllocator<64>> MakeQuantisedKey(const FPlayCheckDeckViewState& ViewState)
	{
		TArray<int32, TInlineAllocator<64>> Key;
		Key.Add(ViewState.Controls.Num());
		for (const FPlayCheckDeckControlState& State : ViewState.Controls)
		{
			AppendQuantisedControl(State, Key);
		}
		return Key;
	}
}

FPlayCheckDeckViewState UE::PlayCheck::MakeBurnedViewState(const FPlayCheckBurnedDeck& Deck, const FPlayCheckInputFrameState& Frame,
	const int32 AfterEffectFrames)
{
	check(Deck.InputsByControl.Num() == Deck.Controls.Num());
	FPlayCheckDeckViewState ViewState;
	ViewState.Controls.SetNum(Deck.Controls.Num());
	for (int32 ControlIndex = 0; ControlIndex < Deck.Controls.Num(); ++ControlIndex)
	{
		FPlayCheckDeckControlState& State = ViewState.Controls[ControlIndex];
		bool bControlHoldsReading = false;
		TArray<FString> CaptionKeys;
		for (const FPlayCheckBurnedInput& Input : Deck.InputsByControl[ControlIndex])
		{
			const int32 InputIndex = Input.InputIndex;
			const FPlayCheckInputChannelFrame* const Channel = Frame.Channels.FindByPredicate(
				[InputIndex](const FPlayCheckInputChannelFrame& Candidate) { return Candidate.InputIndex == InputIndex; });
			if (Channel == nullptr)
			{
				continue;
			}
			const FPlayCheckDeckControlState InputState = PlayCheckInputBurnIn::MakeBurnedInputState(*Channel, AfterEffectFrames);
			const bool bGameReading = !Input.ReachingKey.IsEmpty();
			FoldDeckControlState(State, bControlHoldsReading, InputState, bGameReading);
			if (bGameReading && InputState.bHeld)
			{
				CaptionKeys.Add(Input.ReachingKey);
			}
		}
		State.KeyCaption = MakeKeyCaption(CaptionKeys);
	}
	return ViewState;
}

FPlayCheckBurnedDeck UE::PlayCheck::MakeBurnedDeck(const FPlayCheckPlayerInputRecord& Record, const TConstArrayView<int32> UsedInputs,
	const EPlayCheckInputLabelStyle LabelStyle)
{
	FPlayCheckBurnedDeck Deck;
	// Each control's input path, parallel to the controls, for matching the entries that share it.
	TArray<FString> ControlPaths;
	for (const int32 InputIndex : UsedInputs)
	{
		const FPlayCheckRecordedInputDesc& Input = Record.Inputs[InputIndex];
		// A driven key that reaches an action captions that action's control, as live.
		if (IsFoldedKey(Input))
		{
			continue;
		}
		int32 ControlIndex = INDEX_NONE;
		for (int32 CandidateIndex = 0; CandidateIndex < Deck.Controls.Num(); ++CandidateIndex)
		{
			if (IsSameRecordedInput(Deck.Controls[CandidateIndex].InputName, ControlPaths[CandidateIndex], Input.Name, Input.Path))
			{
				ControlIndex = CandidateIndex;
				break;
			}
		}
		if (ControlIndex == INDEX_NONE)
		{
			ControlIndex = Deck.Controls.Num();
			FPlayCheckDeckControl& Control = Deck.Controls.AddDefaulted_GetRef();
			Control.InputName = Input.Name;
			Control.ValueType = Input.ValueType;
			Control.bTriggerAxis = Input.bTriggerAxis;
			Control.DeclarationIndex = Input.DeclarationIndex;
			Control.Label = MakeInputLabel(Input.Name, Input.Source == KeySource, LabelStyle);
			ControlPaths.Add(Input.Path);
			Deck.InputsByControl.AddDefaulted();
		}
		Deck.InputsByControl[ControlIndex].Add({ InputIndex, Input.ReachingKey });
	}
	return Deck;
}

void UE::PlayCheck::CompositeDeckImage(TArray<FColor>& FramePixels, const int32 FrameWidth, const int32 FrameHeight, const FPlayCheckDeckImage& Image,
	const FIntPoint Origin)
{
	check(FramePixels.Num() == FrameWidth * FrameHeight);
	check(Image.Pixels.Num() == Image.Size.X * Image.Size.Y);
	const int32 FirstX = FMath::Max(0, -Origin.X);
	const int32 FirstY = FMath::Max(0, -Origin.Y);
	const int32 LastX = FMath::Min(Image.Size.X, FrameWidth - Origin.X);
	const int32 LastY = FMath::Min(Image.Size.Y, FrameHeight - Origin.Y);
	for (int32 ImageY = FirstY; ImageY < LastY; ++ImageY)
	{
		const int32 SourceRowStart = ImageY * Image.Size.X;
		const int32 DestinationRowStart = (Origin.Y + ImageY) * FrameWidth + Origin.X;
		for (int32 ImageX = FirstX; ImageX < LastX; ++ImageX)
		{
			const FColor Source = Image.Pixels[SourceRowStart + ImageX];
			if (Source.A == 0 && Source.R == 0 && Source.G == 0 && Source.B == 0)
			{
				continue;
			}
			FColor& Destination = FramePixels[DestinationRowStart + ImageX];
			const int32 Remaining = 255 - Source.A;
			Destination.R = static_cast<uint8>(FMath::Min(255, Source.R + (Destination.R * Remaining + 127) / 255));
			Destination.G = static_cast<uint8>(FMath::Min(255, Source.G + (Destination.G * Remaining + 127) / 255));
			Destination.B = static_cast<uint8>(FMath::Min(255, Source.B + (Destination.B * Remaining + 127) / 255));
		}
	}
}

uint32 UE::PlayCheck::HashDeckViewState(const FPlayCheckDeckViewState& ViewState)
{
	const TArray<int32, TInlineAllocator<64>> Key = PlayCheckInputBurnIn::MakeQuantisedKey(ViewState);
	uint32 Hash = 0;
	for (const int32 Part : Key)
	{
		Hash = HashCombineFast(Hash, GetTypeHash(Part));
	}
	return Hash;
}

bool UE::PlayCheck::IsSameDeckViewState(const FPlayCheckDeckViewState& First, const FPlayCheckDeckViewState& Second)
{
	return PlayCheckInputBurnIn::MakeQuantisedKey(First) == PlayCheckInputBurnIn::MakeQuantisedKey(Second);
}

int32 UE::PlayCheck::GetBurnInRendersPerTick()
{
	return FMath::Clamp(PlayCheckInputBurnIn::CVarBurnInRendersPerTick.GetValueOnGameThread(), 1, 64);
}

TUniquePtr<FPlayCheckDeckRenderer> FPlayCheckDeckRenderer::Create(const FPlayCheckDeckLayout& Layout, const TConstArrayView<FPlayCheckDeckControl> Controls,
	const FPlayCheckDeckSettings& Settings)
{
	check(IsInGameThread());
	if (!FApp::CanEverRender() || !FSlateApplication::IsInitialized())
	{
		UE_LOGF(LogPlayCheck, Log, "input burn-in: nothing can render here (CanEverRender=%d, Slate=%d), so no Deck is drawn",
			FApp::CanEverRender() ? 1 : 0, FSlateApplication::IsInitialized() ? 1 : 0);
		return nullptr;
	}
	TUniquePtr<FPlayCheckDeckRenderer> Renderer(new FPlayCheckDeckRenderer());
	Renderer->Size = FIntPoint(FMath::Max(1, FMath::CeilToInt32(Layout.Size.X)), FMath::Max(1, FMath::CeilToInt32(Layout.Size.Y)));
	Renderer->Deck = SNew(SPlayCheckInputDeck);
	Renderer->Deck->SetContent(Layout, Controls, Settings);
	// Linear colour on a half-float target cleared to transparent, read back at full precision and encoded to sRGB in Render.
	// The gamma-space path converts Slate's already sRGB vertex colours a second time (128 reads back as 188), and an 8-bit
	// target holding linear values bands every dark colour.
	Renderer->WidgetRenderer = new FWidgetRenderer(false, true);
	UTextureRenderTarget2D* const RenderTarget = NewObject<UTextureRenderTarget2D>();
	RenderTarget->ClearColor = FLinearColor::Transparent;
	RenderTarget->InitCustomFormat(Renderer->Size.X, Renderer->Size.Y, PF_FloatRGBA, true);
	RenderTarget->UpdateResourceImmediate(true);
	Renderer->RenderTarget.Reset(RenderTarget);
	return Renderer;
}

FPlayCheckDeckRenderer::~FPlayCheckDeckRenderer()
{
	check(IsInGameThread());
	if (WidgetRenderer != nullptr)
	{
		BeginCleanup(WidgetRenderer);
		WidgetRenderer = nullptr;
	}
}

FPlayCheckDeckImage FPlayCheckDeckRenderer::Render(const FPlayCheckDeckViewState& ViewState)
{
	check(IsInGameThread());
	Deck->SetViewState(ViewState);
	WidgetRenderer->DrawWidget(RenderTarget.Get(), Deck.ToSharedRef(), 1.0f, FVector2D(Size), 0.0f);
	FTextureRenderTargetResource* const Resource = RenderTarget->GameThread_GetRenderTargetResource();
	check(Resource);
	FPlayCheckDeckImage Image;
	Image.Size = Size;
	// Read back as linear colour premultiplied in linear space, at full precision.
	TArray<FLinearColor> LinearPixels;
	const bool bRead = Resource->ReadLinearColorPixels(LinearPixels, FReadSurfaceDataFlags(RCM_MinMax));
	ensureMsgf(bRead && LinearPixels.Num() == Size.X * Size.Y, TEXT("input burn-in: reading back the %dx%d Deck failed (%d pixels)"), Size.X, Size.Y,
		LinearPixels.Num());
	Image.Pixels.Init(FColor(0, 0, 0, 0), Size.X * Size.Y);
	if (LinearPixels.Num() != Size.X * Size.Y)
	{
		return Image;
	}
	// The live Deck is blended into the backbuffer in gamma space: each pixel is encoded to sRGB and premultiplied there, which
	// CompositeDeckImage's over then matches, so an opaque colour lands as the very bytes the live display draws.
	for (int32 PixelIndex = 0; PixelIndex < LinearPixels.Num(); ++PixelIndex)
	{
		const FLinearColor& Premultiplied = LinearPixels[PixelIndex];
		const float Alpha = FMath::Clamp(Premultiplied.A, 0.0f, 1.0f);
		if (Alpha <= 0.0f)
		{
			continue;
		}
		const FColor Straight = FLinearColor(FMath::Clamp(Premultiplied.R / Alpha, 0.0f, 1.0f), FMath::Clamp(Premultiplied.G / Alpha, 0.0f, 1.0f),
			FMath::Clamp(Premultiplied.B / Alpha, 0.0f, 1.0f), 1.0f).ToFColor(true);
		FColor& Pixel = Image.Pixels[PixelIndex];
		Pixel.R = static_cast<uint8>(FMath::RoundToInt32(Straight.R * Alpha));
		Pixel.G = static_cast<uint8>(FMath::RoundToInt32(Straight.G * Alpha));
		Pixel.B = static_cast<uint8>(FMath::RoundToInt32(Straight.B * Alpha));
		Pixel.A = static_cast<uint8>(FMath::RoundToInt32(Alpha * 255.0f));
	}
	return Image;
}
