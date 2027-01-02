// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Materials/MaterialInstanceParameterUpdate.h"

#if WITH_EDITOR

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "CoreGlobals.h"
#include "Cooker/CookDependency.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialEditorBuildData.h"
#include "Materials/MaterialExpressionCollectionParameter.h"
#include "Materials/MaterialExpressionDoubleVectorParameter.h"
#include "Materials/MaterialExpressionFontSampleParameter.h"
#include "Materials/MaterialExpressionMaterialAttributeLayers.h"
#include "Materials/MaterialExpressionMaterialCacheFieldParameter.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionRuntimeVirtualTextureSampleParameter.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionSparseVolumeTextureSample.h"
#include "Materials/MaterialExpressionStaticBoolParameter.h"
#include "Materials/MaterialExpressionStaticComponentMaskParameter.h"
#include "Materials/MaterialExpressionSubstrate.h"
#include "Materials/MaterialExpressionTextureCollectionParameter.h"
#include "Materials/MaterialExpressionTextureSampleParameter.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialFunctionInterface.h"
#include "Materials/MaterialFunctionInterfaceUtils.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInterfaceEditorOnlyData.h"
#include "Misc/App.h"
#include "Misc/Optional.h"
#include "Misc/PackageAccessTracking.h"
#include "StaticParameterSet.h"
#include "Templates/SharedPointer.h"
#include "UObject/ObjectKey.h"
#include "UObject/UObjectGlobals.h"
#include <atomic>

static bool GMICParameterLookupCache = false;
static FAutoConsoleVariableRef CVarMICParameterLookupCache(
	TEXT("cook.MICParameterLookupCache"),
	GMICParameterLookupCache,
	TEXT("UMaterialInstance::UpdateParameters: hash the parent's cached parameter GUIDs for large parameter sets and, in the cook commandlet, ")
	TEXT("memoize the by-name expression search per base material and parameter type. Same results as the uncached search.\n"),
	ECVF_Default);

static int32 GMICParameterLookupCacheMinWork = 1024;
static FAutoConsoleVariableRef CVarMICParameterLookupCacheMinWork(
	TEXT("cook.MICParameterLookupCache.MinWork"),
	GMICParameterLookupCacheMinWork,
	TEXT("With cook.MICParameterLookupCache enabled, the minimum NumParameters * NumCachedParams product for which UMaterialInstance::UpdateParameters builds the cached parameter GUID hash index instead of using the linear scan.\n"),
	ECVF_Default);

namespace UE::MaterialBuild::ParameterUpdate
{

/** Parameter name -> ExpressionGUID of the expression that TParameterByNameResolver::Traverse matches for that name. */
using FParameterGuidsByName = TMap<FName, FGuid>;

/**
 * Memoized answers of TParameterByNameResolver, by base material and parameter type. Entries are read and written on the game
 * thread only. An entry is only added once every object its traversal visited has finished loading; after that the graph changes
 * only through editor operations, which broadcast the delegates below and drop the whole cache. Entries are keyed weakly and
 * pruned after GC.
 */
class FParameterLookupCache
{
public:
	struct FKey
	{
		FObjectKey Material;
		const UClass* ExpressionClass = nullptr;

		bool operator==(const FKey& Other) const
		{
			return Material == Other.Material && ExpressionClass == Other.ExpressionClass;
		}

		friend uint32 GetTypeHash(const FKey& Key)
		{
			return HashCombineFast(GetTypeHash(Key.Material), GetTypeHash(Key.ExpressionClass));
		}
	};

	static FParameterLookupCache& Get()
	{
		// Leaked on purpose so the delegate bindings never outlive the cache during static destruction.
		static FParameterLookupCache* Instance = new FParameterLookupCache();
		return *Instance;
	}

	/** Whether by-name lookups may be memoized across instances (cook.MICParameterLookupCache, cook commandlet, game thread only). */
	static bool IsEnabled()
	{
		return GMICParameterLookupCache && IsRunningCookCommandlet() && IsInGameThread();
	}

