// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PixelInspectorDetailsCustomization.h"

#include "Containers/Array.h"
#include "Containers/EnumAsByte.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "IDetailPropertyRow.h"
#include "DetailWidgetRow.h"
#include "Engine/EngineTypes.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"
#include "Math/IntPoint.h"
#include "Math/UnrealMathSSE.h"
#include "Math/Vector2D.h"
#include "Misc/AssertionMacros.h"
#include "Misc/Attribute.h"
#include "Modules/ModuleManager.h"
#include "PixelInspectorModule.h"
#include "PixelInspectorView.h"
#include "PixelInspectorSampler.h"
#include "PropertyHandle.h"
#include "RenderUtils.h"
#include "RHI.h"
#include "EditorViewportClient.h"
#include "UnrealClient.h"
#include "SlotBase.h"
#include "Templates/Casts.h"
#include "Types/SlateEnums.h"
#include "UObject/WeakObjectPtr.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

class IPropertyHandle;
class UObject;
struct FGeometry;
struct FPointerEvent;

#define LOCTEXT_NAMESPACE "PixelInspector"


FPixelInspectorDetailsCustomization::FPixelInspectorDetailsCustomization()
{
	CachedDetailBuilder = nullptr;
}

TSharedRef<IDetailCustomization> FPixelInspectorDetailsCustomization::MakeInstance()
{
	return MakeShareable(new FPixelInspectorDetailsCustomization);
}

TSharedRef<SHorizontalBox> FPixelInspectorDetailsCustomization::GetGridColorContext()
{
	TSharedRef<SHorizontalBox> HorizontalMainGrid = SNew(SHorizontalBox);
	for (int32 ColumnIndex = 0; ColumnIndex < FinalColorContextGridSize; ++ColumnIndex)
	{
		TSharedRef<SVerticalBox> VerticalColumn = SNew(SVerticalBox);
		for (int32 RowIndex = 0; RowIndex < FinalColorContextGridSize; ++RowIndex)
		{
			VerticalColumn->AddSlot()
				.AutoHeight()
				.Padding(0.0f, 2.0f)
				.VAlign(VAlign_Center)
				.HAlign(HAlign_Center)
				[
					CreateColorCell(RowIndex, ColumnIndex, PixelInspectorView->FinalColorContext[ColumnIndex + RowIndex*FinalColorContextGridSize])
				];
		}
		HorizontalMainGrid->AddSlot()
			.AutoWidth()
			.Padding(2.0f, 2.0f)
			.VAlign(VAlign_Center)
			.HAlign(HAlign_Center)
			[
				VerticalColumn
			];
	}
	return HorizontalMainGrid;
}

FReply FPixelInspectorDetailsCustomization::HandleColorCellMouseButtonDown(const FGeometry &, const FPointerEvent &, int32 RowIndex, int32 ColumnIndex)
{
	FIntPoint InspectViewportPos;
	if (!PixelInspectorView.IsValid() || !PixelInspectorView->GetContextCoordinate(RowIndex, ColumnIndex, InspectViewportPos)
		|| (RowIndex == FinalColorContextGridSize / 2 && ColumnIndex == FinalColorContextGridSize / 2))
	{
		return FReply::Handled();
	}
	FEditorViewportClient* Target = PixelInspector::FindViewport(PixelInspectorView->SampleViewportId);
	if (!Target || Target->Viewport->GetSizeXY() != PixelInspectorView->SampleViewportSize)
	{
		return FReply::Handled();
	}
	FPixelInspectorModule& PixelInspectorModule = FModuleManager::LoadModuleChecked<FPixelInspectorModule>(TEXT("PixelInspectorModule"));
	PixelInspectorModule.SetViewportInformation(PixelInspectorView->SampleViewportId, PixelInspectorView->SampleViewportSize);
	bool IsInspectorActive = PixelInspectorModule.IsPixelInspectorEnable();
	if (!IsInspectorActive)
	{
		PixelInspectorModule.ActivateCoordinateMode();
	}
	PixelInspectorModule.SetCoordinatePosition(InspectViewportPos, true);
	return FReply::Handled();
}

