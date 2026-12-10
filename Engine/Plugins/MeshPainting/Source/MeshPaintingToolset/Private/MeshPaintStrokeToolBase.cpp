// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintStrokeToolBase.h"

#include "BaseBehaviors/TwoAxisPropertyEditBehavior.h"
#include "BaseGizmos/BrushStampIndicator.h"
#include "Engine/HitResult.h"
#include "InputCoreTypes.h"
#include "InputState.h"
#include "InteractiveGizmoManager.h"
#include "InteractiveToolActionSet.h"
#include "InteractiveToolManager.h"
#include "Math/UnrealMathUtility.h"
#include "MeshPaintToolSettingsPersistence.h"
#include "MeshPaintStrokeBrushMath.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshPaintStrokeToolBase)

#define LOCTEXT_NAMESPACE "MeshPaintStrokeToolBase"

namespace UE::MeshPaintingToolset::Private
{
	/** Same gizmo type name as the engine brush tools, only one paint tool is active at a time. */
	static const FString BrushIndicatorGizmoType = TEXT("BrushIndicatorGizmoType");
}

UMeshPaintStrokeToolBase::UMeshPaintStrokeToolBase()
{
	PropertyClass = UMeshPaintStrokeBrushProperties::StaticClass();
}

void UMeshPaintStrokeToolBase::Setup()
{
	Super::Setup();

	BrushProperties = NewObject<UMeshPaintStrokeBrushProperties>(this, PropertyClass.Get(), TEXT("Brush"));

	// Kept per class and per base class, so each tool keeps its own settings and the V2 tools share the brush.
	FMeshPaintToolSettingHelpers::RestorePropertiesForClassHierarchy(this, BrushProperties);

	UpdateSuggestedRadius();

	// Only the first time in the session, after that the radius is what the user chose. The reset of Radius applies the suggestion again.
	if (!BrushProperties->bRadiusInitialized)
	{
		BrushProperties->Radius = BrushProperties->SuggestedRadius;
		BrushProperties->bRadiusInitialized = true;
	}

	AddToolPropertySource(BrushProperties);

	SetupBrushStampIndicator();
	SetupBrushEditBehavior();
}

void UMeshPaintStrokeToolBase::Shutdown(EToolShutdownType ShutdownType)
{
	if (BrushProperties != nullptr)
	{
		FMeshPaintToolSettingHelpers::SavePropertiesForClassHierarchy(this, BrushProperties);
	}

	ShutdownBrushStampIndicator();

	Super::Shutdown(ShutdownType);
}

void UMeshPaintStrokeToolBase::Render(IToolsContextRenderAPI* RenderAPI)
{
	Super::Render(RenderAPI);

	UpdateBrushStampIndicator();
}

void UMeshPaintStrokeToolBase::DrawHUD(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI)
{
	Super::DrawHUD(Canvas, RenderAPI);

	if (ULocalTwoAxisPropertyEditInputBehavior const* EditBehavior = BrushEditBehavior.Get())
	{
		EditBehavior->DrawHUD(Canvas, RenderAPI);
	}
}

