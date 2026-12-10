// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	MeshCardRepresentation.h
=============================================================================*/

#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Math/Box.h"
#include "Math/Matrix.h"
#include "Math/Vector.h"
#include "ProfilingDebugging/ResourceSize.h"
#include "RenderDeferredCleanup.h"
#include "Serialization/Archive.h"
#include "Templates/TypeHash.h"

#include <atomic>

#define UE_API RENDERASSETS_API

class FMeshCardsBuildData;

enum class ELumenCardDilationMode : uint8
{
	Disabled,
	DilateOneTexel,
	Num
};

namespace MeshCardRepresentation
{
	UE_API FVector3f GetAxisAlignedDirection(uint32 AxisAlignedDirectionIndex);
	UE_API int32 GetAxisAlignedDirectionIndex(const FVector3f& Direction);
	UE_API void SetCardsFromBounds(FMeshCardsBuildData& CardData, ELumenCardDilationMode DilationMode = ELumenCardDilationMode::Disabled, bool bCardCoversHalfBounds = false);
};

template<typename T>
class TLumenCardOBB
{
public:
	UE::Math::TVector<T> Origin;
	UE::Math::TVector<float> AxisX;
	UE::Math::TVector<float> AxisY;
	UE::Math::TVector<float> AxisZ;
	UE::Math::TVector<float> Extent;

	/** Default constructor (no initialization). */
	TLumenCardOBB() = default;

	/**
	 * Creates and initializes a new OBB with zeros
	 *
	 * Use enum value EForceInit::ForceInit to force OBB initialization.
	 */
	explicit TLumenCardOBB(EForceInit)
	{
		Reset();
	}

	// Conversion from other type.
	template<typename FArg UE_REQUIRES(!std::is_same_v<T, FArg>)>
	explicit TLumenCardOBB(const TLumenCardOBB<FArg>& From)
	{
		Origin = UE::Math::TVector<T>(From.Origin);
		AxisX = From.AxisX;
		AxisY = From.AxisY;
		AxisZ = From.AxisZ;
		Extent = From.Extent;
	}

	void Reset()
	{
		Origin = UE::Math::TVector<T>::ZeroVector;
		AxisX = UE::Math::TVector<float>::ZeroVector;
		AxisY = UE::Math::TVector<float>::ZeroVector;
		AxisZ = UE::Math::TVector<float>::ZeroVector;
		Extent = UE::Math::TVector<float>::ZeroVector;
	}

	UE::Math::TVector<float> GetDirection() const
	{
		return AxisZ;
	}

	UE::Math::TMatrix<T> GetCardToLocal() const
	{
		return UE::Math::TMatrix<T>(
			UE::Math::TVector<T>(AxisX),
			UE::Math::TVector<T>(AxisY),
			UE::Math::TVector<T>(AxisZ),
			Origin);
	}

	inline UE::Math::TVector<float> RotateCardToLocal(UE::Math::TVector<float> Vector3) const
	{
		return Vector3.X * AxisX + Vector3.Y * AxisY + Vector3.Z * AxisZ;
	}

	inline UE::Math::TVector<float> RotateLocalToCard(UE::Math::TVector<float> Vector3) const
	{
		return UE::Math::TVector<float>(Vector3 | AxisX, Vector3 | AxisY, Vector3 | AxisZ);
	}

	inline UE::Math::TVector<float> TransformLocalToCard(UE::Math::TVector<T> LocalPosition) const
	{
		const UE::Math::TVector<float> Offset(LocalPosition - Origin);
		return UE::Math::TVector<float>(Offset | AxisX, Offset | AxisY, Offset | AxisZ);
	}

	inline UE::Math::TVector<T> TransformCardToLocal(UE::Math::TVector<float> CardPosition) const
	{
		return Origin + UE::Math::TVector<T>(CardPosition.X * AxisX + CardPosition.Y * AxisY + CardPosition.Z * AxisZ);
	}

