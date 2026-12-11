// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TattooBuilder/Customization/CharacterTattooBuilderSurfaceConfigCustomization.h"

// Core
#include "Internationalization/Text.h"

// CoreUObject
#include "UObject/StrongObjectPtr.h"

// Engine
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "StaticMeshResources.h"

// SlateCore
#include "Layout/Geometry.h"
#include "Rendering/DrawElements.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateBrush.h"
#include "Textures/SlateIcon.h"
#include "Widgets/SLeafWidget.h"

// Slate
#include "Framework/Commands/UIAction.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

// PropertyEditor
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "DetailWidgetRow.h"
#include "Modules/ModuleManager.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailGroup.h"
#include "PropertyHandle.h"

// CharacterEditToolsEditor
#include "MaterialEdit/Customization/CharacterMaterialEditCustomizationUtils.h"
#include "TattooBuilder/Widgets/SCharacterTattooBuilderUVCanvas.h"

// CharacterEditTools
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"

#define LOCTEXT_NAMESPACE "CharacterTattooBuilderSurfaceConfigCustomization"

namespace UE::CharacterEditToolsEditor::Tattoo::Private
{
	/** The SourceMeshByBody keys of the edited surface; empty when several surfaces with different keys are selected. */
	static TArray<FName> GetSourceBodies(const TSharedRef<IPropertyHandle>& InStructHandle)
	{
		TArray<FName> Bodies;
		TArray<void*> RawData;
		InStructHandle->AccessRawData(RawData);
		for (int32 Index = 0; Index < RawData.Num(); ++Index)
		{
			const FCharacterTattooBuilderSurfaceConfig* Surface = static_cast<const FCharacterTattooBuilderSurfaceConfig*>(RawData[Index]);
			if (!Surface)
			{
				return {};
			}
			TArray<FName> SurfaceBodies;
			Surface->SourceMeshByBody.GenerateKeyArray(SurfaceBodies);
			SurfaceBodies.Sort(FNameLexicalLess());
			if (Index == 0)
			{
				Bodies = MoveTemp(SurfaceBodies);
			}
			else if (SurfaceBodies != Bodies)
			{
				return {};
			}
		}
		return Bodies;
	}

	/** The edited surface, or null while the handle is stale or several surfaces are selected. Read fresh on every use: array edits move it. */
	static const FCharacterTattooBuilderSurfaceConfig* GetSurface(const TSharedRef<IPropertyHandle>& InStructHandle)
	{
		if (!InStructHandle->IsValidHandle())
		{
			return nullptr;
		}
		TArray<void*> RawData;
		InStructHandle->AccessRawData(RawData);
		return RawData.Num() == 1 ? static_cast<const FCharacterTattooBuilderSurfaceConfig*>(RawData[0]) : nullptr;
	}

	/** The guide named InName, else the first guide (the one the tool's canvas shows), else null. */
	static const FCharacterTattooBuilderGuideTexture* FindGuide(const FCharacterTattooBuilderSurfaceConfig& InSurface, FName InName)
	{
		const FCharacterTattooBuilderGuideTexture* Guide = InSurface.GuideTextures.FindByPredicate([InName](const FCharacterTattooBuilderGuideTexture& InGuide)
		{
			return InGuide.Name == InName;
		});
		return Guide ? Guide : (InSurface.GuideTextures.IsEmpty() ? nullptr : &InSurface.GuideTextures[0]);
	}

	static FText GetGuideText(const FCharacterTattooBuilderGuideTexture& InGuide)
	{
		return InGuide.Label.IsEmpty() ? FText::FromName(InGuide.Name) : InGuide.Label;
	}

	/** Which text the label preview shows. */
	enum class ELabelPreviewForm : uint8
	{
		/** As the tool's canvas at the preview size: Long if it fits, else Short, else hidden (per group). */
		Auto,
		/** Every label's LongText (ShortText when it has none), fitting or not. */
		Long,
		/** Every label's ShortText (LongText when it has none), fitting or not. */
		Short,
	};

