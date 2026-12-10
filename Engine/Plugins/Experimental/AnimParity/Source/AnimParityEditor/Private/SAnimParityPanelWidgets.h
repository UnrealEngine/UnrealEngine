// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimParityComparison.h"
#include "Styling/SlateColor.h"
#include "Templates/SharedPointer.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class UAnimInstance;
class UAnimParityComponent;
class UUAFSystem;
struct FSlateBrush;

namespace UE::AnimParity::Editor
{

/** One side of a comparison as the setup tab edits and saves it. */
struct FAnimParitySideSettings
{
	ESystemKind Kind = ESystemKind::Detect;
	TSoftClassPtr<UAnimInstance> AnimClass;
	TSoftObjectPtr<UUAFSystem> UAFSystem;
};

/** A Details-panel style header over its contents. */
TSharedRef<SWidget> MakePanelSection(const FText& InTitle, const TSharedRef<SWidget>& InContent);

const FSlateBrush* GetPanelCardBrush();

/** Picks which kind of system one side runs, and the class or asset it needs. Edits settings the caller owns. */
class SAnimParitySystemCard : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SAnimParitySystemCard) {}
		SLATE_ARGUMENT(FText, Title)
		SLATE_ARGUMENT(FText, Subtitle)
		SLATE_ARGUMENT(FSlateColor, Accent)
		SLATE_ARGUMENT(TArray<ESystemKind>, Kinds)
		SLATE_EVENT(FSimpleDelegate, OnChanged)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, FAnimParitySideSettings& InSettings);

private:
	static FText GetKindLabel(ESystemKind InKind);

	FAnimParitySideSettings* Settings = nullptr;
	TArray<TSharedPtr<ESystemKind>> Kinds;
	FSimpleDelegate OnChanged;
};

/** How far apart a running comparison's two meshes are right now, measured several times a second. */
class SAnimParityLiveReadout : public SCompoundWidget
{
public:
	DECLARE_DELEGATE_RetVal(const UAnimParityComponent*, FGetComparison);

	SLATE_BEGIN_ARGS(SAnimParityLiveReadout) {}
		SLATE_EVENT(FGetComparison, Comparison)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	struct FTile
	{
		FText Value;
		FText Detail;
	};

	enum class ETile : uint8
	{
		MaxMarker,
		MaxLocal,
		MaxRotation,
		RootOffset,
		Count,
	};

	EActiveTimerReturnType Update(double InCurrentTime, float InDeltaTime);
	TSharedRef<SWidget> MakeTile(const FText& InCaption, ETile InTile);
	void ClearTiles();

	FGetComparison GetComparison;
	FTile Tiles[static_cast<int32>(ETile::Count)];
	FText NoteText;

	// Bone parents of the Baseline mesh asset, for the local errors.
	TWeakObjectPtr<const UObject> ParentIndicesMesh;
	TArray<int32> ParentIndices;
};

} // namespace UE::AnimParity::Editor
