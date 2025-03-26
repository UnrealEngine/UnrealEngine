// Copyright Epic Games, Inc. All Rights Reserved.

#include "Text3DComponent.h"

#include "Async/Async.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/StaticMesh.h"
#include "Fonts/CompositeFont.h"
#include "Fonts/SlateTextShaper.h"
#include "Framework/Text/PlainTextLayoutMarshaller.h"
#include "GeometryBuilders/Text3DGlyph.h"
#include "GeometryBuilders/Text3DGlyphMeshBuilder.h"
#include "Internationalization/Regex.h"
#include "LayoutBuilders/Text3DLayout.h"
#include "LayoutBuilders/Text3DShapedGlyphText.h"
#include "LayoutBuilders/Text3DLayoutShaper.h"
#include "Logs/Text3DLogs.h"
#include "Materials/Material.h"
#include "Misc/ScopeExit.h"
#include "Misc/TransactionObjectEvent.h"
#include "Renderers/Text3DRendererBase.h"
#include "Renderers/StaticMeshes/Text3DStaticMeshesRenderer.h"
#include "Styling/StyleDefaults.h"
#include "Subsystems/Text3DEngineSubsystem.h"
#include "Text3DModule.h"
#include "UObject/ConstructorHelpers.h"

#define LOCTEXT_NAMESPACE "Text3D"

UText3DComponent::UText3DComponent()
	: bIsBuilding(false)
	, ShapedText(new FText3DShapedGlyphText())
{
	if (!IsRunningDedicatedServer())
	{
		struct FConstructorStatics
		{
			ConstructorHelpers::FObjectFinder<UFont> Font;
			ConstructorHelpers::FObjectFinder<UMaterial> Material;
			FConstructorStatics()
				: Font(TEXT("/Engine/EngineFonts/Roboto"))
				, Material(TEXT("/Engine/BasicShapes/BasicShapeMaterial"))
			{
			}
		};
		static FConstructorStatics ConstructorStatics;

		Font = ConstructorStatics.Font.Object;
		RefreshTypeface();

		UMaterial* DefaultMaterial = ConstructorStatics.Material.Object;
		FrontMaterial = DefaultMaterial;
		BevelMaterial = DefaultMaterial;
		ExtrudeMaterial = DefaultMaterial;
		BackMaterial = DefaultMaterial;
	}

	// Legacy renderer
	TextRendererClass = UText3DStaticMeshesRenderer::StaticClass();
	Text = LOCTEXT("DefaultText", "Text");
}

void UText3DComponent::OnComponentCreated()
{
	Super::OnComponentCreated();

	OnTextRendererClassChanged();
}

void UText3DComponent::OnComponentDestroyed(bool bInDestroyingHierarchy)
{
	Super::OnComponentDestroyed(bInDestroyingHierarchy);

	if (TextRenderer)
	{
		TextRenderer->Destroy();
	}
}

void UText3DComponent::PostLoad()
{
	Super::PostLoad();

	// Reset so it's rebuilt (needed if re-using the component!)
	ModifyFlags = EText3DModifyFlags::All;

	OnTextRendererClassChanged();
}

bool UText3DComponent::NeedsMeshRebuild() const
{
	return EnumHasAnyFlags(ModifyFlags,EText3DModifyFlags::Geometry);
}

bool UText3DComponent::NeedsLayoutUpdate() const
{
	return EnumHasAnyFlags(ModifyFlags, EText3DModifyFlags::Layout);
}

void UText3DComponent::MarkForGeometryUpdate()
{
	ModifyFlags |= EText3DModifyFlags::Geometry;
}

void UText3DComponent::MarkForLayoutUpdate()
{
	ModifyFlags |= EText3DModifyFlags::Layout;
}

void UText3DComponent::ClearUpdateFlags()
{
	ModifyFlags = EText3DModifyFlags::None;
}

uint32 UText3DComponent::GetTypeFaceIndex() const
{
	uint32 TypefaceIndex = 0;

	if (Font)
	{
		TArray<FTypefaceEntry>& Fonts = Font->CompositeFont.DefaultTypeface.Fonts;

		for (uint32 Index = 0; Index < static_cast<uint32>(Fonts.Num()); Index++)
		{
			if (Typeface == Fonts[Index].Name)
			{
				TypefaceIndex = Index;
				break;
			}
		}
	}

	return TypefaceIndex;
}