void UMeshPaintStrokeToolBase::RegisterActions(FInteractiveToolActionSet& ActionSet)
{
	// The ids, names and chords of the engine brush tools, so the editor key bindings carry over.
	const int32 BaseActionID = (int32)EStandardToolActions::BaseClientDefinedActionID;
	constexpr EToolActionKeyRepeatMode KeyRepeat = EToolActionKeyRepeatMode::Enabled;

	ActionSet.RegisterAction(this, BaseActionID + 10,
		TEXT("BrushIncreaseSize"),
		LOCTEXT("BrushIncreaseSize", "Increase Brush Size"),
		LOCTEXT("BrushIncreaseSizeTooltip", "Increases the brush radius by 10 percent."),
		EModifierKey::None, EKeys::RightBracket,
		[this]() { IncreaseBrushRadiusAction(); },
		KeyRepeat);

	ActionSet.RegisterAction(this, BaseActionID + 11,
		TEXT("BrushDecreaseSize"),
		LOCTEXT("BrushDecreaseSize", "Decrease Brush Size"),
		LOCTEXT("BrushDecreaseSizeTooltip", "Decreases the brush radius by 10 percent."),
		EModifierKey::None, EKeys::LeftBracket,
		[this]() { DecreaseBrushRadiusAction(); },
		KeyRepeat);

	ActionSet.RegisterAction(this, BaseActionID + 12,
		TEXT("BrushIncreaseFalloff"),
		LOCTEXT("BrushIncreaseFalloff", "Softer Brush"),
		LOCTEXT("BrushIncreaseFalloffTooltip", "Makes the brush softer by lowering its hardness."),
		EModifierKey::Shift | EModifierKey::Control, EKeys::RightBracket,
		[this]() { MakeBrushSofterAction(); },
		KeyRepeat);

	ActionSet.RegisterAction(this, BaseActionID + 13,
		TEXT("BrushDecreaseFalloff"),
		LOCTEXT("BrushDecreaseFalloff", "Harder Brush"),
		LOCTEXT("BrushDecreaseFalloffTooltip", "Makes the brush harder by raising its hardness."),
		EModifierKey::Shift | EModifierKey::Control, EKeys::LeftBracket,
		[this]() { MakeBrushHarderAction(); },
		KeyRepeat);

	ActionSet.RegisterAction(this, BaseActionID + 14,
		TEXT("BrushIncreaseStrength"),
		LOCTEXT("BrushIncreaseStrength", "Increase Brush Strength"),
		LOCTEXT("BrushIncreaseStrengthTooltip", "Increases the brush strength by a fixed step."),
		EModifierKey::Control, EKeys::RightBracket,
		[this]() { IncreaseBrushStrengthAction(); },
		KeyRepeat);

	ActionSet.RegisterAction(this, BaseActionID + 15,
		TEXT("BrushDecreaseStrength"),
		LOCTEXT("BrushDecreaseStrength", "Decrease Brush Strength"),
		LOCTEXT("BrushDecreaseStrengthTooltip", "Decreases the brush strength by a fixed step."),
		EModifierKey::Control, EKeys::LeftBracket,
		[this]() { DecreaseBrushStrengthAction(); },
		KeyRepeat);
}

void UMeshPaintStrokeToolBase::OnBeginDrag(const FRay& Ray)
{
	FHitResult Hit;
	if (HitTest(Ray, Hit))
	{
		UpdateBrushStamp(Hit.ImpactPoint, Hit.Normal, Hit.Distance);
	}
}

void UMeshPaintStrokeToolBase::OnUpdateDrag(const FRay& Ray)
{
	FHitResult Hit;
	if (HitTest(Ray, Hit))
	{
		UpdateBrushStamp(Hit.ImpactPoint, Hit.Normal, Hit.Distance);
	}
}

bool UMeshPaintStrokeToolBase::OnUpdateHover(const FInputDeviceRay& DevicePos)
{
	if (ULocalTwoAxisPropertyEditInputBehavior* EditBehavior = BrushEditBehavior.Get())
	{
		// The brush stays where it is while B edits it.
		if (EditBehavior->IsEditing())
		{
			return true;
		}

		// Keeps the HUD text of the next B edit at the cursor.
		EditBehavior->ResetOrigin(DevicePos.ScreenPosition);
	}

	FHitResult Hit;
	if (HitTest(DevicePos.WorldRay, Hit))
	{
		UpdateBrushStamp(Hit.ImpactPoint, Hit.Normal, Hit.Distance);
	}
	return true;
}

void UMeshPaintStrokeToolBase::IncreaseBrushRadiusAction()
{
	BrushProperties->Radius = UE::MeshPaintingToolset::StepBrushRadius(BrushProperties->Radius, 1, GetMaxBrushRadius(), FMath::Max(UE::MeshPaintingToolset::GBrushRadiusStepMin, GetMinBrushRadius()));
	NotifyOfPropertyChangeByTool(BrushProperties);
}

