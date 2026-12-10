// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "LightSceneInfo.h"
#include "PrimitiveSceneInfo.h"
#include "SceneExtensions.h"
#include "ScenePrivate.h"
#include "Shadows/LocalLightGrid.h"

namespace UE::Shadow
{

/** The shadows a primitive casts. */
enum class ECasterShadows : uint8
{
	None = 0,
	Dynamic = 1 << 0,
	Static = 1 << 1,

	/** Included by lights that cast shadows from cinematic objects only. */
	Cinematic = 1 << 2,
};
ENUM_CLASS_FLAGS(ECasterShadows);

/** How a primitive is drawn into shadow depth. */
enum class ECasterMeshPath : uint8
{
	/** Some vertex factories may lack GPU Scene support: the path is chosen per mesh batch. */
	PerMeshBatch,

	GPUScene,
	Nanite,
	Num,
};

/** The shadow properties of a primitive. */
struct FCasterTraits
{
	ECasterShadows Shadows = ECasterShadows::None;
	ECasterMeshPath MeshPath = ECasterMeshPath::PerMeshBatch;
	uint8 bHasStaticLighting : 1 = 0;

	/** The mesh shape changes often, so its changes do not invalidate cached shadow maps. */
	uint8 bOftenMoving : 1 = 0;

	/** Casts only its own per-object shadow. */
	uint8 bSelfShadowOnly : 1 = 0;

	bool CastsAny(ECasterShadows InShadows) const
	{
		return EnumHasAnyFlags(Shadows, InShadows);
	}
};

struct FCasterRef
{
	SceneData::FPrimitiveId Primitive;
	FCasterTraits Traits;
	uint8 LightingChannelMask = 0;
};

/** Passes casters with all RequiredShadows, an accepted mesh path, and a lighting channel in LightingChannelMask. */
struct FCasterFilter
{
	static constexpr uint8 GetMeshPathBit(ECasterMeshPath MeshPath)
	{
		return uint8(1u << uint32(MeshPath));
	}

	static constexpr uint8 AllMeshPaths = (1u << uint32(ECasterMeshPath::Num)) - 1u;

	static constexpr uint8 AllMeshPathsExcept(ECasterMeshPath MeshPath)
	{
		return uint8(AllMeshPaths & ~GetMeshPathBit(MeshPath));
	}

	ECasterShadows RequiredShadows = ECasterShadows::None;

	/** GetMeshPathBit of every accepted mesh path. */
	uint8 MeshPathMask = AllMeshPaths;

	uint8 LightingChannelMask = 0xFF;

	bool Passes(const FCasterRef& Caster) const
	{
		return EnumHasAllFlags(Caster.Traits.Shadows, RequiredShadows) && (GetMeshPathBit(Caster.Traits.MeshPath) & MeshPathMask) != 0
			&& (Caster.LightingChannelMask & LightingChannelMask) != 0;
	}
};

/**
 * Whether a local light and a primitive are spatially related: the primitive box overlaps the box of the light sphere (inclusive)
 * and the bounding spheres intersect.
 */
inline bool IntersectLightSphere(const FSphere& Light, const FCompactBoxSphereBounds& Caster)
{
	const FVector Delta = (Light.Center - Caster.Origin).GetAbs();
	if (Delta.X > double(Caster.BoxExtent.X) + Light.W || Delta.Y > double(Caster.BoxExtent.Y) + Light.W || Delta.Z > double(Caster.BoxExtent.Z) + Light.W)
	{
		return false;
	}

	return Delta.SizeSquared() <= FMath::Square(Light.W + double(Caster.SphereRadius));
}

/** How the primitive casts shadows for the light. */
enum class EPairCasting : uint8
{
	None,

	/** Casts a dynamic shadow. */
	Dynamic,

	/** Casts a dynamic shadow; the primitive also has the light's shadowing in its precomputed shadow map. */
	DynamicWithPrecomputedShadow,
};

/** The per-object shadows a shadow-casting pair requests. */
enum class EPairObjectShadows : uint8
{
	None = 0,
	Translucent = 1 << 0,
	Inset = 1 << 1,
};
ENUM_CLASS_FLAGS(EPairObjectShadows);

/** Facts about a pair that the scene tracks while the pair exists. */
enum class EPairStatus : uint8
{
	None = 0,

