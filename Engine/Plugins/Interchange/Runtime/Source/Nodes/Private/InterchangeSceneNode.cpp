// Copyright Epic Games, Inc. All Rights Reserved.

#include "InterchangeSceneNode.h"
#include "Nodes/InterchangeBaseNodeContainer.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(InterchangeSceneNode)

//Interchange namespace
namespace UE
{
	namespace Interchange
	{

		const FAttributeKey& FSceneNodeStaticData::GetNodeSpecializeTypeBaseKey()
		{
			static FAttributeKey SceneNodeSpecializeType_BaseKey(TEXT("SceneNodeSpecializeType"));
			return SceneNodeSpecializeType_BaseKey;
		}

		const FAttributeKey& FSceneNodeStaticData::GetMaterialDependencyUidsBaseKey()
		{
			static FAttributeKey MaterialDependencyUids_BaseKey(TEXT("__MaterialDependencyUidsBaseKey__"));
			return MaterialDependencyUids_BaseKey;
		}

		const FString& FSceneNodeStaticData::GetJointSpecializeTypeString()
		{
			static FString JointSpecializeTypeString(TEXT("Joint"));
			return JointSpecializeTypeString;
		}

		const FString& FSceneNodeStaticData::GetLodGroupSpecializeTypeString()
		{
			static FString LodGroupSpecializeTypeString(TEXT("LodGroup"));
			return LodGroupSpecializeTypeString;
		}

		const FString& FSceneNodeStaticData::GetSlotMaterialDependenciesString()
		{
			static FString SlotMaterialDependenciesString(TEXT("__SlotMaterialDependencies__"));
			return SlotMaterialDependenciesString;
		}

		const FString& FSceneNodeStaticData::GetMeshToGlobalBindPoseReferencesString()
		{
			static FString MeshToGlobalBindPoseReferncesString(TEXT("__MeshToGlobalBindPoseReferences__"));
			return MeshToGlobalBindPoseReferncesString;
		}

		const FString& FSceneNodeStaticData::GetMorphTargetCurveWeightsKey()
		{
			static FString MorphTargetCurvesKey(TEXT("__MorphTargetCurveWeights__Key"));
			return MorphTargetCurvesKey;
		}

		const FString& FSceneNodeStaticData::GetLayerNamesKey()
		{
			static FString LayerNamesKey(TEXT("__LayerNames__Key"));
			return LayerNamesKey;
		}

		const FString& FSceneNodeStaticData::GetTagsKey()
		{
			static FString TagsKey(TEXT("__Tags__Key"));
			return TagsKey;
		}

		const FString& FSceneNodeStaticData::GetCurveAnimationTypesKey()
		{
			static FString CurveAnimationTypesKey(TEXT("__CurveAnimationTypes__Key"));
			return CurveAnimationTypesKey;
		}

		const FString& FSceneNodeStaticData::GetComponentUidsKey()
		{
			static FString ComponentsUidsKey(TEXT("__ComponentUids__Key"));
			return ComponentsUidsKey;
		}
	}//ns Interchange
}//ns UE

UInterchangeSceneNode::UInterchangeSceneNode()
{
	NodeSpecializeTypes.Initialize(Attributes, UE::Interchange::FSceneNodeStaticData::GetNodeSpecializeTypeBaseKey().ToString());
	MeshToGlobalBindPoseReferences.Initialize(Attributes.ToSharedRef(), UE::Interchange::FSceneNodeStaticData::GetMeshToGlobalBindPoseReferencesString());
	SlotMaterialDependencies.Initialize(Attributes.ToSharedRef(), UE::Interchange::FSceneNodeStaticData::GetSlotMaterialDependenciesString());
	MorphTargetCurveWeights.Initialize(Attributes.ToSharedRef(), UE::Interchange::FSceneNodeStaticData::GetMorphTargetCurveWeightsKey());
	LayerNames.Initialize(Attributes, UE::Interchange::FSceneNodeStaticData::GetLayerNamesKey());
	Tags.Initialize(Attributes, UE::Interchange::FSceneNodeStaticData::GetTagsKey());
	CurveAnimationTypes.Initialize(Attributes.ToSharedRef(), UE::Interchange::FSceneNodeStaticData::GetCurveAnimationTypesKey());
	ComponentUids.Initialize(Attributes.ToSharedRef(), UE::Interchange::FSceneNodeStaticData::GetComponentUidsKey());
}

