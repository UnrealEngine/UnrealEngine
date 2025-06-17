// Copyright Epic Games, Inc. All Rights Reserved.

#include "Layers/CompositeLayerPlate.h"

#include "Components/StaticMeshComponent.h"
#include "CompositeActor.h"
#include "CompositeAssetUserData.h"
#include "CompositeCoreSubsystem.h"
#include "CompositeCoreSettings.h"
#include "Engine/Texture2D.h"
#include "MediaTexture.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"

#if WITH_EDITOR
#include "Editor.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/ObjectSaveContext.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Misc/TransactionObjectEvent.h"
#include "Widgets/Notifications/SNotificationList.h"
#endif

const FLazyName UCompositeLayerPlate::CompositeTextureName = FLazyName(TEXT("CompositeTexture"));

#define LOCTEXT_NAMESPACE "Composite"

namespace UE
{
	namespace Composite
	{
		namespace Private
		{
			/** Convenience function to remove composite asset user data from tracked mesh actors (before their removal). */
			static void RemoveCompositeAssetUserData(TConstArrayView<AActor*> InPreEditMeshes, TConstArrayView<AActor*> InPostEditMeshes)
			{
				for (const AActor* PreEditMesh : InPreEditMeshes)
				{
					if (!IsValid(PreEditMesh))
					{
						continue;
					}

					if (!InPostEditMeshes.Contains(PreEditMesh))
					{
						for (UActorComponent* Component : PreEditMesh->GetComponents())
						{
							UPrimitiveComponent* PrimitiveComponent = Cast<UPrimitiveComponent>(Component);

							if (IsValid(PrimitiveComponent))
							{
								PrimitiveComponent->RemoveUserDataOfClass(UCompositeAssetUserData::StaticClass());
							}
						}
					}
				}
			}

			/** Convenience function to remove all composite asset user data from tracked mesh actors. */
			static void RemoveCompositeAllAssetUserData(TConstArrayView<AActor*> InPreEditMeshes)
			{
				RemoveCompositeAssetUserData(InPreEditMeshes, {});
			}
		}
	}
}

UCompositeLayerPlate::UCompositeLayerPlate(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	static ConstructorHelpers::FObjectFinder<UTexture2D> DefaultMediaTexture = TEXT("/Composite/Textures/T_Composite_SMPTE_Color_Bars_16x9.T_Composite_SMPTE_Color_Bars_16x9");
	
	Texture = Cast<UTexture>(DefaultMediaTexture.Object);
	bHoldoutComposite = true;
	Operation = ECompositeCoreMergeOp::Over;

#if WITH_EDITOR
	// If we are not the class default object...
	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		// Hook into pre/post save.
		FEditorDelegates::PreSaveWorldWithContext.AddUObject(this, &UCompositeLayerPlate::OnPreSaveWorld);
		FEditorDelegates::PostSaveWorldWithContext.AddUObject(this, &UCompositeLayerPlate::OnPostSaveWorld);
	}
#endif // WITH_EDITOR
}

UCompositeLayerPlate::~UCompositeLayerPlate() = default;

void UCompositeLayerPlate::Tick(float DeltaTime)
{
	if(!bIsEnabled)
	{
		return;
	}

	ACompositeActor* CompositeActor = GetTypedOuter<ACompositeActor>();
	
	if (!IsValid(CompositeActor) || !CompositeActor->IsActive())
	{
		return;
	}

	UCompositeCoreSubsystem* Subsystem = UWorld::GetSubsystem<UCompositeCoreSubsystem>(GetWorld());
	
	if (IsValid(Subsystem))
	{
		if (UE::CompositeCore::IsRegisterPrimitivesOnTickEnabled() && bHoldoutComposite)
		{
			Subsystem->RegisterPrimitives(GetPrimitives());
		}
	}
}

ETickableTickType UCompositeLayerPlate::GetTickableTickType() const
{
	return HasAnyFlags(RF_ClassDefaultObject) ? ETickableTickType::Never : ETickableTickType::Always;
}

bool UCompositeLayerPlate::IsTickable() const
{
	return (HasAnyFlags(RF_ClassDefaultObject) == false);
}

UWorld* UCompositeLayerPlate::GetTickableGameObjectWorld() const
{
	return GetWorld();
}

TStatId UCompositeLayerPlate::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCompositeLayerPlate, STATGROUP_Tickables);
}

