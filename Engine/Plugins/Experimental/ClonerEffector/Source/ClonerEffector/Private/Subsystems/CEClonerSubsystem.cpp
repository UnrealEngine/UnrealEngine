// Copyright Epic Games, Inc. All Rights Reserved.

#include "Subsystems/CEClonerSubsystem.h"

#include "Cloner/CEClonerActor.h"
#include "Cloner/CEClonerComponent.h"
#include "Cloner/Attachments/CEClonerAttachmentTreeBehavior.h"
#include "Cloner/Attachments/CEClonerSceneTreeCustomResolver.h"
#include "Cloner/Extensions/CEClonerEffectorExtension.h"
#include "Cloner/Extensions/CEClonerExtensionBase.h"
#include "Cloner/Layouts/CEClonerCircleLayout.h"
#include "Cloner/Layouts/CEClonerCylinderLayout.h"
#include "Cloner/Layouts/CEClonerGridLayout.h"
#include "Cloner/Layouts/CEClonerHoneycombLayout.h"
#include "Cloner/Layouts/CEClonerLayoutBase.h"
#include "Cloner/Layouts/CEClonerLineLayout.h"
#include "Cloner/Layouts/CEClonerMeshLayout.h"
#include "Cloner/Layouts/CEClonerSphereRandomLayout.h"
#include "Cloner/Layouts/CEClonerSphereUniformLayout.h"
#include "Cloner/Layouts/CEClonerSplineLayout.h"
#include "Cloner/Logs/CEClonerLogs.h"
#include "Engine/Engine.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "UObject/Class.h"
#include "UObject/UObjectIterator.h"
#include "Utilities/CEClonerEffectorUtilities.h"

#if WITH_EDITOR
#include "Editor.h"
#include "ScopedTransaction.h"
#endif

UCEClonerSubsystem::FOnSubsystemInitialized UCEClonerSubsystem::OnSubsystemInitializedDelegate;
UCEClonerSubsystem::FOnClonerSetEnabled UCEClonerSubsystem::OnClonerSetEnabledDelegate;
UCEClonerSubsystem::FOnGetSceneTreeResolver UCEClonerSubsystem::OnGetSceneTreeResolverDelegate;

#define LOCTEXT_NAMESPACE "CEEffectorSubsystem"

UCEClonerSubsystem* UCEClonerSubsystem::Get()
{
	if (GEngine)
	{
		return GEngine->GetEngineSubsystem<UCEClonerSubsystem>();
	}

	return nullptr;
}

void UCEClonerSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	// Register them here to match old order of layout enum
	RegisterLayoutClass(UCEClonerGridLayout::StaticClass());
	RegisterLayoutClass(UCEClonerLineLayout::StaticClass());
	RegisterLayoutClass(UCEClonerCircleLayout::StaticClass());
	RegisterLayoutClass(UCEClonerCylinderLayout::StaticClass());
	RegisterLayoutClass(UCEClonerSphereUniformLayout::StaticClass());
	RegisterLayoutClass(UCEClonerHoneycombLayout::StaticClass());
	RegisterLayoutClass(UCEClonerMeshLayout::StaticClass());
	RegisterLayoutClass(UCEClonerSplineLayout::StaticClass());
	RegisterLayoutClass(UCEClonerSphereRandomLayout::StaticClass());

	// Scan for new layouts
	ScanForRegistrableClasses();

	// Tree implementation
	{
		TFunction<TSharedRef<ICEClonerAttachmentTreeBehavior>()> GroupImplCreator = []()
		{
			return MakeShared<FCEClonerAttachmentGroupBehavior>();
		};
		RegisterAttachmentTreeBehavior(TEXT("Group"), GroupImplCreator);
		
		TFunction<TSharedRef<ICEClonerAttachmentTreeBehavior>()> FlatImplCreator = []()
		{
			return MakeShared<FCEClonerAttachmentFlatBehavior>();
		};
		RegisterAttachmentTreeBehavior(TEXT("Flat"), FlatImplCreator);
	}

	OnSubsystemInitializedDelegate.Broadcast();

	FWorldDelegates::OnWorldCleanup.AddUObject(this, &UCEClonerSubsystem::OnWorldCleanup);
}

void UCEClonerSubsystem::Deinitialize()
{
	Super::Deinitialize();

	FWorldDelegates::OnWorldCleanup.RemoveAll(this);
}