/**
	* Return the node type name of the class. This is used when reporting errors.
	*/
FString UInterchangeSceneNode::GetTypeName() const
{
	const FString TypeName = TEXT("SceneNode");
	return TypeName;
}

#if WITH_EDITOR

FString UInterchangeSceneNode::GetKeyDisplayName(const UE::Interchange::FAttributeKey& NodeAttributeKey) const
{
	FString KeyDisplayName = NodeAttributeKey.ToString();
	const FString NodeAttributeKeyString = KeyDisplayName;
	if (NodeAttributeKey == UE::Interchange::FSceneNodeStaticData::GetNodeSpecializeTypeBaseKey())
	{
		KeyDisplayName = TEXT("Specialized type count");
		return KeyDisplayName;
	}
	else if (NodeAttributeKeyString.StartsWith(UE::Interchange::FSceneNodeStaticData::GetNodeSpecializeTypeBaseKey().ToString()))
	{
		KeyDisplayName = TEXT("Specialized type index ");
		const FString IndexKey = UE::Interchange::TArrayAttributeHelper<FString>::IndexKey();
		int32 IndexPosition = NodeAttributeKeyString.Find(IndexKey) + IndexKey.Len();
		if (IndexPosition < NodeAttributeKeyString.Len())
		{
			KeyDisplayName += NodeAttributeKeyString.RightChop(IndexPosition);
		}
		return KeyDisplayName;
	}
	else if (NodeAttributeKey == UE::Interchange::FSceneNodeStaticData::GetMaterialDependencyUidsBaseKey())
	{
		KeyDisplayName = TEXT("Material dependencies count");
		return KeyDisplayName;
	}
	else if (NodeAttributeKeyString.StartsWith(UE::Interchange::FSceneNodeStaticData::GetMaterialDependencyUidsBaseKey().ToString()))
	{
		KeyDisplayName = TEXT("Material dependency index ");
		const FString IndexKey = UE::Interchange::TArrayAttributeHelper<FString>::IndexKey();
		int32 IndexPosition = NodeAttributeKeyString.Find(IndexKey) + IndexKey.Len();
		if (IndexPosition < NodeAttributeKeyString.Len())
		{
			KeyDisplayName += NodeAttributeKeyString.RightChop(IndexPosition);
		}
		return KeyDisplayName;
	}
	return Super::GetKeyDisplayName(NodeAttributeKey);
}

FString UInterchangeSceneNode::GetAttributeCategory(const UE::Interchange::FAttributeKey& NodeAttributeKey) const
{
	const FString NodeAttributeKeyString = NodeAttributeKey.ToString();

	if (NodeAttributeKey == Macro_CustomLocalTransformKey
		|| NodeAttributeKey == Macro_CustomAssetInstanceUidKey)
	{
		return FString(TEXT("Scene"));
	}
	else if (NodeAttributeKey == Macro_CustomBindPoseLocalTransformKey
		|| NodeAttributeKey == Macro_CustomTimeZeroLocalTransformKey)
	{
		return FString(TEXT("Joint"));
	}
	else if (NodeAttributeKeyString.StartsWith(UE::Interchange::FSceneNodeStaticData::GetNodeSpecializeTypeBaseKey().ToString()))
	{
		return FString(TEXT("SpecializeType"));
	}
	else if (NodeAttributeKeyString.StartsWith(UE::Interchange::FSceneNodeStaticData::GetMaterialDependencyUidsBaseKey().ToString()))
	{
		return FString(TEXT("MaterialDependencies"));
	}
	
	return Super::GetAttributeCategory(NodeAttributeKey);
}

#endif //WITH_EDITOR

FName UInterchangeSceneNode::GetIconName() const
{
	FString SpecializedType;
	GetSpecializedType(0, SpecializedType);
	if (SpecializedType.IsEmpty())
	{
		return NAME_None;
	}
	SpecializedType = TEXT("SceneGraphIcon.") + SpecializedType;
	return FName(*SpecializedType);
}