bool UText3DComponent::IsTypefaceAvailable(FName InTypeface) const
{
	for (const FTypefaceEntry& TypefaceElement : GetAvailableTypefaces())
	{
		if (InTypeface == TypefaceElement.Name)
		{
			return true;
		}
	}

	return false;
}

TArray<FTypefaceEntry> UText3DComponent::GetAvailableTypefaces() const
{
	if (Font)
	{
		return Font->CompositeFont.DefaultTypeface.Fonts;
	}

	return {};
}

void UText3DComponent::RefreshTypeface()
{
	if (Font)
	{
		TArray<FTypefaceEntry>& Fonts = Font->CompositeFont.DefaultTypeface.Fonts;
		for (int32 Index = 0; Index < Fonts.Num(); Index++)
		{
			if (Typeface == Fonts[Index].Name)
			{
				// Typeface stays the same
				return;
			}
		}

		if (!Fonts.IsEmpty())
		{
			Typeface = Fonts[0].Name;
		}
		else
		{
			Typeface = TEXT("");
		}
	}
}

void UText3DComponent::UpdateStatistics()
{
	Statistics = FText3DStatistics();

	const FString WordString = GetFormattedText().ToString();

	const FRegexPattern WordPattern(TEXT("\\S+"));
	FRegexMatcher Matcher(WordPattern, WordString);

	int32 PreviousEndIndex = 0;
	int32 WhitespaceCount = 0;

	while (Matcher.FindNext())
	{
		const FString Word = Matcher.GetCaptureGroup(0);

		if (!Word.IsEmpty())
		{
			FText3DWordStatistics& WordStatistics = Statistics.Words.Add_GetRef(FText3DWordStatistics());
			const int32 MatchBegin = Matcher.GetMatchBeginning();
			const int32 MatchEnd = Matcher.GetMatchEnding();

			WordStatistics.ActualRange = FTextRange(MatchBegin, MatchEnd);

			WhitespaceCount += MatchBegin - PreviousEndIndex;

			WordStatistics.RenderRange = FTextRange(MatchBegin - WhitespaceCount, MatchEnd - WhitespaceCount);

			PreviousEndIndex = MatchEnd;
		}
	}
}

void UText3DComponent::OnRegister()
{
	Super::OnRegister();

	if (TextRenderer)
	{
		TextRenderer->Create();
	}
	
	RebuildInternal(/** AutoUpdate */true, /** CleanCache */true);
}

void UText3DComponent::OnUnregister()
{
	Super::OnUnregister();

	if (IsBeingDestroyed())
	{
		if (TextRenderer)
		{
			TextRenderer->Destroy();
		}
	}
}

void UText3DComponent::PostEditImport()
{
	Super::PostEditImport();

	ModifyFlags = EText3DModifyFlags::All;
}

void UText3DComponent::PostDuplicate(EDuplicateMode::Type InDuplicateMode)
{
	Super::PostDuplicate(InDuplicateMode);

	ModifyFlags = EText3DModifyFlags::All;
}

