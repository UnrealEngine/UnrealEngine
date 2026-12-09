// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Elements/PCGDataFromEntity.h"

#include "Helpers/PCGEntityHelpers.h"
#include "Elements/PCGActorSelector.h"
#include "PCGGraphExecutionStateInterface.h"

#include "PCGContext.h"
#include "PCGParamData.h"
#include "Data/PCGBasePointData.h"
#include "Helpers/PCGHelpers.h"
#include "Helpers/PCGTagHelpers.h"
#include "Metadata/PCGMetadata.h"

#include "Bounded.h"
#include "Component.h"
#include "Entity.h"
#include "EntityVerseEngineSubsystem.h"
#include "SceneGraphUtil.h"
#include "SimulationEntity.h"
#include "TagComponent.h"
#include "TransformEntityComponent.h"
#include "VerseTagTypeInfo.h"
#include "Algo/Transform.h"
#include "Utils/ContentScopeRepository.h"
#include "VerseVM/VVMExecutionContext.h"

namespace PCGDataFromEntity
{
	class FElement : public IPCGElement
	{
	public:
		virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }

	protected:
		
		virtual bool ExecuteInternal(FPCGContext* Context) const override;
		void ForEachEntity(FPCGContext* Context, TFunctionRef<void(TNonNullPtr<verse::entity>)> Func) const;
		TFunction<bool(TNonNullPtr<verse::entity>)> CreateFilter(FPCGContext* Context) const;
		bool BuildOutput(FPCGContext* Context, const TArray<TNonNullPtr<verse::entity>>& Entities) const;

		bool BuildPointPerEntity(FPCGContext* Context, const TArray<TNonNullPtr<verse::entity>>& Entities) const;
		bool BuildPointPerComponent(FPCGContext* Context, const TArray<TNonNullPtr<verse::entity>>& Entities) const;
		bool BuildReferences(FPCGContext* Context, const TArray<TNonNullPtr<verse::entity>>& Entities) const;
		void AddEntityTags(verse::entity* Entity, UPCGMetadata* Metadata, int64 MetadataEntryIndex, const TSet<FName>& ReservedTags, TSet<FString>& OutTags) const;
	};

	const FLazyName EntityReferenceAttribute = "EntityReference";
	const FLazyName ComponentReferenceAttribute = "ComponentReference";

	// TODO: Is this needed?
	// Preserves the attribute names PCG has always produced for tags (the leaf of the class name with "_Tag" dropped and "_" read as "."), kept for that reason only
	FName GetTagAttributeName(const FVerseTagTypeInfo& Tag)
	{
		const UClass* TagClass = Tag.GetInternalType().Get();
		if (!TagClass)
		{
			return NAME_None;
		}

		FString Name = TagClass->GetName();
		Name.RemoveFromEnd(TEXT("_Tag"));
		Name.ReplaceInline(TEXT("_"), TEXT("."));

		int32 LastSeparatorIndex = 0;
		if (Name.FindLastChar(TEXT('.'), LastSeparatorIndex))
		{
			Name.RightChopInline(LastSeparatorIndex + 1);
		}
		return FName(Name);
	}
}

#if WITH_EDITOR
void UPCGDataFromEntitySettings::GetStaticTrackedKeys(FPCGSelectionKeyToSettingsMap& OutKeysToSettings, TArray<TObjectPtr<const UPCGGraph>>& OutVisitedGraphs) const
{
	if (DataSource == EPCGDataFromEntityDataSource::All)
	{
		// Track the class even for empty selections, so new entities and tag changes invalidate the query.
		OutKeysToSettings.FindOrAdd(FPCGSelectionKey(verse::entity::StaticClass())).Emplace(this, false);
	}
}
#endif

TArray<FPCGPinProperties> UPCGDataFromEntitySettings::InputPinProperties() const
{
	return {};
}

FPCGElementPtr UPCGDataFromEntitySettings::CreateElement() const
{
	return MakeShared<PCGDataFromEntity::FElement>();
}

FPCGDataTypeIdentifier UPCGDataFromEntitySettings::GetCurrentPinTypesID(const UPCGPin* InPin) const
{
	check(InPin);

	if (InPin->IsOutputPin())
	{
		if (Mode == EPCGDataFromEntityMode::PointPerEntity || Mode == EPCGDataFromEntityMode::PointPerComponent)
		{
			return FPCGDataTypeIdentifier{ EPCGDataType::Point };
		}
		else if (Mode == EPCGDataFromEntityMode::EntityReference || Mode == EPCGDataFromEntityMode::ComponentsReference)
		{
			return FPCGDataTypeIdentifier{ EPCGDataType::Param };
		}
	}

	// Implementation note: since we can have an input pin in some instances, we can't rely on the
	// base class to provide the proper output type, as this will override the values set in the OutputPinProperties.
	return InPin->Properties.AllowedTypes;
}