bool UInterchangeSceneNode::IsSpecializedTypeContains(const FString& SpecializedType) const
{
	TArray<FString> SpecializedTypes;
	GetSpecializedTypes(SpecializedTypes);
	for (const FString& SpecializedTypeRef : SpecializedTypes)
	{
		if (SpecializedTypeRef.Equals(SpecializedType))
		{
			return true;
		}
	}
	return false;
}

int32 UInterchangeSceneNode::GetSpecializedTypeCount() const
{
	return NodeSpecializeTypes.GetCount();
}

void UInterchangeSceneNode::GetSpecializedType(const int32 Index, FString& OutSpecializedType) const
{
	NodeSpecializeTypes.GetItem(Index, OutSpecializedType);
}

void UInterchangeSceneNode::GetSpecializedTypes(TArray<FString>& OutSpecializedTypes) const
{
	NodeSpecializeTypes.GetItems(OutSpecializedTypes);
}

bool UInterchangeSceneNode::AddSpecializedType(const FString& SpecializedType)
{
	return NodeSpecializeTypes.AddItem(SpecializedType);
}

bool UInterchangeSceneNode::RemoveSpecializedType(const FString& SpecializedType)
{
	return NodeSpecializeTypes.RemoveItem(SpecializedType);
}

bool UInterchangeSceneNode::GetCustomLocalTransform(FTransform& AttributeValue) const
{
	IMPLEMENT_NODE_ATTRIBUTE_GETTER(LocalTransform, FTransform);
}

bool UInterchangeSceneNode::SetCustomLocalTransform(const UInterchangeBaseNodeContainer* BaseNodeContainer, const FTransform& AttributeValue)
{
	// Modifying the LocalTransform can affect all cached global hierarchies.
    // Both BindPoseGlobalTransform and TimeZeroGlobalTransform chains may fall back to LocalTransform when no BindPose or TimeZero attribute is set.
	if (CacheGlobalTransform.IsSet() || CacheBindPoseGlobalTransform.IsSet() || CacheTimeZeroGlobalTransform.IsSet())
	{
		// Clear ALL global transforms
		ResetGlobalTransformCachesOfNodeAndAllChildren(BaseNodeContainer, this);
	}
	IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(LocalTransform, FTransform);
}

// Deprecated
bool UInterchangeSceneNode::SetCustomLocalTransform(const UInterchangeBaseNodeContainer* BaseNodeContainer, const FTransform& AttributeValue, bool bResetCache)
{
	return SetCustomLocalTransform(BaseNodeContainer, AttributeValue);
}

bool UInterchangeSceneNode::GetCustomGlobalTransform(const UInterchangeBaseNodeContainer* BaseNodeContainer, const FTransform& GlobalOffsetTransform, FTransform& AttributeValue) const
{
	return GetGlobalTransformInternal(Macro_CustomLocalTransformKey, BaseNodeContainer, GlobalOffsetTransform, AttributeValue);
}

// Deprecated
bool UInterchangeSceneNode::GetCustomGlobalTransform(const UInterchangeBaseNodeContainer* BaseNodeContainer, const FTransform& GlobalOffsetTransform, FTransform& AttributeValue, bool BForceRecache) const
{
	return GetCustomGlobalTransform(BaseNodeContainer, GlobalOffsetTransform, AttributeValue);
}

bool UInterchangeSceneNode::GetCustomBindPoseLocalTransform(FTransform& AttributeValue) const
{
	IMPLEMENT_NODE_ATTRIBUTE_GETTER(BindPoseLocalTransform, FTransform);
}

bool UInterchangeSceneNode::SetCustomBindPoseLocalTransform(const UInterchangeBaseNodeContainer* BaseNodeContainer, const FTransform& AttributeValue)
{
	// Modifying a Local BindPose only affects the BindPose hierarchy.
	// No need to invalidate GlobalTransform or TimeZeroGlobalTransform
	if (CacheBindPoseGlobalTransform.IsSet())
	{
		// Only clear the BindPose globals
		ResetGlobalTransformCacheInternal(BaseNodeContainer, Macro_CustomBindPoseLocalTransformKey);
	}
	IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(BindPoseLocalTransform, FTransform);
}

