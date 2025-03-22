// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "EditorSequenceNavigationDefs.generated.h"

UENUM()
enum class ENavigationToolItemFlags : uint8
{
	None = 0,
	/** Whether item should get the underlying UObject, ignoring if it's pending kill */
	IgnorePendingKill = 1 << 0,
	/** Item pending removal from the Navigation Tool */
	PendingRemoval = 1 << 1,
	/** Whether the item is in expanded state to show its child items */
	Expanded = 1 << 2,
};
ENUM_CLASS_FLAGS(ENavigationToolItemFlags);

USTRUCT()
struct MOVIESCENE_API FNavigationToolSerializedItem
{
	GENERATED_BODY()

	FNavigationToolSerializedItem() = default;

	FNavigationToolSerializedItem(const FString& InId)
	{
		Id = InId;
	}

	bool IsValid() const
	{
		return !Id.IsEmpty();
	}

	friend uint32 GetTypeHash(const FNavigationToolSerializedItem& InItem)
	{
		return GetTypeHash(InItem.Id);
	}

	bool operator==(const FNavigationToolSerializedItem& InOther) const
	{
		return Id == InOther.Id;
	}

private:
	UPROPERTY()
	FString Id;
};

USTRUCT()
struct MOVIESCENE_API FNavigationToolSerializedTreeNode
{
	GENERATED_BODY()

	friend FNavigationToolSerializedTree;

	int32 GetLocalIndex() const { return LocalIndex; }
	int32 GetGlobalIndex() const { return GlobalIndex; }
	int32 GetParentIndex() const { return ParentIndex; }

	TConstArrayView<int32> GetChildrenIndices() const { return ChildrenIndices; }

	const FNavigationToolSerializedTreeNode* GetParentTreeNode() const;

	int32 CalculateHeight() const;

	TArray<const FNavigationToolSerializedTreeNode*> FindPath(const TArray<const FNavigationToolSerializedTreeNode*>& InItems) const;

	void Reset();

private:
	/** Index of this tree node relative to the parent node children items. Can be used as means of ordering. */
	UPROPERTY()
	int32 LocalIndex = INDEX_NONE;

	/** Index of this tree node in the owning tree */
	UPROPERTY()
	int32 GlobalIndex = INDEX_NONE;

	/** Absolute Index of the Parent Node in the owning tree. If INDEX_NONE, it means Parent is Root. */
	UPROPERTY()
	int32 ParentIndex = INDEX_NONE;

	/** Absolute indices of the children in the owning tree */
	UPROPERTY()
	TArray<int32> ChildrenIndices;

	/** Pointer to the tree that owns this node */
	FNavigationToolSerializedTree* OwningTree = nullptr;
};

USTRUCT()
struct MOVIESCENE_API FNavigationToolSerializedTree
{
	GENERATED_BODY()

	FNavigationToolSerializedTree();

	void PostSerialize(const FArchive& Ar);

	FNavigationToolSerializedTreeNode& GetRootNode() { return RootNode; }
	const FNavigationToolSerializedTreeNode& GetRootNode() const { return RootNode; }

	FNavigationToolSerializedTreeNode* FindTreeNode(const FNavigationToolSerializedItem& InItem);
	const FNavigationToolSerializedTreeNode* FindTreeNode(const FNavigationToolSerializedItem& InItem) const;

	const FNavigationToolSerializedItem* GetItemAtIndex(int32 InIndex) const;

	FNavigationToolSerializedTreeNode& GetOrAddTreeNode(const FNavigationToolSerializedItem& InItem, const FNavigationToolSerializedItem& InParentItem);

	static const FNavigationToolSerializedTreeNode* FindLowestCommonAncestor(const TArray<const FNavigationToolSerializedTreeNode*>& InItems);

	static bool CompareTreeItemOrder(const FNavigationToolSerializedTreeNode* InA, const FNavigationToolSerializedTreeNode* InB);

	void Reset();

private:
	void UpdateTreeNodes();

	UPROPERTY()
	FNavigationToolSerializedTreeNode RootNode;

	UPROPERTY()
	TArray<FNavigationToolSerializedItem> SceneItems;

	UPROPERTY()
	TMap<FNavigationToolSerializedItem, FNavigationToolSerializedTreeNode> ItemTreeMap;
};

USTRUCT()
struct MOVIESCENE_API FNavigationToolViewColumnSaveState
{
	GENERATED_BODY()

	UPROPERTY()
	bool bVisible = false;

	UPROPERTY()
	float Size = 1.f;
};

USTRUCT()
struct MOVIESCENE_API FNavigationToolViewSaveState
{
	GENERATED_BODY()

	/** Items specific to this Navigation Tool Instance, rather than being shared across Navigation Tools (e.g. Expansion flags) */
	UPROPERTY()
	TMap<FString, ENavigationToolItemFlags> ViewItemFlags;

	/** Map of the column Ids to their overriden (i.e. saved) visibility */
	UPROPERTY()
	TMap<FName, FNavigationToolViewColumnSaveState> ColumnsState;

	/** Active list of item filters */
	UPROPERTY()
	TSet<FName> ActiveItemFilters;
};

USTRUCT()
struct MOVIESCENE_API FNavigationToolSaveState
{
	GENERATED_BODY()

	UPROPERTY(Transient)
	FNavigationToolSerializedTree SerializedTree;

	UPROPERTY()
	TMap<FString, FColor> ItemColorMap;

	UPROPERTY()
	TArray<FNavigationToolViewSaveState> ToolViewSaveStates;

	UPROPERTY()
	FString ContextPath;
};

template<>
struct TStructOpsTypeTraits<FNavigationToolSerializedTree> : TStructOpsTypeTraitsBase2<FNavigationToolSerializedTree>
{
	enum 
	{
		WithPostSerialize = true,
	};
};