	/**
	 * Returns the memoized lookup for Key, or null if none is cached. bOutHasLayersExpression reports whether the stored
	 * traversal went through a MaterialAttributeLayers expression (see TParameterByNameResolver::HasActiveLayersOverride).
	 */
	TSharedPtr<const FParameterGuidsByName> Find(const FKey& Key, bool& bOutHasLayersExpression)
	{
		check(IsInGameThread());
		if (bInvalidatePending.exchange(false))
		{
			Entries.Reset();
		}
		const FEntry* Found = Entries.Find(Key);
		bOutHasLayersExpression = Found && Found->bHasLayersExpression;
		return Found ? TSharedPtr<const FParameterGuidsByName>(Found->Guids) : TSharedPtr<const FParameterGuidsByName>();
	}

	void Add(const FKey& Key, const TSharedRef<const FParameterGuidsByName>& Guids, bool bHasLayersExpression)
	{
		check(IsInGameThread());
		Entries.Add(Key, FEntry{ Guids, bHasLayersExpression });
	}

private:
	struct FEntry
	{
		TSharedRef<const FParameterGuidsByName> Guids;
		bool bHasLayersExpression = false;
	};

	FParameterLookupCache()
	{
		FCoreUObjectDelegates::GetPostGarbageCollect().AddRaw(this, &FParameterLookupCache::OnPostGarbageCollect);
		FCoreUObjectDelegates::OnObjectPropertyChanged.AddRaw(this, &FParameterLookupCache::OnObjectPropertyChanged);
		FCoreUObjectDelegates::OnObjectsReplaced.AddRaw(this, &FParameterLookupCache::OnObjectsReplaced);
		FCoreUObjectDelegates::OnPackageReloaded.AddRaw(this, &FParameterLookupCache::OnPackageReloaded);
	}

	static bool AffectsLookup(const UObject* Object)
	{
		return Object && (Object->IsA<UMaterial>() || Object->IsA<UMaterialFunctionInterface>() || Object->IsA<UMaterialExpression>());
	}

	void Invalidate()
	{
		// Resolvers hold shared references, so dropping entries never invalidates a lookup in progress.
		if (IsInGameThread())
		{
			Entries.Reset();
		}
		else
		{
			bInvalidatePending = true;
		}
	}

	void OnPostGarbageCollect()
	{
		for (TMap<FKey, FEntry>::TIterator It = Entries.CreateIterator(); It; ++It)
		{
			if (!It.Key().Material.ResolveObjectPtr())
			{
				It.RemoveCurrent();
			}
		}
	}

	void OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& PropertyChangedEvent)
	{
		if (AffectsLookup(Object))
		{
			Invalidate();
		}
	}

	void OnObjectsReplaced(const FCoreUObjectDelegates::FReplacementObjectMap& ReplacementMap)
	{
		for (const TPair<UObject*, UObject*>& Replacement : ReplacementMap)
		{
			if (AffectsLookup(Replacement.Key))
			{
				Invalidate();
				return;
			}
		}
	}

	void OnPackageReloaded(EPackageReloadPhase Phase, FPackageReloadedEvent* Event)
	{
		Invalidate();
	}

	TMap<FKey, FEntry> Entries;
	std::atomic<bool> bInvalidatePending = false;
};

/**
 * Finds the expression of ExpressionType with the name of an override, for the overrides of one instance. With the lookup cache
 * enabled the expression graph is walked at most once per (base material, expression type) instead of once per unmatched override.
 */
template <typename ParameterType, typename ExpressionType>
class TParameterByNameResolver
{
public:
	explicit TParameterByNameResolver(UMaterial* InBaseMaterial)
		: BaseMaterial(InBaseMaterial)
		, bUseLookupCache(FParameterLookupCache::IsEnabled())
	{
	}

