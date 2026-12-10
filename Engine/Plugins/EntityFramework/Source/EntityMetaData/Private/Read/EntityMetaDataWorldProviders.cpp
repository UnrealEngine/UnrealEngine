// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * The providers of values derived across the nodes of a resolved entity tree: the world transform.
 */

#include "Read/EntityMetaDataWorldProviders.h"
#include "Read/EntityMetaDataResolvedEntityTree.h"

#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsInvalidation.h"
#include "MetaData/Read/TransformComponentMetaData.h"
#include "Read/EntityMetaDataNodeReaders.h"
#include "Read/EntityMetaDataReadersPrivate.h"

namespace UE::EntityMetaData
{

namespace Read::Private
{

/**
 * The world transform a child of InParent composes over: InParent's own when it has one, else the nearest ancestor's that has one, with the
 * issues and unavailable fields of the nodes passed over.
 *
 * Results:
 *   - the worst status, every issue, the stale and unavailable fields (the nearer node's first);
 *   - an unset InParent (the child is a root): identity, Valid.
 *
 * A node without a world transform of its own is passed over: one with no transform (NotPresent) adds only its issues. An Unavailable one is
 * the result as it is: its value already folds its own ancestors (FWorldTransformProvider::Compute).
 */
static TResolvedEntityValue<FTransform> GetParentWorldTransform(FResolvedEntityTree& InOutTree, FResolvedEntityId InParent)
{
	TResolvedEntityValue<FTransform> Result;
	if (!InParent.IsSet())
	{
		Result.Status = EReadStatus::Valid;
		Result.Value = FTransform::Identity;
		return Result;
	}
	const TResolvedEntityValue<FTransform>& WorldTransform = InOutTree.Get<FWorldTransformProvider>(InParent);
	if (WorldTransform.HasOutput() || WorldTransform.Status == EReadStatus::Unavailable)
	{
		return WorldTransform;
	}
	// No transform of its own (NotPresent): passed over, its issues and unavailable fields first, over the world transform its own parent gives
	static_cast<FReadResult&>(Result) = WorldTransform;
	Result.Status = EReadStatus::Valid;
	const TResolvedEntityValue<FTransform> ParentWorldTransform = GetParentWorldTransform(InOutTree, InOutTree.GetParent(InParent));
	FoldReadResult(ParentWorldTransform, Result);
	Result.Value = ParentWorldTransform.Value;
	return Result;
}

/**
 * The world transform provider's entry in the registry of providers, at the module's static initialization, so that ForEachRegisteredProvider lists it
 * before any consumer asks for it.
 */
static const bool bWorldTransformProviderRegistered = []()
{
	GetProviderIndex<FWorldTransformProvider>();
	return true;
}();

} // namespace Read::Private

FName Read::FWorldTransformProvider::GetName()
{
	return FName(TEXT("WorldTransform"));
}

FString Read::FWorldTransformProvider::ToString(const FTransform& InValue)
{
	return InValue.ToString();
}

void Read::FWorldTransformProvider::Compute(FResolvedEntityTree& InOutTree, FResolvedEntityId InNode, TResolvedEntityValue<FTransform>& Out)
{
	const FMetaDataUseScope UseScope;
	Out = TResolvedEntityValue<FTransform>();
	FEntityMetaDataTransformComponentValues LocalValues;
	static_cast<FReadResult&>(Out) = ReadComponentValues(InOutTree, InNode, LocalValues);
	if (Out.Status == EReadStatus::NotPresent)
	{
		// Not created, or no transform of its own: no place in the world to compose
		return;
	}
	if (Out.HasOutput())
	{
		Private::FoldTransformOrigin(LocalValues, Out);
	}
	const TResolvedEntityValue<FTransform> ParentWorldTransform = Private::GetParentWorldTransform(InOutTree, InOutTree.GetParent(InNode));
	Private::FoldReadResult(ParentWorldTransform, Out);
	if (Out.HasOutput())
	{
		// UE composes a child's world transform as Local * ParentWorld, the parent's world transform composed first: folded from the topmost
		// ancestor down. The other order differs once an ancestor with a non-uniform scale has a rotated child (an FTransform cannot hold a shear),
		// and the parent's world transform is then the same value a reader of the parent gets
		Out.Value = LocalValues.LocalTransform * ParentWorldTransform.Value;
	}
}

} // namespace UE::EntityMetaData