#if WITH_EDITOR
void UText3DComponent::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FName MemberPropertyName = PropertyChangedEvent.GetMemberPropertyName();

	static const TSet<FName> FontPropertyNames
	{
		GET_MEMBER_NAME_CHECKED(UText3DComponent, Font),
		GET_MEMBER_NAME_CHECKED(UText3DComponent, Typeface)
	};

	static const TSet<FName> TextPropertyNames
	{
		GET_MEMBER_NAME_CHECKED(UText3DComponent, Text)
	};

	static const TSet<FName> GeometryPropertyNames
	{
		GET_MEMBER_NAME_CHECKED(UText3DComponent, bOutline),
		GET_MEMBER_NAME_CHECKED(UText3DComponent, OutlineExpand),
		GET_MEMBER_NAME_CHECKED(UText3DComponent, Extrude),
		GET_MEMBER_NAME_CHECKED(UText3DComponent, Bevel),
		GET_MEMBER_NAME_CHECKED(UText3DComponent, BevelType),
		GET_MEMBER_NAME_CHECKED(UText3DComponent, BevelSegments),
	};

	static const TSet<FName> LayoutPropertyNames
	{
		GET_MEMBER_NAME_CHECKED(UText3DComponent, Kerning),
		GET_MEMBER_NAME_CHECKED(UText3DComponent, LineSpacing),
		GET_MEMBER_NAME_CHECKED(UText3DComponent, WordSpacing),
		GET_MEMBER_NAME_CHECKED(UText3DComponent, HorizontalAlignment),
		GET_MEMBER_NAME_CHECKED(UText3DComponent, VerticalAlignment),
		GET_MEMBER_NAME_CHECKED(UText3DComponent, bHasMaxWidth),
		GET_MEMBER_NAME_CHECKED(UText3DComponent, MaxWidth),
		GET_MEMBER_NAME_CHECKED(UText3DComponent, bHasMaxHeight),
		GET_MEMBER_NAME_CHECKED(UText3DComponent, MaxHeight),
		GET_MEMBER_NAME_CHECKED(UText3DComponent, bScaleProportionally),
	};

	static const TSet<FName> MaterialPropertyNames
	{
		GET_MEMBER_NAME_CHECKED(UText3DComponent, FrontMaterial),
		GET_MEMBER_NAME_CHECKED(UText3DComponent, BevelMaterial), 
		GET_MEMBER_NAME_CHECKED(UText3DComponent, ExtrudeMaterial),
		GET_MEMBER_NAME_CHECKED(UText3DComponent, BackMaterial),  
	};

	if (MemberPropertyName == GET_MEMBER_NAME_CHECKED(UText3DComponent, TextRendererClass))
	{
		OnTextRendererClassChanged();
	}
	if (TextPropertyNames.Contains(MemberPropertyName))
	{
		OnTextChanged();
	}
	else if (FontPropertyNames.Contains(MemberPropertyName))
	{
		OnFontPropertiesChanged();
	}
	else if (GeometryPropertyNames.Contains(MemberPropertyName))
	{
		OnGeometryPropertiesChanged();
	}
	else if (LayoutPropertyNames.Contains(MemberPropertyName))
	{
		OnLayoutPropertiesChanged();
	}
	else if (MemberPropertyName == GET_MEMBER_NAME_CHECKED(UText3DComponent, MaxWidthHandling))
	{
		OnLayoutHandlingPropertiesChanged();
	}
	else if (MaterialPropertyNames.Contains(MemberPropertyName))
	{
		OnMaterialChanged();
	}
	else if (MemberPropertyName == GET_MEMBER_NAME_CHECKED(UText3DComponent, bCastShadow))
	{
		OnVisibilityPropertiesChanged();
	}
}

void UText3DComponent::PostTransacted(const FTransactionObjectEvent& TransactionEvent)
{
	Super::PostTransacted(TransactionEvent);

	if (TransactionEvent.GetEventType() == ETransactionObjectEventType::UndoRedo)
	{
		ModifyFlags |= EText3DModifyFlags::All;
		RebuildInternal();
	}
}
#endif

void UText3DComponent::SetRefreshOnChange(const bool Value)
{
	if (bRefreshOnChange != Value)
	{
		bRefreshOnChange = Value;
	}
}

void UText3DComponent::SetText(const FText& Value)
{
	if (Text.EqualTo(Value))
	{
		return;
	}

	Text = Value;
	OnTextChanged();
}

FText UText3DComponent::GetFormattedText()
{
	if (!FormattedText.IsSet())
	{
		FormattedText = Text;
		FormatText(FormattedText.GetValue());
	}

	return FormattedText.GetValue();
}

void UText3DComponent::SetFont(UFont* InFont)
{
	if (!InFont || Font == InFont)
	{
		return;
	}
	
	Font = InFont;
	OnFontPropertiesChanged();
}

void UText3DComponent::SetHasOutline(const bool bValue)
{
	if (bOutline == bValue)
	{
		return;
	}

	bOutline = bValue;
	OnGeometryPropertiesChanged();
}

void UText3DComponent::SetOutlineExpand(const float Value)
{
	if (FMath::IsNearlyEqual(OutlineExpand, Value))
	{
		return;
	}

	OutlineExpand = Value;
	OnGeometryPropertiesChanged();
}

void UText3DComponent::SetExtrude(const float Value)
{
	const float NewValue = FMath::Max(0.0f, Value);
	if (FMath::IsNearlyEqual(Extrude, NewValue))
	{
		return;
	}

	Extrude = NewValue;
	OnGeometryPropertiesChanged();
}