void UCompositeLayerPlate::PostInitProperties()
{
	Super::PostInitProperties();

	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		ACompositeActor* CompositeActor = GetTypedOuter<ACompositeActor>();
		
		if (ensure(IsValid(CompositeActor)))
		{
			CompositeActor->OnEnabledStateChange.BindUObject(this, &UCompositeLayerPlate::HandleHoldoutCompositeStateChange);
		}
	}
}

void UCompositeLayerPlate::PostLoad()
{
	Super::PostLoad();

	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		if (IsValid(Texture) && GetValidPreprocessingPassNum() > 0)
		{
			TextureProcessed = CreateTransientRenderTarget();
		}

		UpdateCompositeMeshes();
	}
}

void UCompositeLayerPlate::BeginDestroy()
{
	Super::BeginDestroy();

#if WITH_EDITOR
	// If we are not the class default object...
	if (!HasAnyFlags(RF_ClassDefaultObject))
	{
		// Hook into pre/post save.
		FEditorDelegates::PreSaveWorldWithContext.RemoveAll(this);
		FEditorDelegates::PostSaveWorldWithContext.RemoveAll(this);
	}
#endif // WITH_EDITOR
}

const TArray<AActor*> UCompositeLayerPlate::GetCompositeMeshes() const
{
	return CompositeMeshes;
}

void UCompositeLayerPlate::SetCompositeMeshes(TArray<AActor*> InCompositeMeshes)
{
	// First, we untrack current meshes
	UE::Composite::Private::RemoveCompositeAssetUserData(CompositeMeshes, InCompositeMeshes);

	CompositeMeshes = MoveTemp(InCompositeMeshes);
	
	UpdateCompositeMeshes();
}

void UCompositeLayerPlate::SetHoldoutComposite(bool bInHoldoutComposite)
{
	if (bHoldoutComposite != bInHoldoutComposite)
	{
		bHoldoutComposite = bInHoldoutComposite;
		
		HandleHoldoutCompositeStateChange(bHoldoutComposite, UWorld::GetSubsystem<UCompositeCoreSubsystem>(GetWorld()));
	}
}

UTexture* UCompositeLayerPlate::GetCompositeTexture() const
{
	if (IsValid(TextureProcessed) && GetValidPreprocessingPassNum() > 0)
	{
		return TextureProcessed.Get();
	}
	else if (IsValid(Texture))
	{
		return Texture.Get();
	}

	return nullptr;
}

#if WITH_EDITOR
bool UCompositeLayerPlate::CanEditChange(const FProperty* InProperty) const
{
	bool bIsEditable = Super::CanEditChange(InProperty);

	if (bIsEditable && InProperty)
	{
		const FName PropertyName = InProperty->GetFName();

		// Always return true for enabled toggle
		if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, CompositeMeshes))
		{
			bIsEditable = bHoldoutComposite;
		}
	}

	return bIsEditable;
}

void UCompositeLayerPlate::PreEditChange(FProperty* PropertyThatWillChange)
{
	Super::PreEditChange(PropertyThatWillChange);

	if (!PropertyThatWillChange)
	{
		return;
	}

	const FName PropertyName = PropertyThatWillChange->GetFName();

	if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, CompositeMeshes))
	{
		PreEditCompositeMeshes = CompositeMeshes;

		UCompositeCoreSubsystem* Subsystem = UWorld::GetSubsystem<UCompositeCoreSubsystem>(GetWorld());
		if (IsValid(Subsystem))
		{
			Subsystem->UnregisterPrimitives(GetPrimitives());
		}
	}
}