// Deprecated
bool UInterchangeSceneNode::SetCustomBindPoseLocalTransform(const UInterchangeBaseNodeContainer* BaseNodeContainer, const FTransform& AttributeValue, bool bResetCache)
{
	return SetCustomBindPoseLocalTransform(BaseNodeContainer, AttributeValue);
}

bool UInterchangeSceneNode::GetCustomBindPoseGlobalTransform(const UInterchangeBaseNodeContainer* BaseNodeContainer, const FTransform& GlobalOffsetTransform, FTransform& AttributeValue) const
{
	return GetGlobalTransformInternal(Macro_CustomBindPoseLocalTransformKey, BaseNodeContainer, GlobalOffsetTransform, AttributeValue);
}

// Deprecated
bool UInterchangeSceneNode::GetCustomBindPoseGlobalTransform(const UInterchangeBaseNodeContainer* BaseNodeContainer, const FTransform& GlobalOffsetTransform, FTransform& AttributeValue, bool bForceRecache) const
{
	return GetCustomBindPoseGlobalTransform(BaseNodeContainer, GlobalOffsetTransform, AttributeValue);
}

bool UInterchangeSceneNode::GetCustomTimeZeroLocalTransform(FTransform& AttributeValue) const
{
	IMPLEMENT_NODE_ATTRIBUTE_GETTER(TimeZeroLocalTransform, FTransform);
}

bool UInterchangeSceneNode::SetCustomTimeZeroLocalTransform(const UInterchangeBaseNodeContainer* BaseNodeContainer, const FTransform& AttributeValue)
{
	// Modifying a Local TimeZero only affects the TimeZero hierarchy.
	// No need to invalidate GlobalTransform or BindPoseGlobalTransform
	if (CacheTimeZeroGlobalTransform.IsSet())
	{
		// Only clear the TimeZero globals
		ResetGlobalTransformCacheInternal(BaseNodeContainer, Macro_CustomTimeZeroLocalTransformKey);
	}
	IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(TimeZeroLocalTransform, FTransform);
}

// Deprecated
bool UInterchangeSceneNode::SetCustomTimeZeroLocalTransform(const UInterchangeBaseNodeContainer* BaseNodeContainer, const FTransform& AttributeValue, bool bResetCache)
{
	return SetCustomTimeZeroLocalTransform(BaseNodeContainer, AttributeValue);
}

bool UInterchangeSceneNode::GetCustomTimeZeroGlobalTransform(const UInterchangeBaseNodeContainer* BaseNodeContainer, const FTransform& GlobalOffsetTransform, FTransform& AttributeValue) const
{
	return GetGlobalTransformInternal(Macro_CustomTimeZeroLocalTransformKey, BaseNodeContainer, GlobalOffsetTransform, AttributeValue);
}

// Deprecated
bool UInterchangeSceneNode::GetCustomTimeZeroGlobalTransform(const UInterchangeBaseNodeContainer* BaseNodeContainer, const FTransform& GlobalOffsetTransform, FTransform& AttributeValue, bool bForceRecache) const
{
	return GetCustomTimeZeroGlobalTransform(BaseNodeContainer, GlobalOffsetTransform, AttributeValue);
}

bool UInterchangeSceneNode::GetCustomGeometricTransform(FTransform& AttributeValue) const
{
	IMPLEMENT_NODE_ATTRIBUTE_GETTER(GeometricTransform, FTransform);
}

bool UInterchangeSceneNode::SetCustomGeometricTransform(const FTransform& AttributeValue)
{
	IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(GeometricTransform, FTransform);
}

bool UInterchangeSceneNode::GetCustomPivotNodeTransform(FTransform& AttributeValue) const
{
	IMPLEMENT_NODE_ATTRIBUTE_GETTER(PivotNodeTransform, FTransform);
}

bool UInterchangeSceneNode::SetCustomPivotNodeTransform(const FTransform& AttributeValue)
{
	IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(PivotNodeTransform, FTransform);
}

