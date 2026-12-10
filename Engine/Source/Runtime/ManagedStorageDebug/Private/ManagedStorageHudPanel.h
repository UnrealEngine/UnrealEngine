// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Debug/DebugDrawerHandle.h"
#include "Delegates/IDelegateInstance.h"
#include "Templates/UniquePtr.h"
#include "Templates/UnrealTemplate.h"

class APlayerController;
class UCanvas;

#if !UE_BUILD_SHIPPING
namespace UE
{
class FPersistentCVarSettings;
}
#endif // !UE_BUILD_SHIPPING

namespace UE::ManagedStorage
{

/** Severity of a single line of the panel, which drives both its text color and its meter color. */
enum class EStatLineType : uint8
{
	Info,
	Warning,
	Error,
};

/**
 * A single line of the panel.
 *
 * A line with more than one cell is drawn as a row of columns sharing the panel's column widths. Padding with
 * spaces cannot line those rows up because the hud font is proportional.
 */
struct FStatLine
{
	using FCells = TArray<FString, TInlineAllocator<4>>;

	FStatLine() = default;

	/** An ordinary line of text. */
	explicit FStatLine(FString Text, EStatLineType InType = EStatLineType::Info)
		: Type(InType)
	{
		Cells.Emplace(MoveTemp(Text));
	}

	/** A row whose cells are drawn as columns, aligned with every other row in the panel. */
	explicit FStatLine(FCells&& InCells, EStatLineType InType = EStatLineType::Info)
		: Cells(MoveTemp(InCells))
		, Type(InType)
	{
	}

	FCells Cells;
	EStatLineType Type = EStatLineType::Info;

	/**
	 * Used size as a fraction of the meter's scale, or a negative value for a line that has no meter. May exceed
	 * one when the category is over budget; the fill is clamped but the color still reports the overage.
	 */
	float MeterFraction = -1.0f;

	/**
	 * Where the soft (optional) quota sits as a fraction of the meter's scale, drawn as a tick mark, or a negative
	 * value when the category has no soft quota or the soft quota *is* the meter's scale.
	 */
	float MeterSoftFraction = -1.0f;

	bool HasMeter() const
	{
		return MeterFraction >= 0.0f;
	}

	bool HasMultipleEntries() const
	{
		return Cells.Num() > 1;
	}
};

/**
 * On-screen panel reporting how full each FPersistentStorageCategory is and whether it is over budget.
 * Enabled by ManagedStorage.Hud.Show; see the cvars in the .cpp for the rest of the customization.
 */
class FManagedStorageHudPanel
{
public:
	FManagedStorageHudPanel();
	~FManagedStorageHudPanel();

private:
	/** Draws the panel into the supplied debug canvas. */
	void OnDraw(UCanvas* Canvas);

	/** UDebugDrawService callback. Invoked during the viewport draw, when the debug canvas is valid. */
	void OnDebugDraw(UCanvas* Canvas, APlayerController* PlayerController);

	FDebugDrawerHandle DebugDrawDelegateHandle;

#if !UE_BUILD_SHIPPING
	/** Persists the panel's customization cvars across sessions and provides the ManagedStorage.Hud.ResetSettings command. */
	TUniquePtr<UE::FPersistentCVarSettings> HudSettings;
#endif // !UE_BUILD_SHIPPING

	/** Tracks a stable width for the panel that may be a bit wider than it strictly needs, so it does not resize distractingly often. */
	float StableBoxWidth = 0.0f;
};

} // namespace UE::ManagedStorage