void UMeshPaintStrokeToolBase::DecreaseBrushRadiusAction()
{
	BrushProperties->Radius = UE::MeshPaintingToolset::StepBrushRadius(BrushProperties->Radius, -1, GetMaxBrushRadius(), FMath::Max(UE::MeshPaintingToolset::GBrushRadiusStepMin, GetMinBrushRadius()));
	NotifyOfPropertyChangeByTool(BrushProperties);
}

void UMeshPaintStrokeToolBase::IncreaseBrushStrengthAction()
{
	BrushProperties->Strength = UE::MeshPaintingToolset::StepBrushStrength(BrushProperties->Strength, 1);
	NotifyOfPropertyChangeByTool(BrushProperties);
}

void UMeshPaintStrokeToolBase::DecreaseBrushStrengthAction()
{
	BrushProperties->Strength = UE::MeshPaintingToolset::StepBrushStrength(BrushProperties->Strength, -1);
	NotifyOfPropertyChangeByTool(BrushProperties);
}

void UMeshPaintStrokeToolBase::MakeBrushSofterAction()
{
	BrushProperties->Hardness = UE::MeshPaintingToolset::StepBrushSoftness(BrushProperties->Hardness, 1);
	NotifyOfPropertyChangeByTool(BrushProperties);
}

void UMeshPaintStrokeToolBase::MakeBrushHarderAction()
{
	BrushProperties->Hardness = UE::MeshPaintingToolset::StepBrushSoftness(BrushProperties->Hardness, -1);
	NotifyOfPropertyChangeByTool(BrushProperties);
}

double UMeshPaintStrokeToolBase::EstimateMaximumTargetDimension()
{
	return 100.0;
}

void UMeshPaintStrokeToolBase::UpdateBrushStamp(FVector const& InWorldPosition, FVector const& InWorldNormal, const double InHitDistance)
{
	LastBrushStamp.WorldPosition = InWorldPosition;
	LastBrushStamp.WorldNormal = InWorldNormal;
	LastBrushStamp.HitDistance = InHitDistance;
	if (BrushProperties != nullptr)
	{
		LastBrushStamp.Radius = BrushProperties->Radius;
	}
}

void UMeshPaintStrokeToolBase::UpdateSuggestedRadius()
{
	if (BrushProperties == nullptr)
	{
		return;
	}

	BrushProperties->SuggestedRadius = UE::MeshPaintingToolset::ComputeInitialBrushRadius(EstimateMaximumTargetDimension());
}

void UMeshPaintStrokeToolBase::SetupBrushStampIndicator()
{
	if (BrushStampIndicator != nullptr)
	{
		return;
	}

	UInteractiveGizmoManager* GizmoManager = GetToolManager()->GetPairedGizmoManager();
	GizmoManager->RegisterGizmoType(UE::MeshPaintingToolset::Private::BrushIndicatorGizmoType, NewObject<UBrushStampIndicatorBuilder>());
	BrushStampIndicator = GizmoManager->CreateGizmo<UBrushStampIndicator>(UE::MeshPaintingToolset::Private::BrushIndicatorGizmoType, FString(), this);
}

void UMeshPaintStrokeToolBase::UpdateBrushStampIndicator()
{
	if (BrushStampIndicator == nullptr || BrushProperties == nullptr)
	{
		return;
	}

	BrushStampIndicator->LineColor = IsEditingBrush() ? FLinearColor::White : FLinearColor::Green;
	// The indicator draws its inner circle at the radius times this value. The soft edge of the brush begins at the radius
	// times the hardness, see MakeBrushFalloff, so a hard brush has the two circles together.
	BrushStampIndicator->Update(BrushProperties->Radius, LastBrushStamp.WorldPosition, LastBrushStamp.WorldNormal, BrushProperties->Hardness, BrushProperties->Strength);
}