bool UInterchangeSceneNode::GetCustomComponentVisibility(bool& AttributeValue) const
{
	IMPLEMENT_NODE_ATTRIBUTE_GETTER(ComponentVisibility, bool);
}

bool UInterchangeSceneNode::SetCustomComponentVisibility(bool AttributeValue)
{
	IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(ComponentVisibility, bool);
}

bool UInterchangeSceneNode::GetCustomActorVisibility(bool& AttributeValue) const
{
	IMPLEMENT_NODE_ATTRIBUTE_GETTER(ActorVisibility, bool);
}

bool UInterchangeSceneNode::SetCustomActorVisibility(bool AttributeValue)
{
	IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(ActorVisibility, bool);
}

bool UInterchangeSceneNode::GetCustomAssetInstanceUid(FString& AttributeValue) const
{
	IMPLEMENT_NODE_ATTRIBUTE_GETTER(AssetInstanceUid, FString);
}

bool UInterchangeSceneNode::SetCustomAssetInstanceUid(const FString& AttributeValue)
{
	IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(AssetInstanceUid, FString);
}

void UInterchangeSceneNode::ResetAllGlobalTransformCaches(const UInterchangeBaseNodeContainer* BaseNodeContainer)
{
	BaseNodeContainer->IterateNodes([](const FString& NodeUid, UInterchangeBaseNode* Node)
		{
			if (UInterchangeSceneNode* SceneNode = Cast<UInterchangeSceneNode>(Node))
			{
				SceneNode->CacheGlobalTransform.Reset();
				SceneNode->CacheBindPoseGlobalTransform.Reset();
				SceneNode->CacheTimeZeroGlobalTransform.Reset();
			}
		});
}

void UInterchangeSceneNode::ResetGlobalTransformCachesOfNodeAndAllChildren(const UInterchangeBaseNodeContainer* BaseNodeContainer, const UInterchangeBaseNode* ParentNode)
{
	check(ParentNode);
	if (const UInterchangeSceneNode* SceneNode = Cast<UInterchangeSceneNode>(ParentNode))
	{
		SceneNode->CacheGlobalTransform.Reset();
		SceneNode->CacheBindPoseGlobalTransform.Reset();
		SceneNode->CacheTimeZeroGlobalTransform.Reset();
	}
	TArray<FString> ChildrenUids = BaseNodeContainer->GetNodeChildrenUids(ParentNode->GetUniqueID());
	for (const FString& ChildUid : ChildrenUids)
	{
		if (const UInterchangeBaseNode* ChildNode = BaseNodeContainer->GetNode(ChildUid))
		{
			ResetGlobalTransformCachesOfNodeAndAllChildren(BaseNodeContainer, ChildNode);
		}
	}
}

void UInterchangeSceneNode::ResetGlobalTransformCacheInternal(const UInterchangeBaseNodeContainer* BaseNodeContainer
	, const UE::Interchange::FAttributeKey LocalTransformKey) const
{
	TOptional<FTransform>& CacheTransform = GetTransformCacheInternal(LocalTransformKey);
	CacheTransform.Reset();

	TArray<FString> ChildrenUids = BaseNodeContainer->GetNodeChildrenUids(GetUniqueID());
	for (const FString& ChildUid : ChildrenUids)
	{
		if (const UInterchangeSceneNode* ChildNode = Cast<UInterchangeSceneNode>(BaseNodeContainer->GetNode(ChildUid)))
		{
			ChildNode->ResetGlobalTransformCacheInternal(BaseNodeContainer, LocalTransformKey);
		}
	}
}

/* This function will first check for the desired attribute (either Local, TimeZero or BindPose).
   If the attribute does not exist for this node, fallback to Local, but keep using desired attribute for parents.
   If this node does not have a Local transform either, return false and stop the global computation. */
