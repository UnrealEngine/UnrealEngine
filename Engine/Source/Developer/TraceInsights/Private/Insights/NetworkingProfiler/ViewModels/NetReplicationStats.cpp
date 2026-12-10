// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetReplicationStats.h"

#define LOCTEXT_NAMESPACE "UE::Insights::NetworkingProfiler::NetReplicationStats"

namespace UE::Insights::NetworkingProfiler
{

namespace NetReplicationStats_Private
{
	enum class ERPCField : uint8
	{
		None = 0,
		Size = 1 << 0,
		Locator = 1 << 1,
		Params = 1 << 2,
		All = Size | Locator | Params,
	};
	ENUM_CLASS_FLAGS(ERPCField);

	const TCHAR* const RPCSizeName = TEXT("RPCSize");
	const TCHAR* const FunctionLocatorName = TEXT("FunctionLocator");
	const TCHAR* const FunctionParamsName = TEXT("FunctionParams");
	const TCHAR* const LegacyRPCName = TEXT("LegacyRPC");
	const TCHAR* const FieldHeaderName = TEXT("FieldHeader");
	const TCHAR* const NetObjectReferenceName = TEXT("NetObjectReference");
	const TCHAR* const FullNetObjectReferenceName = TEXT("FullNetObjectReference");
	const TCHAR* const TargetObjectName = TEXT("TargetObject");
	const TCHAR* const ElementName = TEXT("Element");
	const TCHAR* const NetTokenPrefix = TEXT("NetToken (");
	const TCHAR* const ReferencePrefix = TEXT("Ref_");
	const TCHAR* const NetSerializerSuffix = TEXT("NetSerializer");

	const TCHAR* const LifetimeConditions[] =
	{
		TEXT("None"), TEXT("InitialOnly"), TEXT("OwnerOnly"), TEXT("SkipOwner"), TEXT("SimulatedOnly"), TEXT("AutonomousOnly"),
		TEXT("SimulatedOrPhysics"), TEXT("InitialOrOwner"), TEXT("Custom"), TEXT("ReplayOrOwner"), TEXT("ReplayOnly"),
		TEXT("SimulatedOnlyNoReplay"), TEXT("SimulatedOrPhysicsNoReplay"), TEXT("SkipReplay"), TEXT("Dynamic"), TEXT("Never"), TEXT("NetGroup")
	};

