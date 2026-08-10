// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DoodleGeo.h"

#define UE_API DOODLE_API

namespace UE::Doodle
{

struct FDoodleFreeLines;

/** Hashes everything BuildGeometry reads of the given free line, so a rebuild can tell whether it would come out the same */
UE_API uint32 HashGeometry(const FDoodleFreeLines& InFreeLines, int32 InFreeLineIndex);

/** Gets the total number of vertices and triangles all the free lines will need */
UE_API FGeometrySize GetGeometrySize(const FDoodleFreeLines& InFreeLines, const FGeometryOptions& InOptions);

/** Builds the vertices and triangles that form the given free line geometry */
UE_API void BuildGeometry(const FGeometryBuilder& InBuilder, const FDoodleFreeLines& InFreeLines, int32 InFreeLineIndex, const FGeometryOptions& InOptions);

} // UE::Doodle

#undef UE_API