void UMeshPaintStrokeToolBase::ShutdownBrushStampIndicator()
{
	if (BrushStampIndicator == nullptr)
	{
		return;
	}

	UInteractiveGizmoManager* GizmoManager = GetToolManager()->GetPairedGizmoManager();
	GizmoManager->DestroyGizmo(BrushStampIndicator);
	BrushStampIndicator = nullptr;
	GizmoManager->DeregisterGizmoType(UE::MeshPaintingToolset::Private::BrushIndicatorGizmoType);
}

void UMeshPaintStrokeToolBase::SetupBrushEditBehavior()
{
	// Hold B and drag: horizontal changes the radius, vertical the strength.
	ULocalTwoAxisPropertyEditInputBehavior* EditBehavior = NewObject<ULocalTwoAxisPropertyEditInputBehavior>(this);

	EditBehavior->HorizontalProperty.GetValueFunc = [this]()
	{
		return BrushProperties->Radius;
	};
	EditBehavior->HorizontalProperty.SetValueFunc = [this](float InNewValue)
	{
		BrushProperties->Radius = FMath::Clamp(InNewValue, GetMinBrushRadius(), GetMaxBrushRadius());
		NotifyBrushPropertyChanged(GET_MEMBER_NAME_CHECKED(UMeshPaintStrokeBrushProperties, Radius));
	};
	EditBehavior->HorizontalProperty.MutateDeltaFunc = [this](float InDelta)
	{
		// A world radius: the same mouse move changes it more on a surface further away.
		return InDelta * (float)LastBrushStamp.HitDistance;
	};
	EditBehavior->HorizontalProperty.Name = LOCTEXT("BrushRadius", "Radius");
	EditBehavior->HorizontalProperty.EditRate = 0.001f;
	EditBehavior->HorizontalProperty.bEnabled = true;

	EditBehavior->VerticalProperty.GetValueFunc = [this]()
	{
		return BrushProperties->Strength;
	};
	EditBehavior->VerticalProperty.SetValueFunc = [this](float InNewValue)
	{
		BrushProperties->Strength = FMath::Clamp(InNewValue, 0.0f, 1.0f);
		NotifyBrushPropertyChanged(GET_MEMBER_NAME_CHECKED(UMeshPaintStrokeBrushProperties, Strength));
	};
	EditBehavior->VerticalProperty.Name = LOCTEXT("BrushStrength", "Strength");
	EditBehavior->VerticalProperty.EditRate = 0.005f;
	EditBehavior->VerticalProperty.bEnabled = true;

	EditBehavior->OnDragUpdated.AddWeakLambda(this, [this]()
	{
		NotifyOfPropertyChangeByTool(BrushProperties);
	});

	EditBehavior->Initialize();
	AddInputBehavior(EditBehavior);
	BrushEditBehavior = EditBehavior;
}

float UMeshPaintStrokeToolBase::GetMaxBrushRadius() const
{
	return UE::MeshPaintingToolset::GBrushRadiusStepMax;
}

float UMeshPaintStrokeToolBase::GetMinBrushRadius() const
{
	return 0.1f;
}

void UMeshPaintStrokeToolBase::NotifyBrushPropertyChanged(const FName InPropertyName)
{
#if WITH_EDITOR
	FPropertyChangedEvent PropertyChangedEvent(UMeshPaintStrokeBrushProperties::StaticClass()->FindPropertyByName(InPropertyName));
	BrushProperties->PostEditChangeProperty(PropertyChangedEvent);
#endif
}

bool UMeshPaintStrokeToolBase::IsEditingBrush() const
{
	ULocalTwoAxisPropertyEditInputBehavior const* EditBehavior = BrushEditBehavior.Get();
	return EditBehavior != nullptr && EditBehavior->IsEditing();
}

#undef LOCTEXT_NAMESPACE