bool UInterchangeSceneNode::GetGlobalTransformInternal(const UE::Interchange::FAttributeKey LocalTransformKey
	, const UInterchangeBaseNodeContainer* BaseNodeContainer
	, const FTransform& GlobalOffsetTransform
	, FTransform& OutAttributeValue) const
{
	bool bAllowsNoTransforms = IsSpecializedTypeContains(UE::Interchange::FSceneNodeStaticData::GetLodGroupSpecializeTypeString());

	UE::Interchange::FAttributeKey TransformKey = LocalTransformKey;
	if (!Attributes->ContainAttribute(TransformKey))
	{
		//Fallback to LocalTransform:
		if (TransformKey != Macro_CustomLocalTransformKey && Attributes->ContainAttribute(Macro_CustomLocalTransformKey))
		{
			TransformKey = Macro_CustomLocalTransformKey;
		}
		else if (!bAllowsNoTransforms)
		{
			//LOD Group nodes do not necessarily have Transforms.
			return false;
		}
	}

	TOptional<FTransform>& CacheTransform = GetTransformCacheInternal(LocalTransformKey);

	if (!CacheTransform.IsSet())
	{
		FTransform LocalTransform = FTransform::Identity;

		UE::Interchange::FAttributeStorage::TAttributeHandle<FTransform> AttributeHandle;
		if (Attributes->ContainAttribute(TransformKey))
		{
			AttributeHandle = GetAttributeHandle<FTransform>(TransformKey);
		}

		if ((AttributeHandle.IsValid() && IsAttributeStorageResultSuccess(AttributeHandle.Get(LocalTransform))) || bAllowsNoTransforms)
		{
			//Compute the Global
			FString ParentUid = GetParentUid();
			if (!ParentUid.IsEmpty())
			{
				FTransform GlobalParent;
				if (const UInterchangeSceneNode* ParentSceneNode = Cast<UInterchangeSceneNode>(BaseNodeContainer->GetNode(ParentUid)))
				{
					ParentSceneNode->GetGlobalTransformInternal(LocalTransformKey, BaseNodeContainer, GlobalOffsetTransform, GlobalParent);
				}
				CacheTransform = LocalTransform * GlobalParent;
			}
			else
			{
				//Scene Node without parent will need the global offset to be apply
				CacheTransform = LocalTransform * GlobalOffsetTransform;
			}
		}
		else
		{
			CacheTransform = FTransform::Identity;
		}
	}
	//The cache is always valid here
	check(CacheTransform.IsSet());
	OutAttributeValue = CacheTransform.GetValue();
	return true;
}

TOptional<FTransform>& UInterchangeSceneNode::GetTransformCacheInternal(const UE::Interchange::FAttributeKey LocalTransformKey) const
{
	if (LocalTransformKey == Macro_CustomLocalTransformKey)
	{
		return CacheGlobalTransform;
	}

	if (LocalTransformKey == Macro_CustomBindPoseLocalTransformKey)
	{
		return CacheBindPoseGlobalTransform;
	}

	ensure(LocalTransformKey == Macro_CustomTimeZeroLocalTransformKey);
	return CacheTimeZeroGlobalTransform;
}

void UInterchangeSceneNode::GetSlotMaterialDependencies(TMap<FString, FString>& OutMaterialDependencies) const
{
	OutMaterialDependencies = SlotMaterialDependencies.ToMap();
}

bool UInterchangeSceneNode::GetSlotMaterialDependencyUid(const FString& SlotName, FString& OutMaterialDependency) const
{
	return SlotMaterialDependencies.GetValue(SlotName, OutMaterialDependency);
}

bool UInterchangeSceneNode::SetSlotMaterialDependencyUid(const FString& SlotName, const FString& MaterialDependencyUid)
{
	return SlotMaterialDependencies.SetKeyValue(SlotName, MaterialDependencyUid);
}

bool UInterchangeSceneNode::RemoveSlotMaterialDependencyUid(const FString& SlotName)
{
	return SlotMaterialDependencies.RemoveKey(SlotName);
}


bool UInterchangeSceneNode::SetMorphTargetCurveWeight(const FString& MorphTargetName, const float& Weight)
{
	return MorphTargetCurveWeights.SetKeyValue(MorphTargetName, Weight);
}

void UInterchangeSceneNode::GetMorphTargetCurveWeights(TMap<FString, float>& OutMorphTargetCurveWeights) const
{
	OutMorphTargetCurveWeights = MorphTargetCurveWeights.ToMap();
}

