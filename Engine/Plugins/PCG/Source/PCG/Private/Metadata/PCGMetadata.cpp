// Copyright Epic Games, Inc. All Rights Reserved.

#include "Metadata/PCGMetadata.h"

#include "PCGContext.h"
#include "PCGCustomVersion.h"
#include "PCGData.h"
#include "PCGPoint.h"

#include "Algo/Transform.h"
#include "Serialization/ArchiveCrc32.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMetadata)

////////////////////////////
// UPCGMetadata
////////////////////////////

template <typename Func, typename ...Args>
decltype(auto) UPCGMetadata::WithMetadataLayer(const FPCGMetadataLayerID& InMetadataLayerID, Func InFunc, Args&& ...InArgs)
{
	if (FPCGMetadataLayer* FoundMetadataLayer = GetMetadataLayer(InMetadataLayerID))
	{
		return Invoke(InFunc, *FoundMetadataLayer, std::forward<Args>(InArgs)...);
	}
	else
	{
		UE_LOG(LogPCG, Error, TEXT("Failed to find MetadataLayer with id %s"), *InMetadataLayerID.DebugName.ToString());
		
		using ReturnType = std::invoke_result_t<Func, FPCGMetadataLayer&, Args...>;
		if constexpr (!std::is_same_v<ReturnType, void>)
		{
			return ReturnType{};
		}
	}
}

template <typename Func>
decltype(auto) UPCGMetadata::WithMetadataLayer_Lambda(const FPCGMetadataLayerID& InMetadataLayerID, Func InFunc)
{
	if (FPCGMetadataLayer* FoundMetadataLayer = GetMetadataLayer(InMetadataLayerID))
	{
		return InFunc(FoundMetadataLayer);
	}
	else
	{
		UE_LOG(LogPCG, Error, TEXT("Failed to find layer with id %s"), *InMetadataLayerID.DebugName.ToString());
		
		using ReturnType = std::invoke_result_t<Func, FPCGMetadataLayer*>;
		if constexpr (!std::is_same_v<ReturnType, void>)
		{
			return ReturnType{};
		}
	}
}

template <typename Func, typename ...Args>
decltype(auto) UPCGMetadata::WithConstMetadataLayer(const FPCGMetadataLayerID& InMetadataLayerID, Func InFunc, Args&& ...InArgs) const
{
	if (const FPCGMetadataLayer* FoundMetadataLayer = GetConstMetadataLayer(InMetadataLayerID))
	{
		return Invoke(InFunc, *FoundMetadataLayer, std::forward<Args>(InArgs)...);
	}
	else
	{
		UE_LOG(LogPCG, Error, TEXT("Failed to find layer with id %s"), *InMetadataLayerID.DebugName.ToString());
		
		using ReturnType = typename std::invoke_result_t<Func, FPCGMetadataLayer&, Args...>;
		if constexpr (!std::is_same_v<ReturnType, void>)
		{
			return ReturnType{};
		}
	}
}

template <typename Func>
void UPCGMetadata::ForEachValidUniqueConstMetadataLayer(Func InFunc) const
{
	auto Apply = [this, &InFunc](const FPCGMetadataLayerID& LayerID)
	{
		if (LayerID == DefaultLayer && !LayerID.IsDefault())
		{
			return;
		}
		
		const FPCGMetadataLayer* CurrentMetadataLayer = MetadataLayers[LayerID].Get();
		if (!CurrentMetadataLayer)
		{
			return;
		}
		
		InFunc(LayerID, *CurrentMetadataLayer);
	};

	// Always check the default first
	Apply(PCGMetadataLayerID::Default);
	
	for (const auto& It : MetadataLayers)
	{
		if (It.Key.IsDefault())
		{
			continue;
		}

		Apply(It.Key);
	}
}

template <typename Func>
void UPCGMetadata::ForEachValidUniqueMetadataLayer(Func InFunc)
{	
	auto Apply = [this, &InFunc](const FPCGMetadataLayerID& LayerID)
	{
		if (LayerID == DefaultLayer && !LayerID.IsDefault())
		{
			return;
		}
		
		FPCGMetadataLayer* CurrentMetadataLayer = MetadataLayers[LayerID].Get();
		if (!CurrentMetadataLayer)
		{
			return;
		}
		
		InFunc(LayerID, *CurrentMetadataLayer);
	};
	
	// Always check the default first
	Apply(PCGMetadataLayerID::Default);
	
	for (const auto& It : MetadataLayers)
	{
		if (It.Key.IsDefault())
		{
			continue;
		}

		Apply(It.Key);
	}
}

FPCGMetadataLayer* UPCGMetadata::GetMetadataLayer(const FPCGMetadataLayerID& InMetadataLayerID)
{
	return FindOrCreateMetadataLayer(InMetadataLayerID);
}

const FPCGMetadataLayer* UPCGMetadata::GetConstMetadataLayer(const FPCGMetadataLayerID& InMetadataLayerID) const
{
	const TSharedPtr<FPCGMetadataLayer>* FoundMetadataLayer = MetadataLayers.Find(InMetadataLayerID);
	return FoundMetadataLayer ? FoundMetadataLayer->Get() : nullptr;
}

FPCGMetadataLayer* UPCGMetadata::FindOrCreateMetadataLayer(const FPCGMetadataLayerID& InMetadataLayerID)
{
	TSharedPtr<FPCGMetadataLayer>* FoundMetadataLayer = MetadataLayers.Find(InMetadataLayerID);
	if(!ensure(FoundMetadataLayer))
	{
		return nullptr;
	}

	if (!FoundMetadataLayer->IsValid())
	{
		UE::TScopeLock<UE::FSpinLock> Lock(MetadataLayersSpinLock);
		
		FoundMetadataLayer = MetadataLayers.Find(InMetadataLayerID);
		if (!FoundMetadataLayer->IsValid())
		{
			CreateMetadataLayer_Unsafe(InMetadataLayerID);
		}
		
	}

	return FoundMetadataLayer->Get();
}