bool PCGDataFromEntity::FElement::ExecuteInternal(FPCGContext* Context) const
{
	check(Context);
	
	IPCGGraphExecutionSource* ExecutionSource = Context->ExecutionSource.Get();
	if (!ExecutionSource)
	{
		return true;
	}

	const UPCGDataFromEntitySettings* Settings = Context->GetInputSettings<UPCGDataFromEntitySettings>();
	check(Settings);

#if WITH_EDITOR
	if (const UPCGSettings* OriginalSettings = Context->GetOriginalSettings<UPCGSettings>())
	{
		TArray<TPair<FPCGSelectionKey, bool>> TrackingKeys;
		if (Settings->DataSource == EPCGDataFromEntityDataSource::Self)
		{
			if (const verse::entity* Entity = PCGEntityHelpers::GetEntity(ExecutionSource))
			{
				TrackingKeys.Emplace(FPCGSelectionKey::CreateFromObjectPtr(Entity), true);
			}
		}
	
		ExecutionSource->GetExecutionState().RegisterDynamicTracking(OriginalSettings, TrackingKeys);
	}
#endif

	TArray<TNonNullPtr<verse::entity>> Entities;

	TFunction<bool(TNonNullPtr<verse::entity>)> Filter = CreateFilter(Context);

	ForEachEntity(Context, [&Entities, &Filter](TNonNullPtr<verse::entity> Entity)
	{
		if(Filter(Entity))
		{
			Entities.Add(Entity);
		}
	});

	return BuildOutput(Context, Entities);
}

TFunction<bool(TNonNullPtr<verse::entity>)> PCGDataFromEntity::FElement::CreateFilter(FPCGContext* Context) const
{
	check(Context);
	
	const UPCGDataFromEntitySettings* Settings = Context->GetInputSettings<UPCGDataFromEntitySettings>();
	check(Settings);

	TArray<TFunction<bool(TNonNullPtr<verse::entity>)>> Filters;

	// Add ComponentClass filter if needed
	if (TSubclassOf<verse::component> ComponentClass = Settings->ComponentClass.Get())
	{
		Filters.Add([ComponentClass](TNonNullPtr<verse::entity> Entity)
		{
			return !!Entity->GetComponentByType(ComponentClass);
		});
	}

	// Add Bound filter if needed
	if (Settings->bMustOverlapSelf && Settings->DataSource != EPCGDataFromEntityDataSource::Self)
	{
		FBox Bounds = Context->ExecutionSource.Get()->GetExecutionState().GetBounds();
		Filters.Add([Bounds](TNonNullPtr<verse::entity> Entity)
		{
			FBoxSphereBounds EntityBounds;

			// @todo_pcg: for now we get the bounds of the entity without its children/owned entities but we might want to have an option on the settings at some point to control this
			if (UE::SceneGraphUtil::GetEntityBounds(Entity, EntityBounds, UE::SceneGraphUtil::FGetEntityBoundsOptions{ .bIncludeOwnedEntities = false }))
			{
				return EntityBounds.GetBox().Intersect(Bounds);
			}
			return false;
		});
	}

	// Return composite filter
	return [Filters = MoveTemp(Filters)](TNonNullPtr<verse::entity> Entity) 
	{ 
		for(const auto& Filter : Filters)
		{
			if (!Filter(Entity))
			{
				return false;
			}
		}

		return true; 
	};
}