	/** The primitive casts a baked shadow from this light that has not been built yet. Never set in Shipping and Test. */
	UnbuiltShadow = 1 << 0,

	/** The light lights the primitive as a mobile dynamic local light. */
	MobileDynamicLocalLight = 1 << 1,
};
ENUM_CLASS_FLAGS(EPairStatus);

/** What a light-primitive pair does, decided when the pair is made. ObjectShadows is None when Casting is None. */
struct FPairDecision
{
	EPairCasting Casting : 2 = EPairCasting::None;
	EPairObjectShadows ObjectShadows : 2 = EPairObjectShadows::None;
	EPairStatus Status : 2 = EPairStatus::None;

	bool CastsShadow() const
	{
		return Casting != EPairCasting::None;
	}

	bool operator==(const FPairDecision& Other) const = default;
};

/** A contiguous range of a light's pairs. */
enum class EPairSet : uint8
{
	/** Shadow casters that are not often moving. */
	StaticCasters,

	/** Shadow casters that are often moving. */
	MovableCasters,

	/** Shadow casters that may get a per-object shadow: translucent or inset shadow, or outside the static shadowing of a light that has it. */
	ObjectShadowCasters,

	/** Every pair, including pairs without a shadow. */
	All,
};

/** One stored light-primitive pair. */
struct FLightPrimitivePair
{
	SceneData::FPrimitiveId Primitive;
	FPairDecision Decision;

	/** The primitive's traits when the pair was made. */
	FCasterTraits Caster;

	/** Position of the pair's handle in the primitive's handle list. */
	int32 HandleIndex = INDEX_NONE;
};

FCasterTraits MakeCasterTraits(const FPrimitiveSceneProxy& Proxy);

/** The pair rule: whether the light and the primitive interact, and if so their decision. Does not test bounds, lighting channels or cinematic-only. */
bool EvaluatePair(const FScene& Scene, const FLightSceneInfo& Light, const FPrimitiveSceneInfo& Primitive, FPairDecision& OutDecision);

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
/** No-op unless r.Shadow.LightPrimitivePairs.Audit is set; then audits the scene's light-primitive pairs and logs the result. */
void AuditLightPrimitivePairs(const FScene& Scene);
#endif

/**
 * The scene's light-primitive pairs. A moved primitive finds its candidate lights in an octree of the local lights;
 * a moved local light finds its candidate primitives in the scene's primitive octree.
 *
 * A pair is made when its light or primitive is added, or when a moved light or primitive reaches the other. It keeps its decision until its
 * light or primitive is removed, or a moved local light no longer reaches the primitive; update a primitive to re-decide its pairs.
 * Each pair keeps the unbuilt interaction counters, the primitive's mobile dynamic local light count and the light's cached shadow maps
 * up to date as it is made and removed.
 *
 * Modifications must not overlap each other or any query; queries are const and may run concurrently.
 */
class FLightPrimitivePairSceneExtension : public ISceneExtension
{
	DECLARE_SCENE_EXTENSION(RENDERER_API, FLightPrimitivePairSceneExtension);
public:
	explicit FLightPrimitivePairSceneExtension(FScene& InScene);
	virtual ~FLightPrimitivePairSceneExtension();

	/** The primitive must have a non-zero lighting channel mask and must not already be added. */
	void AddPrimitive(FPrimitiveSceneInfo& Primitive);

	/**
	 * The primitive must be added. Moves it to its current bounds and re-decides its pairs:
	 * an unchanged decision keeps its pair, a changed or lost one removes it, a new one adds a pair.
	 */
	void UpdatePrimitive(FPrimitiveSceneInfo& Primitive);

	/** No-op when the primitive was not added. */
	void RemovePrimitive(FPrimitiveSceneInfo& Primitive);

	/** Invalidates the cached shadow maps of every light the primitive casts a shadow for, unless the primitive is often moving. */
	void InvalidatePrimitive(const FPrimitiveSceneInfo& Primitive);

	/** A light without shadows, static lighting or mobile dynamic local lighting gets no pairs. */
	void AddLight(FLightSceneInfo& Light);