FPCGMetadataLayer* UPCGMetadata::CreateMetadataLayer_Unsafe(const FPCGMetadataLayerID& InMetadataLayerID)
{
	check(MetadataLayers.Contains(InMetadataLayerID) && !MetadataLayers[InMetadataLayerID].IsValid());
	if (!InMetadataLayerID.IsDefault() && InMetadataLayerID == DefaultLayer)
	{
		// Nothing to do
	}
	else if (!MetadataLayers[InMetadataLayerID].IsValid())
	{
		MetadataLayers[InMetadataLayerID] = MakeShared<FPCGMetadataLayer>(this, InMetadataLayerID);
	}
	
	return MetadataLayers[InMetadataLayerID].Get();
}

UPCGMetadata::UPCGMetadata(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	// Always initialize the default level
	SetupLayer(PCGMetadataLayerID::Default, /*bIsDefault=*/true);
	CreateMetadataLayer_Unsafe(PCGMetadataLayerID::Default);
}

void UPCGMetadata::SetupLayer(FPCGMetadataLayerID LayerID, bool bIsDefault)
{
	check(!MetadataLayers.Contains(LayerID));
	if (bIsDefault && !LayerID.IsDefault())
	{
		check(MetadataLayers.Contains(PCGMetadataLayerID::Default) && MetadataLayers[PCGMetadataLayerID::Default].IsValid());
		// If the default level is not Default, we need to change it
		if (!DefaultLayer.IsDefault())
		{
			check(MetadataLayers.Contains(DefaultLayer) && MetadataLayers[DefaultLayer] == MetadataLayers[PCGMetadataLayerID::Default]);
			MetadataLayers[DefaultLayer].Reset();
		}
		
		DefaultLayer = LayerID;
		// Map the default layer to the DefaultID layer and update layer to the not-default layerID.
		MetadataLayers.Emplace(LayerID, MetadataLayers[PCGMetadataLayerID::Default])->LayerID = LayerID;
	}
	else
	{
		MetadataLayers.Emplace(LayerID);
	}
}

void UPCGMetadata::SetupLayersFromPCGDataType(const TSubclassOf<UPCGData>& PCGDataType)
{
	const UPCGData* CDO = *PCGDataType ? CastChecked<const UPCGData>(PCGDataType->GetDefaultObject()) : nullptr;
	if (CDO)
	{
		SetupLayersFromOtherMetadataIfNeeded(CDO->ConstMetadata());
	}
}

void UPCGMetadata::Serialize(FArchive& InArchive)
{
	Super::Serialize(InArchive);

	InArchive.UsingCustomVersion(FPCGCustomVersion::GUID);

	TArray<FPCGMetadataLayerID> LayerIDs;
	
	if (InArchive.IsLoading())
	{
		if (InArchive.CustomVer(FPCGCustomVersion::GUID) < FPCGCustomVersion::MultiLevelMetadata)
		{
			const UPCGData* Outer = Cast<const UPCGData>(GetOuter());
			FPCGMetadataLayer* DefaultMetadataLayer = GetDefaultMetadataLayer();
			check(DefaultMetadataLayer);
			DefaultMetadataLayer->Serialize(InArchive);
		}
		else
		{
			FPCGMetadataLayerID ArchiveDefaultLevel;
			InArchive << ArchiveDefaultLevel;

			if (ArchiveDefaultLevel != DefaultLayer)
			{
				UE_LOG(LogPCG, Warning, TEXT("Mismatch between default metadata levels while loading. "
								 "You should make sure to update the serialized metadata with the new default. "
								 "Serialized level: %s ; Current level: %s"),
								 *ArchiveDefaultLevel.DebugName.ToString(), *DefaultLayer.DebugName.ToString());
			}
			
			InArchive << LayerIDs;
			
			for (const FPCGMetadataLayerID& LayerID : LayerIDs)
			{
				bool bIsValid = false;
				InArchive << bIsValid;
				
				// If the layer is the default layer, nothing to do.
				if (!LayerID.IsDefault())
				{
					FPCGMetadataLayer* NewMetadataLayer = FindOrCreateMetadataLayer(LayerID);
					check(NewMetadataLayer);
					if (bIsValid)
					{
						NewMetadataLayer->Serialize(InArchive);
					}
				}
			}
		}
	}
	else
	{
		MetadataLayers.GetKeys(LayerIDs);
		// Sort the layers to always serialize in the same order.
		LayerIDs.Sort();

		InArchive << DefaultLayer;
		InArchive << LayerIDs;
		for (const FPCGMetadataLayerID& LayerID : LayerIDs)
		{
			bool bIsValid = MetadataLayers[LayerID].IsValid();
			InArchive << bIsValid;

			// Don't serialize the default level
			if (bIsValid &&  !LayerID.IsDefault())
			{
				MetadataLayers[LayerID]->Serialize(InArchive);
			}
		}
	}
}

void UPCGMetadata::AddToCrc(FArchiveCrc32& Ar, bool bFullDataCrc) const
{
	const UPCGData* Data = Cast<UPCGData>(GetOuter());
	check(Data);
	
	TArray<FPCGMetadataLayerID> LayerIDs;
	MetadataLayers.GetKeys(LayerIDs);
	LayerIDs.Sort();

	for (const FPCGMetadataLayerID& LayerID : LayerIDs)
	{
		bool bIsValid = MetadataLayers[LayerID].IsValid();
		Ar << bIsValid;

		if (bIsValid)
		{
			MetadataLayers[LayerID]->AddToCrc(Ar, Data, bFullDataCrc);
		}
	}
}

void UPCGMetadata::Initialize(const UPCGMetadata* InParent, bool bAddAttributesFromParent)
{
	// If we are adding attributes from parent, then we use exclude filter with empty list so
	// that all parameters added. Otherwise use include filter with empty list so none are added.
	const EPCGMetadataFilterMode bFilter = bAddAttributesFromParent ? EPCGMetadataFilterMode::ExcludeAttributes : EPCGMetadataFilterMode::IncludeAttributes;
	InitializeWithAttributeFilter(InParent, TSet<FName>(), bFilter);
}

void UPCGMetadata::InitializeWithAttributeFilter(const UPCGMetadata* InParent, const TSet<FName>& InFilteredAttributes, EPCGMetadataFilterMode InFilterMode, EPCGStringMatchingOperator InMatchOperator)
{
	return InitializeWithAttributeFilter(InParent, FPCGAttributeIdentifier::TransformNameSet(InFilteredAttributes), InFilterMode, InMatchOperator);
}

