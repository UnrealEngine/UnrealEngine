// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Misc/ScopeRWLock.h"
#include "PrimitiveSceneInfo.h"
#include "PrimitiveComponentId.h"
#include "Components/ComponentInterfaces.h"

#define UE_API RENDERER_API

#if !UE_BUILD_SHIPPING // TODO: Decide whether or not the struct should be entirely stripped out of shipping

class UMaterialInterface;
class FScene;
class FViewInfo;
class FViewCommands;

DECLARE_MULTICAST_DELEGATE(FOnUpdateViewDebugInfo);

/**
 * A collection of debug data associated with the current on screen view.
 */
struct FViewDebugInfo
{
	friend class FDrawPrimitiveDebuggerModule;

private:

	static UE_API FViewDebugInfo Instance;

	FViewDebugInfo();
	
public:

	/**
	 * Gets a reference to the view debug information that is used by the renderer.
	 * @returns The debug information that is used by the renderer.
	 */
	static inline FViewDebugInfo& Get()
	{
		return Instance;
	}

	/**
	 * Data collected about a single primitive being drawn to the screen.
	 */
	struct FPrimitiveInfo
	{
		TWeakObjectPtr<UObject> Owner;
		FPrimitiveComponentId ComponentId;
		IPrimitiveComponent* ComponentInterface;
		TWeakObjectPtr<UObject> ComponentUObject;
		FPrimitiveSceneInfo* PrimitiveSceneInfo;
		FString Name;
		FPrimitiveStats Stats;
		TArray<TWeakObjectPtr<UMaterialInterface>> Materials;
		TWeakObjectPtr<UMaterialInterface> OverlayMaterial;
		int32 LODAtLastCapture;
		// Captured with LODAtLastCapture, from the same view: the inputs of the static mesh LOD selection (screen size, threshold scale,
		// asset thresholds, the MinLOD clamp the proxy applies, forced LOD as 1-based ForcedLodModel or r.ForceLOD, 0 = none), bounds radius
		// and distance, the proxy instance count (before per-instance LOD and GPU culling) and the height of the render rect (dynamic resolution applied)
		float ScreenSizeAtLastCapture = 0.0f;
		float LODScaleAtLastCapture = 1.0f;
		float BoundsRadius = 0.0f;
		float ViewDistance = 0.0f;
		int32 NumInstances = 1;
		int32 ViewHeightAtLastCapture = 0;
		int32 MinLOD = 0;
		int32 ForcedLOD = 0;
		TArray<float, TInlineAllocator<8>> LODScreenSizes;		// MAX_STATIC_MESH_LODS
		FName ResourceName;		// the mesh asset, as the material draw events name it

		bool operator<(const FPrimitiveInfo& Other) const
		{
			// Sort by name to group similar assets together, then by exact primitives so we can ignore duplicates
			const int32 NameCompare = Name.Compare(Other.Name);
			if (NameCompare != 0)
			{
				return NameCompare < 0;
			}

			return PrimitiveSceneInfo < Other.PrimitiveSceneInfo;
		}

		bool IsPrimitiveValid() const
		{
			bool bValid = true;
			bValid &= Owner.IsValid();
			bValid &= ComponentInterface != nullptr;
			if (bValid)
			{
				bValid &= ComponentUObject.IsValid();
				if (bValid)
				{
					bValid &= !ComponentInterface->IsUnreachable();
				}
			}
			return bValid;
		}

		inline bool HasLODs() const
		{
			return !Stats.LODStats.IsEmpty();
		}

		inline bool IsLODIndexValid(int32 LOD) const
		{
			return LOD >= 0 && LOD < Stats.LODStats.Num();
		}

		UE_API int32 ComputeCurrentLODIndex(int32 PlayerIndex = 0, int32 ViewIndex = 0) const;

		inline FPrimitiveLODStats* GetCurrentLOD(int32 PlayerIndex = 0, int32 ViewIndex = 0)
		{
			int32 LOD = ComputeCurrentLODIndex(PlayerIndex, ViewIndex);
			if (!IsLODIndexValid(LOD)) LOD = LODAtLastCapture;
			return IsLODIndexValid(LOD) ? &Stats.LODStats[LOD] : nullptr;
		}

