// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Layout/SlateRect.h"

// Forward declarations
class IVplHost;

/* VplTileMenuPolicy
 *****************************************************************************/

struct FVplTileMenuLayout
{
	enum EAlignment
	{
		Left,
		Right,
		Top,
		Bottom,
		Scaled
	};
	EAlignment Alignment = EAlignment::Right;
	float CoveragePercent = 0.66f;
	FMargin Padding;
};

class IVplTileMenuPolicy : public TSharedFromThis<IVplTileMenuPolicy>
{
public:
	virtual ~IVplTileMenuPolicy() = default;
	virtual FVplTileMenuLayout GetTileMenuLayout(TSharedRef<IVplHost> Host) const = 0;
};

class FFullScreenTileMenuPolicy : public IVplTileMenuPolicy
{
public:
	virtual FVplTileMenuLayout GetTileMenuLayout(TSharedRef<IVplHost> Host) const override
	{
		FVplTileMenuLayout MyLayout;
		MyLayout.Padding = FMargin(8.f);
		MyLayout.CoveragePercent = 1.f;

		return MyLayout;
	}
};

class FRightAlignedTileMenuPolicy : public IVplTileMenuPolicy
{
public:
	virtual FVplTileMenuLayout GetTileMenuLayout(TSharedRef<IVplHost> Host) const override
	{
		FVplTileMenuLayout MyLayout;
		MyLayout.Alignment = FVplTileMenuLayout::Scaled;
		MyLayout.CoveragePercent = 0.66f;

		return MyLayout;
	}
};