void UPCGMetadata::InitializeWithAttributeFilter(const UPCGMetadata* InParent, const TSet<FPCGAttributeIdentifier>& InFilteredAttributes, EPCGMetadataFilterMode InFilterMode, EPCGStringMatchingOperator InMatchOperator)
{
	if (Parent)
	{
		// Already initialized; note that while that might be constructed as a warning, there are legit cases where this is correct
		return;
	}

	if (InParent != this && InParent)
	{
		SetupLayersFromOtherMetadataIfNeeded(InParent);
		Parent = InParent;
		
		TMap<FPCGMetadataLayerID, TSet<FName>> FilteredAttributeSplit = FPCGAttributeIdentifier::SplitByLayer(InFilteredAttributes);
		
		InParent->ForEachValidUniqueConstMetadataLayer([this, &FilteredAttributeSplit, InFilterMode, InMatchOperator](const FPCGMetadataLayerID& LayerID, const FPCGMetadataLayer& OtherMetadataLayer)
		{
			TSet<FName>* FilteredAttributesPtr = FilteredAttributeSplit.Find(LayerID);
			FPCGMetadataLayer* CurrentMetadataLayer = FindOrCreateMetadataLayer(LayerID);
			CurrentMetadataLayer->InitializeWithAttributeFilter(&OtherMetadataLayer, (FilteredAttributesPtr ? *FilteredAttributesPtr : TSet<FName>{}), InFilterMode, InMatchOperator);
		});
	}
}

void UPCGMetadata::InitializeAsCopy(const UPCGMetadata* InMetadataToCopy, const TArray<PCGMetadataEntryKey>* EntriesToCopy)
{
	InitializeAsCopyWithAttributeFilter(InMetadataToCopy, TSet<FName>(), EPCGMetadataFilterMode::ExcludeAttributes, EntriesToCopy);
}

void UPCGMetadata::InitializeAsCopyWithAttributeFilter(const UPCGMetadata* InMetadataToCopy, const TSet<FName>& InFilteredAttributes, EPCGMetadataFilterMode InFilterMode, const TArray<PCGMetadataEntryKey>* EntriesToCopy)
{
	InitializeAsCopyWithAttributeFilter(InMetadataToCopy, FPCGAttributeIdentifier::TransformNameSet(InFilteredAttributes), InFilterMode, EntriesToCopy);
}

void UPCGMetadata::InitializeAsCopyWithAttributeFilter(const UPCGMetadata* InMetadataToCopy, const TSet<FPCGAttributeIdentifier>& InFilteredAttributes, EPCGMetadataFilterMode InFilterMode, const TArray<PCGMetadataEntryKey>* EntriesToCopy)
{
	if (!InMetadataToCopy)
	{
		return;
	}
	
	check(InMetadataToCopy);
	
	if (Parent)
	{
		UE_LOG(LogPCG, Error, TEXT("Metadata has already been initialized."));
		return;
	}

	SetupLayersFromOtherMetadataIfNeeded(InMetadataToCopy);
		
	TMap<FPCGMetadataLayerID, TSet<FName>> FilteredAttributeSplit = FPCGAttributeIdentifier::SplitByLayer(InFilteredAttributes);
	InMetadataToCopy->ForEachValidUniqueConstMetadataLayer([this, &FilteredAttributeSplit, InFilterMode, &EntriesToCopy](const FPCGMetadataLayerID& LayerID, const FPCGMetadataLayer& OtherMetadataLayer)
	{
		TSet<FName>* FilteredAttributesPtr = FilteredAttributeSplit.Find(LayerID);
		FPCGMetadataLayer* CurrentMetadataLayer = FindOrCreateMetadataLayer(LayerID);
		CurrentMetadataLayer->InitializeAsCopyWithAttributeFilter(&OtherMetadataLayer, (FilteredAttributesPtr ? *FilteredAttributesPtr : TSet<FName>{}), InFilterMode, EntriesToCopy);
	});
}

void UPCGMetadata::AddAttributesFiltered(const UPCGMetadata* InOther, const TSet<FName>& InFilteredAttributes, EPCGMetadataFilterMode InFilterMode, EPCGStringMatchingOperator InMatchOperator)
{
	AddAttributesFiltered(InOther, FPCGAttributeIdentifier::TransformNameSet(InFilteredAttributes), InFilterMode, InMatchOperator);
}

void UPCGMetadata::AddAttributesFiltered(const UPCGMetadata* InOther, const TSet<FPCGAttributeIdentifier>& InFilteredAttributes, EPCGMetadataFilterMode InFilterMode, EPCGStringMatchingOperator InMatchOperator)
{
	if (!InOther)
	{
		return;
	}
	
	TMap<FPCGMetadataLayerID, TSet<FName>> FilteredAttributeSplit = FPCGAttributeIdentifier::SplitByLayer(InFilteredAttributes);

	InOther->ForEachValidUniqueConstMetadataLayer([this, &FilteredAttributeSplit, InFilterMode, InMatchOperator, InOther](const FPCGMetadataLayerID& LayerID, const FPCGMetadataLayer& OtherMetadataLayer)
	{
		TSet<FName>* FilteredAttributesPtr = FilteredAttributeSplit.Find(LayerID);
		FPCGMetadataLayer* CurrentMetadataLayer = FindOrCreateMetadataLayer(LayerID);
				
		if (CurrentMetadataLayer->AddAttributesFiltered(&OtherMetadataLayer, (FilteredAttributesPtr ? *FilteredAttributesPtr : TSet<FName>{}), InFilterMode, InMatchOperator))
		{
			if (InOther != Parent)
			{
				OtherParents.Add(InOther);
			}
		}
	});
}

void UPCGMetadata::BP_AddAttribute(const UPCGMetadata* InOther, FName AttributeName)
{
	AddAttribute(InOther, AttributeName);
}