bool UInterchangeSceneNode::SetCustomAnimationAssetUidToPlay(const FString& AttributeValue)
{
	IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(AnimationAssetUidToPlay, FString);
}
bool UInterchangeSceneNode::GetCustomAnimationAssetUidToPlay(FString& AttributeValue) const
{
	IMPLEMENT_NODE_ATTRIBUTE_GETTER(AnimationAssetUidToPlay, FString);
}

bool UInterchangeSceneNode::GetGlobalBindPoseReferenceForMeshUID(const FString& MeshUID, FMatrix& GlobalBindPoseReference) const
{
	return MeshToGlobalBindPoseReferences.GetValue(MeshUID, GlobalBindPoseReference);
}

void UInterchangeSceneNode::SetGlobalBindPoseReferenceForMeshUIDs(const TMap<FString, FMatrix>& GlobalBindPoseReferenceForMeshUIDs)
{
	for (const TPair<FString, FMatrix>& Entry: GlobalBindPoseReferenceForMeshUIDs)
	{
		MeshToGlobalBindPoseReferences.SetKeyValue(Entry.Key, Entry.Value);
	}
}

bool UInterchangeSceneNode::SetCustomHasBindPose(const bool& AttributeValue)
{
	IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(HasBindPose, bool);
}

bool UInterchangeSceneNode::GetCustomHasBindPose(bool& AttributeValue) const
{
	IMPLEMENT_NODE_ATTRIBUTE_GETTER(HasBindPose, bool);
}

void UInterchangeSceneNode::GetLayerNames(TArray<FString>& OutLayerNames) const
{
	LayerNames.GetItems(OutLayerNames);
}

bool UInterchangeSceneNode::AddLayerName(const FString& LayerName)
{
	return LayerNames.AddItem(LayerName);
}

bool UInterchangeSceneNode::RemoveLayerName(const FString& LayerName)
{
	return LayerNames.RemoveItem(LayerName);
}

void UInterchangeSceneNode::GetTags(TArray<FString>& OutTags) const
{
	Tags.GetItems(OutTags);
}

bool UInterchangeSceneNode::AddTag(const FString& Tag)
{
	return Tags.AddItem(Tag);
}

bool UInterchangeSceneNode::RemoveTag(const FString& Tag)
{
	return Tags.RemoveItem(Tag);
}

bool UInterchangeSceneNode::SetAnimationCurveTypeForCurveName(const FString& CurveName, const EInterchangeAnimationPayLoadType& AnimationCurveType)
{
	return CurveAnimationTypes.SetKeyValue(CurveName, AnimationCurveType);
}

bool UInterchangeSceneNode::GetAnimationCurveTypeForCurveName(const FString& CurveName, EInterchangeAnimationPayLoadType& OutCurveAnimationType) const
{
	return CurveAnimationTypes.GetValue(CurveName, OutCurveAnimationType);
}

bool UInterchangeSceneNode::AddComponentUid(const FString& ComponentUid)
{
	return ComponentUids.AddItem(ComponentUid);
}

void UInterchangeSceneNode::GetComponentUids(TArray<FString>& OutComponentUids) const
{
	ComponentUids.GetItems(OutComponentUids);
}

bool UInterchangeSceneNode::SetCustomGlobalMatrixForT0Rebinding(const FMatrix& AttributeValue)
{
	IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(GlobalMatrixForT0Rebinding, FMatrix);
}

bool UInterchangeSceneNode::GetCustomGlobalMatrixForT0Rebinding(FMatrix& AttributeValue) const
{
	IMPLEMENT_NODE_ATTRIBUTE_GETTER(GlobalMatrixForT0Rebinding, FMatrix);
}

bool UInterchangeSceneNode::SetCustomIsSceneRoot(const bool& AttributeValue)
{
	IMPLEMENT_NODE_ATTRIBUTE_SETTER_NODELEGATE(IsSceneRoot, bool);
}

bool UInterchangeSceneNode::GetCustomIsSceneRoot(bool& AttributeValue) const
{
	IMPLEMENT_NODE_ATTRIBUTE_GETTER(IsSceneRoot, bool);
}