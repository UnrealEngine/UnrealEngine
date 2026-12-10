// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Math/Vector2D.h"
#include "Math/Vector4.h"
#include "Templates/SharedPointer.h"

class UCharacterTattooBuilderSurfaceData;

/**
 * Immutable TattooUV -> mesh UV transfer triangles of one surface data asset, shared by the CPU and GPU compositors
 * (FCharacterTattooBuilderTransferGeometry::Buffers). The GPU compositor uploads Corners once per instance and caches the
 * buffer and the coverage maps on the render thread, keyed by this object.
 */
struct FCharacterTattooBuilderUVTransferBuffers
{
	/** Revision of the surface data (or a caller-chosen id for synthetic data). */
	FString Revision;

	/** 3 per triangle: authoring UV (TattooUV) and mesh UV (UV0). */
	TArray<FVector2f> SourceUVs;
	TArray<FVector2f> TargetUVs;

	/** GPU layout of the corners: (TargetUV.xy, SourceUV.xy). */
	TArray<FVector4f> Corners;

	int32 GetNumTriangles() const
	{
		return Corners.Num() / 3;
	}

	/**
	 * Validates and packs triangle corners (prototype transfer.py: matching counts, a multiple of 3, finite, within
	 * [-1e-6, 1.000001]). Returns null with OutError on invalid data.
	 */
	static TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> Create(const FString& InRevision, TArray<FVector2f> InSourceUVs,
		TArray<FVector2f> InTargetUVs, FText* OutError = nullptr);

	/**
	 * The buffers of a surface data asset, cached per asset and Revision (game thread). Null with OutError when the asset has no
	 * or invalid transfer data.
	 */
	static TSharedPtr<const FCharacterTattooBuilderUVTransferBuffers> FindOrCreate(const UCharacterTattooBuilderSurfaceData* InSurfaceData,
		FText* OutError = nullptr);
};