	/** Returns true if Name is Prefix followed by Suffix, ignoring case, without building the concatenated string. */
	bool IsConcatenation(FStringView Name, FStringView Prefix, FStringView Suffix)
	{
		return Name.Len() == Prefix.Len() + Suffix.Len() && Name.StartsWith(Prefix, ESearchCase::IgnoreCase) && Name.EndsWith(Suffix, ESearchCase::IgnoreCase);
	}
}

FNetReplicationStats::FNetReplicationStats()
{
	Roots.SetNum(2);
	Roots[ObjectTypesRootIndex] = MakeShared<FNetReplicationNode>(LOCTEXT("ObjectTypes", "Object types"));
	Roots[RPCsRootIndex] = MakeShared<FNetReplicationNode>(LOCTEXT("RPCs", "RPCs"));
}

void FNetReplicationNode::AddReplicationSample(uint64 InclusiveSize, uint64 ExclusiveSize)
{
	++Stats.InstanceCount;
	Stats.TotalInclusive += InclusiveSize;
	Stats.TotalExclusive += ExclusiveSize;
	Stats.MaxInclusive = FMath::Max(Stats.MaxInclusive, InclusiveSize);
	Stats.MaxExclusive = FMath::Max(Stats.MaxExclusive, ExclusiveSize);
	Stats.AverageInclusive = Stats.TotalInclusive / Stats.InstanceCount;
}

FNetReplicationNodePtr FNetReplicationStats::FindOrAddChild(const FNetReplicationNodePtr& Parent, FStringView Name, uint32 EventTypeIndex)
{
	if (!Parent)
	{
		return nullptr;
	}

	TMap<FString, FNetReplicationNodePtr>& Siblings = Children.FindOrAdd(Parent.Get());
	if (const FNetReplicationNodePtr* Existing = Siblings.FindByHash(GetTypeHash(Name), Name))
	{
		return *Existing;
	}

	FNetReplicationNodePtr Node = MakeShared<FNetReplicationNode>(EventTypeIndex, FText::FromStringView(Name), ENetEventNodeType::NetEvent, Parent->GetLevel() + 1);
	Siblings.Add(FString(Name), Node);
	Parent->InitGroupData();
	Parent->AddChildAndSetParent(Node);
	return Node;
}

void FNetReplicationStats::AddPacket(double TimeStamp, TConstArrayView<FNetReplicationEvent> Events)
{
	using namespace NetReplicationStats_Private;

	FirstTime = FMath::Min(FirstTime, TimeStamp);
	LastTime = FMath::Max(LastTime, TimeStamp);

	Scopes.Reset();
	Scopes.SetNum(Events.Num(), EAllowShrinking::No);
	Stack.Reset();
	for (int32 Index = 0; Index < Events.Num(); ++Index)
	{
		const FNetReplicationEvent& Event = Events[Index];
		while (!Stack.IsEmpty() && Events[Stack.Last()].Content.Level >= Event.Content.Level)
		{
			Stack.Pop(EAllowShrinking::No);
		}

		FScope& Scope = Scopes[Index];
		Scope.Parent = Stack.IsEmpty() ? INDEX_NONE : Stack.Last();
		Scope.Object = Scope.Parent != INDEX_NONE ? Scopes[Scope.Parent].Object : INDEX_NONE;
		if (Event.Content.ObjectInstanceIndex != 0)
		{
			if (Scope.Object == INDEX_NONE || Events[Scope.Object].Content.ObjectInstanceIndex != Event.Content.ObjectInstanceIndex)
			{
				Scope.Object = Index;
			}

			int32 Reference = Scope.Parent;
			if (Reference != INDEX_NONE && Events[Reference].Name == NetObjectReferenceName)
			{
				Reference = Scopes[Reference].Parent;
			}
			if (Reference != INDEX_NONE && Events[Reference].Name == FullNetObjectReferenceName)
			{
				const int32 Target = Scopes[Reference].Parent;
				if (Target != INDEX_NONE && Events[Target].Name == TargetObjectName && Scopes[Target].Parent != INDEX_NONE)
				{
					Scopes[Scopes[Target].Parent].TargetObject = Index;
				}
			}
		}
		if (Scope.Parent != INDEX_NONE)
		{
			FScope& Parent = Scopes[Scope.Parent];
			if (Event.Name == RPCSizeName)
			{
				Parent.RPCFields |= ERPCField::Size;
			}
			else if (Event.Name == FunctionLocatorName)
			{
				Parent.RPCFields |= ERPCField::Locator;
			}
			else if (Event.Name == FunctionParamsName)
			{
				Parent.RPCFields |= ERPCField::Params;
			}
			else if (Event.Name == LegacyRPCName)
			{
				Parent.bHasLegacyRPCMarker = true;
			}
			else if (Event.Name == FieldHeaderName)
			{
				Parent.bHasLegacyFieldHeader = true;
			}
		}

		if (!Event.Content.bIsCommitSummary)
		{
			Stack.Add(Index);
		}
	}

	const auto GetObjectName = [](const FNetReplicationEvent& Object)
	{
		FString Name(Object.ObjectName.IsEmpty() ? Object.Name : Object.ObjectName);
		if (Object.TypeId != 0)
		{
			Name += FString::Printf(TEXT(" [Protocol %llu]"), Object.TypeId);
		}
		return Name;
	};

	for (int32 Index = 0; Index < Events.Num(); ++Index)
	{
		const FNetReplicationEvent& Event = Events[Index];
		FScope& Scope = Scopes[Index];
		Scope.bIsLegacyRPC = Scope.bHasLegacyRPCMarker && Scope.bHasLegacyFieldHeader;
		const bool bIsRPC = Scope.RPCFields == ERPCField::All || Scope.bIsLegacyRPC;
		Scope.bInsideRPC = bIsRPC || (Scope.Parent != INDEX_NONE && Scopes[Scope.Parent].bInsideRPC);
		Scope.bInsideProperty = Scope.Parent != INDEX_NONE && (Scopes[Scope.Parent].bIsProperty || Scopes[Scope.Parent].bInsideProperty);
		const bool bRPCParameters = Scope.Parent != INDEX_NONE && Scopes[Scope.Parent].RPCFields == ERPCField::All && Event.Name == FunctionParamsName;
		Scope.bInsideRPCParameters = bRPCParameters || (Scope.Parent != INDEX_NONE && (Scopes[Scope.Parent].bInsideRPCParameters || Scopes[Scope.Parent].bIsLegacyRPC));
		Scope.PayloadScope = Scope.Parent != INDEX_NONE ? Scopes[Scope.Parent].PayloadScope : INDEX_NONE;
		Scope.bIgnorePayload = Scope.Parent != INDEX_NONE && Scopes[Scope.Parent].bIgnorePayload;
		const uint32 Start = Event.Content.StartPos;
		const uint32 End = Event.Content.EndPos;
		if (Event.Content.bIsCommitSummary || End < Start)
		{
			continue;
		}

		if (!Scope.bInsideRPC && !Scope.bInsideProperty && Scope.Object != INDEX_NONE && Scope.Object != Index && Scope.Parent != INDEX_NONE && Event.Content.ObjectInstanceIndex == 0)
		{
			const FNetReplicationEvent& Object = Events[Scope.Object];
			const FStringView OwnerName = Object.ObjectName.IsEmpty() ? Object.Name : Object.ObjectName;
			int32 StateIndex = Scope.Parent;
			bool bConditionScope = false;
			for (const TCHAR* Condition : LifetimeConditions)
			{
				bConditionScope |= Event.Name == Condition;
				if (Events[Scope.Parent].Name == Condition)
				{
					StateIndex = Scopes[Scope.Parent].Parent;
				}
			}
			if (StateIndex != INDEX_NONE)
			{
				const FStringView StateName = Events[StateIndex].Name;
				const bool bIsLifetimeConditionalsState = IsConcatenation(StateName, OwnerName, IrisReplicationStateSuffix::LifetimeConditionals);
				const bool bIsConditionWrapper = bConditionScope && StateIndex == Scope.Parent && bIsLifetimeConditionalsState;
				Scope.bIsProperty = !bIsConditionWrapper && (IsConcatenation(StateName, OwnerName, IrisReplicationStateSuffix::State) || IsConcatenation(StateName, OwnerName, IrisReplicationStateSuffix::InitOnly) ||
					bIsLifetimeConditionalsState || IsConcatenation(StateName, OwnerName, Event.Name));
				if (Scope.bIsProperty)
				{
					const FNetReplicationNodePtr Owner = FindOrAddChild(Roots[ObjectTypesRootIndex], GetObjectName(Object), FNetEventNode::InvalidEventTypeIndex);
					Scope.PayloadNode = FindOrAddChild(Owner, Event.Name, Event.Content.EventTypeIndex);
					Scope.PayloadScope = Index;
				}
			}
		}

		if (bIsRPC)
		{
			const int32 RPCObject = Scope.TargetObject != INDEX_NONE ? Scope.TargetObject : Scope.Object;
			const FString OwnerName = RPCObject != INDEX_NONE ? GetObjectName(Events[RPCObject]) : TEXT("Unknown object type");
			const FNetReplicationNodePtr Owner = FindOrAddChild(Roots[RPCsRootIndex], OwnerName, FNetEventNode::InvalidEventTypeIndex);
			Scope.PayloadNode = FindOrAddChild(Owner, Event.Name, Event.Content.EventTypeIndex);
			Scope.PayloadScope = Index;
		}
		else if (!Scope.PayloadNode && Scope.PayloadScope != INDEX_NONE && (Scope.bInsideProperty || Scope.bInsideRPCParameters))
		{
			Scope.bIgnorePayload |= Event.Content.ObjectInstanceIndex != 0 || Event.Name == NetObjectReferenceName ||
				Event.Name == FullNetObjectReferenceName || Event.Name.StartsWith(NetTokenPrefix) || Event.Name.StartsWith(ReferencePrefix);
			const bool bSerializer = Event.Name.EndsWith(NetSerializerSuffix);
			const bool bLegacyHeader = Scope.Parent != INDEX_NONE && Scopes[Scope.Parent].bIsLegacyRPC &&
				(Event.Name == FieldHeaderName || Event.Name == LegacyRPCName);
			if (!Scope.bIgnorePayload && !bSerializer && !bRPCParameters && !bLegacyHeader && Event.Name != ElementName)
			{
				FScope& ParentPayload = Scopes[Scope.PayloadScope];
				Scope.PayloadNode = FindOrAddChild(ParentPayload.PayloadNode, Event.Name, Event.Content.EventTypeIndex);
				ParentPayload.PayloadChildIntervals.Emplace(Start, End);
				Scope.PayloadScope = Index;
			}
		}
	}

	for (int32 Index = 0; Index < Scopes.Num(); ++Index)
	{
		FScope& Scope = Scopes[Index];
		if (!Scope.PayloadNode)
		{
			continue;
		}
		const uint32 Start = uint32(Events[Index].Content.StartPos);
		const uint32 End = uint32(Events[Index].Content.EndPos);
		uint64 ChildSize = 0;
		uint32 CoveredEnd = Start;
		Scope.PayloadChildIntervals.Sort(
			[](const TPair<uint32, uint32>& Left, const TPair<uint32, uint32>& Right)
			{
				return Left.Key < Right.Key;
			});
		for (const TPair<uint32, uint32>& Interval : Scope.PayloadChildIntervals)
		{
			const uint32 ChildStart = FMath::Max(CoveredEnd, FMath::Max(Start, Interval.Key));
			const uint32 ChildEnd = FMath::Min(End, Interval.Value);
			if (ChildEnd > ChildStart)
			{
				ChildSize += ChildEnd - ChildStart;
				CoveredEnd = ChildEnd;
			}
		}
		const uint64 InclusiveSize = End - Start;
		const uint64 ExclusiveSize = InclusiveSize - ChildSize;
		Scope.PayloadNode->AddReplicationSample(InclusiveSize, ExclusiveSize);
	}
}

} // namespace UE::Insights::NetworkingProfiler

#undef LOCTEXT_NAMESPACE