void UCompositeLayerPlate::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FName PropertyName = PropertyChangedEvent.GetMemberPropertyName();

	if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, Texture))
	{
		UpdateCompositeMeshes();
	}
	if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, bHoldoutComposite))
	{
		HandleHoldoutCompositeStateChange(bHoldoutComposite, UWorld::GetSubsystem<UCompositeCoreSubsystem>(GetWorld()));
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, Preprocessing))
	{
		const bool bChangeWasRemoval = PropertyChangedEvent.ChangeType == EPropertyChangeType::ArrayRemove
			|| PropertyChangedEvent.ChangeType == EPropertyChangeType::ArrayClear;

		if (bChangeWasRemoval)
		{
			if (IsValid(TextureProcessed) && GetValidPreprocessingPassNum() == 0)
			{
				TextureProcessed->ConditionalBeginDestroy();
				TextureProcessed->ReleaseResource();
				TextureProcessed = nullptr;

				CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
			}
		}
		else if (PropertyChangedEvent.ChangeType == EPropertyChangeType::ArrayAdd)
		{
			// Always add elements at the start of the array (top of the stack)
			Algo::Rotate(Preprocessing, Preprocessing.Num() - 1);
		}
		else if (PropertyChangedEvent.ChangeType == EPropertyChangeType::ValueSet)
		{
			if (IsValid(Texture) && !IsValid(TextureProcessed))
			{
				TextureProcessed = CreateTransientRenderTarget();
			}
		}

		UpdateCompositeMeshes();
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, Postprocessing))
	{
		if (PropertyChangedEvent.ChangeType == EPropertyChangeType::ArrayAdd)
		{
			// Always add elements at the start of the array (top of the stack)
			Algo::Rotate(Postprocessing, Postprocessing.Num() - 1);
		}
	}
	else if (PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, CompositeMeshes))
	{
		const bool bChangeWasRemoval = PropertyChangedEvent.ChangeType == EPropertyChangeType::ArrayRemove
			|| PropertyChangedEvent.ChangeType == EPropertyChangeType::ArrayClear;

		if (bChangeWasRemoval)
		{
			UE::Composite::Private::RemoveCompositeAssetUserData(PreEditCompositeMeshes, CompositeMeshes);
		}
		else
		{
			if (PropertyChangedEvent.ChangeType == EPropertyChangeType::ArrayAdd ||
				PropertyChangedEvent.ChangeType == EPropertyChangeType::ValueSet ||
				PropertyChangedEvent.ChangeType == EPropertyChangeType::ResetToDefault)
			{
				const int32 AlteredIndex = PropertyChangedEvent.GetArrayIndex(PropertyName.ToString());
				if (CompositeMeshes.IsValidIndex(AlteredIndex))
				{
					TObjectPtr<AActor>& NewCompositeMesh = CompositeMeshes[AlteredIndex];

					if (IsCompositeMeshActorAlreadyInUse(NewCompositeMesh))
					{
						FNotificationInfo NotifyInfo(LOCTEXT("CompositeMeshAlreadyInUse", "The composite mesh is already in use by another layer."));
						NotifyInfo.ExpireDuration = 4.0f;
						FSlateNotificationManager::Get().AddNotification(NotifyInfo)->SetCompletionState(SNotificationItem::CS_Fail);

						NewCompositeMesh = nullptr;
					}
				}
			}

			UpdateCompositeMeshes();
		}

		UCompositeCoreSubsystem* Subsystem = UWorld::GetSubsystem<UCompositeCoreSubsystem>(GetWorld());
		if (IsValid(Subsystem))
		{
			// Register primitives to be marked as holdout and rendered in the built-in composite custom render pass.
			Subsystem->RegisterPrimitives(GetPrimitives());
		}

		PreEditCompositeMeshes.Reset();
	}
}

void UCompositeLayerPlate::PostTransacted(const FTransactionObjectEvent& InTransactionEvent)
{
	Super::PostTransacted(InTransactionEvent);

	if (InTransactionEvent.HasPropertyChanges())
	{
		const TArray<FName>& ChangedProperties = InTransactionEvent.GetChangedProperties();

		if( ChangedProperties.Contains(GET_MEMBER_NAME_CHECKED(ThisClass, Texture)))
		{
			UpdateCompositeMeshes();
		}
		else if (ChangedProperties.Contains(GET_MEMBER_NAME_CHECKED(ThisClass, CompositeMeshes)))
		{
			UpdateCompositeMeshes();

			UCompositeCoreSubsystem* Subsystem = UWorld::GetSubsystem<UCompositeCoreSubsystem>(GetWorld());
			if (IsValid(Subsystem))
			{
				// Register primitives to be marked as holdout and rendered in the built-in composite custom render pass.
				Subsystem->RegisterPrimitives(GetPrimitives());
			}
		}
		else if (ChangedProperties.Contains(GET_MEMBER_NAME_CHECKED(ThisClass, Texture)))
		{
			HandleHoldoutCompositeStateChange(bHoldoutComposite, UWorld::GetSubsystem<UCompositeCoreSubsystem>(GetWorld()));
		}
	}
}
#endif