	/** The label preview's options, shared by its controls and its canvas. */
	struct FLabelPreviewSettings
	{
		/** The picked guide; NAME_None (or a name no longer in GuideTextures) shows the first, as the tool's canvas does. */
		FName Guide;
		ELabelPreviewForm Form = ELabelPreviewForm::Auto;
		/** Transfer surfaces: draw the authoring UV (UV1) wireframe of TransferReferenceMesh. */
		bool bShowMesh = true;
	};

	static FText GetLabelFormText(ELabelPreviewForm InForm)
	{
		switch (InForm)
		{
			case ELabelPreviewForm::Long:
				return LOCTEXT("LabelFormLong", "Long Labels");
			case ELabelPreviewForm::Short:
				return LOCTEXT("LabelFormShort", "Short Labels");
			default:
				return LOCTEXT("LabelFormAuto", "Labels as in the Tool");
		}
	}

	/** Every label at its UV with the text of InForm (Long or Short), skipping labels with neither text. */
	static void LayoutLabelsInForm(TConstArrayView<FCharacterTattooBuilderCanvasLabel> InLabels, ELabelPreviewForm InForm,
		TArray<SCharacterTattooBuilderUVCanvas::FLabelLayout>& OutLayout)
	{
		OutLayout.Reset();
		for (int32 Index = 0; Index < InLabels.Num(); ++Index)
		{
			const FCharacterTattooBuilderCanvasLabel& Label = InLabels[Index];
			const FText& Preferred = InForm == ELabelPreviewForm::Long ? Label.LongText : Label.ShortText;
			const FText& Fallback = InForm == ELabelPreviewForm::Long ? Label.ShortText : Label.LongText;
			const FText& Text = Preferred.IsEmpty() ? Fallback : Preferred;
			if (!Text.IsEmpty())
			{
				SCharacterTattooBuilderUVCanvas::FLabelLayout& Layout = OutLayout.AddDefaulted_GetRef();
				Layout.Label = Index;
				Layout.Text = Text;
				Layout.UV = FVector2D(Label.UV);
			}
		}
	}