		inline const FPrimitiveLODStats* GetCurrentLOD(int32 PlayerIndex = 0, int32 ViewIndex = 0) const
		{
			int32 LOD = ComputeCurrentLODIndex(PlayerIndex, ViewIndex);
			if (!IsLODIndexValid(LOD)) LOD = LODAtLastCapture;
			return IsLODIndexValid(LOD) ? &Stats.LODStats[LOD] : nullptr;
		}

		inline FPrimitiveLODStats* GetLOD(int32 LOD)
		{
			return IsLODIndexValid(LOD) ? &Stats.LODStats[LOD] : nullptr;
		}

		inline const FPrimitiveLODStats* GetLOD(int32 LOD) const
		{
			return IsLODIndexValid(LOD) ? &Stats.LODStats[LOD] : nullptr;
		}

		inline UMaterialInterface* GetMaterial(uint16 Index) const
		{
			return Index < Materials.Num() ? Materials[Index].Get() : nullptr;
		}

		inline int32 GetNumLODs() const
		{
			return Stats.LODStats.Num();
		}

		UE_API FString GetOwnerName() const;

		inline FVector GetPrimitiveLocation() const
		{
			return ComponentInterface->GetTransform().GetLocation();
		}
	};

private:

	bool bHasEverUpdated;
	bool bIsOutdated;
	bool bShouldUpdate;
	bool bShouldCaptureSingleFrame;
	bool bShouldClearCapturedData;

	FOnUpdateViewDebugInfo OnUpdate;

	mutable FRWLock Lock;
	
	TMap<FPrimitiveComponentId, FPrimitiveInfo> Primitives;

	void ProcessPrimitive(FPrimitiveSceneInfo* PrimitiveSceneInfo, const FViewInfo& View, FScene* Scene, IPrimitiveComponent* DebugComponent);

	UE_API void CaptureNextFrame();

	UE_API void EnableLiveCapture();

	UE_API void DisableLiveCapture();
	
	UE_API void ClearCaptureData();

public:
	void ProcessPrimitives(FScene* Scene, const FViewInfo& View, const FViewCommands& ViewCommands);

	/**
	 * Writes the draw call count of all currently tracked primitives to a csv file.
	 * The file will be stored in /Saved/Profiling/Primitives/...
	 */
	void DumpDrawCallsToCSV();

	/**
	 * Writes detailed information about all currently tracked primitives to a csv file.
	 * The file will be stored in /Saved/Profiling/Primitives/...
	 */
	UE_API void DumpToCSV() const;

	/**
	 * Same, with the file named PrimitivesDetailed-<FileTag>.csv (date and time when FileTag is empty) and, if bLogRows, every row echoed to
	 * the log (DumpDetailedPrimitives <suffix> -log).
	 */
	void DumpToCSV(const FString& FileTag, bool bLogRows) const;

	/**
	 * Performs an operation for each primitive currently tracked.
	 * @param Action The action to perform for each primitive.
	 */
	template <typename CallableT>
	void ForEachPrimitive(CallableT Action) const
	{
		const FPrimitiveSceneInfo* LastPrimitiveSceneInfo = nullptr;
		FRWScopeLock ScopeLock(Lock, SLT_ReadOnly);
		for (const auto& [PrimitiveId, Primitive] : Primitives)
		{
			if (Primitive.PrimitiveSceneInfo != LastPrimitiveSceneInfo)
			{
				Invoke(Action, Primitive);
				LastPrimitiveSceneInfo = Primitive.PrimitiveSceneInfo;
			}
		}
	}

	/**
	 * Checks if this debug information has ever been updated.
	 * @returns True if the information has been updated at least once.
	 */
	UE_API bool HasEverUpdated() const;

	/**
	 * Checks if current information is from an older frame.
	 * @returns True if the data in this object is outdated.
	 */
	bool IsOutOfDate() const;

	template <typename UserClass>
	FDelegateHandle AddUpdateHandler(UserClass* UserObject, void (UserClass::*Func)())
	{
		return OnUpdate.AddRaw(UserObject, Func);
	}

	FDelegateHandle AddUpdateHandler(void (*Func)())
	{
		return OnUpdate.AddStatic(Func);
	}

	void RemoveUpdateHandler(const FDelegateHandle& Handle)
	{
		OnUpdate.Remove(Handle);
	}
};
#endif

#undef UE_API