void PCGDataFromEntity::FElement::ForEachEntity(FPCGContext* Context, TFunctionRef<void(TNonNullPtr<verse::entity>)> Func) const
{
	check(Context);
	IPCGGraphExecutionSource* ExecutionSource = Context->ExecutionSource.Get();
	check(ExecutionSource);
	
	const UPCGDataFromEntitySettings* Settings = Context->GetInputSettings<UPCGDataFromEntitySettings>();
	check(Settings);

	if (Settings->DataSource == EPCGDataFromEntityDataSource::Self)
	{
		if (verse::entity* entity = PCGEntityHelpers::GetEntity(ExecutionSource))
		{
			Func(entity);
		}
		else
		{
			PCGLog::LogWarningOnGraph(NSLOCTEXT("PCGDataFromEntitySettings", "MissingSelfEntity", "Self requires an entity execution target. Use All to query entities from an actor-based PCG source."), Context);
		}
	}
	else
	{
		check(Settings->DataSource == EPCGDataFromEntityDataSource::All);

		if (Settings->Tags.Num() > 0)
		{
			TArray<TNonNullPtr<verse::entity>> TaggedEntities = PCGEntityHelpers::FindEntitiesByTag(ExecutionSource, Settings->Tags);
			for (auto Entity : TaggedEntities)
			{
				Func(Entity);
			}
		}
		else
		{
			verse::simulation_entity* SimulationEntity = PCGEntityHelpers::GetSimulationEntity(Context->ExecutionSource.Get());
			if (!SimulationEntity)
			{
				return;
			}
			FForEachEntityHelper::ForEachEntityAndDescendants(SimulationEntity, [&Func](TNotNull<verse::entity*> Entity)
			{
				Func(Entity);
				return true;
			});
		}
	}
}

bool PCGDataFromEntity::FElement::BuildOutput(FPCGContext* Context, const TArray<TNonNullPtr<verse::entity>>& Entities) const
{
	const UPCGDataFromEntitySettings* Settings = Context->GetInputSettings<UPCGDataFromEntitySettings>();
	check(Settings);

	if (Settings->Mode == EPCGDataFromEntityMode::PointPerEntity)
	{
		return BuildPointPerEntity(Context, Entities);
	}
	else if (Settings->Mode == EPCGDataFromEntityMode::PointPerComponent)
	{
		return BuildPointPerComponent(Context, Entities);
	}
	else if (Settings->Mode == EPCGDataFromEntityMode::EntityReference || Settings->Mode == EPCGDataFromEntityMode::ComponentsReference)
	{
		return BuildReferences(Context, Entities);
	}

	return true;
}

void PCGDataFromEntity::FElement::AddEntityTags(verse::entity* Entity, UPCGMetadata* Metadata, int64 MetadataEntryIndex, const TSet<FName>& ReservedTags, TSet<FString>& OutTags) const
{
	if (verse::tag_component* TagComponent = Entity->GetComponentByType<verse::tag_component>())
	{
		for (auto It = TagComponent->CreateTypeInfoIterator(); It; ++It)
		{
			const FName TagName = GetTagAttributeName(*It);
			if (ReservedTags.Contains(TagName))
			{
				continue;
			}

			FString TagStr = TagName.ToString();
			OutTags.Add(TagStr);

			PCG::Private::SetAttributeFromTag(TagStr, Metadata, MetadataEntryIndex, PCG::Private::ESetAttributeFromTagFlags::CreateAttribute);
		}
	}
}

bool PCGDataFromEntity::FElement::BuildPointPerEntity(FPCGContext* Context, const TArray<TNonNullPtr<verse::entity>>& Entities) const
{
	if (Entities.IsEmpty())
	{
		return true;
	}

	const UPCGDataFromEntitySettings* Settings = Context->GetInputSettings<UPCGDataFromEntitySettings>();
	check(Settings);

	UPCGBasePointData* PointData = FPCGContext::NewPointData_AnyThread(Context);
	PointData->SetNumPoints(Entities.Num());
	PointData->AllocateProperties(EPCGPointNativeProperties::Transform | EPCGPointNativeProperties::Seed | EPCGPointNativeProperties::BoundsMin | EPCGPointNativeProperties::BoundsMax | EPCGPointNativeProperties::MetadataEntry);

	FPCGPointValueRanges PointRange(PointData, /*bAllocate=*/false);

	UPCGMetadata* Metadata = PointData->MutableMetadata();
	FPCGMetadataAttribute<FSoftObjectPath>* EntityReference = Metadata->CreateAttribute(PCGDataFromEntity::EntityReferenceAttribute, FSoftObjectPath(), /*bAllowsInterpolation=*/false, /*bOverrideParent=*/false);

	TSet<FName> ReservedTags;
	ReservedTags.Add(PCGDataFromEntity::EntityReferenceAttribute);

	TSet<FString> Tags;

	for (int32 Index = 0; Index < Entities.Num(); ++Index)
	{
		TNonNullPtr<verse::entity> Entity = Entities[Index];

		const int64 Entry = Metadata->AddEntry();
		PointRange.MetadataEntryRange[Index] = Entry;

		// Set Tag Attributes
		AddEntityTags(Entity, Metadata, Entry, ReservedTags, Tags);

		// Set Entity Reference Attribute
		EntityReference->SetValue(Entry, FSoftObjectPath(Entity));

		FTransform Transform;
		if (UE::SceneGraphUtil::GetEntityTransform(Entity, Transform))
		{
			PointRange.TransformRange[Index] = Transform;

			const FVector Position = Transform.GetLocation();
			PointRange.SeedRange[Index] = PCGHelpers::ComputeSeed((int)Position.X, (int)Position.Y, (int)Position.Z);
		}

		// @todo_pcg: for now we get the bounds of the entity without its children/owned entities but we might want to have an option on the settings at some point to control this
		FBox SelfBounds = UE::SceneGraphAPI::GetSelfLocalBounds(Entity);
		if (SelfBounds.IsValid)
		{
			PointRange.BoundsMinRange[Index] = SelfBounds.Min;
			PointRange.BoundsMaxRange[Index] = SelfBounds.Max;
		}
	}

	FPCGAttributePropertySelector LastSelector;
	LastSelector.SetAttributeName(PCGDataFromEntity::EntityReferenceAttribute);
	PointData->SetLastSelector(LastSelector);

	FPCGTaggedData& TaggedData = Context->OutputData.TaggedData.Emplace_GetRef();
	TaggedData.Data = PointData;
	TaggedData.Tags = MoveTemp(Tags);

	return true;
}