void UPCGMetadata::AddAttribute(const UPCGMetadata* InOther, FPCGAttributeIdentifier AttributeName)
{
	if (!InOther || !InOther->HasAttribute(AttributeName) || HasAttribute(AttributeName))
	{
		return;
	}

	const bool bAttributeAdded = CopyAttribute(InOther->GetConstAttribute(AttributeName), AttributeName, /*bKeepParent=*/InOther == Parent, /*bCopyEntries=*/false, /*bCopyValues=*/false) != nullptr;

	if (InOther != Parent && bAttributeAdded)
	{
		OtherParents.Add(InOther);
	}
}

void UPCGMetadata::CopyAttributes(const UPCGMetadata* InOther)
{
	if (!InOther || InOther == Parent)
	{
		return;
	}

	if (GetItemCountForChild() != InOther->GetItemCountForChild())
	{
		UE_LOG(LogPCG, Error, TEXT("Mismatch in copy attributes since the entries do not match"));
		return;
	}

	InOther->ForEachValidUniqueConstMetadataLayer([this](const FPCGMetadataLayerID& LayerID, const FPCGMetadataLayer& OtherMetadataLayer)
	{
		FPCGMetadataLayer* CurrentMetadataLayer = FindOrCreateMetadataLayer(LayerID);
		CurrentMetadataLayer->CopyAttributes(&OtherMetadataLayer);
	});
}

void UPCGMetadata::BP_CopyAttribute(const UPCGMetadata* InOther, FName AttributeToCopy, FName NewAttributeName)
{
	CopyAttribute(InOther, AttributeToCopy, NewAttributeName); 
}

void UPCGMetadata::CopyAttribute(const UPCGMetadata* InOther, FPCGAttributeIdentifier AttributeToCopy, FName NewAttributeName)
{
	if (!InOther)
	{
		return;
	}
	else if (HasAttribute(NewAttributeName) || !InOther->HasAttribute(AttributeToCopy))
	{
		return;
	}
	else if (InOther == Parent)
	{
		CopyExistingAttribute(AttributeToCopy, NewAttributeName);
		return;
	}

	if (GetItemCountForChild() != InOther->GetItemCountForChild())
	{
		UE_LOG(LogPCG, Error, TEXT("Mismatch in copy attributes since the entries do not match"));
		return;
	}
	
	CopyAttribute(InOther->GetConstAttribute(AttributeToCopy), NewAttributeName, /*bKeepParent=*/false, /*bCopyEntries=*/true, /*bCopyValues=*/true);
}

const UPCGMetadata* UPCGMetadata::GetRoot() const
{
	if (Parent)
	{
		return Parent->GetRoot();
	}
	else
	{
		return this;
	}
}

bool UPCGMetadata::HasParent(const UPCGMetadata* InTentativeParent) const
{
	if (!InTentativeParent)
	{
		return false;
	}

	const UPCGMetadata* HierarchicalParent = Parent.Get();
	while (HierarchicalParent && HierarchicalParent != InTentativeParent)
	{
		HierarchicalParent = HierarchicalParent->Parent.Get();
	}

	return HierarchicalParent == InTentativeParent;
}

void UPCGMetadata::Flatten()
{
	// Check if we have a UPCGData owner, if so call it, otherwise just call FlattenImpl
	if (UPCGData* Owner = Cast<UPCGData>(GetOuter()))
	{
		Owner->Flatten();
	}
	else
	{
		FlattenImpl();
	}
}

void UPCGMetadata::FlattenImpl()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGMetadata::FlattenImpl);
	Modify();

	ForEachValidUniqueMetadataLayer([](const FPCGMetadataLayerID& LayerID, FPCGMetadataLayer& MetadataLayer) { MetadataLayer.FlattenImpl();});

	Parent = nullptr;
}

bool UPCGMetadata::FlattenAndCompress(const TArray<PCGMetadataEntryKey>& InEntryKeysToKeep)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGMetadata::FlattenAndCompress);
	
	ForEachValidUniqueMetadataLayer([&InEntryKeysToKeep](const FPCGMetadataLayerID& LayerID, FPCGMetadataLayer& MetadataLayer) { MetadataLayer.FlattenAndCompress(InEntryKeysToKeep);});

	Parent = nullptr;
	return true;
}

FPCGMetadataAttributeBase* UPCGMetadata::GetMutableAttribute(FPCGAttributeIdentifier AttributeName)
{
	return WithMetadataLayer(AttributeName.MetadataLayer, &FPCGMetadataLayer::GetMutableAttribute, AttributeName.Name);
}

const FPCGMetadataAttributeBase* UPCGMetadata::GetConstAttribute(FPCGAttributeIdentifier AttributeName) const
{
	return WithConstMetadataLayer(AttributeName.MetadataLayer, &FPCGMetadataLayer::GetConstAttribute, AttributeName.Name);
}

bool UPCGMetadata::BP_HasAttribute(FName AttributeName) const
{
	return HasAttribute(AttributeName);
}

bool UPCGMetadata::HasAttribute(FPCGAttributeIdentifier AttributeName) const
{
	return WithConstMetadataLayer(AttributeName.MetadataLayer, &FPCGMetadataLayer::HasAttribute, AttributeName.Name);
}

bool UPCGMetadata::HasCommonAttributes(const UPCGMetadata* InMetadata) const
{
	if (!InMetadata)
	{
		return false;
	}
	
	bool bHasCommonAttribute = false;
	ForEachValidUniqueConstMetadataLayer([InMetadata, &bHasCommonAttribute](const FPCGMetadataLayerID& LayerID, const FPCGMetadataLayer& MetadataLayer)
	{
		if (bHasCommonAttribute)
		{
			return;
		}
		
		const FPCGMetadataLayer* OtherMetadataLayer = InMetadata->GetConstMetadataLayer(LayerID);
		bHasCommonAttribute = OtherMetadataLayer && MetadataLayer.HasCommonAttributes(OtherMetadataLayer);
	});

	return bHasCommonAttribute;
}

int32 UPCGMetadata::GetAttributeCount() const
{
	int32 Count = 0;
	ForEachValidUniqueConstMetadataLayer([&Count](const FPCGMetadataLayerID& LayerID, const FPCGMetadataLayer& MetadataLayer) { Count += MetadataLayer.GetAttributeCount(); });
	
	return Count;
}