	/**
	 * Read-only preview of a surface's canvas labels over one of its guide textures and, for Transfer surfaces, the authoring UV
	 * wireframe of TransferReferenceMesh, painted like the tool's UV canvas (shared SCharacterTattooBuilderUVCanvas painters).
	 * Reads the surface on every paint, so label edits show as they are typed.
	 */
	class SCanvasLabelPreview : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SCanvasLabelPreview) {}
			/** The edited surface; may return null. */
			SLATE_ARGUMENT(TFunction<const FCharacterTattooBuilderSurfaceConfig*()>, Surface)
			SLATE_ARGUMENT(TSharedPtr<const FLabelPreviewSettings>, Settings)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			Surface = InArgs._Surface;
			Settings = InArgs._Settings;
			check(Settings.IsValid());
			// The surface isn't an attribute; paint every frame so edits elsewhere in the details panel show.
			ForceVolatile(true);
		}

		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
			int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
		{
			const FVector2D LocalSize(AllottedGeometry.GetLocalSize());
			const double Side = FMath::Max(1.0, FMath::Min(LocalSize.X, LocalSize.Y));
			const FVector2D Origin = (LocalSize - FVector2D(Side)) * 0.5;
			const FCharacterTattooBuilderSurfaceConfig* SurfaceConfig = Surface ? Surface() : nullptr;

			OutDrawElements.PushClip(FSlateClippingZone(AllottedGeometry));
			const FCharacterTattooBuilderGuideTexture* ShownGuide = SurfaceConfig ? FindGuide(*SurfaceConfig, Settings->Guide) : nullptr;
			LayerId = SCharacterTattooBuilderUVCanvas::PaintAtlasBackground(GetGuideBrush(ShownGuide), Origin, Side, AllottedGeometry, OutDrawElements, LayerId);
			if (SurfaceConfig)
			{
				if (Settings->bShowMesh && SurfaceConfig->UVMode == ECharacterTattooBuilderUVMode::Transfer)
				{
					LayerId = SCharacterTattooBuilderUVCanvas::PaintMeshWireframe(GetReferenceTriangles(SurfaceConfig->TransferReferenceMesh), Origin, Side,
						AllottedGeometry, OutDrawElements, LayerId);
				}

				TArray<SCharacterTattooBuilderUVCanvas::FLabelLayout> Layout;
				if (Settings->Form == ELabelPreviewForm::Auto)
				{
					SCharacterTattooBuilderUVCanvas::LayoutLabels(SurfaceConfig->CanvasLabels, Side, Layout);
				}
				else
				{
					LayoutLabelsInForm(SurfaceConfig->CanvasLabels, Settings->Form, Layout);
				}
				LayerId = SCharacterTattooBuilderUVCanvas::PaintLabels(Layout, Origin, Side, AllottedGeometry, OutDrawElements, LayerId);
			}
			OutDrawElements.PopClip();
			return LayerId;
		}

		virtual FVector2D ComputeDesiredSize(float) const override
		{
			return FVector2D(PreviewSize);
		}

	private:
		/** The brush of InGuide's texture (with one retry if a missing asset appears in the registry), or null for the checkerboard. */
		const FSlateBrush* GetGuideBrush(const FCharacterTattooBuilderGuideTexture* InGuide) const
		{
			const FSoftObjectPath Path = InGuide ? InGuide->Texture.ToSoftObjectPath() : FSoftObjectPath();
			if (!bGuideTextureLoadAttempted || GuideTexturePath != Path)
			{
				GuideTexture.Reset();
				GuideBrush.SetResourceObject(nullptr);
				GuideTexturePath = Path;
				bGuideTextureLoadAttempted = true;
				bGuideTextureRegisteredLoadAttempted = false;
				GuideTexture.Reset(InGuide ? InGuide->Texture.LoadSynchronous() : nullptr);
			}
			else if (InGuide != nullptr && !GuideTexture.IsValid() && !Path.IsNull() && !bGuideTextureRegisteredLoadAttempted)
			{
				const IAssetRegistry& AssetRegistry = FModuleManager::GetModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
				if (AssetRegistry.GetAssetByObjectPath(Path).IsValid())
				{
					bGuideTextureRegisteredLoadAttempted = true;
					GuideTexture.Reset(InGuide->Texture.LoadSynchronous());
				}
			}
			UTexture2D* Texture = GuideTexture.Get();
			if (!Texture)
			{
				return nullptr;
			}
			if (GuideBrush.GetResourceObject() != Texture)
			{
				GuideBrush.SetResourceObject(Texture);
				GuideBrush.DrawAs = ESlateBrushDrawType::Image;
				GuideBrush.ImageSize = FVector2f(FMath::Max(1, Texture->GetSizeX()), FMath::Max(1, Texture->GetSizeY()));
			}
			return &GuideBrush;
		}

		/**
		 * UV1 (the authoring layout) of every LOD0 triangle of InMesh, 3 points each; empty while it compiles or without UV1. Cached per
		 * render data, so a reimport is picked up.
		 */
		TConstArrayView<FVector2f> GetReferenceTriangles(const TSoftObjectPtr<UStaticMesh>& InMesh) const
		{
			UStaticMesh* Mesh = InMesh.LoadSynchronous();
			const FStaticMeshRenderData* RenderData = Mesh && !Mesh->IsCompiling() ? Mesh->GetRenderData() : nullptr;
			if (!RenderData || RenderData->LODResources.IsEmpty())
			{
				return {};
			}
			if (ReferenceMesh.Get() != Mesh || ReferenceRenderData != RenderData)
			{
				ReferenceMesh = Mesh;
				ReferenceRenderData = RenderData;
				ReferenceTriangles.Reset();

				const FStaticMeshLODResources& LOD = RenderData->LODResources[0];
				const FStaticMeshVertexBuffer& Vertices = LOD.VertexBuffers.StaticMeshVertexBuffer;
				if (Vertices.GetNumTexCoords() > 1)
				{
					const FIndexArrayView Indices = LOD.IndexBuffer.GetArrayView();
					ReferenceTriangles.Reserve(Indices.Num());
					for (int32 Index = 0; Index + 2 < Indices.Num(); Index += 3)
					{
						ReferenceTriangles.Add(Vertices.GetVertexUV(Indices[Index], 1));
						ReferenceTriangles.Add(Vertices.GetVertexUV(Indices[Index + 1], 1));
						ReferenceTriangles.Add(Vertices.GetVertexUV(Indices[Index + 2], 1));
					}
				}
			}
			return ReferenceTriangles;
		}

		static constexpr double PreviewSize = 512.0;

		TFunction<const FCharacterTattooBuilderSurfaceConfig*()> Surface;
		TSharedPtr<const FLabelPreviewSettings> Settings;
		/** Keeps the shown guide loaded; the brush doesn't reference its resource for the garbage collector. */
		mutable TStrongObjectPtr<UTexture2D> GuideTexture;
		mutable FSoftObjectPath GuideTexturePath;
		mutable bool bGuideTextureLoadAttempted = false;
		/** Avoid repeated synchronous retries after the asset appears in the registry but still cannot load. */
		mutable bool bGuideTextureRegisteredLoadAttempted = false;
		mutable FSlateBrush GuideBrush;
		mutable TWeakObjectPtr<UStaticMesh> ReferenceMesh;
		/** Identity only (never dereferenced): a new pointer means the mesh was rebuilt. */
		mutable const FStaticMeshRenderData* ReferenceRenderData = nullptr;
		mutable TArray<FVector2f> ReferenceTriangles;
	};

	/** The header summary: the surface's display name, or its name when the display name is empty. */
	static FText GetSurfaceTitle(const TSharedRef<IPropertyHandle>& InStructHandle)
	{
		FText DisplayName;
		if (const TSharedPtr<IPropertyHandle> DisplayNameHandle = InStructHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderSurfaceConfig, DisplayName)))
		{
			DisplayNameHandle->GetValueAsDisplayText(DisplayName);
		}
		if (!DisplayName.IsEmpty())
		{
			return DisplayName;
		}
		return UE::Character::Private::GetNameValueText(InStructHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderSurfaceConfig, Name)));
	}
}