	/** Gives Parameter the guid of the expression with its name. Returns whether there is one. */
	bool UpdateParameter(ParameterType& Parameter)
	{
		if (!bUseLookupCache)
		{
			return Traverse(Parameter);
		}

		if (!Guids.IsValid())
		{
			ResolveGuids();
		}

		if (const FGuid* Guid = Guids->Find(Parameter.ParameterInfo.Name))
		{
			Parameter.ExpressionGUID = *Guid;
			return true;
		}
		return false;
	}

private:
	bool Traverse(ParameterType& Parameter) const
	{
		for (UMaterialExpression* Expression : BaseMaterial->GetPartial<FMaterialBuildData>().GetExpressions())
		{
			// Null entries are expressions whose class is missing.
			if (!Expression)
			{
				continue;
			}
			if (const ExpressionType* ParameterExpression = Cast<ExpressionType>(Expression))
			{
				if (ParameterExpression->ParameterName == Parameter.ParameterInfo.Name)
				{
					Parameter.ExpressionGUID = ParameterExpression->ExpressionGUID;
					return true;
				}
			}
			else if (const UMaterialExpressionMaterialFunctionCall* FunctionCall = Cast<UMaterialExpressionMaterialFunctionCall>(Expression))
			{
				if (FunctionCall->MaterialFunction && UpdateParameterSet<ParameterType, ExpressionType>(*FunctionCall->MaterialFunction, Parameter))
				{
					return true;
				}
			}
			else if (const UMaterialExpressionMaterialAttributeLayers* LayersExpression = Cast<UMaterialExpressionMaterialAttributeLayers>(Expression))
			{
				for (UMaterialFunctionInterface* Layer : LayersExpression->GetLayers())
				{
					if (Layer && UpdateParameterSet<ParameterType, ExpressionType>(*Layer, Parameter))
					{
						return true;
					}
				}

				for (UMaterialFunctionInterface* Blend : LayersExpression->GetBlends())
				{
					if (Blend && UpdateParameterSet<ParameterType, ExpressionType>(*Blend, Parameter))
					{
						return true;
					}
				}
			}
		}
		return false;
	}

	void ResolveGuids()
	{
		// The walk reads base-material inputs; recording them on whichever instance resolves first would depend on
		// load order. The base material declares them.
		UE_COOK_DISABLE_PACKAGE_ACCESS_TRACKING_SCOPED();

		const FParameterLookupCache::FKey Key{ FObjectKey(BaseMaterial), ExpressionType::StaticClass() };
		bool bCachedHasLayersExpression = false;
		TSharedPtr<const FParameterGuidsByName> Cached = FParameterLookupCache::Get().Find(Key, bCachedHasLayersExpression);
		if (Cached.IsValid() && !(bCachedHasLayersExpression && HasActiveLayersOverride()))
		{
			Guids = MoveTemp(Cached);
			return;
		}

		bool bStable = false;
		bool bHasLayersExpression = false;
		TSharedRef<FParameterGuidsByName> Gathered = MakeShared<FParameterGuidsByName>(GatherGuids(bStable, bHasLayersExpression));
		if (bStable && BaseMaterial->HasAnyFlags(RF_WasLoaded))
		{
			FParameterLookupCache::Get().Add(Key, Gathered, bHasLayersExpression);
		}
		Guids = MoveTemp(Gathered);
	}

	/**
	 * Builds the answer Traverse gives for every parameter name at once. The traversal visits the same expression sequence for
	 * every name and returns on the first name match, so keeping the first guid per name is equivalent.
	 * bOutStable is false if the result may differ once pending loads finish or while a layer graph override is active.
	 * bOutHasLayersExpression is true if the walk went through a MaterialAttributeLayers expression.
	 */
	FParameterGuidsByName GatherGuids(bool& bOutStable, bool& bOutHasLayersExpression) const
	{
		FParameterGuidsByName Gathered;
		bOutStable = IsStable(BaseMaterial);
		bOutHasLayersExpression = false;
		for (UMaterialExpression* Expression : BaseMaterial->GetPartial<FMaterialBuildData>().GetExpressions())
		{
			// Skip null entries (missing expression classes), as Traverse does.
			if (!Expression)
			{
				continue;
			}
			bOutStable = bOutStable && IsStable(Expression);
			if (const ExpressionType* ParameterExpression = Cast<ExpressionType>(Expression))
			{
				Gathered.FindOrAdd(ParameterExpression->ParameterName, ParameterExpression->ExpressionGUID);
			}
			else if (const UMaterialExpressionMaterialFunctionCall* FunctionCall = Cast<UMaterialExpressionMaterialFunctionCall>(Expression))
			{
				if (FunctionCall->MaterialFunction)
				{
					GatherFunctionGuids(FunctionCall->MaterialFunction, Gathered, bOutStable);
				}
			}
			else if (const UMaterialExpressionMaterialAttributeLayers* LayersExpression = Cast<UMaterialExpressionMaterialAttributeLayers>(Expression))
			{
				// GetLayers() returns a translator-owned override while a compile is in flight; never memoize that transient state.
				bOutStable = bOutStable && UsesDefaultLayers(LayersExpression);
				bOutHasLayersExpression = true;

				for (UMaterialFunctionInterface* Layer : LayersExpression->GetLayers())
				{
					if (Layer)
					{
						GatherFunctionGuids(Layer, Gathered, bOutStable);
					}
				}

				for (UMaterialFunctionInterface* Blend : LayersExpression->GetBlends())
				{
					if (Blend)
					{
						GatherFunctionGuids(Blend, Gathered, bOutStable);
					}
				}
			}
		}
		return Gathered;
	}