void UText3DComponent::SetBevel(const float Value)
{
	const float NewValue = FMath::Clamp(Value, 0.f, GetMaxBevel());
	if (FMath::IsNearlyEqual(Bevel, NewValue))
	{
		return;
	}
	
	Bevel = NewValue;
	OnGeometryPropertiesChanged();
}

void UText3DComponent::SetBevelType(const EText3DBevelType Value)
{
	if (BevelType == Value)
	{
		return;
	}

	BevelType = Value;
	OnGeometryPropertiesChanged();
}

void UText3DComponent::SetBevelSegments(const int32 Value)
{
	int32 MinBevelSegments = 1;
	if (BevelType == EText3DBevelType::HalfCircle)
	{
		MinBevelSegments = 2;
	}

	const int32 NewValue = FMath::Clamp(Value, MinBevelSegments, 15);
	if (BevelSegments == NewValue)
	{
		return;
	}
	
	BevelSegments = NewValue;
	OnGeometryPropertiesChanged();
}

void UText3DComponent::SetFrontMaterial(UMaterialInterface* Value)
{
	SetMaterial(EText3DGroupType::Front, Value);
}

void UText3DComponent::SetBevelMaterial(UMaterialInterface* Value)
{
	SetMaterial(EText3DGroupType::Bevel, Value);
}

void UText3DComponent::SetExtrudeMaterial(UMaterialInterface* Value)
{
	SetMaterial(EText3DGroupType::Extrude, Value);
}

void UText3DComponent::SetBackMaterial(UMaterialInterface* Value)
{
	SetMaterial(EText3DGroupType::Back, Value);
}

UMaterialInterface* UText3DComponent::GetMaterial(const EText3DGroupType Type) const
{
	switch (Type)
	{
	case EText3DGroupType::Front:
	{
		return FrontMaterial;
	}

	case EText3DGroupType::Bevel:
	{
		return BevelMaterial;
	}

	case EText3DGroupType::Extrude:
	{
		return ExtrudeMaterial;
	}

	case EText3DGroupType::Back:
	{
		return BackMaterial;
	}

	default:
	{
		return nullptr;
	}
	}
}

TSharedPtr<FText3DShapedGlyphText> UText3DComponent::GetShapedText() const
{
	return ShapedText;
}

UText3DRendererBase* UText3DComponent::GetTextRenderer() const
{
	return TextRenderer;
}

void UText3DComponent::SetMaterial(const EText3DGroupType Type, UMaterialInterface* Value)
{
	UMaterialInterface* OldMaterial = GetMaterial(Type);
	if (Value != OldMaterial)
	{
		switch (Type)
		{
		case EText3DGroupType::Front:
		{
			FrontMaterial = Value;
			break;
		}

		case EText3DGroupType::Back:
		{
			BackMaterial = Value;
			break;
		}

		case EText3DGroupType::Extrude:
		{
			ExtrudeMaterial = Value;
			break;
		}

		case EText3DGroupType::Bevel:
		{
			BevelMaterial = Value;
			break;
		}

		default:
		{
			return;
		}
		}

		OnMaterialChanged();
	}
}

void UText3DComponent::SetKerning(const float Value)
{
	if (FMath::IsNearlyEqual(Kerning, Value))
	{
		return;
	}
	
	Kerning = Value;
	OnLayoutPropertiesChanged();
}

void UText3DComponent::SetLineSpacing(const float Value)
{
	if (FMath::IsNearlyEqual(LineSpacing, Value))
	{
		return;
	}
	
	LineSpacing = Value;
	OnLayoutPropertiesChanged();
}

void UText3DComponent::SetWordSpacing(const float Value)
{
	if (FMath::IsNearlyEqual(WordSpacing, Value))
	{
		return;
	}

	WordSpacing = Value;
	OnLayoutPropertiesChanged();
}

void UText3DComponent::SetHorizontalAlignment(const EText3DHorizontalTextAlignment Value)
{
	if (HorizontalAlignment == Value)
	{
		return;
	}

	HorizontalAlignment = Value;
	OnLayoutPropertiesChanged();
}

void UText3DComponent::SetVerticalAlignment(const EText3DVerticalTextAlignment Value)
{
	if (VerticalAlignment == Value)
	{
		return;
	}
	
	VerticalAlignment = Value;
	OnLayoutPropertiesChanged();
}