bool UCompositeLayerPlate::GetProxy(FTraversalContext& InContext, FSceneRenderingBulkObjectAllocator& InFrameAllocator, FCompositeCorePassProxy*& OutProxy) const
{
	using namespace UE::CompositeCore;

	FPassInputDeclArray Inputs;
	Inputs.SetNum(2);

	TOptional<ResourceId> TextureId;
	TOptional<ResourceId> TextureProcessedId;

	if (IsValid(Texture))
	{
		FExternalTexture& ExternalTexture = InContext.ExternalTextures.AddDefaulted_GetRef();
		ExternalTexture.Texture = Texture;
		ExternalTexture.Metadata.bDistorted = true;

		TextureId = EXTERNAL_RANGE_START_ID + static_cast<ResourceId>(InContext.ExternalTextures.Num() - 1);
	}

	if (TextureId.IsSet() && IsValid(TextureProcessed))
	{
		// Iterate backwards so that lower passes in the UI are executed first
		const int32 FirstPassIndex = Preprocessing.Num() - 1;

		TOptional<int32> FirstValidPassIndex;
		TOptional<int32> LastValidPassIndex;
		for (int32 PassIndex = FirstPassIndex; PassIndex >= 0; --PassIndex)
		{
			const TObjectPtr<UCompositePassBase>& Prepass = Preprocessing[PassIndex];

			if (IsValid(Prepass) && Prepass->IsActive())
			{
				if (!FirstValidPassIndex.IsSet())
				{
					FirstValidPassIndex = PassIndex;
				}

				LastValidPassIndex = PassIndex;
			}
		}

		for (int32 PassIndex = FirstPassIndex; PassIndex >= 0; --PassIndex)
		{
			const TObjectPtr<UCompositePassBase>& Prepass = Preprocessing[PassIndex];

			if (!IsValid(Prepass) || !Prepass->IsActive())
			{
				continue;
			}

			FPassInputDecl PassInput;
			if (PassIndex == FirstValidPassIndex)
			{
				PassInput.Set<FPassExternalResourceDesc>({ TextureId.GetValue() });
			}
			else
			{
				// Default input from previous pass
				PassInput.Set<FPassInternalResourceDesc>({});
			}

			FCompositeCorePassProxy* PrepassProxy;
			if (Prepass->GetProxy(PassInput, InFrameAllocator, PrepassProxy))
			{
				if (PassIndex == LastValidPassIndex)
				{
					FExternalTexture& ExternalTexture = InContext.ExternalTextures.AddDefaulted_GetRef();
					ExternalTexture.Texture = TextureProcessed;
					ExternalTexture.Metadata.bDistorted = true;

					check(!TextureProcessedId.IsSet());
					TextureProcessedId = EXTERNAL_RANGE_START_ID + static_cast<ResourceId>(InContext.ExternalTextures.Num() - 1);

					PrepassProxy->DeclareOutputOverride(TextureProcessedId.GetValue());
				}

				TArray<const FCompositeCorePassProxy*>& PrepassProxies = InContext.PreprocessingPasses.FindOrAdd(TextureId.GetValue());
				PrepassProxies.Add(PrepassProxy);
			}
		}
	}
	
	ResourceId InputId = BUILT_IN_EMPTY_ID;
	if (bHoldoutComposite && (GetValidPrimitivesNum() > 0))
	{
		InputId = BUILT_IN_CRP_ID;
	}
	else if (TextureProcessedId.IsSet())
	{
		InputId = TextureProcessedId.GetValue();
	}
	else if (TextureId.IsSet())
	{
		InputId = TextureId.GetValue();
	}

	Inputs[0].Set<FPassExternalResourceDesc>({ InputId });
	Inputs[1] = GetDefaultSecondInput(InContext);

	// Copy for subpasses before we move the declared inputs
	FPassInputDecl BaseInput0 = Inputs[0];

	FMergePassProxy* Proxy = InFrameAllocator.Create<FMergePassProxy>(MoveTemp(Inputs));
	Proxy->MergeOp = GetOperation(InContext);
	Proxy->bUseLensDistortion = false;

	if (!Postprocessing.IsEmpty())
	{
		TArray<const FCompositeCorePassProxy*> SubPassProxies;
		SubPassProxies.Reserve(Postprocessing.Num());

		bool bFirstValidPass = true;

		// Iterate backwards so that lower passes in the UI are executed first
		for (int32 PassIndex = Postprocessing.Num() - 1; PassIndex >= 0; --PassIndex)
		{
			const TObjectPtr<UCompositePassBase>& SubPass = Postprocessing[PassIndex];

			if (IsValid(SubPass) && SubPass->IsActive())
			{
				FPassInputDecl PassInput;
				if (bFirstValidPass)
				{
					PassInput = BaseInput0;
					bFirstValidPass = false;
				}
				else
				{
					// Default input from previous pass
					PassInput.Set<FPassInternalResourceDesc>({});
				}

				FCompositeCorePassProxy* SubPassProxy;
				if (SubPass->GetProxy(PassInput, InFrameAllocator, SubPassProxy))
				{
					SubPassProxies.Add(SubPassProxy);
				}
			}
		}

		// Apply sub-passes overriding the first input
		Proxy->AddSubPasses(0, SubPassProxies);
	}

	OutProxy = Proxy;
	return true;
}