	/** Local lights only. Pass bTransformChanged = false when only the radius changed. Pairs the light still reaches keep their decision. */
	void UpdateLightTransform(FLightSceneInfo& Light, bool bTransformChanged);

	void RemoveLight(FLightSceneInfo& Light);

	void ApplyWorldOffset(const FVector& Offset);

	/** Empty for a light without pairs. The view is invalidated by the next modification. */
	TConstArrayView<FLightPrimitivePair> GetPairs(SceneData::FLightId Light, EPairSet Set) const;

	bool HasLight(SceneData::FLightId Light) const
	{
		return Lights.IsValidIndex(Light.GetIndex());
	}

	bool HasPrimitive(SceneData::FPrimitiveId Primitive) const
	{
		const int32 Index = Primitive.GetIndex();
		return Members.IsValidIndex(Index) && Members[Index];
	}

	/** The bounds the local light's pairs were last found with; null for a directional light or a light without pairs. */
	const FSphere* FindLocalLightBounds(SceneData::FLightId Light) const;

	/**
	 * Calls Function for every light the primitive is paired with; none before the primitive is added. A Nanite primitive on a platform
	 * that skips Nanite pairs has none stored and is evaluated against the pair rule instead.
	 */
	void ForEachInteractingLight(const FPrimitiveSceneInfo& Primitive, TFunctionRef<void(const FLightSceneInfo&)> Function) const;

	/** Whether a primitive gaining its first or losing its last mobile dynamic local light requests a static mesh update. */
	bool ShouldRequestStaticMeshUpdates() const;

	SIZE_T GetAllocatedSize() const;

	/** Records this scene's pair storage as its share of the process-wide light interaction memory stat while stats are collected. */
	void RecordMemoryStats();

#if !(UE_BUILD_SHIPPING || UE_BUILD_TEST)
	struct FAuditResult
	{
		/** Local light array, pair list and handle inconsistencies. */
		int32 NumStructureErrors = 0;

		/** Unbuilt and mobile dynamic local light counters that differ from the stored pairs. */
		int32 NumCounterErrors = 0;

		/** Pairs the rule makes now that are not stored. Local light pairs are checked only while the platform needs them; skipped Nanite casters are excluded. */
		int32 NumMissingPairs = 0;

		/** Stored pairs the rule would now reject or decide differently. Expected after a light move or a proxy state change; not an error. */
		int32 NumOutdatedPairs = 0;

		int32 NumPairs = 0;
		FString FirstError;

		bool HasErrors() const
		{
			return NumStructureErrors + NumCounterErrors + NumMissingPairs > 0;
		}
	};

	/** Checks the stored pairs, lists and counters against each other and against the pair rule evaluated over the whole scene. */
	FAuditResult Audit() const;
#endif

private:
	/** The spans of a light's pair list, in list order, so that every EPairSet is contiguous. */
	enum class EPairSpan : uint8
	{
		StaticCaster,
		StaticObjectShadowCaster,
		MovableObjectShadowCaster,
		MovableCaster,

		NoShadow,

		Num,
	};

	/** The primitives a moving local light can reach while its sphere stays inside its query box. */
	struct FCandidateList
	{
		/** The members the primitive octree finds in the query box, plus primitives added to or moved into it since; each primitive once. */
		TArray<SceneData::FPrimitiveId> Primitives;

		/** By persistent primitive index: the primitive is in Primitives. */
		TBitArray<> Listed;

		int32 NumAtBuild = 0;

		/** No-op when the primitive is listed. */
		void Add(SceneData::FPrimitiveId Primitive);
	};

	struct FLightState
	{
		FLightSceneInfo* LightSceneInfo = nullptr;
		bool bDirectional = false;
		FCasterFilter Filter;
		TArray<FLightPrimitivePair> Pairs;

		/** End of each span in Pairs. */
		int32 SpanEnds[int32(EPairSpan::Num)] = {};

		/** Set once a local light has moved. */
		TOptional<FCandidateList> Candidates;

		int32 GetSpanBegin(EPairSpan Span) const
		{
			return Span == EPairSpan(0) ? 0 : SpanEnds[int32(Span) - 1];
		}
	};