void UText3DComponent::SetHasMaxWidth(const bool Value)
{
	if (bHasMaxWidth == Value)
	{
		return;
	}

	bHasMaxWidth = Value;
	OnLayoutPropertiesChanged();
}

void UText3DComponent::SetMaxWidth(const float Value)
{
	const float NewValue = FMath::Max(1.0f, Value);
	if (FMath::IsNearlyEqual(MaxWidth, NewValue))
	{
		return;
	}
	
	MaxWidth = NewValue;
	OnLayoutPropertiesChanged();
}

void UText3DComponent::SetMaxWidthHandling(const EText3DMaxWidthHandling Value)
{
	if (MaxWidthHandling == Value)
	{
		return;
	}

	MaxWidthHandling = Value;
	OnLayoutHandlingPropertiesChanged();
}

void UText3DComponent::SetHasMaxHeight(const bool Value)
{
	if (bHasMaxHeight == Value)
	{
		return;
	}
	
	bHasMaxHeight = Value;
	OnLayoutPropertiesChanged();
}

void UText3DComponent::SetMaxHeight(const float Value)
{
	const float NewValue = FMath::Max(1.0f, Value);
	if (FMath::IsNearlyEqual(MaxHeight, NewValue))
	{
		return;
	}

	MaxHeight = NewValue;
	OnLayoutPropertiesChanged();
}

void UText3DComponent::SetScaleProportionally(const bool Value)
{
	if (bScaleProportionally == Value)
	{
		return;
	}

	bScaleProportionally = Value;
	OnLayoutPropertiesChanged();
}

void UText3DComponent::SetFreeze(const bool bFreeze)
{
	bFreezeBuild = bFreeze;
	if (bFreeze)
	{
		ModifyFlags |= EText3DModifyFlags::Unfreeze;
	}
	else if (EnumHasAnyFlags(ModifyFlags,EText3DModifyFlags::Unfreeze))
	{
		RebuildInternal();
	}
}

void UText3DComponent::SetCastShadow(bool NewCastShadow)
{
	if (NewCastShadow == bCastShadow)
	{
		return;
	}

	bCastShadow = NewCastShadow;
	OnVisibilityPropertiesChanged();
}

void UText3DComponent::SetTypeface(const FName InTypeface)
{
	if (Typeface == InTypeface || !IsTypefaceAvailable(InTypeface))
	{
		return;
	}

	Typeface = InTypeface;
	OnFontPropertiesChanged();
}

void UText3DComponent::SetTextRendererClass(const TSubclassOf<UText3DRendererBase>& InClass)
{
	if (!TextRendererClass.Get()
		|| TextRendererClass == InClass)
	{
		return;
	}

	TextRendererClass = InClass;
	OnTextRendererClassChanged();
}

void UText3DComponent::Rebuild()
{
	// Rebuild, ignoring RefreshOnChange
	RebuildInternal(false);
}

void UText3DComponent::RebuildInternal(const bool& bIsAutoUpdate, const bool& bCleanCache)
{
	// If this is an auto update, but the flag is off, ignore this rebuild request
	if (bIsAutoUpdate && bRefreshOnChange == false)
	{
		return;
	}

	if (NeedsMeshRebuild() && !bFreezeBuild)
	{
		BuildTextMesh(bCleanCache);
	}
	else if (NeedsLayoutUpdate())
	{
		UpdateTransforms();
	}
}

float UText3DComponent::GetTextHeight() const
{
	return ShapedText->Lines.Num() * ShapedText->LineHeight + (ShapedText->Lines.Num() - 1) * LineSpacing;
}

void UText3DComponent::CalculateTextScale()
{
	FVector Scale(1.0f, 1.0f, 1.0f);

	float TextMaxWidth = 0.0f;
	for (const FShapedGlyphLine& ShapedLine : ShapedText->Lines)
	{
		TextMaxWidth = FMath::Max(TextMaxWidth, ShapedLine.Width);
	}

	if (bHasMaxWidth && TextMaxWidth > MaxWidth && TextMaxWidth > 0.0f)
	{
		Scale.Y *= MaxWidth / TextMaxWidth;
		if (bScaleProportionally)
		{
			Scale.Z = Scale.Y;
		}
	}

	const float TotalHeight = GetTextHeight();
	if (bHasMaxHeight && TotalHeight > MaxHeight && TotalHeight > 0.0f)
	{
		Scale.Z *= MaxHeight / TotalHeight;
		if (bScaleProportionally)
		{
			Scale.Y = Scale.Z;
		}
	}

	if (bScaleProportionally)
	{
		Scale.X = Scale.Y;
	}

	TextScale = Scale;
}