	float ComputeSquaredDistanceToPoint(UE::Math::TVector<T> WorldPosition) const
	{
		const UE::Math::TVector<float> CardPositon = TransformLocalToCard(WorldPosition);
		return ::ComputeSquaredDistanceFromBoxToPoint(-Extent, Extent, CardPositon);
	}

	template<typename TT UE_REQUIRES(sizeof(TT) >= sizeof(T))>
	TLumenCardOBB<TT> Transform(UE::Math::TMatrix<TT> LocalToWorld, bool* bAxisXFlippedPtr = nullptr) const
	{
		TLumenCardOBB<TT> WorldOBB;
		WorldOBB.Origin = LocalToWorld.TransformPosition(UE::Math::TVector<TT>(Origin));

		const UE::Math::TVector<TT> ScaledXAxis(LocalToWorld.TransformVector(UE::Math::TVector<TT>(AxisX)));
		const UE::Math::TVector<TT> ScaledYAxis(LocalToWorld.TransformVector(UE::Math::TVector<TT>(AxisY)));
		const UE::Math::TVector<TT> ScaledZAxis(LocalToWorld.TransformVector(UE::Math::TVector<TT>(AxisZ)));
		const TT XAxisLength = ScaledXAxis.Size();
		const TT YAxisLength = ScaledYAxis.Size();
		const TT ZAxisLength = ScaledZAxis.Size();

		// #lumen_todo: fix axisX flip cascading into entire card code
		WorldOBB.AxisY = FVector3f(ScaledYAxis / FMath::Max(YAxisLength, TT(UE_DELTA)));
		WorldOBB.AxisZ = FVector3f(ScaledZAxis / FMath::Max(ZAxisLength, TT(UE_DELTA)));
		WorldOBB.AxisX = FVector3f::CrossProduct(WorldOBB.AxisZ, WorldOBB.AxisY);
		FVector3f::CreateOrthonormalBasis(WorldOBB.AxisX, WorldOBB.AxisY, WorldOBB.AxisZ);

		if (bAxisXFlippedPtr)
		{
			*bAxisXFlippedPtr = FVector3f::DotProduct(FVector3f(ScaledXAxis), WorldOBB.AxisX) < 0.0f;
		}

		WorldOBB.Extent = Extent * UE::Math::TVector<float>(XAxisLength, YAxisLength, ZAxisLength);
		WorldOBB.Extent.Z = FMath::Max(WorldOBB.Extent.Z, 1.0f);

		return WorldOBB;
	}

	UE::Math::TBox<T> GetBox() const
	{
		UE::Math::TVector<T> BoxMin(AxisX.GetAbs() * -Extent.X + AxisY.GetAbs() * -Extent.Y + AxisZ.GetAbs() * -Extent.Z);
		UE::Math::TVector<T> BoxMax(AxisX.GetAbs() * +Extent.X + AxisY.GetAbs() * +Extent.Y + AxisZ.GetAbs() * +Extent.Z);
		return UE::Math::TBox<T>(BoxMin + Origin, BoxMax + Origin);
	}

	bool ContainsNaN() const
	{
		return Origin.ContainsNaN() || AxisX.ContainsNaN() || AxisY.ContainsNaN() || AxisZ.ContainsNaN() || Extent.ContainsNaN();
	}

	friend FArchive& operator<<(FArchive& Ar, TLumenCardOBB<T>& Data)
	{
		Ar << Data.AxisX;
		Ar << Data.AxisY;
		Ar << Data.AxisZ;
		Ar << Data.Origin;
		Ar << Data.Extent;
		return Ar;
	}
};

using FLumenCardOBBf = TLumenCardOBB<float>;
using FLumenCardOBBd = TLumenCardOBB<double>;

class FLumenCardBuildData
{
public:
	FLumenCardOBBf OBB;
	uint8 AxisAlignedDirectionIndex;
	ELumenCardDilationMode DilationMode = ELumenCardDilationMode::Disabled;

	bool ContainsNaN() const
	{
		return OBB.ContainsNaN();
	}