	/** Where one of a primitive's pairs is stored. */
	struct FPairHandle
	{
		static constexpr int32 MaxPairsPerLight = 1 << 26;

		/** The index in the light is set when the pair is placed. */
		FPairHandle(int32 InLightIndex, FPairDecision Decision);

		/** Equals the pair's decision. */
		FPairDecision GetDecision() const;

		int32 LightIndex;
		uint32 IndexInLight : 26;
		uint32 PackedDecision : 6;
	};

	static FCasterRef MakeCasterRef(const FPrimitiveSceneInfo& Primitive);

	/**
	 * Lists Primitive in the candidate list of every local light whose query box intersects Bounds,
	 * and calls Function(Light state) for every local light that is spatially related to Bounds.
	 */
	template <typename FunctionType>
	void ForEachLocalLight(SceneData::FPrimitiveId Primitive, const FCompactBoxSphereBounds& Bounds, FunctionType&& Function);

	/**
	 * Calls Function(Primitive, Caster, Bounds) for every added primitive that passes the light's filter and is spatially related to LightBounds,
	 * using the primitive bounds of the scene's primitive octree.
	 */
	template <typename FunctionType>
	void ForEachCaster(const FLightState& State, const FSphere& LightBounds, FunctionType&& Function) const;

	/** As ForEachCaster, walking the light's candidate list instead of the primitive octree. The light has a candidate list. */
	template <typename FunctionType>
	void ForEachCandidate(const FLightState& State, const FSphere& LightBounds, FunctionType&& Function) const;

	/** Replaces the light's candidate list with the members whose primitive octree bounds intersect QueryBox. */
	void BuildCandidates(FLightState& State, const FBox& QueryBox);

	/** Removes every light's candidate list. No-op when no light has one. */
	void DropCandidateLists();

	/** Tests the light's filter and AffectsBounds, then evaluates the pair rule. */
	bool TestPair(const FLightState& State, const FPrimitiveSceneInfo& Primitive, const FCasterRef& Caster, const FCompactBoxSphereBounds& Bounds, FPairDecision& OutDecision) const;

	bool ShouldSkipPairs(const FCasterRef& Caster) const;
	EPairSpan GetSpan(const FLightState& State, const FCasterTraits& Caster, FPairDecision Decision) const;

	/** Index in the light's list of the pair with the primitive, or INDEX_NONE. */
	int32 FindPair(int32 LightIndex, SceneData::FPrimitiveId Primitive) const;

	void TryAddPair(FLightState& State, FPrimitiveSceneInfo& Primitive, const FCasterRef& Caster, const FCompactBoxSphereBounds& Bounds);
	void AddPair(FLightState& State, FPrimitiveSceneInfo& Primitive, const FCasterRef& Caster, FPairDecision Decision);
	void RemovePair(FLightState& State, int32 Index);
	void RemovePrimitivePairs(SceneData::FPrimitiveId Primitive);

	/** Writes the pair at Index of the light's list and points the pair's handle at it. */
	void PlacePair(FLightState& State, int32 Index, const FLightPrimitivePair& Pair);

	void AddUnbuiltInteractions(FLightState& State, FPrimitiveSceneInfo& Primitive, int32 Delta);
	void AddMobileDynamicLocalLights(FPrimitiveSceneInfo& Primitive, int32 Delta);
	void InvalidateCachedShadowMaps(const FLightState& State);

	TSparseArray<FLightState> Lights;

	/** The local lights with pairs. A light's query box contains every primitive of its candidate list. */
	FLocalLightGrid LocalLights;

	/** By persistent primitive index: the primitive is added. */
	TBitArray<> Members;

	/** By persistent primitive index: the caster of each member. */
	TArray<FCasterRef> Casters;

	/** By persistent primitive index: the bounds of each member. */
	TArray<FCompactBoxSphereBounds> MemberBounds;

	/** Some light has a candidate list. */
	bool bHasCandidateLists = false;

	/** A primitive pairs with directional lights in this order. */
	TArray<SceneData::FLightId> DirectionalLights;

	/** By persistent primitive index. */
	TArray<TArray<FPairHandle>> PrimitivePairs;

#if STATS
	/** This scene's share of the light interaction memory stat. */
	SIZE_T ReportedMemorySize = 0;
#endif
};

}
