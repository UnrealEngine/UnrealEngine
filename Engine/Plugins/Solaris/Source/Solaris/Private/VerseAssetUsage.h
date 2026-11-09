// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Concepts/Invocable.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/BitArray.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Misc/TVariant.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"
#include "UObject/PrimaryAssetId.h"
#include "UObject/SoftObjectPath.h"
#include "uLang/Common/Text/UTF8String.h"
#include "VersePackageSet.h"

namespace UE::VersePackage
{

/**
 * The soft object paths named by one Verse package's code, sorted so that
 * - they can be referenced by stable index
 * - they are both compact and fast to search
 *
 * This is an implementation detail of FCompiledPackageRegistry.
 */
class FSoftObjectPaths
{
public:
	FSoftObjectPaths() = default;
	FSoftObjectPaths(FSoftObjectPaths&&) = default;
	FSoftObjectPaths& operator=(FSoftObjectPaths&&) = default;

	/** Takes ownership of a set of unique paths and sorts them. */
	explicit FSoftObjectPaths(TArray<FSoftObjectPath>&& UniquePaths);

	int32 Num() const
	{
		return Paths.Num();
	}

	bool IsEmpty() const
	{
		return Paths.IsEmpty();
	}

	const FSoftObjectPath& GetPath(int32 Index) const
	{
		return Paths[Index];
	}

	/** Index of the path, or INDEX_NONE.  Binary search. */
	int32 IndexOf(const FSoftObjectPath& Path) const;

	/** Visits the path at each of Indices, in the order given. */
	template <UE::CInvocable<const FSoftObjectPath&> VisitorType>
	void ForEach(TConstArrayView<int32> Indices, VisitorType&& Visitor) const
	{
		for (const int32 Index : Indices)
		{
			Visitor(Paths[Index]);
		}
	}

	/** Visits every path in lexical order, optionally only those set in Mask (which must be Num() bits long). */
	void ForEachSoftObjectPath(TFunctionRef<void(const FSoftObjectPath&)> Visitor, const TBitArray<>* Mask = nullptr) const;

	/** Whether any path belongs to the given UPackage, optionally only those set in Mask.  Binary search. */
	bool ContainsPackage(FName AssetPackageName, const TBitArray<>* Mask = nullptr) const;

private:
	// Sorted by FSoftObjectPathLexicalLess.
	TArray<FSoftObjectPath> Paths;
};

/** Bit array annotated with the total number of ones/trues. */
class FBitArrayWithNum
{
public:
	explicit FBitArrayWithNum(TBitArray<>&& InMask)
		: Mask(MoveTemp(InMask))
		, NumUsed(Mask.CountSetBits())
	{
	}

	const TBitArray<>& GetMask() const
	{
		return Mask;
	}

	int32 Num() const
	{
		return NumUsed;
	}

private:
	// Bit per index of the package's FSoftObjectPaths
	TBitArray<> Mask;
	int32 NumUsed;
};

/**
 * One cached answer to "which soft object paths does root set X reach?", across every package.
 *
 * This is an implementation detail of FCompiledPackageRegistry.
 */
class FReachabilityCache
{
public:
	/** Masks: by package, a bit per index of its FSoftObjectPaths; packages with no bit set may be omitted. */
	FReachabilityCache(FPackageSet&& InRoots, TSet<FName>&& InTraversedPackages, TMap<FName, TBitArray<>>&& Masks);

	const FPackageSet& GetRoots() const
	{
		return Roots;
	}

	bool DependsOnPackage(FName Package) const
	{
		return TraversedPackages.Contains(Package);
	}

	/** Null if the roots reach none of the package's paths. */
	const FBitArrayWithNum* FindUsed(FName Package) const
	{
		return UsesPerPackage.Find(Package);
	}