TArray<UPrimitiveComponent*> UCompositeLayerPlate::GetPrimitives() const
{
	const UCompositeCorePluginSettings* Settings = GetDefault<UCompositeCorePluginSettings>();
	check(Settings);

	TArray<UPrimitiveComponent*> OutPrimitiveComponents;

	for (const AActor* Actor : CompositeMeshes)
	{
		TInlineComponentArray<UPrimitiveComponent*> PrimComponents(Actor);

		for (UPrimitiveComponent* PrimitiveComponent : PrimComponents)
		{
			if (Settings->IsAllowedPrimitiveClass(PrimitiveComponent))
			{
				OutPrimitiveComponents.Add(PrimitiveComponent);
			}
		}
	}

	return OutPrimitiveComponents;
}

int32 UCompositeLayerPlate::GetValidPrimitivesNum() const
{
	const UCompositeCorePluginSettings* Settings = GetDefault<UCompositeCorePluginSettings>();
	check(Settings);

	int32 Count = 0;

	for (const AActor* Actor : CompositeMeshes)
	{
		TInlineComponentArray<UPrimitiveComponent*> PrimComponents(Actor);

		for (UPrimitiveComponent* PrimitiveComponent : PrimComponents)
		{
			if (Settings->IsAllowedPrimitiveClass(PrimitiveComponent))
			{
				++Count;
			}
		}
	}

	return Count;
}

int32 UCompositeLayerPlate::GetValidPreprocessingPassNum() const
{
	int32 Count = 0;

	for (int32 Index = 0; Index < Preprocessing.Num(); ++Index)
	{
		const TObjectPtr<UCompositePassBase>& Prepass = Preprocessing[Index];

		if (IsValid(Prepass) && Prepass->IsActive())
		{
			++Count;
		}
	}

	return Count;
}

#if WITH_EDITOR
void UCompositeLayerPlate::OnPreSaveWorld(UWorld* InWorld, FObjectPreSaveContext ObjectSaveContext)
{
	// We need to remove our asset user data before saving, as we do not need to save it out
	// and only use it to know when the static mesh component changes.
	UE::Composite::Private::RemoveCompositeAllAssetUserData(CompositeMeshes);
}

void UCompositeLayerPlate::OnPostSaveWorld(UWorld* InWorld, FObjectPostSaveContext ObjectSaveContext)
{
	constexpr bool bRegisterOnly = true;
	UpdateCompositeMeshes(bRegisterOnly);
}
#endif

TObjectPtr<UTextureRenderTarget2D> UCompositeLayerPlate::CreateTransientRenderTarget()
{
	FIntPoint Resolution = FIntPoint(1920, 1080);
		
	if (ACompositeActor* CompositeActor = GetTypedOuter<ACompositeActor>())
	{
		Resolution = CompositeActor->RenderResolution;
	}

#if 0 // Note: We may wish to expose options to retain the original texture resolution
	if (const UMediaTexture* MediaTexture = Cast<UMediaTexture>(Texture))
	{
		Resolution = FIntPoint(MediaTexture->GetWidth(), MediaTexture->GetHeight());
	}
	else if (const UTexture2D* Texture2D = Cast<UTexture2D>(Texture))
	{
		Resolution = FIntPoint(Texture2D->GetSizeX(), Texture2D->GetSizeY());
	}
#endif

	const FName UniqueName = MakeUniqueObjectName(this, UTextureRenderTarget2D::StaticClass(), FName("CompositeProcessedPlate"));
	TObjectPtr<UTextureRenderTarget2D> RenderTarget = NewObject<UTextureRenderTarget2D>(this, UniqueName, RF_Transient);
	RenderTarget->SizeX = Resolution.X;
	RenderTarget->SizeY = Resolution.Y;
	RenderTarget->RenderTargetFormat = ETextureRenderTargetFormat::RTF_RGBA16f;
	RenderTarget->bForceLinearGamma = true;
	RenderTarget->bSupportsUAV = true;
	RenderTarget->AddressX = TA_Clamp;
	RenderTarget->AddressY = TA_Clamp;

	RenderTarget->UpdateResource();

	return RenderTarget;
}

