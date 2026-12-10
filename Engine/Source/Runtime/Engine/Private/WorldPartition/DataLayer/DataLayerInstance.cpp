// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WorldPartition/DataLayer/DataLayerInstance.h"

#include "Internationalization/Text.h"
#include "UObject/AssetRegistryTagsContext.h"
#include "UObject/UnrealType.h"
#include "WorldPartition/WorldPartitionLog.h"
#include "WorldPartition/WorldPartitionActorLoaderInterface.h"
#include "WorldPartition/DataLayer/DataLayerUtils.h"
#include "WorldPartition/DataLayer/DataLayerAsset.h"
#include "WorldPartition/DataLayer/WorldDataLayers.h"
#include "WorldPartition/DataLayer/WorldDataLayersActorDesc.h"
#include "WorldPartition/DataLayer/DataLayerInstanceWithAsset.h"
#include "WorldPartition/DataLayer/ExternalDataLayerInstance.h"
#include "WorldPartition/ErrorHandling/WorldPartitionStreamingGenerationErrorHandler.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryHelpers.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DataLayerInstance)

#define LOCTEXT_NAMESPACE "DataLayer"

UDataLayerInstance::UDataLayerInstance(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
#if WITH_EDITORONLY_DATA
	, bIsVisible(true)
	, bIsInitiallyVisible(true)
	, bIsInitiallyLoadedInEditor(true)
	, bIsLoadedInEditor(true)
	, bIsLocked(false)
	, OverrideBlockOnSlowStreaming(EOverrideBlockOnSlowStreaming::NoOverride)
	, StreamingPriority(0)
#endif
	, InitialRuntimeState(EDataLayerRuntimeState::Unloaded)
{}

void UDataLayerInstance::PostLoad()
{
	Super::PostLoad();

#if WITH_EDITORONLY_DATA
	// Initialize bIsVisible with persistent flag bIsInitiallyVisible
	bIsVisible = bIsInitiallyVisible;
#endif

	if (Parent)
	{
		Parent->AddChild(this);
	}

	// Only apply the initial runtime state override cvar in the game world.
	// This is important to prevent modifying the serialized state of the data layer.
	if (!InitialRuntimeStateOverrideCVarName.IsNone() && GetOuterWorld() && GetOuterWorld()->IsGameWorld())
	{
		const IConsoleVariable* InitialRuntimeStateOverrideCVar = IConsoleManager::Get().FindConsoleVariable(*InitialRuntimeStateOverrideCVarName.ToString());
		if (InitialRuntimeStateOverrideCVar)
		{
			EDataLayerRuntimeState InitialRuntimeStateOverride = InitialRuntimeState;
			switch (InitialRuntimeStateOverrideCVar->GetInt())
			{
				case 0:
					InitialRuntimeStateOverride = EDataLayerRuntimeState::Unloaded;
					break;
				case 1:
					InitialRuntimeStateOverride = EDataLayerRuntimeState::Loaded;
					break;
				case 2:
					InitialRuntimeStateOverride = EDataLayerRuntimeState::Activated;
					break;
				default:
					break;
			}
			if (InitialRuntimeState != InitialRuntimeStateOverride)
			{
				UE_LOGF(LogWorldPartition, Log, "Overriding initial runtime state from %ls to %ls for DataLayerInstance: %ls",
						*StaticEnum<EDataLayerRuntimeState>()->GetDisplayNameTextByValue((int64)InitialRuntimeState).ToString(),
						*StaticEnum<EDataLayerRuntimeState>()->GetDisplayNameTextByValue((int64)InitialRuntimeStateOverride).ToString(),
						*GetDataLayerShortName());
			}
			InitialRuntimeState = InitialRuntimeStateOverride;
		}
	}
}

UWorld* UDataLayerInstance::GetOuterWorld() const
{
	return UObject::GetTypedOuter<UWorld>();
}

AWorldDataLayers* UDataLayerInstance::GetOuterWorldDataLayers() const
{
	check(GetOuterWorld());
	return GetOuterWorld()->GetWorldDataLayers();
}

AWorldDataLayers* UDataLayerInstance::GetDirectOuterWorldDataLayers() const
{
	// To retrieve the direct outer WorldDataLayers use UObject interface since UDataLayerInstance::GetTypedOuter<AWorldDataLayers>() won't compile.
	AWorldDataLayers* DirectOuterWorldDataLayers = this->UObject::GetTypedOuter<AWorldDataLayers>();
	return DirectOuterWorldDataLayers;
}

#if WITH_EDITOR
bool UDataLayerInstance::IsAsset() const
{
	// When using external packaging, Data Layer Instances are considered assets to allow using the asset logic for save dialogs, etc.
	// Also, they return true even if pending kill, in order to show up as deleted in these dialogs.
	return IsPackageExternal() && !GetPackage()->HasAnyFlags(RF_Transient) && !HasAnyFlags(RF_Transient | RF_ClassDefaultObject) && !GetPackage()->HasAnyPackageFlags(PKG_PlayInEditor);
}

namespace DataLayerInstance
{
	static const FName NAME_DataLayerInstanceName("DataLayerInstanceName");
	static const FName NAME_DataLayerInstanceParentName("DataLayerInstanceParentName");
	static const FName NAME_DataLayerInstanceAssetPath("DataLayerInstanceAssetPath");
	static const FName NAME_DataLayerInstanceIsPrivate("DataLayerInstanceIsPrivate");
	static const FName NAME_DataLayerInstanceIsIncludedInActorFilterDefault("DataLayerInstanceIsIncludedInActorFilterDefault");
	static const FName NAME_DataLayerInstancePrivateDataLayerSupportsActorFilter("DataLayerInstancePrivateDataLayerSupportsActorFilter");
	static const FName NAME_DataLayerInstancePrivateShortName("DataLayerInstancePrivateShortName");
	static const FName NAME_DataLayerInstanceInitialRuntimeState("DataLayerInstanceInitialRuntimeState");
};

void UDataLayerInstance::GetAssetRegistryTags(FAssetRegistryTagsContext Context) const
{
	Super::GetAssetRegistryTags(Context);

	if (IsPackageExternal())
	{
		// Set generic FPrimaryAssetId::PrimaryAssetDisplayNameTag
		Context.AddTag(FAssetRegistryTag(FPrimaryAssetId::PrimaryAssetDisplayNameTag, *GetDataLayerShortName(), FAssetRegistryTag::TT_Hidden));

		// Set DataLayerInstance specific tags
		Context.AddTag(FAssetRegistryTag(DataLayerInstance::NAME_DataLayerInstanceName, *GetFName().ToString(), FAssetRegistryTag::TT_Hidden));
		if (GetParent())
		{
			Context.AddTag(FAssetRegistryTag(DataLayerInstance::NAME_DataLayerInstanceParentName, *GetParent()->GetFName().ToString(), FAssetRegistryTag::TT_Hidden));
		}
		if (const UDataLayerAsset* DataLayerAsset = GetAsset())
		{
			Context.AddTag(FAssetRegistryTag(DataLayerInstance::NAME_DataLayerInstanceAssetPath, *DataLayerAsset->GetPathName(), FAssetRegistryTag::TT_Hidden));
			Context.AddTag(FAssetRegistryTag(DataLayerInstance::NAME_DataLayerInstanceIsPrivate, DataLayerAsset->IsPrivate() ? TEXT("1") : TEXT("0"), FAssetRegistryTag::TT_Hidden));
		}
		Context.AddTag(FAssetRegistryTag(DataLayerInstance::NAME_DataLayerInstanceIsIncludedInActorFilterDefault, IsIncludedInActorFilterDefault() ? TEXT("1") : TEXT("0"), FAssetRegistryTag::TT_Hidden));
		Context.AddTag(FAssetRegistryTag(DataLayerInstance::NAME_DataLayerInstancePrivateDataLayerSupportsActorFilter, SupportsActorFilters() ? TEXT("1") : TEXT("0"), FAssetRegistryTag::TT_Hidden));
		Context.AddTag(FAssetRegistryTag(DataLayerInstance::NAME_DataLayerInstancePrivateShortName, *GetDataLayerShortName(), FAssetRegistryTag::TT_Hidden));
		Context.AddTag(FAssetRegistryTag(DataLayerInstance::NAME_DataLayerInstanceInitialRuntimeState, *StaticEnum<EDataLayerRuntimeState>()->GetNameStringByValue(static_cast<int64>(InitialRuntimeState)), FAssetRegistryTag::TT_Hidden));
	}
}

bool UDataLayerInstance::GetAssetRegistryInfoFromPackage(FName InDataLayerInstancePackageName, FDataLayerInstanceDesc& OutDataLayerInstanceDesc)
{
	IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	TArray<FAssetData> Assets;
	AssetRegistry.GetAssetsByPackageName(InDataLayerInstancePackageName, Assets, true);
	check(Assets.Num() <= 1);
	if (Assets.Num() == 1)
	{
		return GetAssetRegistryInfoFromPackage(Assets[0], OutDataLayerInstanceDesc);
	}
	return false;
}

bool UDataLayerInstance::GetAssetRegistryInfoFromPackage(const FAssetData& InAsset, FDataLayerInstanceDesc& OutDataLayerInstanceDesc)
{
	// Same rule as FDataLayerInstanceDesc::Init: an asset-based class uses an asset even when none is set, so does any instance with an asset (a private one), a legacy UDeprecatedDataLayerInstance never does; without this the descriptor reads as a legacy editor data layer
	const UClass* InstanceClass = InAsset.GetClass();
	OutDataLayerInstanceDesc.bIsUsingAsset = InstanceClass && InstanceClass->IsChildOf<UDataLayerInstanceWithAsset>();
	FString Value;
	if (InAsset.GetTagValue(DataLayerInstance::NAME_DataLayerInstanceName, Value))
	{
		OutDataLayerInstanceDesc.Name = *Value;
	}
	if (InAsset.GetTagValue(DataLayerInstance::NAME_DataLayerInstanceParentName, Value))
	{
		OutDataLayerInstanceDesc.ParentName = *Value;
	}
	if (InAsset.GetTagValue(DataLayerInstance::NAME_DataLayerInstanceAssetPath, Value))
	{
		FName AssetPath = *Value;
		UAssetRegistryHelpers::FixupRedirectedAssetPath(AssetPath);
		OutDataLayerInstanceDesc.AssetPath = AssetPath;
		OutDataLayerInstanceDesc.bIsUsingAsset = true;
	}
	if (InAsset.GetTagValue(DataLayerInstance::NAME_DataLayerInstanceIsPrivate, Value))
	{
		OutDataLayerInstanceDesc.bIsPrivate = (Value == TEXT("1"));
	}
	if (InAsset.GetTagValue(DataLayerInstance::NAME_DataLayerInstanceIsIncludedInActorFilterDefault, Value))
	{
		OutDataLayerInstanceDesc.bIsIncludedInActorFilterDefault = (Value == TEXT("1"));
	}
	if (InAsset.GetTagValue(DataLayerInstance::NAME_DataLayerInstancePrivateDataLayerSupportsActorFilter, Value))
	{
		OutDataLayerInstanceDesc.bPrivateDataLayerSupportsActorFilter = (Value == TEXT("1"));
	}
	if (InAsset.GetTagValue(DataLayerInstance::NAME_DataLayerInstancePrivateShortName, Value))
	{
		OutDataLayerInstanceDesc.PrivateShortName = Value;
	}
	if (InAsset.GetTagValue(DataLayerInstance::NAME_DataLayerInstanceInitialRuntimeState, Value))
	{
		OutDataLayerInstanceDesc.InitialRuntimeState = static_cast<EDataLayerRuntimeState>(StaticEnum<EDataLayerRuntimeState>()->GetValueByNameString(Value));
	}
	return !OutDataLayerInstanceDesc.Name.IsNone();
}

void UDataLayerInstance::PreEditUndo()
{
	Super::PreEditUndo();
	bUndoIsLoadedInEditor = bIsLoadedInEditor;
}

void UDataLayerInstance::PostEditUndo()
{
	Super::PostEditUndo();
	if (bIsLoadedInEditor != bUndoIsLoadedInEditor)
	{
		IWorldPartitionActorLoaderInterface::RefreshLoadedState(true);
	}
}

void UDataLayerInstance::SetVisible(bool bInIsVisible)
{
	if (bIsVisible != bInIsVisible)
	{
		Modify(/*bAlwaysMarkDirty*/false);
		bIsVisible = bInIsVisible;
	}
}

void UDataLayerInstance::SetIsInitiallyVisible(bool bInIsInitiallyVisible)
{
	if (bIsInitiallyVisible != bInIsInitiallyVisible)
	{
		Modify();
		bIsInitiallyVisible = bInIsInitiallyVisible;
	}
}

void UDataLayerInstance::SetIsLoadedInEditor(bool bInIsLoadedInEditor, bool bInFromUserChange)
{
	if (bIsLoadedInEditor != bInIsLoadedInEditor)
	{
		Modify(false);
		bIsLoadedInEditor = bInIsLoadedInEditor;
		bIsLoadedInEditorChangedByUserOperation |= bInFromUserChange;
	}
}

bool UDataLayerInstance::IsEffectiveLoadedInEditor() const
{
	bool bResult = IsLoadedInEditor();

	const UDataLayerInstance* ParentDataLayer = GetParent();
	while (ParentDataLayer && bResult)
	{
		bResult = bResult && ParentDataLayer->IsLoadedInEditor();
		ParentDataLayer = ParentDataLayer->GetParent();
	}
	return bResult;
}

bool UDataLayerInstance::CanEditChange(const FProperty* InProperty) const
{
	if (!Super::CanEditChange(InProperty))
	{
		return false;
	}

	if (IsReadOnly())
	{
		return false;
	}

	if (InProperty->GetFName() == GET_MEMBER_NAME_CHECKED(UDataLayerInstance, InitialRuntimeState))
	{
		if (!IsRuntime())
		{
			return false;
		}
	}

	return true;
}

bool UDataLayerInstance::IsLocked(FText* OutReason) const
{
	if (bIsLocked)
	{
		if (OutReason)
		{
			*OutReason = LOCTEXT("DataLayerInstanceLocked", "Data layer instance is locked.");
		}
		return true;
	}

	// A data layer instance whose world has no WorldDataLayers can't be edited either
	const UWorld* OuterWorld = GetOuterWorld();
	const AWorldDataLayers* OuterWorldDataLayers = OuterWorld ? OuterWorld->GetWorldDataLayers() : nullptr;
	if (IsRuntime() && (!OuterWorldDataLayers || !OuterWorldDataLayers->GetAllowRuntimeDataLayerEditing()))
	{
		if (OutReason)
		{
			*OutReason = LOCTEXT("DataLayerRuntimeDataLayerEditingNotAllowed", "Runtime data layer editing is not allowed.");
		}
		return true;
	}

	return false;
}

void UDataLayerInstance::K2_IsReadOnly(bool& bOutIsReadOnly, FText& OutReason) const
{
	bOutIsReadOnly = IsReadOnly(&OutReason);
}

void UDataLayerInstance::K2_CanBeChildOf(const UDataLayerInstance* InParent, bool& bOutCanBeChildOf, FText& OutReason) const
{
	bOutCanBeChildOf = CanBeChildOf(InParent, &OutReason);
}

void UDataLayerInstance::K2_CanUserAddActors(bool& bOutCanUserAddActors, FText& OutReason) const
{
	bOutCanUserAddActors = CanUserAddActors(&OutReason);
}

void UDataLayerInstance::K2_CanUserRemoveActors(bool& bOutCanUserRemoveActors, FText& OutReason) const
{
	bOutCanUserRemoveActors = CanUserRemoveActors(&OutReason);
}

void UDataLayerInstance::K2_CanAddActor(AActor* Actor, bool& bOutCanAddActor, FText& OutReason) const
{
	bOutCanAddActor = CanAddActor(Actor, &OutReason);
}

void UDataLayerInstance::K2_CanRemoveActor(AActor* Actor, bool& bOutCanRemoveActor, FText& OutReason) const
{
	bOutCanRemoveActor = CanRemoveActor(Actor, &OutReason);
}

bool UDataLayerInstance::IsReadOnly(FText* OutReason) const
{
	const UWorld* World = GetWorld();
	if (!World || World->IsGameWorld())
	{
		if (OutReason)
		{
			*OutReason = LOCTEXT("DataLayerInstanceReadOnlyInGameWorld", "Data layer instance is read-only in game world.");
		}
		return true;
	}

	// Check if root External Data Layer is read-only
	const UExternalDataLayerInstance* ExternalDataLayerInstance = GetRootExternalDataLayerInstance();
	if (ExternalDataLayerInstance && (ExternalDataLayerInstance != this))
	{
		if (ExternalDataLayerInstance->IsReadOnly(OutReason))
		{
			return true;
		}
	}

	return IsLocked(OutReason);
}

const TCHAR* UDataLayerInstance::GetDataLayerIconName() const
{
	return FDataLayerUtils::GetDataLayerIconName(GetType());
}

bool UDataLayerInstance::CanUserAddActors(FText* OutReason) const
{
	return !IsReadOnly(OutReason);
}

bool UDataLayerInstance::CanUserRemoveActors(FText* OutReason) const
{
	return !IsReadOnly(OutReason);
}

bool UDataLayerInstance::CanAddActor(AActor* InActor, FText* OutReason) const
{
	if (!InActor)
	{
		if (OutReason)
		{
			*OutReason = LOCTEXT("CantAddActorInvalidActor", "Invalid actor.");
		}
		return false;
	}

	if (IsReadOnly(OutReason))
	{
		return false;
	}

	if (!InActor->CanAddDataLayer(this, OutReason))
	{
		return false;
	}

	const UExternalDataLayerInstance* ExternalDataLayerInstance = GetRootExternalDataLayerInstance();
	if (ExternalDataLayerInstance && (ExternalDataLayerInstance != this))
	{
		if (InActor->GetExternalDataLayerAsset() != ExternalDataLayerInstance->GetAsset())
		{
			if (OutReason)
			{
				*OutReason = LOCTEXT("CantAddActorMismatchRootExternalDataLayer", "Can't assign actors to a Data Layer child of an External Data Layer that is not already assigned to the actors");
			}
			return false;
		}
	}
	return true;
}

bool UDataLayerInstance::AddActor(AActor* InActor) const
{
	if (CanAddActor(InActor))
	{
		return PerformAddActor(InActor);
	}

	return false;
}

bool UDataLayerInstance::CanRemoveActor(AActor* InActor, FText* OutReason) const
{
	if (!InActor)
	{
		if (OutReason)
		{
			*OutReason = LOCTEXT("CantRemoveActorInvalidActor", "Invalid actor.");
		}
		return false;
	}

	if (IsReadOnly(OutReason))
	{
		return false;
	}

	if (!InActor->GetDataLayerInstances().Contains(this) && !InActor->GetDataLayerInstancesForLevel().Contains(this))
	{
		if (OutReason)
		{
			*OutReason = LOCTEXT("CantRemoveActorNotAssignedToDataLayer", "Actor is not assigned to data layer.");
		}
		return false;
	}

	return true;
}

bool UDataLayerInstance::RemoveActor(AActor* InActor) const
{
	if (CanRemoveActor(InActor))
	{
		return PerformRemoveActor(InActor);
	}

	return false;
}

// Validation helper: the data layers that would be ancestors of InDataLayerInstance under InNewParent, guarded against parent cycles.
// InDataLayerInstance may already be an ancestor of InNewParent: SetParent then first moves InNewParent to the root, which is reproduced here and reported through bOutNewParentIsDescendant
static TArray<const UDataLayerInstance*, TInlineAllocator<8>> GetProspectiveAncestors(const UDataLayerInstance* InDataLayerInstance, const UDataLayerInstance* InNewParent, bool* bOutNewParentIsDescendant = nullptr)
{
	if (bOutNewParentIsDescendant)
	{
		*bOutNewParentIsDescendant = false;
	}
	TArray<const UDataLayerInstance*, TInlineAllocator<8>> ProspectiveAncestors;
	for (const UDataLayerInstance* Ancestor = InNewParent; Ancestor && !ProspectiveAncestors.Contains(Ancestor); Ancestor = Ancestor->GetParent())
	{
		if (Ancestor == InDataLayerInstance)
		{
			ProspectiveAncestors.Reset();
			ProspectiveAncestors.Add(InNewParent);
			if (bOutNewParentIsDescendant)
			{
				*bOutNewParentIsDescendant = true;
			}
			break;
		}
		ProspectiveAncestors.Add(Ancestor);
	}
	return ProspectiveAncestors;
}

// Validation helper: the ancestor whose load filter blocks InDataLayerInstance; the unfiltered-under-filtered warning is left to Validate
static const UDataLayerInstance* FindIncompatibleLoadFilterAncestor(const UDataLayerInstance* InDataLayerInstance, TConstArrayView<const UDataLayerInstance*> InAncestors)
{
	bool bIsError = false;
	const UDataLayerInstance* Ancestor = FDataLayerUtils::FindLoadFilterConflict(InDataLayerInstance, InAncestors, bIsError);
	return bIsError ? Ancestor : nullptr;
}
static const UDataLayerInstance* FindIncompatibleLoadFilterAncestor(const UDataLayerInstance* InDataLayerInstance, const UDataLayerInstance* InParent)
{
	return FindIncompatibleLoadFilterAncestor(InDataLayerInstance, GetProspectiveAncestors(InDataLayerInstance, InParent));
}

// Moving a data layer moves its descendants, which must also accept the new ancestors
static const UDataLayerInstance* FindDescendantIncompatibleWithNewParent(const UDataLayerInstance* InDataLayerInstance, TConstArrayView<const UDataLayerInstance*> InProspectiveAncestors)
{
	TSet<const UDataLayerInstance*> Visited;
	TArray<const UDataLayerInstance*, TInlineAllocator<16>> Children;
	InDataLayerInstance->ForEachChild([&Children](const UDataLayerInstance* Child) { Children.Add(Child); return true; });
	while (Children.Num())
	{
		const UDataLayerInstance* Descendant = Children.Pop();
		bool bAlreadyVisited = false;
		Visited.Add(Descendant, &bAlreadyVisited);
		if (bAlreadyVisited || (Descendant == InDataLayerInstance))
		{
			continue;
		}
		if (FindIncompatibleLoadFilterAncestor(Descendant, InProspectiveAncestors))
		{
			return Descendant;
		}
		Descendant->ForEachChild([&Children](const UDataLayerInstance* Child) { Children.Add(Child); return true; });
	}
	return nullptr;
}

bool UDataLayerInstance::CanBeChildOf(const UDataLayerInstance* InParent, FText* OutReason) const
{
	if (this == InParent)
	{
		if (OutReason)
		{
			*OutReason = LOCTEXT("ParentIsThis", "Can't parent to itself");
		}
		return false;
	}

	if (Parent == InParent)
	{
		if (OutReason)
		{
			*OutReason = LOCTEXT("SameParent", "Data Layer already has this parent");
		}
		return false;
	}

	// Check if root External Data Layer is the same for the parent
	if (const UExternalDataLayerInstance* ExternalDataLayerInstance = GetRootExternalDataLayerInstance())
	{
		if (!InParent || (InParent->GetRootExternalDataLayerInstance() != ExternalDataLayerInstance))
		{
			if (OutReason)
			{
				*OutReason = LOCTEXT("ParentHasDifferentRootExternalDataLayer", "Can't reparent Data Layer in a different root External Data Layer");
			}
			return false;
		}
	}

	if (InParent == nullptr)
	{
		// nullptr is considered a valid parent
		return true;
	}

	// Parenting under a descendant first moves that descendant to the root, which SetParent can't do inside an External Data Layer
	bool bNewParentIsDescendant = false;
	const TArray<const UDataLayerInstance*, TInlineAllocator<8>> ProspectiveAncestors = GetProspectiveAncestors(this, InParent, &bNewParentIsDescendant);
	if (bNewParentIsDescendant && !InParent->CanBeChildOf(nullptr))
	{
		if (OutReason)
		{
			*OutReason = FText::Format(LOCTEXT("ParentIsDescendantInExternalDataLayer", "Data Layer \"{0}\" is a descendant and can't be moved to the root of its External Data Layer"), FText::FromString(InParent->GetDataLayerShortName()));
		}
		return false;
	}

	if (!CanHaveParentDataLayerInstance())
	{
		if (OutReason)
		{
			*OutReason = FText::Format(LOCTEXT("ParentDataLayerUnsupported", "Data Layer \"{0}\" does not support parent data layers"), FText::FromString(GetDataLayerShortName()));
		}
		return false;
	}

	if (!InParent->CanHaveChildDataLayerInstance(this))
	{
		if (OutReason)
		{
			*OutReason = FText::Format(LOCTEXT("ChildDataLayerUnsuported", "Data Layer \"{0}\" does not support child data layers"), FText::FromString(InParent->GetDataLayerShortName()));
		}
		return false;
	}

	if (!IsParentDataLayerTypeCompatible(InParent, OutReason))
	{
		return false;
	}

	if (const UDataLayerInstance* IncompatibleDescendant = FindDescendantIncompatibleWithNewParent(this, ProspectiveAncestors))
	{
		if (OutReason)
		{
			*OutReason = FText::Format(LOCTEXT("DescendantLoadFilterIncompatibleWithParent", "Data Layer \"{0}\" with load filter '{1}' cannot be under Data Layer \"{2}\" or its ancestors"),
				FText::FromString(IncompatibleDescendant->GetDataLayerShortName()), UEnum::GetDisplayValueAsText(FDataLayerUtils::GetDataLayerLoadFilter(IncompatibleDescendant)), FText::FromString(InParent->GetDataLayerShortName()));
		}
		return false;
	}

	if (InParent->GetDirectOuterWorldDataLayers() != GetDirectOuterWorldDataLayers())
	{
		if (OutReason)
		{
			*OutReason = LOCTEXT("DifferentOuterWorldDataLayer", "Parent WorldDataLayers is a different from child WorldDataLayers");
		}
		return false;
	}

	return true;
}

bool UDataLayerInstance::IsParentDataLayerTypeCompatible(const UDataLayerInstance* InParent, FText* OutReasonText, IStreamingGenerationErrorHandler::EDataLayerHierarchyInvalidReason* OutReason) const
{
	if (InParent == nullptr)
	{
		return false;
	}

	if (const UDataLayerInstance* IncompatibleAncestor = FindIncompatibleLoadFilterAncestor(this, InParent))
	{
		if (OutReason)
		{
			*OutReason = IStreamingGenerationErrorHandler::EDataLayerHierarchyInvalidReason::IncompatibleLoadFilter;
		}
		if (OutReasonText)
		{
			*OutReasonText = FText::Format(LOCTEXT("LoadFilterIncompatibleWithAncestor", "Data Layer with load filter '{0}' cannot be under Data Layer \"{1}\" with load filter '{2}'"),
				UEnum::GetDisplayValueAsText(FDataLayerUtils::GetDataLayerLoadFilter(this)), FText::FromString(IncompatibleAncestor->GetDataLayerShortName()), UEnum::GetDisplayValueAsText(FDataLayerUtils::GetDataLayerLoadFilter(IncompatibleAncestor)));
		}
		return false;
	}

	if (!FDataLayerUtils::AreDataLayerTypesCompatible(InParent->GetType(), GetType(), InParent->IsA<UExternalDataLayerInstance>(), OutReasonText))
	{
		if (OutReason)
		{
			*OutReason = IStreamingGenerationErrorHandler::EDataLayerHierarchyInvalidReason::IncompatibleDataLayerType;
		}
		return false;
	}
	return true;
}

void UDataLayerInstance::SetInitialRuntimeState(EDataLayerRuntimeState InInitialRuntimeState)
{
	if (IsRuntime())
	{
		InitialRuntimeState = InInitialRuntimeState;
	}
}

bool UDataLayerInstance::SetParent(UDataLayerInstance* InParent)
{
	if (!CanBeChildOf(InParent))
	{
		return false;
	}

	check(CanHaveParentDataLayerInstance());

	Modify();

	// If we find ourself in the parent chain of the provided parent
	UDataLayerInstance* CurrentInstance = InParent;
	while (CurrentInstance)
	{
		if (CurrentInstance == this)
		{
			// Detach the parent from its parent; fails inside an External Data Layer, where detaching to the root isn't allowed
			if (!InParent->SetParent(nullptr))
			{
				return false;
			}
			break;
		}
		CurrentInstance = CurrentInstance->GetParent();
	};

	if (Parent)
	{
		Parent->RemoveChild(this);
	}
	Parent = InParent;
	if (Parent)
	{
		Parent->AddChild(this);
	}

	return true;
}

void UDataLayerInstance::OnRemovedFromWorldDataLayers()
{
	while (Children.Num())
	{
		// If can't reparent, move to root
		UDataLayerInstance* Child = Children[0];
		UDataLayerInstance* ChildNewParent = Child->CanBeChildOf(Parent) ? Parent.Get() : nullptr;
		if (!Child->SetParent(ChildNewParent))
		{
			// Neither is valid inside an External Data Layer, e.g. after a load filter changed or when removing its root: force the grandparent, which may be none
			UE_LOGF(LogWorldPartition, Warning, "Data Layer '%ls' has no valid parent after removing '%ls', forcing it under '%ls'", *Child->GetDataLayerFullName(), *GetDataLayerFullName(), Parent ? *Parent->GetDataLayerFullName() : TEXT("None"));
			Child->Modify();
			RemoveChild(Child);
			Child->Parent = Parent;
			if (Parent)
			{
				Parent->AddChild(Child);
			}
		}
	};

	if (Parent)
	{
		Parent->RemoveChild(this);
	}
}

void UDataLayerInstance::RemoveChild(UDataLayerInstance* InDataLayer)
{
	Modify(false);
	check(Children.Contains(InDataLayer));
	Children.RemoveSingle(InDataLayer);
}

FText UDataLayerInstance::GetDataLayerText(const UDataLayerInstance* InDataLayer)
{
	return InDataLayer ? FText::FromString(InDataLayer->GetDataLayerShortName()) : LOCTEXT("InvalidDataLayerShortName", "<None>");
}

bool UDataLayerInstance::Validate(IStreamingGenerationErrorHandler* ErrorHandler) const
{
	// No need to run the validation for game worlds
	UWorld* World = GetOuterWorld();
	if (World->IsGameWorld())
	{
		return true;
	}

	if (GetParent() != nullptr)
	{
		FText ReasonText;
		IStreamingGenerationErrorHandler::EDataLayerHierarchyInvalidReason Reason;
		if (!IsParentDataLayerTypeCompatible(GetParent(), &ReasonText, &Reason))
		{
			const UDataLayerInstance* MismatchedParent = (Reason == IStreamingGenerationErrorHandler::EDataLayerHierarchyInvalidReason::IncompatibleLoadFilter) ? FindIncompatibleLoadFilterAncestor(this, GetParent()) : GetParent();
			ErrorHandler->OnDataLayerHierarchyTypeMismatch(this, MismatchedParent, Reason);
			return false;
		}

		// The hierarchy is valid; the only conflict left is the warning for an unfiltered data layer under a server-only runtime ancestor
		bool bIsError = false;
		if (const UDataLayerInstance* FilteredAncestor = FDataLayerUtils::FindLoadFilterConflict<UDataLayerInstance>(this, GetProspectiveAncestors(this, GetParent()), bIsError))
		{
			ErrorHandler->OnDataLayerHierarchyTypeMismatch(this, FilteredAncestor, IStreamingGenerationErrorHandler::EDataLayerHierarchyInvalidReason::UnfilteredUnderFilteredDataLayer);
		}
	}

	return true;
}

bool UDataLayerInstance::CanBeInActorEditorContext() const
{
	return !IsReadOnly() && GetOuterWorldDataLayers()->ContainsDataLayer(this);
}

bool UDataLayerInstance::IsActorEditorContextCurrentColorized() const
{
	return GetOuterWorldDataLayers()->IsActorEditorContextCurrentColorized(this);
}

bool UDataLayerInstance::IsInActorEditorContext() const
{
	return GetOuterWorldDataLayers()->IsInActorEditorContext(this);
}

bool UDataLayerInstance::AddToActorEditorContext()
{
	return GetOuterWorldDataLayers()->AddToActorEditorContext(this);
}

bool UDataLayerInstance::RemoveFromActorEditorContext()
{
	return GetOuterWorldDataLayers()->RemoveFromActorEditorContext(this);
}

#endif

bool UDataLayerInstance::IsInitiallyVisible() const
{
#if WITH_EDITOR
	return bIsInitiallyVisible;
#else
	return false;
#endif
}

bool UDataLayerInstance::IsVisible() const
{
#if WITH_EDITOR
	return bIsVisible;
#else
	return false;
#endif
}

bool UDataLayerInstance::IsEffectiveVisible() const
{
#if WITH_EDITOR
	bool bResult = IsVisible();
	const UDataLayerInstance* ParentDataLayer = GetParent();
	while (ParentDataLayer && bResult)
	{
		bResult = bResult && ParentDataLayer->IsVisible();
		ParentDataLayer = ParentDataLayer->GetParent();
	}
	return bResult && IsEffectiveLoadedInEditor();
#else
	return false;
#endif
}

void UDataLayerInstance::ForEachChild(TFunctionRef<bool(const UDataLayerInstance*)> Operation) const
{
	for (const UDataLayerInstance* Child : Children)
	{
		if (!Operation(Child))
		{
			break;
		}
	}
}

void UDataLayerInstance::AddChild(UDataLayerInstance* InDataLayer)
{
	check(InDataLayer->GetDirectOuterWorldDataLayers() == GetDirectOuterWorldDataLayers())
	check(CanHaveChildDataLayerInstance(InDataLayer));
	Modify(false);
	checkSlow(!Children.Contains(InDataLayer));
	Children.Add(InDataLayer);
}

EDataLayerRuntimeState UDataLayerInstance::GetRuntimeState() const
{
	return GetOuterWorldDataLayers()->GetDataLayerRuntimeStateByName(GetFName());
}

EDataLayerRuntimeState UDataLayerInstance::GetEffectiveRuntimeState() const
{
	return GetOuterWorldDataLayers()->GetDataLayerEffectiveRuntimeStateByName(GetFName());
}

#undef LOCTEXT_NAMESPACE