FVector UText3DComponent::GetTextScale()
{
	if (TextScale == FVector::ZeroVector)
	{
		CalculateTextScale();
	}

	return TextScale;
}

FVector UText3DComponent::GetLineLocation(int32 LineIndex) const
{
	float HorizontalOffset = 0.0f, VerticalOffset = 0.0f;
	if (LineIndex < 0 || LineIndex >= ShapedText->Lines.Num())
	{
		return FVector();
	}

	const FShapedGlyphLine& ShapedLine = ShapedText->Lines[LineIndex];

	if (HorizontalAlignment == EText3DHorizontalTextAlignment::Center)
	{
		HorizontalOffset = -ShapedLine.Width * 0.5f;
	}
	else if (HorizontalAlignment == EText3DHorizontalTextAlignment::Right)
	{
		HorizontalOffset = -ShapedLine.Width;
	}

	const float TotalHeight = GetTextHeight();
	if (VerticalAlignment != EText3DVerticalTextAlignment::FirstLine)
	{
		// First align it to Top
		VerticalOffset -= ShapedText->FontAscender;

		if (VerticalAlignment == EText3DVerticalTextAlignment::Center)
		{
			VerticalOffset += TotalHeight * 0.5f;
		}
		else if (VerticalAlignment == EText3DVerticalTextAlignment::Bottom)
		{
			VerticalOffset += TotalHeight + ShapedText->FontDescender;
		}
	}

	VerticalOffset -= LineIndex * (ShapedText->LineHeight + LineSpacing);

	return FVector(0.0f, HorizontalOffset, VerticalOffset);
}

void UText3DComponent::UpdateTransforms()
{
	ShapedText->Kerning = Kerning;
	ShapedText->WordSpacing = WordSpacing;
	ShapedText->MaxWidth = MaxWidth;
	ShapedText->bWrap = bHasMaxWidth && MaxWidthHandling == EText3DMaxWidthHandling::WrapAndScale;

	ShapedText->CalculateWidth();
	CalculateTextScale();

	if (TextRenderer)
	{
		TextRenderer->Update(EText3DRendererFlags::Layout);
	}

	ModifyFlags &= ~EText3DModifyFlags::Layout;
}

void UText3DComponent::ClearTextMesh()
{
	if (TextRenderer)
	{
		TextRenderer->Clear();
	}
}

void UText3DComponent::TriggerInternalRebuild(const EText3DModifyFlags InModifyFlags)
{
	if (EnumHasAnyFlags(InModifyFlags, EText3DModifyFlags::Geometry))
	{
		MarkForGeometryUpdate();
	}

	if (EnumHasAnyFlags(InModifyFlags, EText3DModifyFlags::Layout))
	{
		MarkForLayoutUpdate();
	}

	RebuildInternal();
}

void UText3DComponent::OnTextRendererClassChanged()
{
	const UText3DRendererBase* RendererCDO = TextRendererClass.Get() ? TextRendererClass->GetDefaultObject<UText3DRendererBase>() : nullptr;

	if (!RendererCDO)
	{
		if (TextRenderer)
		{
			TextRendererClass = TextRenderer->GetClass();
		}

		return;
	}

	FName OldRendererName = NAME_None;

	if (TextRenderer)
	{
		if (TextRendererClass == TextRenderer->GetClass())
		{
			return;
		}

		OldRendererName = TextRenderer->GetName();

		TextRenderer->Clear();
		TextRenderer->Destroy();
		TextRenderer->MarkAsGarbage();
		TextRenderer = nullptr;
	}

	TextRenderer = NewObject<UText3DRendererBase>(this, TextRendererClass.Get(), RendererCDO->GetName());

	const AActor* ContextActor = GetOwner();
	UE_LOG(LogText3D, Log, TEXT("%s : Text3D renderer changed : old %s - new %s"), !!ContextActor ? *ContextActor->GetActorNameOrLabel() : TEXT("Invalid owner"), *OldRendererName.ToString(), *TextRenderer->GetName().ToString());

	if (IsRegistered())
	{
		TextRenderer->Create();
		RebuildInternal(/** AutoUpdate */true, /** CleanCache */true);
	}
}