void UPCGMetadata::GetAttributes(TArray<FName>& AttributeNames, TArray<EPCGMetadataTypes>& AttributeTypes) const
{
	AttributeNames.Reset();
	AttributeTypes.Reset();

	ForEachValidUniqueConstMetadataLayer([&AttributeNames, &AttributeTypes](const FPCGMetadataLayerID& LayerID, const FPCGMetadataLayer& MetadataLayer) { MetadataLayer.GetAttributes(AttributeNames, AttributeTypes); });
}

void UPCGMetadata::GetAllAttributes(TArray<FPCGAttributeIdentifier>& AttributeNames, TArray<EPCGMetadataTypes>& AttributeTypes) const
{
	AttributeNames.Reset();
	AttributeTypes.Reset();

	TArray<FName> SubAttributeNames;

	ForEachValidUniqueConstMetadataLayer([&AttributeNames, &AttributeTypes, &SubAttributeNames](const FPCGMetadataLayerID& LayerID, const FPCGMetadataLayer& MetadataLayer)
	{
		SubAttributeNames.Empty();
		MetadataLayer.GetAttributes(SubAttributeNames, AttributeTypes);
		Algo::Transform(SubAttributeNames, AttributeNames, [&LayerID](const FName Name) { return FPCGAttributeIdentifier(Name, LayerID);});
	});
}

FName UPCGMetadata::GetLatestAttributeNameOrNone() const
{
	const FPCGMetadataLayer* DefaultMetadataLayer = GetConstDefaultMetadataLayer();
	check(DefaultMetadataLayer);
	return DefaultMetadataLayer->GetLatestAttributeNameOrNone();
}

bool UPCGMetadata::ParentHasAttribute(FPCGAttributeIdentifier AttributeName) const
{
	return Parent && Parent->HasAttribute(AttributeName);
}

#define PCG_IMPL_CREATE_TYPED_ATTRIBUTE(FuncName, ArgType) \
UPCGMetadata* UPCGMetadata::FuncName(FName AttributeName, ArgType DefaultValue, bool bAllowsInterpolation, bool bOverrideParent) \
{ \
	CreateAttribute<std::remove_const_t<std::remove_reference_t<ArgType>>>(AttributeName, DefaultValue, bAllowsInterpolation, bOverrideParent); \
	return this; \
}

PCG_IMPL_CREATE_TYPED_ATTRIBUTE(CreateInteger32Attribute, int32)
PCG_IMPL_CREATE_TYPED_ATTRIBUTE(CreateInteger64Attribute, int64)
PCG_IMPL_CREATE_TYPED_ATTRIBUTE(CreateFloatAttribute, float)
PCG_IMPL_CREATE_TYPED_ATTRIBUTE(CreateDoubleAttribute, double)
PCG_IMPL_CREATE_TYPED_ATTRIBUTE(CreateVectorAttribute, FVector)
PCG_IMPL_CREATE_TYPED_ATTRIBUTE(CreateVector4Attribute, FVector4)
PCG_IMPL_CREATE_TYPED_ATTRIBUTE(CreateVector2Attribute, FVector2D)
PCG_IMPL_CREATE_TYPED_ATTRIBUTE(CreateRotatorAttribute, FRotator)
PCG_IMPL_CREATE_TYPED_ATTRIBUTE(CreateQuatAttribute, FQuat)
PCG_IMPL_CREATE_TYPED_ATTRIBUTE(CreateTransformAttribute, FTransform)
PCG_IMPL_CREATE_TYPED_ATTRIBUTE(CreateStringAttribute, FString)
PCG_IMPL_CREATE_TYPED_ATTRIBUTE(CreateNameAttribute, FName)
PCG_IMPL_CREATE_TYPED_ATTRIBUTE(CreateBoolAttribute, bool)
PCG_IMPL_CREATE_TYPED_ATTRIBUTE(CreateSoftObjectPathAttribute, const FSoftObjectPath&)
PCG_IMPL_CREATE_TYPED_ATTRIBUTE(CreateSoftClassPathAttribute, const FSoftClassPath&)

#undef PCG_IMPL_CREATE_TYPED_ATTRIBUTE

bool UPCGMetadata::CreateAttributeFromProperty(FPCGAttributeIdentifier AttributeName, const UObject* Object, const FProperty* InProperty)
{
	FPCGMetadataLayer* FoundMetadataLayer = FindOrCreateMetadataLayer(AttributeName.MetadataLayer);
	return FoundMetadataLayer ? FoundMetadataLayer->CreateAttributeFromProperty(AttributeName.Name, Object, InProperty) : false;
}

bool UPCGMetadata::CreateAttributeFromDataProperty(FPCGAttributeIdentifier AttributeName, const void* Data, const FProperty* InProperty)
{
	FPCGMetadataLayer* FoundMetadataLayer = FindOrCreateMetadataLayer(AttributeName.MetadataLayer);
	return FoundMetadataLayer ? FoundMetadataLayer->CreateAttributeFromDataProperty(AttributeName.Name, Data, InProperty) : false;
}

bool UPCGMetadata::SetAttributeFromProperty(FPCGAttributeIdentifier AttributeName, PCGMetadataEntryKey& EntryKey, const UObject* Object, const FProperty* InProperty, bool bCreate)
{
	FPCGMetadataLayer* FoundMetadataLayer = FindOrCreateMetadataLayer(AttributeName.MetadataLayer);
	return FoundMetadataLayer ? FoundMetadataLayer->SetAttributeFromProperty(AttributeName.Name, EntryKey, Object, InProperty, bCreate) : false;
}

bool UPCGMetadata::SetAttributeFromDataProperty(FPCGAttributeIdentifier AttributeName, PCGMetadataEntryKey& EntryKey, const void* Data, const FProperty* InProperty, bool bCreate)
{
	FPCGMetadataLayer* FoundMetadataLayer = FindOrCreateMetadataLayer(AttributeName.MetadataLayer);
	return FoundMetadataLayer ? FoundMetadataLayer->SetAttributeFromDataProperty(AttributeName.Name, EntryKey, Data, InProperty, bCreate) : false;
}

bool UPCGMetadata::BP_CopyExistingAttribute(FName AttributeToCopy, FName NewAttributeName, bool bKeepParent)
{
	return CopyExistingAttribute(AttributeToCopy, NewAttributeName, bKeepParent);
}