	/** Visits the expressions in the order UpdateParameterSet does, so the memoized guid for a name is the one a traversal would pick. */
	static void GatherFunctionGuids(UMaterialFunctionInterface* MaterialFunction, FParameterGuidsByName& InOutGuids, bool& bInOutStable)
	{
		bInOutStable = bInOutStable && IsStable(MaterialFunction);
		for (UMaterialFunctionInterface* Function : GetDependenciesAndBaseFunction(*MaterialFunction))
		{
			bInOutStable = bInOutStable && IsStable(Function);
			for (const TObjectPtr<UMaterialExpression>& FunctionExpression : Function->GetExpressions())
			{
				if (FunctionExpression)
				{
					bInOutStable = bInOutStable && IsStable(FunctionExpression);
				}
				if (const ExpressionType* ParameterExpression = Cast<ExpressionType>(FunctionExpression))
				{
					// FindOrAdd keeps the first expression seen for a name, which is the one the traversal returns on.
					InOutGuids.FindOrAdd(ParameterExpression->ParameterName, ParameterExpression->ExpressionGUID);
				}
			}
		}
	}

	/**
	 * An object still waiting for Serialize or PostLoad can change what the traversal sees
	 * (UMaterialExpression::PostLoad generates missing parameter guids), so a lookup that visited one is not memoized.
	 */
	static bool IsStable(const UObject* Object)
	{
		return !Object->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad);
	}

	/** False while a translator's layer override is set, in which case GetLayers() and GetBlends() return the override. */
	static bool UsesDefaultLayers(const UMaterialExpressionMaterialAttributeLayers* LayersExpression)
	{
		return static_cast<const void*>(&LayersExpression->GetLayers()) == static_cast<const void*>(&LayersExpression->DefaultLayers.Layers);
	}

	/**
	 * Whether a MaterialAttributeLayers expression of the base material currently returns a layer override. A memoized lookup
	 * describes the default layers, so it must not be served while this is true.
	 */
	bool HasActiveLayersOverride() const
	{
		for (UMaterialExpression* Expression : BaseMaterial->GetPartial<FMaterialBuildData>().GetExpressions())
		{
			const UMaterialExpressionMaterialAttributeLayers* LayersExpression = Cast<UMaterialExpressionMaterialAttributeLayers>(Expression);
			if (LayersExpression && !UsesDefaultLayers(LayersExpression))
			{
				return true;
			}
		}
		return false;
	}

	UMaterial* BaseMaterial;
	TSharedPtr<const FParameterGuidsByName> Guids;
	bool bUseLookupCache;
};

/**
 * Replaces the linear guid scan per override with a hash lookup when the scan would be large. Guids that occur more than once in
 * the cached list (UE-57086) keep the original scan so its name tie-break is unchanged.
 */
class FCachedParameterGuidIndex
{
public:
	/** Returns true if indexing is enabled and pays off for this many overrides scanned against this many cached entries (cook.MICParameterLookupCache.MinWork). */
	static bool IsWorthBuilding(int32 NumParameters, int32 NumCachedParams)
	{
		return GMICParameterLookupCache && int64(NumParameters) * int64(NumCachedParams) >= int64(GMICParameterLookupCacheMinWork);
	}

	explicit FCachedParameterGuidIndex(TConstArrayView<FGuid> CachedParamGuids)
	{
		FirstIndexByGuid.Reserve(CachedParamGuids.Num());
		for (int32 CachedParamIdx = 0; CachedParamIdx < CachedParamGuids.Num(); ++CachedParamIdx)
		{
			if (FirstIndexByGuid.FindOrAdd(CachedParamGuids[CachedParamIdx], CachedParamIdx) != CachedParamIdx)
			{
				DuplicatedGuids.Add(CachedParamGuids[CachedParamIdx]);
			}
		}
	}