TSharedRef<SColorBlock> FPixelInspectorDetailsCustomization::CreateColorCell(int32 RowIndex, int32 ColumnIndex, const FLinearColor &CellColor)
{
	int32 SquareSize = FMath::FloorToInt(80.0f / (float)FinalColorContextGridSize);
	return SNew(SColorBlock)
		.Color(CellColor)
		.AlphaDisplayMode(EColorBlockAlphaDisplayMode::Ignore)
		.Size(FVector2D(SquareSize, SquareSize))
		.OnMouseButtonDown(this, &FPixelInspectorDetailsCustomization::HandleColorCellMouseButtonDown, RowIndex, ColumnIndex);
}

void FPixelInspectorDetailsCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	CachedDetailBuilder = &DetailBuilder;
	TArray<TWeakObjectPtr<UObject>> EditingObjects;
	DetailBuilder.GetObjectsBeingCustomized(EditingObjects);
	check(EditingObjects.Num() == 1);

	PixelInspectorView = Cast<UPixelInspectorView>(EditingObjects[0].Get());

	IDetailCategoryBuilder& FinalColorCategory = DetailBuilder.EditCategory("FinalColor", FText::GetEmpty());
	FinalColorCategory.SetSortOrder(0);
	DetailBuilder.EditCategory("SceneColor", FText::GetEmpty()).SetSortOrder(1);
	if (PixelInspectorView.IsValid() )
	{
		FDetailWidgetRow& MergeRow = FinalColorCategory.AddCustomRow(LOCTEXT("FinalColorContextArray", "Context Color"))
		.NameContent()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("ContextColorRowTitle", "Context Colors"))
		];

		MergeRow.ValueContent()
		[
			GetGridColorContext()
		];
	}
	

	const TSharedRef<IPropertyHandle> SubstrateProperty = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UPixelInspectorView, Substrate));
	DetailBuilder.HideProperty(SubstrateProperty);
	// Blendable Substrate uses the legacy GBuffer fields, including on platforms without adaptive GBuffer support.
	if (Substrate::IsSubstrateEnabled() && !Substrate::IsSubstrateBlendableGBufferEnabled(GMaxRHIShaderPlatform))
	{
		IDetailCategoryBuilder& SubstrateCategory = DetailBuilder.EditCategory("Substrate", LOCTEXT("SubstrateCategory", "Substrate"));
		SubstrateCategory.SetSortOrder(2);
		SubstrateCategory.AddCustomRow(LOCTEXT("SubstrateComponentFilter", "Shading Component"))
		.WholeRowContent()
		[
			SNew(STextBlock)
			.Text(LOCTEXT("SubstrateComponentDescription", "Showing the first shading component."))
			.AutoWrapText(true)
		];
		SubstrateCategory.AddProperty(SubstrateProperty->GetChildHandle(GET_MEMBER_NAME_CHECKED(FPixelInspectorSubstrateSample, bIsValid)))
			.DisplayName(LOCTEXT("SubstrateDataAvailable", "Data Available"));
		SubstrateCategory.AddProperty(SubstrateProperty->GetChildHandle(GET_MEMBER_NAME_CHECKED(FPixelInspectorSubstrateSample, ClosureCount)))
			.DisplayName(LOCTEXT("SubstrateShadingComponents", "Shading Components"))
			.IsEnabled(PixelInspectorView->Substrate.bIsValid);
		const FName MaterialProperties[] = {
			GET_MEMBER_NAME_CHECKED(FPixelInspectorSubstrateSample, Normal),
			GET_MEMBER_NAME_CHECKED(FPixelInspectorSubstrateSample, DiffuseColor),
			GET_MEMBER_NAME_CHECKED(FPixelInspectorSubstrateSample, SpecularColor),
			GET_MEMBER_NAME_CHECKED(FPixelInspectorSubstrateSample, Roughness),
			GET_MEMBER_NAME_CHECKED(FPixelInspectorSubstrateSample, AmbientOcclusion)
		};
		for (FName PropertyName : MaterialProperties)
		{
			SubstrateCategory.AddProperty(SubstrateProperty->GetChildHandle(PropertyName))
				.IsEnabled(PixelInspectorView->Substrate.bIsValid);
		}

		// Keep the material layout fixed across samples, including pixels with no material data.
		DetailBuilder.HideCategory("GBufferA");
		DetailBuilder.HideCategory("GBufferB");
		DetailBuilder.HideCategory("GBufferC");
		DetailBuilder.HideCategory("GBufferD");
		return;
	}
	DetailBuilder.HideCategory("Substrate");

	// Keep unavailable legacy values visible but disabled.
	int32 CategorySortOrder = 2;
	for (FName CategoryName : { FName("GBufferA"), FName("GBufferB"), FName("GBufferC"), FName("GBufferD") })
	{
		IDetailCategoryBuilder& Category = DetailBuilder.EditCategory(CategoryName);
		Category.SetSortOrder(CategorySortOrder++);
		TArray<TSharedRef<IPropertyHandle>> Properties;
		Category.GetDefaultProperties(Properties);
		const bool bDataAvailable = PixelInspectorView->bGBufferValid
			&& (CategoryName != FName("GBufferD") || PixelInspectorView->bCustomDataValid);
		for (const TSharedRef<IPropertyHandle>& Property : Properties)
		{
			const FName PropertyName = Property->GetProperty()->GetFName();
			if (PropertyName != GET_MEMBER_NAME_CHECKED(UPixelInspectorView, bGBufferValid)
				&& PropertyName != GET_MEMBER_NAME_CHECKED(UPixelInspectorView, bCustomDataValid))
			{
				if (IDetailPropertyRow* Row = DetailBuilder.EditDefaultProperty(Property))
				{
					Row->IsEnabled(bDataAvailable);
				}
			}
		}
	}

	// Show only the options that go with the shading model.
	TSharedRef<IPropertyHandle> SubSurfaceColorProp = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UPixelInspectorView, SubSurfaceColor));
	TSharedRef<IPropertyHandle> SubSurfaceProfileProp = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UPixelInspectorView, SubsurfaceProfile));
	TSharedRef<IPropertyHandle> OpacityProp = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UPixelInspectorView, Opacity));
	TSharedRef<IPropertyHandle> ClearCoatProp = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UPixelInspectorView, ClearCoat));
	TSharedRef<IPropertyHandle> ClearCoatRoughnessProp = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UPixelInspectorView, ClearCoatRoughness));
	TSharedRef<IPropertyHandle> WorldNormalProp = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UPixelInspectorView, WorldNormal));
	TSharedRef<IPropertyHandle> BackLitProp = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UPixelInspectorView, BackLit));
	TSharedRef<IPropertyHandle> ClothProp = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UPixelInspectorView, Cloth));
	TSharedRef<IPropertyHandle> EyeTangentProp = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UPixelInspectorView, EyeTangent));
	TSharedRef<IPropertyHandle> IrisMaskProp = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UPixelInspectorView, IrisMask));
	TSharedRef<IPropertyHandle> IrisDistanceProp = DetailBuilder.GetProperty(GET_MEMBER_NAME_CHECKED(UPixelInspectorView, IrisDistance));

	EMaterialShadingModel MaterialShadingModel = PixelInspectorView->MaterialShadingModel;
	switch (MaterialShadingModel)
	{
		case MSM_DefaultLit:
		case MSM_SingleLayerWater:
		case MSM_ThinTranslucent:
		case MSM_Unlit:
		{
			DetailBuilder.HideProperty(SubSurfaceColorProp);
			DetailBuilder.HideProperty(SubSurfaceProfileProp);
			DetailBuilder.HideProperty(OpacityProp);
			DetailBuilder.HideProperty(ClearCoatProp);
			DetailBuilder.HideProperty(ClearCoatRoughnessProp);
			DetailBuilder.HideProperty(WorldNormalProp);
			DetailBuilder.HideProperty(BackLitProp);
			DetailBuilder.HideProperty(ClothProp);
			DetailBuilder.HideProperty(EyeTangentProp);
			DetailBuilder.HideProperty(IrisMaskProp);
			DetailBuilder.HideProperty(IrisDistanceProp);
		}
		break;
		case MSM_Subsurface:
		case MSM_PreintegratedSkin:
		case MSM_TwoSidedFoliage:
		{
			DetailBuilder.HideProperty(SubSurfaceProfileProp);
			DetailBuilder.HideProperty(ClearCoatProp);
			DetailBuilder.HideProperty(ClearCoatRoughnessProp);
			DetailBuilder.HideProperty(WorldNormalProp);
			DetailBuilder.HideProperty(BackLitProp);
			DetailBuilder.HideProperty(ClothProp);
			DetailBuilder.HideProperty(EyeTangentProp);
			DetailBuilder.HideProperty(IrisMaskProp);
			DetailBuilder.HideProperty(IrisDistanceProp);
		}
		break;
		case MSM_SubsurfaceProfile:
		{
			DetailBuilder.HideProperty(SubSurfaceColorProp);
			DetailBuilder.HideProperty(ClearCoatProp);
			DetailBuilder.HideProperty(ClearCoatRoughnessProp);
			DetailBuilder.HideProperty(WorldNormalProp);
			DetailBuilder.HideProperty(BackLitProp);
			DetailBuilder.HideProperty(ClothProp);
			DetailBuilder.HideProperty(EyeTangentProp);
			DetailBuilder.HideProperty(IrisMaskProp);
			DetailBuilder.HideProperty(IrisDistanceProp);
		}
		break;
		case MSM_ClearCoat:
		{
			DetailBuilder.HideProperty(SubSurfaceColorProp);
			DetailBuilder.HideProperty(SubSurfaceProfileProp);
			DetailBuilder.HideProperty(OpacityProp);
			DetailBuilder.HideProperty(WorldNormalProp);
			DetailBuilder.HideProperty(BackLitProp);
			DetailBuilder.HideProperty(ClothProp);
			DetailBuilder.HideProperty(EyeTangentProp);
			DetailBuilder.HideProperty(IrisMaskProp);
			DetailBuilder.HideProperty(IrisDistanceProp);
		}
		break;
		case MSM_Hair:
		{
			DetailBuilder.HideProperty(SubSurfaceColorProp);
			DetailBuilder.HideProperty(SubSurfaceProfileProp);
			DetailBuilder.HideProperty(OpacityProp);
			DetailBuilder.HideProperty(ClearCoatProp);
			DetailBuilder.HideProperty(ClearCoatRoughnessProp);
			DetailBuilder.HideProperty(ClothProp);
			DetailBuilder.HideProperty(EyeTangentProp);
			DetailBuilder.HideProperty(IrisMaskProp);
			DetailBuilder.HideProperty(IrisDistanceProp);
		}
		break;
		case MSM_Cloth:
		{
			DetailBuilder.HideProperty(SubSurfaceProfileProp);
			DetailBuilder.HideProperty(OpacityProp);
			DetailBuilder.HideProperty(ClearCoatProp);
			DetailBuilder.HideProperty(ClearCoatRoughnessProp);
			DetailBuilder.HideProperty(WorldNormalProp);
			DetailBuilder.HideProperty(BackLitProp);
			DetailBuilder.HideProperty(EyeTangentProp);
			DetailBuilder.HideProperty(IrisMaskProp);
			DetailBuilder.HideProperty(IrisDistanceProp);
		}
		break;
		case MSM_Eye:
		{
			DetailBuilder.HideProperty(SubSurfaceColorProp);
			DetailBuilder.HideProperty(SubSurfaceProfileProp);
			DetailBuilder.HideProperty(OpacityProp);
			DetailBuilder.HideProperty(ClearCoatProp);
			DetailBuilder.HideProperty(ClearCoatRoughnessProp);
			DetailBuilder.HideProperty(WorldNormalProp);
			DetailBuilder.HideProperty(BackLitProp);
			DetailBuilder.HideProperty(ClothProp);
		}
		break;
	}
}

#undef LOCTEXT_NAMESPACE