	/** Only the packages the roots reach at least one path of. */
	const TMap<FName, FBitArrayWithNum>& GetUsesPerPackage() const
	{
		return UsesPerPackage;
	}

private:
	FPackageSet Roots;
	// Every package the traversal passed through, including Roots, and the targets of dangling edges.  Recompiling
	// any of these can change transitive conclusions, must invalidate this record.  A package outside this set cannot
	// be reached from Roots until one inside it changes, so its absence from UsedByPackage stays correct.
	TSet<FName> TraversedPackages;

	/** Which assets this root-set uses, keyed by Verse Package name. */
	TMap<FName, FBitArrayWithNum> UsesPerPackage;
};

/**
 * A package's soft object paths as seen from one root set.  The enumerator that consumers outside
 * FCompiledPackageRegistry actually use.
 *
 * Valid until the next Verse build.
 */
class FSoftObjectPathsView
{
public:
	/** Every path of the package, unfiltered. */
	explicit FSoftObjectPathsView(const FSoftObjectPaths& InPaths)
		: Paths(&InPaths)
		, Used(nullptr)
		, bFiltered(false)
	{
	}

	/** Only the paths in Used; null meaning none of them. */
	FSoftObjectPathsView(const FSoftObjectPaths& InPaths, const FBitArrayWithNum* InUsed)
		: Paths(&InPaths)
		, Used(InUsed)
		, bFiltered(true)
	{
	}

	int32 Num() const
	{
		if (!bFiltered)
		{
			return Paths->Num();
		}
		return Used ? Used->Num() : 0;
	}

	bool IsEmpty() const
	{
		return Num() == 0;
	}

	void ForEachSoftObjectPath(TFunctionRef<void(const FSoftObjectPath&)> Visitor) const
	{
		if (!bFiltered || Used)
		{
			Paths->ForEachSoftObjectPath(Visitor, Used ? &Used->GetMask() : nullptr);
		}
	}

	bool ContainsPackage(FName AssetPackageName) const
	{
		return (!bFiltered || Used) && Paths->ContainsPackage(AssetPackageName, Used ? &Used->GetMask() : nullptr);
	}

private:
	const FSoftObjectPaths* Paths;
	const FBitArrayWithNum* Used;
	bool bFiltered;
};

/** 
 * Identifies a definition across packages: the package's Verse name plus the definition's verse path within it.
 */
class FAssetUsageNodeKey
{
public:
	FAssetUsageNodeKey() = default;
	FAssetUsageNodeKey(FName InPackage, uLang::CUTF8String InPath)
		: Package(InPackage)
		, Path(MoveTemp(InPath))
	{
	}

	FName GetPackage() const
	{
		return Package;
	}

	const uLang::CUTF8String& GetPath() const
	{
		return Path;
	}

	bool operator==(const FAssetUsageNodeKey& Other) const
	{
		return Package == Other.Package && Path == Other.Path;
	}

	friend uint32 GetTypeHash(const FAssetUsageNodeKey& Key)
	{
		return HashCombine(GetTypeHash(Key.Package), GetTypeHash(Key.Path));
	}

private:
	FName Package;
	uLang::CUTF8String Path;
};

/**
 * One pathable definition's direct asset usage, and relationships through which assets can be used or owned
 * transitively.
 * 
 * Pathable definitions are functions, data, classes and type aliases whose enclosing scopes are all modules or classes;
 * definitions that are nested inside function bodies do not get their own nodes.
 */
class FAssetUsageNode
{
public:
	FAssetUsageNode() = default;

	/**
	 * Item definitions named inside this `@preload` class, in one of two forms:
	 * - As compiled: indices into the owning package's paths (a subset of GetAssets()'s targets, recorded on the
	 *   class's node). Resolving them costs an AssetRegistry lookup per path, so that waits until the preloads are
	 *   asked for, and then upgrades the node in place (UpgradePreloads).
	 * - Resolved: primary asset ids, either upgraded as above or rebuilt from a cooked digest.
	 */
	using FPreloads = TVariant<TArray<int32>, TArray<FPrimaryAssetId>>;