bool PCGDataFromEntity::FElement::BuildPointPerComponent(FPCGContext* Context, const TArray<TNonNullPtr<verse::entity>>& Entities) const
{
	if (Entities.IsEmpty())
	{
		return true;
	}

	const UPCGDataFromEntitySettings* Settings = Context->GetInputSettings<UPCGDataFromEntitySettings>();
	check(Settings);

	// Filter entities that don't have matching component class
	const TSubclassOf<verse::component> ComponentClass = Settings->ComponentClass.Get() ? Settings->ComponentClass.Get() : verse::transform_component::StaticClass();
	TArray<TKeyValuePair<verse::entity*, verse::component*>> EntitiesToComponents;
	for (const auto& Entity : Entities)
	{
		if (verse::component* Component = Entity->GetComponentByType(ComponentClass))
		{
			EntitiesToComponents.Add({ Entity.Get(), Component });
		}
	}

	UPCGBasePointData* PointData = FPCGContext::NewPointData_AnyThread(Context);

	PointData->SetNumPoints(EntitiesToComponents.Num());
	PointData->AllocateProperties(EPCGPointNativeProperties::Transform | EPCGPointNativeProperties::Seed | EPCGPointNativeProperties::BoundsMin | EPCGPointNativeProperties::BoundsMax | EPCGPointNativeProperties::MetadataEntry);

	FPCGPointValueRanges PointRange(PointData, /*bAllocate=*/false);

	UPCGMetadata* Metadata = PointData->MutableMetadata();
	FPCGMetadataAttribute<FSoftObjectPath>* ComponentReference = Metadata->CreateAttribute(PCGDataFromEntity::ComponentReferenceAttribute, FSoftObjectPath(), /*bAllowsInterpolation=*/false, /*bOverrideParent=*/false);

	TSet<FName> ReservedTags;
	ReservedTags.Add(PCGDataFromEntity::ComponentReferenceAttribute);

	TSet<FString> Tags;

	for (int32 Index = 0; Index < EntitiesToComponents.Num(); ++Index)
	{
		verse::entity* Entity = EntitiesToComponents[Index].Key;
		verse::component* Component = EntitiesToComponents[Index].Value;
		
		const int64 Entry = Metadata->AddEntry();
		PointRange.MetadataEntryRange[Index] = Entry;

		// Set Tag Attributes
		AddEntityTags(Entity, Metadata, Entry, ReservedTags, Tags);

		// Set Comopnent Reference Attribute
		ComponentReference->SetValue(Entry, FSoftObjectPath(Component));

		FTransform Transform;
		if (UE::SceneGraphUtil::GetEntityTransform(Entity, Transform))
		{
			PointRange.TransformRange[Index] = Transform;

			const FVector Position = Transform.GetLocation();
			PointRange.SeedRange[Index] = PCGHelpers::ComputeSeed((int)Position.X, (int)Position.Y, (int)Position.Z);
		}

		const verse::FExecutionContext& ActiveContext = verse::FExecutionContext::GetActiveContext();
		if (Component->GetClass()->ImplementsInterface(verse::bounded::StaticClass()))
		{
			UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(Entity));
			const TInterfaceInstance<verse::bounded> Bounded(const_cast<verse::component*>(static_cast<const verse::component*>(Component)));
			FBoundedBox BoundedBox;
			Bounded->GetBoundedLocalBox(ActiveContext, BoundedBox);
			if (BoundedBox.bValid)
			{
				FBox Box = FBoundedBox::ToFBox(BoundedBox);
				PointRange.BoundsMinRange[Index] = Box.Min;
				PointRange.BoundsMaxRange[Index] = Box.Max;
			}
		}
	}

	FPCGAttributePropertySelector LastSelector;
	LastSelector.SetAttributeName(PCGDataFromEntity::ComponentReferenceAttribute);
	PointData->SetLastSelector(LastSelector);

	FPCGTaggedData& TaggedData = Context->OutputData.TaggedData.Emplace_GetRef();
	TaggedData.Data = PointData;
	TaggedData.Tags = MoveTemp(Tags);

	return true;
}