bool UPCGMetadata::CopyExistingAttribute(FPCGAttributeIdentifier AttributeToCopy, FName NewAttributeName, bool bKeepParent)
{
	return CopyAttribute(AttributeToCopy, NewAttributeName, bKeepParent, /*bCopyEntries=*/true, /*bCopyValues=*/true) != nullptr;
}

FPCGMetadataAttributeBase* UPCGMetadata::CopyAttribute(FPCGAttributeIdentifier AttributeToCopy, FName NewAttributeName, bool bKeepParent, bool bCopyEntries, bool bCopyValues)
{
	return WithMetadataLayer_Lambda(AttributeToCopy.MetadataLayer, [&](FPCGMetadataLayer* MetadataLayer) { return MetadataLayer->CopyAttribute(AttributeToCopy.Name, NewAttributeName, bKeepParent, bCopyEntries, bCopyValues); });
}

FPCGMetadataAttributeBase* UPCGMetadata::CopyAttribute(const FPCGMetadataAttributeBase* OriginalAttribute, FPCGAttributeIdentifier NewAttributeName, bool bKeepParent, bool bCopyEntries, bool bCopyValues)
{
	check(OriginalAttribute);
	const FPCGMetadataLayer* OriginalMetadataLayer = OriginalAttribute->GetMetadataLayer();
	check(OriginalMetadataLayer);
	const UPCGMetadata* RootMetadata = GetRoot();
	check((RootMetadata && RootMetadata->MetadataLayers.Contains(OriginalMetadataLayer->LayerID) && RootMetadata->MetadataLayers[OriginalMetadataLayer->LayerID].Get() == OriginalMetadataLayer->GetRoot()) || !bKeepParent);

	FPCGMetadataAttributeBase* Attribute = WithMetadataLayer_Lambda(NewAttributeName.MetadataLayer, [&](FPCGMetadataLayer* MetadataLayer) -> FPCGMetadataAttributeBase*
	{
		// TODO: Maybe the operation needs to be handled differently? 
		if (OriginalMetadataLayer->LayerID != MetadataLayer->LayerID)
		{
			// UE_LOG(LogPCG, Error, TEXT("[Metadata - CopyAttribute] Can't copy across levels."));
			// return nullptr;
		}

		return MetadataLayer->CopyAttribute(OriginalAttribute, NewAttributeName.Name, bKeepParent, bCopyEntries, bCopyValues);
	});
	
	if (!Attribute)
	{
		UE_LOG(LogPCG, Error, TEXT("[Metadata - CopyAttribute] Metadata level not existing in current metadata or copy failed."));
	}

	return Attribute;
}

bool UPCGMetadata::BP_RenameAttribute(FName AttributeToRename, FName NewAttributeName)
{
	return RenameAttribute(AttributeToRename, NewAttributeName);
}

bool UPCGMetadata::RenameAttribute(FPCGAttributeIdentifier AttributeToRename, FName NewAttributeName)
{
	if (FPCGMetadataLayer* FoundMetadataLayer = GetMetadataLayer(AttributeToRename.MetadataLayer))
	{
		return FoundMetadataLayer->RenameAttribute(AttributeToRename.Name, NewAttributeName);
	}
	else
	{
		return false;
	}
}

void UPCGMetadata::BP_ClearAttribute(FName AttributeToClear)
{
	ClearAttribute(AttributeToClear);
}

void UPCGMetadata::ClearAttribute(FPCGAttributeIdentifier AttributeToClear)
{
	return WithMetadataLayer(AttributeToClear.MetadataLayer, &FPCGMetadataLayer::ClearAttribute, AttributeToClear.Name);
}

void UPCGMetadata::BP_DeleteAttribute(FName AttributeToDelete)
{
	DeleteAttribute(AttributeToDelete);
}

void UPCGMetadata::DeleteAttribute(FPCGAttributeIdentifier AttributeToDelete)
{
	return WithMetadataLayer(AttributeToDelete.MetadataLayer, &FPCGMetadataLayer::DeleteAttribute, AttributeToDelete.Name);
}

bool UPCGMetadata::ChangeAttributeType(FPCGAttributeIdentifier AttributeName, int16 AttributeNewType)
{
	return WithMetadataLayer(AttributeName.MetadataLayer, &FPCGMetadataLayer::ChangeAttributeType, AttributeName.Name, AttributeNewType);
}

int64 UPCGMetadata::GetItemCountForChild() const
{
	return WithConstMetadataLayer(PCGMetadataLayerID::Default, &FPCGMetadataLayer::GetItemCountForChild);
}

int64 UPCGMetadata::GetLocalItemCount() const
{
	return WithConstMetadataLayer(PCGMetadataLayerID::Default, &FPCGMetadataLayer::GetLocalItemCount);
}

int64 UPCGMetadata::AddEntry(int64 ParentEntry)
{
	return WithMetadataLayer(PCGMetadataLayerID::Default, &FPCGMetadataLayer::AddEntry, ParentEntry);
}

TArray<int64> UPCGMetadata::AddEntries(TArrayView<const int64> ParentEntryKeys)
{
	return WithMetadataLayer(PCGMetadataLayerID::Default, &FPCGMetadataLayer::AddEntries, ParentEntryKeys);
}

void UPCGMetadata::AddEntriesInPlace(TArrayView<int64*> ParentEntryKeys)
{
	return WithMetadataLayer(PCGMetadataLayerID::Default, &FPCGMetadataLayer::AddEntriesInPlace, ParentEntryKeys);
}

int64 UPCGMetadata::AddEntryPlaceholder()
{
	return WithMetadataLayer(PCGMetadataLayerID::Default, &FPCGMetadataLayer::AddEntryPlaceholder);
}

void UPCGMetadata::AddDelayedEntries(const TArray<TTuple<int64, int64>>& AllEntries)
{
	return WithMetadataLayer(PCGMetadataLayerID::Default, &FPCGMetadataLayer::AddDelayedEntries, AllEntries);
}