TSharedRef<IPropertyTypeCustomization> FCharacterTattooBuilderSurfaceConfigCustomization::MakeInstance()
{
	return MakeShared<FCharacterTattooBuilderSurfaceConfigCustomization>();
}

void FCharacterTattooBuilderSurfaceConfigCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InStructPropertyHandle, FDetailWidgetRow& HeaderRow,
	IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Private;

	HeaderRow
	.NameContent()
	[
		InStructPropertyHandle->CreatePropertyNameWidget()
	]
	.ValueContent()
	[
		SNew(STextBlock)
		.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
		.Text_Lambda([InStructPropertyHandle]()
		{
			return GetSurfaceTitle(InStructPropertyHandle);
		})
	];
}

void FCharacterTattooBuilderSurfaceConfigCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> InStructPropertyHandle, IDetailChildrenBuilder& ChildBuilder,
	IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Private;

	uint32 NumChildren = 0;
	InStructPropertyHandle->GetNumChildren(NumChildren);
	for (uint32 ChildIndex = 0; ChildIndex < NumChildren; ++ChildIndex)
	{
		const TSharedPtr<IPropertyHandle> ChildHandle = InStructPropertyHandle->GetChildHandle(ChildIndex);
		if (!ChildHandle.IsValid())
		{
			continue;
		}

		const FProperty* ChildProperty = ChildHandle->GetProperty();
		if (ChildProperty && ChildProperty->GetFName() == GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderSurfaceConfig, CanvasLabels))
		{
			AddLabelPreview(InStructPropertyHandle, ChildBuilder);
			ChildBuilder.AddProperty(ChildHandle.ToSharedRef());
			continue;
		}
		if (!ChildProperty || ChildProperty->GetFName() != GET_MEMBER_NAME_CHECKED(FCharacterTattooBuilderSurfaceConfig, CanonicalBody))
		{
			ChildBuilder.AddProperty(ChildHandle.ToSharedRef());
			continue;
		}

		// AddProperty keeps the row's EditCondition (Transfer only) and EditConditionHides.
		const TSharedRef<IPropertyHandle> BodyHandle = ChildHandle.ToSharedRef();
		ChildBuilder.AddProperty(BodyHandle)
			.CustomWidget()
			.NameContent()
			[
				BodyHandle->CreatePropertyNameWidget()
			]
			.ValueContent()
			.MinDesiredWidth(125.0f)
			[
				SNew(SComboButton)
				.OnGetMenuContent_Lambda([InStructPropertyHandle, BodyHandle]()
				{
					// Read the keys each time the menu opens, so edits to SourceMeshByBody show without a panel rebuild.
					FMenuBuilder MenuBuilder(/*bShouldCloseWindowAfterMenuSelection*/ true, nullptr);
					const TArray<FName> Bodies = GetSourceBodies(InStructPropertyHandle);
					for (const FName Body : Bodies)
					{
						MenuBuilder.AddMenuEntry(
							Body.IsNone() ? LOCTEXT("AnyBody", "(Any body)") : FText::FromName(Body),
							FText::GetEmpty(),
							FSlateIcon(),
							FUIAction(FExecuteAction::CreateLambda([BodyHandle, Body]()
							{
								BodyHandle->SetValue(Body);
							})));
					}
					if (Bodies.IsEmpty())
					{
						MenuBuilder.AddMenuEntry(LOCTEXT("NoBodies", "Source Mesh By Body has no bodies"), FText::GetEmpty(), FSlateIcon(),
							FUIAction(FExecuteAction(), FCanExecuteAction::CreateLambda([]()
							{
								return false;
							})));
					}
					return MenuBuilder.MakeWidget();
				})
				.ButtonContent()
				[
					SNew(STextBlock)
					.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
					.Text_Lambda([BodyHandle]()
					{
						return UE::Character::Private::GetNameValueText(BodyHandle);
					})
				]
			];
	}
}