void UText3DComponent::OnTextChanged()
{
	FormattedText = Text;
	FormatText(FormattedText.GetValue());
	
	MarkForGeometryUpdate();
	RebuildInternal();
}

void UText3DComponent::OnFontPropertiesChanged()
{
	RefreshTypeface();

	MarkForGeometryUpdate();
	RebuildInternal();
}

void UText3DComponent::OnGeometryPropertiesChanged()
{
	// Extrude
	
	Extrude = FMath::Max(0.0f, Extrude);

	// Bevels
	
	Bevel = FMath::Clamp(Bevel, 0.f, GetMaxBevel());

	int32 MaxBevelSegments = 1;
	int32 MinBevelSegments = 1;
	switch (BevelType)
	{
	case EText3DBevelType::Linear:
	case EText3DBevelType::OneStep:
	case EText3DBevelType::TwoSteps:
	case EText3DBevelType::Engraved:
		{
			MaxBevelSegments = 1;
			break;
		}
	case EText3DBevelType::Convex:
	case EText3DBevelType::Concave:
		{
			MaxBevelSegments = 8;
			break;
		}
	case EText3DBevelType::HalfCircle:
		{
			MaxBevelSegments = 16;
			MinBevelSegments = 2;
			break;
		}
	}

	BevelSegments = FMath::Clamp(BevelSegments, MinBevelSegments, MaxBevelSegments);

	MarkForGeometryUpdate();
	RebuildInternal();
}

void UText3DComponent::OnLayoutPropertiesChanged()
{
	MaxWidth = FMath::Max(1.0f, MaxWidth);
	MaxHeight = FMath::Max(1.0f, MaxHeight);

	UpdateTransforms();
}

void UText3DComponent::OnLayoutHandlingPropertiesChanged()
{
	if (MaxWidthHandling == EText3DMaxWidthHandling::WrapAndScale)
	{
		OnGeometryPropertiesChanged();
	}
	else
	{
		OnLayoutPropertiesChanged();
	}
}

void UText3DComponent::OnVisibilityPropertiesChanged()
{
	if (TextRenderer)
	{
		TextRenderer->Update(EText3DRendererFlags::Visibility);
	}

	MarkRenderStateDirty();
}

void UText3DComponent::BuildTextMesh(const bool& bCleanCache)
{
	// If we're already building, or have a build pending, don't do anything.
	if (bIsBuilding)
	{
		return;
	}

	bIsBuilding = true;

	TWeakObjectPtr<UText3DComponent> WeakThis(this);

	// Execution guarded by the above flag
	AsyncTask(ENamedThreads::GameThread, [WeakThis, bCleanCache]()
	{
		if (UText3DComponent* StrongThis = WeakThis.Get())
		{
			if (!UE::IsSavingPackage(StrongThis))
			{
				StrongThis->BuildTextMeshInternal(bCleanCache);
			}
		}
	});
}