bool UCEClonerSubsystem::RegisterLayoutClass(UClass* InClonerLayoutClass)
{
	if (!IsValid(InClonerLayoutClass))
	{
		return false;
	}

	if (!InClonerLayoutClass->IsChildOf(UCEClonerLayoutBase::StaticClass())
		|| InClonerLayoutClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
	{
		return false;
	}

	if (IsLayoutClassRegistered(InClonerLayoutClass))
	{
		return false;
	}

	const UCEClonerLayoutBase* CDO = InClonerLayoutClass->GetDefaultObject<UCEClonerLayoutBase>();

	if (!CDO)
	{
		return false;
	}

	// Check niagara asset is valid
	if (!CDO->IsLayoutValid())
	{
		return false;
	}

	// Does not overwrite existing layouts
	const FName LayoutName = CDO->GetLayoutName();
	if (LayoutName.IsNone() || LayoutClasses.Contains(LayoutName))
	{
		return false;
	}

	LayoutClasses.Add(LayoutName, CDO->GetClass());

	return true;
}

bool UCEClonerSubsystem::UnregisterLayoutClass(UClass* InClonerLayoutClass)
{
	if (!IsValid(InClonerLayoutClass))
	{
		return false;
	}

	TSubclassOf<UCEClonerLayoutBase> LayoutClass(InClonerLayoutClass);
	if (const FName* LayoutName = LayoutClasses.FindKey(LayoutClass))
	{
		LayoutClasses.Remove(*LayoutName);
		return true;
	}

	return false;
}

bool UCEClonerSubsystem::IsLayoutClassRegistered(UClass* InClonerLayoutClass)
{
	if (!IsValid(InClonerLayoutClass))
	{
		return false;
	}

	TSubclassOf<UCEClonerLayoutBase> LayoutClass(InClonerLayoutClass);
	if (const FName* LayoutName = LayoutClasses.FindKey(LayoutClass))
	{
		return true;
	}

	return false;
}

bool UCEClonerSubsystem::RegisterExtensionClass(UClass* InClass)
{
	if (!IsValid(InClass))
	{
		return false;
	}

	if (!InClass->IsChildOf(UCEClonerExtensionBase::StaticClass())
		|| InClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
	{
		return false;
	}

	if (IsExtensionClassRegistered(InClass))
	{
		return false;
	}

	const UCEClonerExtensionBase* CDO = InClass->GetDefaultObject<UCEClonerExtensionBase>();

	if (!CDO)
	{
		return false;
	}

	const FName ExtensionName = CDO->GetExtensionName();
	if (ExtensionName.IsNone() || ExtensionClasses.Contains(ExtensionName))
	{
		return false;
	}

	ExtensionClasses.Add(ExtensionName, CDO->GetClass());

	return true;
}

bool UCEClonerSubsystem::UnregisterExtensionClass(UClass* InClass)
{
	if (!IsValid(InClass))
	{
		return false;
	}

	TSubclassOf<UCEClonerExtensionBase> ExtensionClass(InClass);
	if (const FName* ExtensionName = ExtensionClasses.FindKey(ExtensionClass))
	{
		ExtensionClasses.Remove(*ExtensionName);
		return true;
	}

	return false;
}

bool UCEClonerSubsystem::IsExtensionClassRegistered(UClass* InClass) const
{
	if (!IsValid(InClass))
	{
		return false;
	}

	TSubclassOf<UCEClonerExtensionBase> ExtensionClass(InClass);
	return !!ExtensionClasses.FindKey(ExtensionClass);
}

TSet<FName> UCEClonerSubsystem::GetExtensionNames() const
{
	TArray<FName> ExtensionNames;
	ExtensionClasses.GenerateKeyArray(ExtensionNames);
	return TSet<FName>(ExtensionNames);
}

TSet<TSubclassOf<UCEClonerExtensionBase>> UCEClonerSubsystem::GetExtensionClasses() const
{
	TArray<TSubclassOf<UCEClonerExtensionBase>> Extensions;
	ExtensionClasses.GenerateValueArray(Extensions);
	return TSet<TSubclassOf<UCEClonerExtensionBase>>(Extensions);
}

FName UCEClonerSubsystem::FindExtensionName(TSubclassOf<UCEClonerExtensionBase> InClass) const
{
	if (const FName* Key = ExtensionClasses.FindKey(InClass))
	{
		return *Key;
	}

	return NAME_None;
}

UCEClonerExtensionBase* UCEClonerSubsystem::CreateNewExtension(FName InExtensionName, UCEClonerComponent* InCloner)
{
	if (!IsValid(InCloner))
	{
		return nullptr;
	}

	TSubclassOf<UCEClonerExtensionBase> const* ExtensionClass = ExtensionClasses.Find(InExtensionName);

	if (!ExtensionClass)
	{
		return nullptr;
	}

	return NewObject<UCEClonerExtensionBase>(InCloner, ExtensionClass->Get(), NAME_None, RF_Transactional);
}

void UCEClonerSubsystem::SetClonersEnabled(const TSet<UCEClonerComponent*>& InCloners, bool bInEnable, bool bInShouldTransact)
{
	if (InCloners.IsEmpty())
	{
		return;
	}

#if WITH_EDITOR
	const FText TransactionText = bInEnable
		? LOCTEXT("SetClonersEnabled", "Cloners enabled")
		: LOCTEXT("SetClonersDisabled", "Cloners disabled");

	FScopedTransaction Transaction(TransactionText, bInShouldTransact);
#endif

	for (UCEClonerComponent* Cloner : InCloners)
	{
		if (!IsValid(Cloner))
		{
			continue;
		}

#if WITH_EDITOR
		Cloner->Modify();
#endif

		Cloner->SetEnabled(bInEnable);
	}
}

void UCEClonerSubsystem::SetLevelClonersEnabled(const UWorld* InWorld, bool bInEnable, bool bInShouldTransact)
{
	if (!IsValid(InWorld))
	{
		return;
	}

#if WITH_EDITOR
	const FText TransactionText = bInEnable
		? LOCTEXT("SetLevelClonersEnabled", "Level cloners enabled")
		: LOCTEXT("SetLevelClonersDisabled", "Level cloners disabled");

	FScopedTransaction Transaction(TransactionText, bInShouldTransact);
#endif

	OnClonerSetEnabledDelegate.Broadcast(InWorld, bInEnable, bInShouldTransact);
}

#if WITH_EDITOR
void UCEClonerSubsystem::ConvertCloners(const TSet<UCEClonerComponent*>& InCloners, ECEClonerMeshConversion InMeshConversion)
{
	if (InCloners.IsEmpty())
	{
		return;
	}

	using namespace UE::ClonerEffector::Conversion;

	for (UCEClonerComponent* ClonerComponent : InCloners)
	{
		if (!IsValid(ClonerComponent) || !ClonerComponent->GetEnabled())
		{
			continue;
		}

		switch(InMeshConversion)
		{
			case ECEClonerMeshConversion::StaticMesh:
				ClonerComponent->ConvertToStaticMesh();
			break;

			case ECEClonerMeshConversion::StaticMeshes:
				ClonerComponent->ConvertToStaticMeshes();
			break;

			case ECEClonerMeshConversion::DynamicMesh:
				ClonerComponent->ConvertToDynamicMesh();
			break;

			case ECEClonerMeshConversion::DynamicMeshes:
				ClonerComponent->ConvertToDynamicMeshes();
			break;

			case ECEClonerMeshConversion::InstancedStaticMesh:
				ClonerComponent->ConvertToInstancedStaticMeshes();
			break;

			default:;
		}
	}
}

void UCEClonerSubsystem::CreateLinkedEffector(const TSet<UCEClonerComponent*>& InCloners)
{
	if (InCloners.IsEmpty())
	{
		return;
	}

	for (UCEClonerComponent* ClonerComponent : InCloners)
	{
		if (!IsValid(ClonerComponent))
		{
			continue;
		}

		if (UCEClonerEffectorExtension* EffectorExtension = ClonerComponent->GetExtension<UCEClonerEffectorExtension>())
		{
			EffectorExtension->CreateLinkedEffector();
		}
	}
}
#endif

AActor* UCEClonerSubsystem::CreateClonerWithActors(UWorld* InWorld, const TSet<AActor*>& InActors, bool bInShouldTransact)
{
	ACEClonerActor* NewClonerActor = nullptr;

	if (!IsValid(InWorld))
	{
		return NewClonerActor;
	}

#if WITH_EDITOR
	FScopedTransaction Transaction(LOCTEXT("CreateClonerWithActors", "Create cloner with actors attached"), bInShouldTransact);
#endif

	FActorSpawnParameters Parameters;
	Parameters.ObjectFlags = RF_Transactional;
#if WITH_EDITOR
	Parameters.bTemporaryEditorActor = false;
#endif

	NewClonerActor = InWorld->SpawnActor<ACEClonerActor>(Parameters);

	if (NewClonerActor)
	{
#if WITH_EDITOR
		NewClonerActor->Modify();
#endif

		if (!InActors.IsEmpty())
		{
			FVector NewAverageLocation;

			for (AActor* Actor : InActors)
			{
				if (IsValid(Actor))
				{
					NewAverageLocation += Actor->GetActorLocation() / InActors.Num();
				}
			}

			NewClonerActor->SetActorLocation(NewAverageLocation);

			for (AActor* Actor : InActors)
			{
				if (IsValid(Actor))
				{
#if WITH_EDITOR
					Actor->Modify();
#endif

					Actor->AttachToActor(NewClonerActor, FAttachmentTransformRules::KeepWorldTransform);
				}
			}
		}

#if WITH_EDITOR
		if (GEditor)
		{
			GEditor->SelectNone(/** SelectionChange */false, /** DeselectBSP */true);
			GEditor->SelectActor(NewClonerActor, /** Selected */true, /** Notify */true);
		}
#endif
	}

	return NewClonerActor;
}

void UCEClonerSubsystem::FireMaterialWarning(const AActor* InClonerActor, const AActor* InContextActor, const TArray<TWeakObjectPtr<UMaterialInterface>>& InUnsetMaterials)
{
	if (!IsValid(InContextActor) || !IsValid(InClonerActor) || InUnsetMaterials.IsEmpty())
	{
		return;
	}

	UE_LOG(LogCECloner, Warning, TEXT("%s : %i unsupported material(s) detected due to missing niagara usage flag (bUsedWithNiagaraMeshParticles) on actor (%s), see logs below"), *InClonerActor->GetActorNameOrLabel(), InUnsetMaterials.Num(), *InContextActor->GetActorNameOrLabel());

	for (const TWeakObjectPtr<UMaterialInterface>& UnsetMaterialWeak : InUnsetMaterials)
	{
		if (UMaterialInterface* UnsetMaterial = UnsetMaterialWeak.Get())
		{
			UE_LOG(LogCECloner, Warning, TEXT("%s : The following materials (%s) on actor (%s) does not have the usage flag (bUsedWithNiagaraMeshParticles) set to work with the cloner, set the flag and resave the asset to avoid this warning"), *InClonerActor->GetActorNameOrLabel(), *UnsetMaterial->GetMaterial()->GetPathName(), *InContextActor->GetActorNameOrLabel());
		}
	}

#if WITH_EDITOR
	using namespace UE::ClonerEffector::Utilities;

	// Fire warning notification when invalid materials are found and at least 5s has elapsed since last notification
	constexpr double MinNotificationElapsedTime = 5.0;
	const double CurrentTime = FApp::GetCurrentTime();

	if (CurrentTime - LastNotificationTime > MinNotificationElapsedTime)
	{
		LastNotificationTime = CurrentTime;
		ShowWarning(FText::Format(GetMaterialWarningText(), InUnsetMaterials.Num()));
	}
#endif
}

bool UCEClonerSubsystem::RegisterAttachmentTreeBehavior(FName InName, TFunction<TSharedRef<ICEClonerAttachmentTreeBehavior>()>& InCreator)
{
	if (!TreeBehaviorCreators.Contains(InName))
	{
		TreeBehaviorCreators.Add(InName, InCreator);
		return true;
	}

	return false;
}

bool UCEClonerSubsystem::UnregisterAttachmentTreeBehavior(FName InName)
{
	return TreeBehaviorCreators.Remove(InName) > 0;
}

TArray<FName> UCEClonerSubsystem::GetAttachmentTreeBehaviorNames() const
{
	TArray<FName> TreeImplNames;
	TreeBehaviorCreators.GenerateKeyArray(TreeImplNames);
	return TreeImplNames;
}

TSharedPtr<ICEClonerAttachmentTreeBehavior> UCEClonerSubsystem::CreateAttachmentTreeBehavior(FName InName) const
{
	TSharedPtr<ICEClonerAttachmentTreeBehavior> TreeBehavior = nullptr;

	if (const TFunction<TSharedRef<ICEClonerAttachmentTreeBehavior>()>* BehaviorCreator = TreeBehaviorCreators.Find(InName))
	{
		TreeBehavior = (*BehaviorCreator)();
	}

	return TreeBehavior;
}

TSharedPtr<ICEClonerSceneTreeCustomResolver> UCEClonerSubsystem::FindCustomLevelSceneTreeResolver(ULevel* InLevel)
{
	TSharedPtr<ICEClonerSceneTreeCustomResolver> Resolver = nullptr;

	if (!InLevel)
	{
		return Resolver;
	}

	if (const TSharedRef<ICEClonerSceneTreeCustomResolver>* CachedResolver = LevelCustomResolvers.Find(InLevel))
	{
		Resolver = *CachedResolver;
	}

	if (!Resolver.IsValid() && OnGetSceneTreeResolverDelegate.IsBound())
	{
		Resolver = OnGetSceneTreeResolverDelegate.Execute(InLevel);

		if (Resolver.IsValid())
		{
			LevelCustomResolvers.Add(InLevel, Resolver.ToSharedRef());
			InLevel->OnCleanupLevel.AddUObject(this, &UCEClonerSubsystem::OnLevelCleanup, InLevel);
			Resolver->Activate();
		}
	}

	return Resolver;
}

TSet<FName> UCEClonerSubsystem::GetLayoutNames() const
{
	TArray<FName> LayoutNames;
	LayoutClasses.GenerateKeyArray(LayoutNames);
	return TSet<FName>(LayoutNames);
}

TSet<TSubclassOf<UCEClonerLayoutBase>> UCEClonerSubsystem::GetLayoutClasses() const
{
	TArray<TSubclassOf<UCEClonerLayoutBase>> Layouts;
	LayoutClasses.GenerateValueArray(Layouts);
	return TSet<TSubclassOf<UCEClonerLayoutBase>>(Layouts);
}

FName UCEClonerSubsystem::FindLayoutName(TSubclassOf<UCEClonerLayoutBase> InLayoutClass) const
{
	if (const FName* Key = LayoutClasses.FindKey(InLayoutClass))
	{
		return *Key;
	}

	return NAME_None;
}

TSubclassOf<UCEClonerLayoutBase> UCEClonerSubsystem::FindLayoutClass(FName InLayoutName) const
{
	if (const TSubclassOf<UCEClonerLayoutBase>* Value = LayoutClasses.Find(InLayoutName))
	{
		return *Value;
	}

	return TSubclassOf<UCEClonerLayoutBase>();
}

UCEClonerLayoutBase* UCEClonerSubsystem::CreateNewLayout(FName InLayoutName, UCEClonerComponent* InCloner)
{
	if (!IsValid(InCloner))
	{
		return nullptr;
	}

	TSubclassOf<UCEClonerLayoutBase> const* LayoutClass = LayoutClasses.Find(InLayoutName);

	if (!LayoutClass)
	{
		return nullptr;
	}

	return NewObject<UCEClonerLayoutBase>(InCloner, LayoutClass->Get());
}

void UCEClonerSubsystem::ScanForRegistrableClasses()
{
	{
		TArray<UClass*> DerivedLayoutClasses;
		GetDerivedClasses(UCEClonerLayoutBase::StaticClass(), DerivedLayoutClasses, true);

		for (UClass* LayoutClass : DerivedLayoutClasses)
		{
			RegisterLayoutClass(LayoutClass);
		}
	}

	{
		TArray<UClass*> DerivedExtensionClasses;
		GetDerivedClasses(UCEClonerExtensionBase::StaticClass(), DerivedExtensionClasses, true);

		for (UClass* ExtensionClass : DerivedExtensionClasses)
		{
			RegisterExtensionClass(ExtensionClass);
		}
	}
}

void UCEClonerSubsystem::OnLevelCleanup(ULevel* InLevel)
{
	if (const TSharedRef<ICEClonerSceneTreeCustomResolver>* CustomResolver = LevelCustomResolvers.Find(InLevel))
	{
		InLevel->OnCleanupLevel.RemoveAll(this);
		(*CustomResolver)->Deactivate();
		LevelCustomResolvers.Remove(InLevel);
	}
}

void UCEClonerSubsystem::OnWorldCleanup(UWorld* InWorld, bool, bool bInCleanupResources)
{
	if (bInCleanupResources)
	{
		for (ULevel* Level : InWorld->GetLevels())
		{
			OnLevelCleanup(Level);
		}
	}
}

#undef LOCTEXT_NAMESPACE