	friend FArchive& operator<<(FArchive& Ar, FLumenCardBuildData& Data)
	{
		// Note: this is derived data, no need for versioning (bump the DDC guid)
		Ar << Data.OBB;
		Ar << Data.AxisAlignedDirectionIndex;
		return Ar;
	}
};

#if WITH_EDITORONLY_DATA
/** Filled by the editor card build when r.MeshCardRepresentation.Debug is set, for the Lumen card generation visualization. */
class FLumenCardBuildDebugData
{
public:
	enum class ESurfelType : uint8
	{
		Valid,
		Invalid,

		Idle,
		Cluster,
		Used
	};

	struct FRay
	{
		FVector3f RayStart;
		FVector3f RayEnd;
		bool bHit;
	};

	struct FSurfel
	{
		FVector3f Position;
		FVector3f Normal;
		float Coverage = 0.0f;
		float Visibility = 1.0f;
		int32 SourceSurfelIndex = -1;
		ESurfelType Type;
	};

	struct FSurfelCluster
	{
		TArray<FSurfel> Surfels;
		TArray<FRay> Rays;
	};

	TArray<FSurfel> Surfels;
	TArray<FRay> SurfelRays;
	TArray<FSurfelCluster> Clusters;
	int32 NumSurfels = 0;

	void Init()
	{
		Surfels.Reset();
		SurfelRays.Reset();
		Clusters.Reset();
		NumSurfels = 0;
	}
};
#endif // WITH_EDITORONLY_DATA

class FMeshCardsBuildData
{
public:
	FBox Bounds = FBox(ForceInit);
	bool bMostlyTwoSided = false;
	TArray<FLumenCardBuildData> CardBuildData;

#if WITH_EDITORONLY_DATA
	// Temporary debug visualization data, don't serialize
	FLumenCardBuildDebugData DebugData;
#endif

	bool ContainsNaN() const
	{
		return Bounds.ContainsNaN() || CardBuildData.ContainsByPredicate([](const FLumenCardBuildData& Data) { return Data.ContainsNaN(); });
	}

	UE_API void FitToNewBounds(const FBox& NewBounds);

	friend FArchive& operator<<(FArchive& Ar, FMeshCardsBuildData& Data)
	{
		// Note: this is derived data, no need for versioning (bump the DDC guid)
		Ar << Data.Bounds;
		Ar << Data.bMostlyTwoSided;
		Ar << Data.CardBuildData;
		return Ar;
	}
};

// Unique id per card representation data instance.
class FCardRepresentationDataId
{
public:
	uint32 Value = 0;

	bool IsValid() const
	{
		return Value != 0;
	}

	bool operator==(FCardRepresentationDataId B) const
	{
		return Value == B.Value;
	}

	friend uint32 GetTypeHash(FCardRepresentationDataId DataId)
	{
		return GetTypeHash(DataId.Value);
	}
};

/** Card representation payload and output of the mesh build process. */
class FCardRepresentationData : public FDeferredCleanupInterface
{
public:

	FMeshCardsBuildData MeshCardsBuildData;

	FCardRepresentationDataId CardRepresentationDataId;

	FCardRepresentationData()
	{
		// 0 means invalid id.
		static std::atomic<uint32> NextCardRepresentationId { 1 };
		CardRepresentationDataId.Value = NextCardRepresentationId++;
	}

	void GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize) const
	{
		CumulativeResourceSize.AddDedicatedSystemMemoryBytes(sizeof(*this));
	}

	SIZE_T GetResourceSizeBytes() const
	{
		FResourceSizeEx ResSize;
		GetResourceSizeEx(ResSize);
		return ResSize.GetTotalMemoryBytes();
	}

	bool ContainsNaN() const
	{
		return MeshCardsBuildData.ContainsNaN();
	}

	friend FArchive& operator<<(FArchive& Ar, FCardRepresentationData& Data)
	{
		// Note: this is derived data, no need for versioning (bump the DDC guid)
		Ar << Data.MeshCardsBuildData;
		return Ar;
	}
};

#undef UE_API