	/** Returns false if the guid is duplicated and the caller must scan. Otherwise OutIndex is its only index, or INDEX_NONE. */
	bool TryFindUniqueIndex(const FGuid& Guid, int32& OutIndex) const
	{
		if (DuplicatedGuids.Contains(Guid))
		{
			return false;
		}
		const int32* FoundIndex = FirstIndexByGuid.Find(Guid);
		OutIndex = FoundIndex ? *FoundIndex : INDEX_NONE;
		return true;
	}

private:
	TMap<FGuid, int32> FirstIndexByGuid;
	TSet<FGuid> DuplicatedGuids;
};

/**
 * Matches the overrides of one parameter type to the parameters of BaseMaterial, whose expressions are of ExpressionType.
 * Returns whether any override changed.
 */
template <typename ExpressionType, typename ParameterType>
static bool UpdateOverrides(EMaterialParameterType Type, TArray<ParameterType>& Parameters, UMaterial* BaseMaterial)
{
	// Most instances override few of the types, and listing the parameters of the base material copies them.
	if (Parameters.IsEmpty())
	{
		return false;
	}

	bool bChanged = false;

	TArray<FMaterialParameterInfo> CachedParamInfos;
	TArray<FGuid> CachedParamGuids;
	BaseMaterial->GetAllParameterInfoOfType(Type, CachedParamInfos, CachedParamGuids);
	const int32 NumCachedParams = CachedParamGuids.Num();
	check(NumCachedParams == CachedParamInfos.Num());

	TOptional<FCachedParameterGuidIndex> CachedParamGuidIndex;
	if (FCachedParameterGuidIndex::IsWorthBuilding(Parameters.Num(), NumCachedParams))
	{
		CachedParamGuidIndex.Emplace(CachedParamGuids);
	}
	TParameterByNameResolver<ParameterType, ExpressionType> ByNameResolver(BaseMaterial);

	// Loop through all of the parameters and try to either establish a reference to the
	// expression the parameter represents, or check to see if the parameter's name has changed.
	for (ParameterType& Parameter : Parameters)
	{
		bool bTryToFindByName = true;

		if (Parameter.ExpressionGUID.IsValid())
		{
			int32 CachedParamCandidate = INDEX_NONE;
			if (!CachedParamGuidIndex.IsSet() || !CachedParamGuidIndex->TryFindUniqueIndex(Parameter.ExpressionGUID, CachedParamCandidate))
			{
				for (int32 CachedParamIdx = 0; CachedParamIdx < NumCachedParams; ++CachedParamIdx)
				{
					if (CachedParamGuids[CachedParamIdx] == Parameter.ExpressionGUID)
					{
						// UE-57086, workaround - To deal with duplicated parameters with matching GUIDs we walk
						// through every parameter rather than taking the first. Either we return the first matching GUID
						// we encounter (as before), or if we find another with the same name that can take precedence.
						// Only taking the first parameter means we can incorrectly treat the parameter as a rename and
						// lose/move data when we encounter an illegal GUID duplicate.
						// Properly fixing duplicate GUIDs is beyond the scope of a hotfix, see UE-47863 for more info.
						// NOTE: The case where a parameter in a function is renamed but another function in the material
						// contains a duplicate GUID is still broken and may lose the data. This still leaves us in a
						// more consistent state than 4.18 and should minimize the impact to a rarer occurrence.
						if (CachedParamCandidate == INDEX_NONE || Parameter.ParameterInfo.Name == CachedParamInfos[CachedParamIdx].Name)
						{
							CachedParamCandidate = CachedParamIdx;
						}
					}
				}
			}

			// Check to see if the parameter name was changed.
			if (CachedParamCandidate != INDEX_NONE)
			{
				const FMaterialParameterInfo& CandidateParamInfo = CachedParamInfos[CachedParamCandidate];
				bTryToFindByName = false;

				if (Parameter.ParameterInfo.Name != CandidateParamInfo.Name)
				{
					Parameter.ParameterInfo.Name = CandidateParamInfo.Name;
					bChanged = true;
				}
			}
		}

		// No reference to the material expression exists, so try to find one by name, in the editor and in a cook. The guid of a static
		// parameter is in the shader map key, so a cooker without Engine, where GIsEditor is false, needs the same guid as one with it.
		if (bTryToFindByName && (IsRunningCookCommandlet() || (GIsEditor && !FApp::IsGame())))
		{
			// A parameter held inside an expression, e.g. a parameter of a UMSL expression (see
			// UMaterialExpression::GetInnerParameters), which the cached data lists with its GUID and association. It
			// is looked up before the traversal, which matches the name only, e.g. of a global parameter for a layer's.
			const int32 CachedParamIdx = CachedParamInfos.IndexOfByKey(Parameter.ParameterInfo);
			if (CachedParamIdx != INDEX_NONE && CachedParamGuids[CachedParamIdx].IsValid())
			{
				Parameter.ExpressionGUID = CachedParamGuids[CachedParamIdx];
				bChanged = true;
			}
			else if (ByNameResolver.UpdateParameter(Parameter))
			{
				bChanged = true;
			}
		}
	}

	return bChanged;
}

} // namespace UE::MaterialBuild::ParameterUpdate