bool PCGDataFromEntity::FElement::BuildReferences(FPCGContext* Context, const TArray<TNonNullPtr<verse::entity>>& Entities) const
{
	if (Entities.IsEmpty())
	{
		return true;
	}

	const UPCGDataFromEntitySettings* Settings = Context->GetInputSettings<UPCGDataFromEntitySettings>();
	check(Settings);

	const bool bCreateComponentReferences = (Settings->Mode == EPCGDataFromEntityMode::ComponentsReference);

	UPCGParamData* ParamData = FPCGContext::NewObject_AnyThread<UPCGParamData>(Context);
	UPCGMetadata* Metadata = ParamData->MutableMetadata();

	FPCGMetadataAttribute<FSoftObjectPath>* EntityReference = Metadata->CreateAttribute(PCGDataFromEntity::EntityReferenceAttribute, FSoftObjectPath(), /*bAllowsInterpolation=*/false, /*bOverrideParent=*/false);
	FPCGMetadataAttribute<FSoftObjectPath>* ComponentReference = bCreateComponentReferences ? Metadata->CreateAttribute(PCGDataFromEntity::ComponentReferenceAttribute, FSoftObjectPath(), /*bAllowsInterpolation=*/false, /*bOverrideParent=*/false) : nullptr;

	TSet<FName> ReservedTags;
	ReservedTags.Add(PCGDataFromEntity::EntityReferenceAttribute);
	ReservedTags.Add(PCGDataFromEntity::ComponentReferenceAttribute);

	TSet<FString> Tags;

	for (const auto& Entity : Entities)
	{
		if (!ComponentReference)
		{
			const int64 EntryKey = ParamData->MutableMetadata()->AddEntry();

			// Set Tag Attributes
			AddEntityTags(Entity, Metadata, EntryKey, ReservedTags, Tags);

			// Set Entity Reference Attribute
			EntityReference->SetValue(EntryKey, FSoftObjectPath(Entity));
		}
		else
		{
			UClass* ComponentClass = Settings->ComponentClass.Get() ? Settings->ComponentClass.Get() : verse::transform_component::StaticClass();
			FForEachEntityComponentHelper::ForEachComponent(Entity, [this, ComponentClass, EntityReference, ComponentReference, ParamData, Entity, &ReservedTags, &Tags](TNotNull<verse::component*> Component)
			{
				if (Component->IsA(ComponentClass))
				{
					const int64 EntryKey = ParamData->MutableMetadata()->AddEntry();
					
					// Set Tag Attributes
					AddEntityTags(Entity, ParamData->MutableMetadata(), EntryKey, ReservedTags, Tags);

					// Set Entity Reference Attribute
					EntityReference->SetValue(EntryKey, FSoftObjectPath(Entity));
					
					// Set Component Reference Attribute
					ComponentReference->SetValue(EntryKey, FSoftObjectPath(Component));
				}
				return true;
			});
		}
	}

	FPCGAttributePropertySelector LastSelector;
	LastSelector.SetAttributeName(bCreateComponentReferences ? PCGDataFromEntity::ComponentReferenceAttribute : PCGDataFromEntity::EntityReferenceAttribute);
	ParamData->SetLastSelector(LastSelector);

	FPCGTaggedData& TaggedData = Context->OutputData.TaggedData.Emplace_GetRef();
	TaggedData.Data = ParamData;
	TaggedData.Tags = MoveTemp(Tags);

	return true;
}