void FCharacterTattooBuilderSurfaceConfigCustomization::AddLabelPreview(const TSharedRef<IPropertyHandle>& InStructPropertyHandle, IDetailChildrenBuilder& ChildBuilder)
{
	using namespace UE::CharacterEditToolsEditor::Tattoo::Private;

	const TSharedRef<FLabelPreviewSettings> Settings = MakeShared<FLabelPreviewSettings>();
	auto GetGuideName = [InStructPropertyHandle, Settings]()
	{
		const FCharacterTattooBuilderSurfaceConfig* Surface = GetSurface(InStructPropertyHandle);
		const FCharacterTattooBuilderGuideTexture* Guide = Surface ? FindGuide(*Surface, Settings->Guide) : nullptr;
		return Guide ? GetGuideText(*Guide) : LOCTEXT("NoGuide", "(No guide texture)");
	};
	auto IsTransfer = [InStructPropertyHandle]()
	{
		const FCharacterTattooBuilderSurfaceConfig* Surface = GetSurface(InStructPropertyHandle);
		return Surface && Surface->UVMode == ECharacterTattooBuilderUVMode::Transfer;
	};

	// A group so the preview starts collapsed; it is large and only needed while editing the labels.
	IDetailGroup& Group = ChildBuilder.AddGroup(TEXT("CanvasLabelPreview"), LOCTEXT("LabelPreview", "Canvas Label Preview"), /*bStartExpanded*/ false);
	Group.SetToolTip(LOCTEXT("LabelPreviewTooltip", "The canvas labels over a guide texture, as the tool's UV canvas lays them out at this size."));
	Group.AddWidgetRow()
	.FilterString(LOCTEXT("LabelPreviewFilter", "Canvas Label Preview"))
	.NameContent()
	[
		SNew(STextBlock)
		.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
		.Text(LOCTEXT("LabelPreviewRow", "Preview"))
	]
	.ValueContent()
	.MinDesiredWidth(256.0f)
	.MaxDesiredWidth(512.0f)
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 2.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			[
				SNew(SComboButton)
				.ToolTipText(LOCTEXT("GuidePickerTooltip", "Guide texture shown behind the labels"))
				.OnGetMenuContent_Lambda([InStructPropertyHandle, Settings]()
				{
					FMenuBuilder MenuBuilder(/*bShouldCloseWindowAfterMenuSelection*/ true, nullptr);
					if (const FCharacterTattooBuilderSurfaceConfig* Surface = GetSurface(InStructPropertyHandle))
					{
						for (const FCharacterTattooBuilderGuideTexture& Guide : Surface->GuideTextures)
						{
							const FName GuideName = Guide.Name;
							MenuBuilder.AddMenuEntry(GetGuideText(Guide), FText::FromName(GuideName), FSlateIcon(),
								FUIAction(FExecuteAction::CreateLambda([Settings, GuideName]()
								{
									Settings->Guide = GuideName;
								})));
						}
					}
					return MenuBuilder.MakeWidget();
				})
				.ButtonContent()
				[
					SNew(STextBlock)
					.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
					.Text_Lambda(GetGuideName)
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.Padding(4.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SComboButton)
				.ToolTipText(LOCTEXT("LabelFormTooltip", "Labels as the tool's canvas picks them at this size, or every label's long or short text"))
				.OnGetMenuContent_Lambda([Settings]()
				{
					FMenuBuilder MenuBuilder(/*bShouldCloseWindowAfterMenuSelection*/ true, nullptr);
					for (const ELabelPreviewForm Form : { ELabelPreviewForm::Auto, ELabelPreviewForm::Long, ELabelPreviewForm::Short })
					{
						MenuBuilder.AddMenuEntry(GetLabelFormText(Form), FText::GetEmpty(), FSlateIcon(),
							FUIAction(FExecuteAction::CreateLambda([Settings, Form]()
							{
								Settings->Form = Form;
							})));
					}
					return MenuBuilder.MakeWidget();
				})
				.ButtonContent()
				[
					SNew(STextBlock)
					.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
					.Text_Lambda([Settings]()
					{
						return GetLabelFormText(Settings->Form);
					})
				]
			]
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(8.0f, 0.0f, 0.0f, 0.0f)
			[
				SNew(SCheckBox)
				.ToolTipText(LOCTEXT("ShowMeshTooltip", "Show the authoring UV (UV1) wireframe of Transfer Reference Mesh"))
				.IsEnabled_Lambda(IsTransfer)
				.IsChecked_Lambda([Settings]()
				{
					return Settings->bShowMesh ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
				})
				.OnCheckStateChanged_Lambda([Settings](ECheckBoxState InState)
				{
					Settings->bShowMesh = InState == ECheckBoxState::Checked;
				})
				[
					SNew(STextBlock)
					.Font(FAppStyle::Get().GetFontStyle("PropertyWindow.NormalFont"))
					.Text(LOCTEXT("ShowMesh", "Mesh"))
				]
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.0f, 2.0f)
		[
			SNew(SBox)
			.HeightOverride(512.0f)
			[
				SNew(SCanvasLabelPreview)
				.Surface([InStructPropertyHandle]()
				{
					return GetSurface(InStructPropertyHandle);
				})
				.Settings(Settings)
			]
		]
	];
}

#undef LOCTEXT_NAMESPACE