bool UPCGMetadata::InitializeOnSet(PCGMetadataEntryKey& InOutKey, PCGMetadataEntryKey InParentKeyA, const UPCGMetadata* InParentMetadataA, PCGMetadataEntryKey InParentKeyB, const UPCGMetadata* InParentMetadataB)
{
	return WithMetadataLayer(PCGMetadataLayerID::Default, &FPCGMetadataLayer::InitializeOnSet, InOutKey, InParentKeyA, InParentMetadataA ? InParentMetadataA->GetConstMetadataLayer(PCGMetadataLayerID::Default) : nullptr, InParentKeyB, InParentMetadataB ? InParentMetadataB->GetConstMetadataLayer(PCGMetadataLayerID::Default) : nullptr);
}

PCGMetadataEntryKey UPCGMetadata::GetParentKey(PCGMetadataEntryKey LocalItemKey) const
{
	return WithConstMetadataLayer(PCGMetadataLayerID::Default, &FPCGMetadataLayer::GetParentKey, LocalItemKey);
}

void UPCGMetadata::GetParentKeys(TArrayView<PCGMetadataEntryKey> LocalItemKeys, const TBitArray<>* Mask) const
{
	return WithConstMetadataLayer(PCGMetadataLayerID::Default, &FPCGMetadataLayer::GetParentKeys, LocalItemKeys, Mask);
}

void UPCGMetadata::MergePointAttributes(const FPCGPoint& InPointA, const FPCGPoint& InPointB, FPCGPoint& OutPoint, EPCGMetadataOp Op)
{
	MergeAttributes(InPointA.MetadataEntry, this, InPointB.MetadataEntry, this, OutPoint.MetadataEntry, Op);
}

void UPCGMetadata::MergePointAttributesSubset(const FPCGPoint& InPointA, const UPCGMetadata* InMetadataA, const UPCGMetadata* InMetadataSubsetA, const FPCGPoint& InPointB, const UPCGMetadata* InMetadataB, const UPCGMetadata* InMetadataSubsetB, FPCGPoint& OutPoint, EPCGMetadataOp Op)
{
	MergeAttributesSubset(InPointA.MetadataEntry, InMetadataA, InMetadataSubsetA, InPointB.MetadataEntry, InMetadataB, InMetadataSubsetB, OutPoint.MetadataEntry, Op);
}

void UPCGMetadata::MergeAttributes(PCGMetadataEntryKey InKeyA, const UPCGMetadata* InMetadataA, PCGMetadataEntryKey InKeyB, const UPCGMetadata* InMetadataB, PCGMetadataEntryKey& OutKey, EPCGMetadataOp Op)
{
	MergeAttributesSubset(InKeyA, InMetadataA, InMetadataA, InKeyB, InMetadataB, InMetadataB, OutKey, Op);
}

void UPCGMetadata::MergeAttributesSubset(PCGMetadataEntryKey InKeyA, const UPCGMetadata* InMetadataA, const UPCGMetadata* InMetadataSubsetA, PCGMetadataEntryKey InKeyB, const UPCGMetadata* InMetadataB, const UPCGMetadata* InMetadataSubsetB, PCGMetadataEntryKey& OutKey, EPCGMetadataOp Op)
{
	// TODO Support more levels?
	const FPCGMetadataLayer* InMetadataLayerA = InMetadataA->GetConstMetadataLayer(PCGMetadataLayerID::Default);
	const FPCGMetadataLayer* InMetadataLayerSubsetA = InMetadataSubsetA->GetConstMetadataLayer(PCGMetadataLayerID::Default);
	const FPCGMetadataLayer* InMetadataLayerB = InMetadataB->GetConstMetadataLayer(PCGMetadataLayerID::Default);
	const FPCGMetadataLayer* InMetadataLayerSubsetB = InMetadataSubsetB->GetConstMetadataLayer(PCGMetadataLayerID::Default);

	return WithMetadataLayer(PCGMetadataLayerID::Default, &FPCGMetadataLayer::MergeAttributesSubset, InKeyA, InMetadataLayerA, InMetadataLayerSubsetA, InKeyB, InMetadataLayerB, InMetadataLayerSubsetB, OutKey, Op); 
}

void UPCGMetadata::ResetWeightedAttributes(PCGMetadataEntryKey& OutKey)
{
	return WithMetadataLayer(PCGMetadataLayerID::Default, &FPCGMetadataLayer::ResetWeightedAttributes, OutKey);
}

void UPCGMetadata::AccumulateWeightedAttributes(PCGMetadataEntryKey InKey, const UPCGMetadata* InMetadata, float Weight, bool bSetNonInterpolableAttributes, PCGMetadataEntryKey& OutKey)
{
	// TODO: Support other levels?
	return WithMetadataLayer(PCGMetadataLayerID::Default, &FPCGMetadataLayer::AccumulateWeightedAttributes, InKey, InMetadata ? InMetadata->GetConstMetadataLayer(PCGMetadataLayerID::Default) : nullptr, Weight, bSetNonInterpolableAttributes, OutKey);
}

void UPCGMetadata::ComputePointWeightedAttribute(FPCGPoint& OutPoint, const TArrayView<TPair<const FPCGPoint*, float>>& InWeightedPoints, const UPCGMetadata* InMetadata)
{
	// TODO: Support other levels?
	return WithMetadataLayer_Lambda(PCGMetadataLayerID::Default, [&](FPCGMetadataLayer* MetadataLayer)
	{
		PCGMetadataHelpers::ComputePointWeightedAttribute(MetadataLayer, OutPoint, InWeightedPoints, InMetadata->GetConstMetadataLayer(PCGMetadataLayerID::Default));
	});
}

void UPCGMetadata::ComputeWeightedAttribute(PCGMetadataEntryKey& OutKey, const TArrayView<TPair<PCGMetadataEntryKey, float>>& InWeightedKeys, const UPCGMetadata* InMetadata)
{
	if (!InMetadata || InWeightedKeys.IsEmpty())
	{
		return;
	}

	// TODO: Support other levels?
	return WithMetadataLayer(PCGMetadataLayerID::Default, &FPCGMetadataLayer::ComputeWeightedAttribute, OutKey, InWeightedKeys, InMetadata->GetConstMetadataLayer(PCGMetadataLayerID::Default));
}

int64 UPCGMetadata::GetItemKeyCountForParent() const
{
	return WithConstMetadataLayer(PCGMetadataLayerID::Default, &FPCGMetadataLayer::GetItemKeyCountForParent);
}

