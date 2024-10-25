// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkeletonTemplateFramework/SkeletonTemplate.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SkeletonTemplate)

USkeletonTemplate::USkeletonTemplate(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

const TArray<FSkeletonNamedAttribute>& USkeletonTemplate::GetNamedAttributes() const
{
	return NamedAttributes;
}

bool USkeletonTemplate::AddNamedAttribute(const FSkeletonNamedAttribute& NewNamedAttribute)
{
	if (NewNamedAttribute.Name == NAME_None)
	{
		return false; // Reserved name for denoting unrooted attributes
	}

	int32 ExistingAttributeIndex = FindNamedAttributeIndex(NewNamedAttribute.Name);
	if (ExistingAttributeIndex == INDEX_NONE)
	{
		NamedAttributes.Add(NewNamedAttribute);
		return true;
	}

	return false;
}

bool USkeletonTemplate::RenameNamedAttribute(const FName OldAttributeName, const FName NewAttributeName)
{
	if (NewAttributeName == NAME_None)
	{
		return false; // Reserved name for denoting unrooted attributes
	}

	int32 AttributeToRenameIndex = FindNamedAttributeIndex(OldAttributeName);
	if (AttributeToRenameIndex == INDEX_NONE)
	{
		return false; // Attribute with old name does not exist
	}

	int32 ExistingAttributeIndex = FindNamedAttributeIndex(NewAttributeName);
	if (ExistingAttributeIndex != INDEX_NONE)
	{
		return false; // Attribute with this name already exists
	}

	for (FSkeletonNamedAttribute& NamedAttribute : NamedAttributes)
	{
		if (NamedAttribute.ParentName == OldAttributeName)
		{
			NamedAttribute.ParentName = NewAttributeName;
		}
	}
	
	FSkeletonNamedAttribute& NamedAttribute = NamedAttributes[AttributeToRenameIndex];
	NamedAttribute.Name = NewAttributeName;

	return true;
}

bool USkeletonTemplate::ReparentNamedAttribute(const FName AttributeName, const FName NewParentName)
{
	if (AttributeName == NewParentName)
	{
		return false; // Cannot set parent of self
	}

	FSkeletonNamedAttribute* AttributeToReparent = FindMutableNamedAttribute(AttributeName);
	if (!AttributeToReparent)
	{
		return false; // Attribute does not exist
	}

	FSkeletonNamedAttribute* NewParentAttribute = FindMutableNamedAttribute(NewParentName);
	if (!NewParentAttribute)
	{
		return false; // Parent does not exist
	}

	// Update hierarchy to prevent cycles
	{
		FSkeletonNamedAttribute* AncestorAttribute = NewParentAttribute;
		while (AncestorAttribute)
		{
			if (AncestorAttribute->ParentName == AttributeName)
			{
				AncestorAttribute->ParentName = AttributeToReparent->ParentName;
				break;
			}
			AncestorAttribute = FindMutableNamedAttribute(AncestorAttribute->ParentName);
		}
	}

	AttributeToReparent->ParentName = NewParentName;
	SortNamedAttributes();
	return true;
}

bool USkeletonTemplate::RemoveNamedAttribute(const FName AttributeToRemoveName, const ERemoveNamedAttributeBehavior Behavior)
{
	FName ParentOfAttributeToRemove = NAME_None;
	
	if (Behavior == ERemoveNamedAttributeBehavior::MoveChildrenToParent)
	{
		int32 AttributeToRemoveIndex = FindNamedAttributeIndex(AttributeToRemoveName);

		if (AttributeToRemoveIndex != INDEX_NONE)
		{
			ParentOfAttributeToRemove = NamedAttributes[AttributeToRemoveIndex].ParentName;
			NamedAttributes.RemoveAtSwap(AttributeToRemoveIndex, EAllowShrinking::No);
		}
		else
		{
			return false;
		}
	}

	const int32 NumNamedAttributes = NamedAttributes.Num();
	for (int32 Index = NumNamedAttributes - 1; Index >= 0; --Index)
	{
		FSkeletonNamedAttribute& NamedAttribute = NamedAttributes[Index];

		if (NamedAttribute.ParentName == AttributeToRemoveName)
		{
			if (Behavior == ERemoveNamedAttributeBehavior::RemoveChildren)
			{
				NamedAttributes.RemoveAtSwap(Index, EAllowShrinking::No);
			}
			else
			{
				NamedAttribute.ParentName = ParentOfAttributeToRemove;
			}
		}
	}

	SortNamedAttributes();
	return true;
}

bool USkeletonTemplate::SetNamedAttributeType(const FName AttributeName, const TObjectPtr<const UScriptStruct> NewType)
{
	FSkeletonNamedAttribute* NamedAttribute = FindMutableNamedAttribute(AttributeName);

	if (NamedAttribute)
	{
		NamedAttribute->Type = NewType;
		return true;
	}

	return false;
}

const TArray<FSkeletonNamedAttributeSet>& USkeletonTemplate::GetNamedAttributeSets() const
{
	return NamedAttributeSets;
}

const FSkeletonNamedAttribute* const USkeletonTemplate::FindNamedAttribute(const FName AttributeName) const
{
	return NamedAttributes.FindByPredicate([AttributeName](const FSkeletonNamedAttribute& Candidate)
			{
				return Candidate.Name == AttributeName;
			});
}

bool USkeletonTemplate::AddAttributeSet(const FName AttributeSetName)
{
	FSkeletonNamedAttributeSet* AttributeSet = FindMutableNamedAttributeSet(AttributeSetName);
	if (AttributeSet)
	{
		return false; // Set already exists with that name
	}

	FSkeletonNamedAttributeSet NewSet;
	NewSet.Name = AttributeSetName;

	NamedAttributeSets.Add(NewSet);
	return true;
}

bool USkeletonTemplate::RemoveAttributeSet(const FName AttributeSetName)
{
	int32 AttributeSetIndex = FindNamedAttributeSetIndex(AttributeSetName);
	if (AttributeSetIndex == INDEX_NONE)
	{
		return false; // Cannot find set with that name
	}

	NamedAttributeSets.RemoveAt(AttributeSetIndex);
	return true;
}

bool USkeletonTemplate::AddAttributeToSet(const FName AttributeSetName, const FName AttributeName)
{
	FSkeletonNamedAttributeSet* AttributeSet = FindMutableNamedAttributeSet(AttributeSetName);
	if (!AttributeSet)
	{
		return false;
	}

	const int32 Index = AttributeSet->NamedAttributes.AddUnique(AttributeName);

	return Index != INDEX_NONE;
}

bool USkeletonTemplate::RemoveAttributeFromSet(const FName AttributeSetName, const FName AttributeName)
{
	FSkeletonNamedAttributeSet* AttributeSet = FindMutableNamedAttributeSet(AttributeSetName);
	if (!AttributeSet)
	{
		return false;
	}

	const int32 RemoveCount = AttributeSet->NamedAttributes.Remove(AttributeName);

	return RemoveCount > 0;
}

FSkeletonNamedAttributeSet* USkeletonTemplate::FindMutableNamedAttributeSet(const FName AttributeSetName)
{
	return NamedAttributeSets.FindByPredicate([AttributeSetName](const FSkeletonNamedAttributeSet& Candidate)
		{
			return Candidate.Name == AttributeSetName;
		});
}

bool USkeletonTemplate::RenameNamedAttributeSet(const FName AttributeSetName, const FName NewAttributeSetName)
{
	FSkeletonNamedAttributeSet* AttributeSetToRename = FindMutableNamedAttributeSet(AttributeSetName);
	if (!AttributeSetToRename)
	{
		return false; // No attribute set with old name
	}

	FSkeletonNamedAttributeSet* ExistingAttributeSet = FindMutableNamedAttributeSet(NewAttributeSetName);
	if (ExistingAttributeSet)
	{
		return false; // Attribute set with new name already exists
	}

	AttributeSetToRename->Name = NewAttributeSetName;
	return true;
}

const TArray<FSkeletonNamedAttributeMapping>& USkeletonTemplate::GetNamedAttributeMappings() const
{
	return NamedAttributeMappings;
}

FSkeletonNamedAttribute* USkeletonTemplate::FindMutableNamedAttribute(const FName AttributeName)
{
	return NamedAttributes.FindByPredicate([AttributeName](const FSkeletonNamedAttribute& Candidate)
		{
			return Candidate.Name == AttributeName;
		});
}

int32 USkeletonTemplate::FindNamedAttributeSetIndex(const FName AttributeSetName)
{
	return NamedAttributeSets.IndexOfByPredicate([AttributeSetName](const FSkeletonNamedAttributeSet& Candidate)
		{
			return Candidate.Name == AttributeSetName;
		});
}

int32 USkeletonTemplate::FindNamedAttributeIndex(const FName AttributeName)
{
	return NamedAttributes.IndexOfByPredicate([AttributeName](const FSkeletonNamedAttribute& Candidate)
		{
			return Candidate.Name == AttributeName;
		});
}

void USkeletonTemplate::SortNamedAttributes()
{
	struct Node
	{
		FName AttributeName;
		TArray<FName> Children;
		int32 InDegree;

		Node(const FName InAttributeName)
			: AttributeName(InAttributeName)
			, InDegree(0)
		{
		}
	};

	TMap<FName, Node> Graph;

	for (const FSkeletonNamedAttribute& NamedAttribute : NamedAttributes)
	{
		Graph.Add(NamedAttribute.Name, Node(NamedAttribute.Name));
		Graph.Add(NamedAttribute.ParentName, Node(NamedAttribute.ParentName));
	}

	for (const FSkeletonNamedAttribute& NamedAttribute : NamedAttributes)
	{
		Graph[NamedAttribute.ParentName].Children.Add(NamedAttribute.Name);
		++Graph[NamedAttribute.Name].InDegree;
	}

	TArray<FName> NodeQueue;
	for (const TPair<FName, Node>& AttributeDegree : Graph)
	{
		if (AttributeDegree.Value.InDegree == 0)
		{
			NodeQueue.Add(AttributeDegree.Key);
		}
	}

	TArray<FSkeletonNamedAttribute> SortedNamedAttributes;

	while (!NodeQueue.IsEmpty())
	{
		const FName AttributeName = NodeQueue.Pop();
		if (AttributeName != NAME_None)
		{
			SortedNamedAttributes.Add(*FindNamedAttribute(AttributeName));
		}

		for (const FName& Child : Graph[AttributeName].Children)
		{
			--Graph[Child].InDegree;
			if (Graph[Child].InDegree == 0)
			{
				NodeQueue.Add(Child);
			}
		}
	}

	ensureMsgf(NamedAttributes.Num() == SortedNamedAttributes.Num(), TEXT("Cycle found in the named attribute DAG"));
	NamedAttributes = SortedNamedAttributes;
}