bool FMaterialInstanceParameterUpdate::UpdateParameterSets(UMaterialInstance& Instance, TArray<FStaticSwitchParameter>& StaticSwitches, UMaterial* BaseMaterial)
{
	using namespace UE::MaterialBuild::ParameterUpdate;

	FStaticParameterSetEditorOnlyData& StaticParameters = Instance.GetEditorOnlyData()->StaticParameters;
	bool bChanged = false;
	bChanged |= UpdateOverrides<UMaterialExpressionScalarParameter>(EMaterialParameterType::Scalar, Instance.ScalarParameterValues, BaseMaterial);
	bChanged |= UpdateOverrides<UMaterialExpressionVectorParameter>(EMaterialParameterType::Vector, Instance.VectorParameterValues, BaseMaterial);
	bChanged |= UpdateOverrides<UMaterialExpressionDoubleVectorParameter>(EMaterialParameterType::DoubleVector, Instance.DoubleVectorParameterValues, BaseMaterial);
	bChanged |= UpdateOverrides<UMaterialExpressionTextureSampleParameter>(EMaterialParameterType::Texture, Instance.TextureParameterValues, BaseMaterial);
	bChanged |= UpdateOverrides<UMaterialExpressionTextureCollectionParameter>(EMaterialParameterType::TextureCollection, Instance.TextureCollectionParameterValues, BaseMaterial);
	bChanged |= UpdateOverrides<UMaterialExpressionCollectionParameter>(EMaterialParameterType::ParameterCollection, Instance.ParameterCollectionParameterValues, BaseMaterial);
	bChanged |= UpdateOverrides<UMaterialExpressionRuntimeVirtualTextureSampleParameter>(EMaterialParameterType::RuntimeVirtualTexture, Instance.RuntimeVirtualTextureParameterValues, BaseMaterial);
	bChanged |= UpdateOverrides<UMaterialExpressionSparseVolumeTextureSampleParameter>(EMaterialParameterType::SparseVolumeTexture, Instance.SparseVolumeTextureParameterValues, BaseMaterial);
	bChanged |= UpdateOverrides<UMaterialExpressionSubstrateToonProfileParameter>(EMaterialParameterType::ToonProfile, Instance.ToonProfileParameterValues, BaseMaterial);
	bChanged |= UpdateOverrides<UMaterialExpressionMaterialCacheFieldParameter>(EMaterialParameterType::MaterialCacheField, Instance.MaterialCacheFieldParameterValues, BaseMaterial);
	bChanged |= UpdateOverrides<UMaterialExpressionFontSampleParameter>(EMaterialParameterType::Font, Instance.FontParameterValues, BaseMaterial);
	bChanged |= UpdateOverrides<UMaterialExpressionStaticBoolParameter>(EMaterialParameterType::StaticSwitch, StaticSwitches, BaseMaterial);
	bChanged |= UpdateOverrides<UMaterialExpressionStaticComponentMaskParameter>(EMaterialParameterType::StaticComponentMask, StaticParameters.StaticComponentMaskParameters, BaseMaterial);
	return bChanged;
}

#endif // WITH_EDITOR