void UText3DComponent::BuildTextMeshInternal(const bool& bCleanCache)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UText3DComponent::Rebuild);

	ON_SCOPE_EXIT { bIsBuilding = false; };

	if (!IsRegistered())
	{
		return;
	}

	if (!TextRenderer)
	{
		UE_LOG(LogText3D, Error, TEXT("Text renderer is not valid"));
		return;
	}

	ClearTextMesh();

	if (!Font)
	{
		UE_LOG(LogText3D, Error, TEXT("Font object is not valid"));
		return;
	}

	UText3DEngineSubsystem* Subsystem = UText3DEngineSubsystem::Get();

	const uint32 TypefaceIndex = GetTypeFaceIndex();
	FCachedFontData& CachedFontData = Subsystem->GetCachedFontData(Font, TypefaceIndex);
	const FT_Face Face = CachedFontData.GetFreeTypeFace(TypefaceIndex);
	if (!Face)
	{
		UE_LOG(LogText3D, Error, TEXT("Failed to load font data '%s'"), *CachedFontData.GetFontName());
		return;
	}

	ShapedText->Reset();
	ShapedText->LineHeight = Face->size->metrics.height * FontInverseScale;
	ShapedText->FontAscender = Face->size->metrics.ascender * FontInverseScale;
	ShapedText->FontDescender = Face->size->metrics.descender * FontInverseScale;
	ShapedText->Kerning = Kerning;
	ShapedText->WordSpacing = WordSpacing;
	ShapedText->MaxWidth = MaxWidth;
	ShapedText->bWrap = bHasMaxWidth && MaxWidthHandling == EText3DMaxWidthHandling::WrapAndScale;

	constexpr int32 AdjustedFontSize = 48; // Magic number that makes font scale consistent with previous implementation
	FSlateFontInfo FontInfo(Font, AdjustedFontSize);
	FontInfo.CompositeFont = FStyleDefaults::GetFontInfo().CompositeFont;
	FontInfo.TypefaceFontName = Typeface;

	FTextBlockStyle Style;
	Style.SetFont(FontInfo);

	if (!TextLayout.IsValid())
	{
		TextLayout = MakeShared<FText3DLayout>(Style);
	}

	if (!TextLayoutMarshaller.IsValid())
	{
		TextLayoutMarshaller = FPlainTextLayoutMarshaller::Create();
	}

	if (!FormattedText.IsSet())
	{
		FormattedText = Text;
		FormatText(FormattedText.GetValue());
	}

	FText3DLayoutShaper::Get()->ShapeBidirectionalText(Style, FormattedText.GetValue().ToString(), TextLayout, TextLayoutMarshaller, ShapedText->Lines);

	const int32 ApproximateGlyphNum = Algo::TransformAccumulate(ShapedText->Lines,
		[](const FShapedGlyphLine& InLine)
		{
			return InLine.GlyphsToRender.Num();
		},
		0);

	ShapedText->GlyphIndexToFontFace.Reserve(ApproximateGlyphNum);

	for (int32 LineIndex = 0; LineIndex < ShapedText->Lines.Num(); ++LineIndex)
	{
		for (const FShapedGlyphEntry& GlyphEntry : ShapedText->Lines[LineIndex].GlyphsToRender)
		{
			if (!GlyphEntry.FontFaceData.IsValid())
			{
				// Add as nullptr if not already in map
				if (!ShapedText->GlyphIndexToFontFace.Contains(GlyphEntry.GlyphIndex))
				{
					ShapedText->GlyphIndexToFontFace.Add(GlyphEntry.GlyphIndex, nullptr);
				}

				continue;
			}

			const TSharedPtr<FFreeTypeFace> FontFacePtr = GlyphEntry.FontFaceData->FontFace.Pin();

			if (FontFacePtr.IsValid())
			{
				ShapedText->GlyphIndexToFontFace.FindOrAdd(GlyphEntry.GlyphIndex, FontFacePtr.Get());
			}
		}
	}

	ShapedText->CalculateWidth();
	CalculateTextScale();

	TextRenderer->Update(EText3DRendererFlags::All);

	UpdateStatistics();

	TextGeneratedNativeDelegate.Broadcast();
	TextGeneratedDelegate.Broadcast();

	ClearUpdateFlags();

	if (bCleanCache)
	{
		Subsystem->Cleanup();
	}
}

float UText3DComponent::GetMaxBevel() const
{
	return Extrude / 2.0f;
}

void UText3DComponent::OnMaterialChanged()
{
	if (TextRenderer)
	{
		TextRenderer->Update(EText3DRendererFlags::Material);
	}
}

TArray<FName> UText3DComponent::GetTypefaceNames() const
{
	TArray<FName> TypefaceNames;

	if (Font)
	{
		for (const FTypefaceEntry& TypeFaceFont : Font->CompositeFont.DefaultTypeface.Fonts)
		{
			TypefaceNames.Add(TypeFaceFont.Name);
		}
	}

	return TypefaceNames;
}

void UText3DComponent::OnVisibilityChanged()
{
	Super::OnVisibilityChanged();

	if (TextRenderer)
	{
		TextRenderer->Update(EText3DRendererFlags::Visibility);
	}
}

void UText3DComponent::OnHiddenInGameChanged()
{
	Super::OnHiddenInGameChanged();

	if (TextRenderer)
	{
		TextRenderer->Update(EText3DRendererFlags::Visibility);
	}
}

void UText3DComponent::GetBounds(FVector& Origin, FVector& BoxExtent)
{
	FBox Box(ForceInit);

	if (TextRenderer)
	{
		Box = TextRenderer->GetBounds();
	}

	Box.GetCenterAndExtents(Origin, BoxExtent);
}

#undef LOCTEXT_NAMESPACE