	/** Construct a node recorded by compiling the package's source. */
	FAssetUsageNode(TArray<int32>&& InAssets, TArray<uLang::CUTF8String>&& InCalls, TArray<FAssetUsageNodeKey>&& InImports, uLang::CUTF8String&& InParentClass, TArray<int32>&& InPreloadAssets)
		: Assets(MoveTemp(InAssets))
		, Calls(MoveTemp(InCalls))
		, Imports(MoveTemp(InImports))
		, ParentClass(MoveTemp(InParentClass))
		, Preloads(TInPlaceType<TArray<int32>>(), MoveTemp(InPreloadAssets))
	{
	}

	/** Construct a node rebuilt from a cooked digest: no edges or paths, only preloads. */
	explicit FAssetUsageNode(TArray<FPrimaryAssetId>&& InResolvedPreloads)
		: Preloads(TInPlaceType<TArray<FPrimaryAssetId>>(), MoveTemp(InResolvedPreloads))
	{
	}

	/** Assets named immediately within this node.  Indices into the owning package's FSoftObjectPaths. */
	TConstArrayView<int32> GetAssets() const
	{
		return Assets;
	}

	/**
	 * Definitions this one references within the same package, by verse path.  Includes pathable children (e.g. data
	 * members of a class), except a class's member functions that override nothing, which are only reached by being
	 * called.  Overrides are included because they can be called through a base type without being named.
	 */
	TConstArrayView<uLang::CUTF8String> GetCalls() const
	{
		return Calls;
	}

	/** Definitions this one references in other packages. */
	TConstArrayView<FAssetUsageNodeKey> GetImports() const
	{
		return Imports;
	}

	/**
	 * Verse path of the nearest enclosing class: a class's own path, its member's class, or empty for other
	 * module-level definitions.
	 */
	const uLang::CUTF8String& GetParentClass() const
	{
		return ParentClass;
	}

	const FPreloads& GetPreloads() const
	{
		return Preloads;
	}

	/** Replaces the preloads' indices with the primary asset ids every one of them resolved to. */
	void UpgradePreloads(TArray<FPrimaryAssetId>&& ResolvedPreloads) const
	{
		check(Preloads.IsType<TArray<int32>>());
		Preloads.Emplace<TArray<FPrimaryAssetId>>(MoveTemp(ResolvedPreloads));
	}

private:
	TArray<int32> Assets;
	TArray<uLang::CUTF8String> Calls;
	TArray<FAssetUsageNodeKey> Imports;
	uLang::CUTF8String ParentClass;

	/** Mutable: the upgrade changes how the preloads are held, not which assets the compile recorded. */
	mutable FPreloads Preloads;
};

/** All of one package's usage nodes, keyed by the definition's verse path. */
using FAssetUsageNodeMap = TMap<uLang::CUTF8String, FAssetUsageNode>;

/** Everything one compile of a package records about its asset usage. */
class FAssetUsageGraph
{
public:
	FAssetUsageGraph() = default;
	FAssetUsageGraph(FSoftObjectPaths&& InSoftObjectPaths, FAssetUsageNodeMap&& InNodes, TBitArray<>&& InPackagePrivateNodes)
		: SoftObjectPaths(MoveTemp(InSoftObjectPaths))
		, Nodes(MoveTemp(InNodes))
		, PackagePrivateNodes(MoveTemp(InPackagePrivateNodes))
	{
		check(PackagePrivateNodes.Num() == Nodes.GetMaxIndex());
	}

	const FSoftObjectPaths& GetSoftObjectPaths() const
	{
		return SoftObjectPaths;
	}

	const FAssetUsageNodeMap& GetNodes() const
	{
		return Nodes;
	}

	/**
	 * A bit per node, indexed by its GetNodes() slot (FindId): whether no other package can link to it, because its
	 * definition is `<private>` or nested in a `<private>` scope.
	 */
	const TBitArray<>& GetPackagePrivateNodes() const
	{
		return PackagePrivateNodes;
	}

private:
	FSoftObjectPaths SoftObjectPaths;
	FAssetUsageNodeMap Nodes;
	TBitArray<> PackagePrivateNodes;
};

} // namespace UE::VersePackage