void UCompositeLayerPlate::UpdateCompositeMeshes(bool bRegisterOnly) const
{
	for (AActor* MeshActor : CompositeMeshes)
	{
		if (!IsValid(MeshActor))
		{
			continue;
		}

		for (UActorComponent* Component : MeshActor->GetComponents())
		{
			UPrimitiveComponent* PrimitiveComponent = Cast<UPrimitiveComponent>(Component);

			if (!IsValid(PrimitiveComponent))
			{
				continue;
			}

			// Track meshes so that we can update their material upon changes
			if (!PrimitiveComponent->HasAssetUserDataOfClass(UCompositeAssetUserData::StaticClass()))
			{
				UCompositeAssetUserData* AssetUserData = NewObject<UCompositeAssetUserData>(PrimitiveComponent);
				AssetUserData->OnPostEditChangeOwner.BindUObject(this, &UCompositeLayerPlate::UpdatePrimitiveComponent);
				PrimitiveComponent->AddAssetUserData(AssetUserData);
			}

			if (!bRegisterOnly)
			{
				UpdatePrimitiveComponent(*PrimitiveComponent);
			}
		}
	}
}

void UCompositeLayerPlate::UpdatePrimitiveComponent(UPrimitiveComponent& InPrimitiveComponent) const
{
	for (int32 ElementIndex = 0; ElementIndex < InPrimitiveComponent.GetNumMaterials(); ++ElementIndex)
	{
		UMaterialInterface* MaterialInterface = InPrimitiveComponent.GetMaterial(ElementIndex);

		if (!IsValid(MaterialInterface))
		{
			continue;
		}

		TArray<FMaterialParameterInfo> ParameterInfo;
		TArray<FGuid> ParameterIds;
		MaterialInterface->GetAllTextureParameterInfo(ParameterInfo, ParameterIds);

		// Avoid conversion to MID if parameter doesn't exist
		const bool bHasTextureParameter = ParameterInfo.ContainsByPredicate([](const FMaterialParameterInfo& ParamInfo)
			{
				return ParamInfo.Name.IsEqual(CompositeTextureName);
			}
		);

		if (bHasTextureParameter)
		{
			UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(MaterialInterface);

			if (!MID)
			{
				/**
				* Note: Unfortunately, MIDs are the only currently viable approach to bind textures to composite meshes.
				* Texture collection could provide a nice alternative, but are experimental, have limited support and do
				* not provide the same world-unique instance functionality that MPCs do, which would cause dynamic
				* bindings to dirty a texture collection asset.
				*/
				MID = InPrimitiveComponent.CreateAndSetMaterialInstanceDynamic(ElementIndex);
			}

			MID->SetTextureParameterValue(TEXT("CompositeTexture"), GetCompositeTexture());
		}
	}
}

void UCompositeLayerPlate::HandleHoldoutCompositeStateChange(bool bInEnabled, UCompositeCoreSubsystem* InSubsystem) const
{
	if (bInEnabled)
	{
		constexpr bool bRegisterOnly = true;
		UpdateCompositeMeshes(bRegisterOnly);

		if (IsValid(InSubsystem))
		{
			InSubsystem->RegisterPrimitives(GetPrimitives());
		}
	}
	else
	{
		UE::Composite::Private::RemoveCompositeAllAssetUserData(CompositeMeshes);

		if (IsValid(InSubsystem))
		{
			InSubsystem->UnregisterPrimitives(GetPrimitives());
		}
	}
}

bool UCompositeLayerPlate::IsCompositeMeshActorAlreadyInUse(AActor* InCompositeMeshActor) const
{
	ACompositeActor* CompositeActor = GetTypedOuter<ACompositeActor>();
	if (!IsValid(CompositeActor))
	{
		return false;
	}

	for (const TObjectPtr<UCompositeLayerBase>& Layer : CompositeActor->CompositeLayers)
	{
		const UCompositeLayerPlate* PlateLayer = Cast<UCompositeLayerPlate>(Layer.Get());
		if (IsValid(PlateLayer) && PlateLayer != this)
		{
			if (PlateLayer->CompositeMeshes.Contains(InCompositeMeshActor))
			{
				return true;
			}
		}
	}

	return false;
}

#undef LOCTEXT_NAMESPACE
