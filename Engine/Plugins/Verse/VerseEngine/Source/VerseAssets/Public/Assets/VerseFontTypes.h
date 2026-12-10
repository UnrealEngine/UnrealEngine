// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VerseVM/VVMNativeRational.h"

#include "Assets.font_face_desc.gen.h"
#include "Assets.font_metrics.gen.h"

// Separate from AssetTypes.h: every module that includes a native Verse struct definition instantiates its struct ops.
namespace verse
{

struct font_metrics
{
	FONT_METRICS_BODY()

	FVerseRational LineHeight;
	FVerseRational CapHeight;
	FVerseRational ExHeight;
	FVerseRational ZeroAdvance;
};

struct font_face_desc
{
	FONT_FACE_DESC_BODY()

	verse::string TypefaceName;
	double Weight;
	bool Italic;
	double Width;
	int64 UnitsPerEm;
	int64 LineHeight;
	int64 CapHeight;
	int64 ExHeight;
	int64 ZeroAdvance;
};

} // namespace verse