void UPCGMetadata::SetAttributes(PCGMetadataEntryKey InKey, const UPCGMetadata* InMetadata, PCGMetadataEntryKey& OutKey)
{
	if (!InMetadata)
	{
		return;
	}

	// TODO: Support other levels?
	return WithMetadataLayer_Lambda(PCGMetadataLayerID::Default, [&InKey, InMetadataLayer = InMetadata->GetConstMetadataLayer(PCGMetadataLayerID::Default), &OutKey](FPCGMetadataLayer* MetadataLayer)
	{
		return MetadataLayer->SetAttributes(InKey, InMetadataLayer, OutKey);
	});
}

void UPCGMetadata::SetPointAttributes(const TArrayView<const FPCGPoint>& InPoints, const UPCGMetadata* InMetadata, const TArrayView<FPCGPoint>& OutPoints, FPCGContext* OptionalContext)
{
	if (!InMetadata || InMetadata->GetAttributeCount() == 0 || GetAttributeCount() == 0)
	{
		return;
	}

	// TODO: Support other levels?
	return WithMetadataLayer_Lambda(PCGMetadataLayerID::Default, [&](FPCGMetadataLayer* MetadataLayer)
	{
		PCGMetadataHelpers::SetPointAttributes(MetadataLayer, InPoints, InMetadata->GetConstMetadataLayer(PCGMetadataLayerID::Default), OutPoints, OptionalContext);
	});
}

void UPCGMetadata::SetAttributes(const TArrayView<const PCGMetadataEntryKey>& InOriginalKeys, const UPCGMetadata* InMetadata, const TArrayView<PCGMetadataEntryKey>* InOutOptionalKeys, FPCGContext* OptionalContext)
{
	if (!InMetadata || InMetadata->GetAttributeCount() == 0 || GetAttributeCount() == 0 || InOriginalKeys.IsEmpty())
	{
		return;
	}

	// TODO: Support other levels?
	return WithMetadataLayer_Lambda(PCGMetadataLayerID::Default, [&](FPCGMetadataLayer* MetadataLayer)
	{
		return MetadataLayer->SetAttributes(InOriginalKeys, InMetadata->GetConstMetadataLayer(PCGMetadataLayerID::Default), InOutOptionalKeys, OptionalContext);
	});
}

void UPCGMetadata::SetAttributes(const TArrayView<const PCGMetadataEntryKey>& InKeys, const UPCGMetadata* InMetadata, const TArrayView<PCGMetadataEntryKey>& OutKeys, FPCGContext* OptionalContext)
{
	SetAttributes(InKeys, InMetadata, &OutKeys, OptionalContext);
}

void UPCGMetadata::MergeAttributesByKey(int64 KeyA, const UPCGMetadata* MetadataA, int64 KeyB, const UPCGMetadata* MetadataB, int64 TargetKey, EPCGMetadataOp Op, int64& OutKey)
{
	OutKey = TargetKey;
	MergeAttributes(KeyA, MetadataA, KeyB, MetadataB, OutKey, Op);
}

void UPCGMetadata::SetAttributesByKey(int64 Key, const UPCGMetadata* Metadata, int64 TargetKey, int64& OutKey)
{
	OutKey = TargetKey;
	SetAttributes(Key, Metadata, OutKey);
}

void UPCGMetadata::ResetWeightedAttributesByKey(int64 TargetKey, int64& OutKey)
{
	OutKey = TargetKey;
	ResetWeightedAttributes(OutKey);
}

void UPCGMetadata::AccumulateWeightedAttributesByKey(PCGMetadataEntryKey Key, const UPCGMetadata* Metadata, float Weight, bool bSetNonInterpolableAttributes, int64 TargetKey, int64& OutKey)
{
	OutKey = TargetKey;
	AccumulateWeightedAttributes(Key, Metadata, Weight, bSetNonInterpolableAttributes, OutKey);
}

void UPCGMetadata::MergePointAttributes(const FPCGPoint& PointA, const UPCGMetadata* MetadataA, const FPCGPoint& PointB, const UPCGMetadata* MetadataB, UPARAM(ref) FPCGPoint& TargetPoint, EPCGMetadataOp Op)
{
	MergeAttributes(PointA.MetadataEntry, MetadataA, PointB.MetadataEntry, MetadataB, TargetPoint.MetadataEntry, Op);
}

void UPCGMetadata::SetPointAttributes(const FPCGPoint& Point, const UPCGMetadata* Metadata, FPCGPoint& OutPoint)
{
	SetAttributes(Point.MetadataEntry, Metadata, OutPoint.MetadataEntry);
}

void UPCGMetadata::ResetPointWeightedAttributes(FPCGPoint& OutPoint)
{
	ResetWeightedAttributes(OutPoint.MetadataEntry);
}

void UPCGMetadata::AccumulatePointWeightedAttributes(const FPCGPoint& InPoint, const UPCGMetadata* InMetadata, float Weight, bool bSetNonInterpolableAttributes, FPCGPoint& OutPoint)
{
	AccumulateWeightedAttributes(InPoint.MetadataEntry, InMetadata, Weight, bSetNonInterpolableAttributes, OutPoint.MetadataEntry);
}

void UPCGMetadata::SetLastCachedSelectorOnOwner(FName AttributeName)
{
	if (UPCGData* OwnerData = Cast<UPCGData>(GetOuter()))
	{
		FPCGAttributePropertyInputSelector Selector;
		Selector.SetAttributeName(AttributeName);
		OwnerData->SetLastSelector(Selector);
	}
}

void UPCGMetadata::SetupLayersFromOtherMetadataIfNeeded(const UPCGMetadata* OtherMetadata)
{
	// Only do this if our outer is not a PCG data and we are not setuped.
	// To be used with caution, only with floating metadata.
	if (!OtherMetadata || OtherMetadata->DefaultLayer.IsDefault() || !DefaultLayer.IsDefault() || (GetOuter() && GetOuter()->IsA<UPCGData>()))
	{
		return;
	}

	for (const auto& It : OtherMetadata->MetadataLayers)
	{
		if (MetadataLayers.Contains(It.Key))
		{
			continue;
		}
		
		SetupLayer(It.Key, It.Key == OtherMetadata->DefaultLayer);
	}
}
