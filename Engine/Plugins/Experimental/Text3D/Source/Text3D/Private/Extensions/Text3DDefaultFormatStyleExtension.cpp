// Copyright Epic Games, Inc. All Rights Reserved.

#include "Extensions/Text3DDefaultFormatStyleExtension.h"

#include "Engine/Font.h"
#include "Fonts/SlateFontInfo.h"
#include "Styles/Text3DFormatStyleBase.h"
#include "Styling/SlateStyle.h"
#include "Text3DComponent.h"

#if WITH_EDITOR
void UText3DDefaultFormatStyleExtension::PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);

	const FName MemberPropertyName = InPropertyChangedEvent.GetMemberPropertyName();

	if (MemberPropertyName == GET_MEMBER_NAME_CHECKED(UText3DDefaultFormatStyleExtension, FormatStyles))
	{
		if (InPropertyChangedEvent.ChangeType == EPropertyChangeType::ArrayClear
			|| InPropertyChangedEvent.ChangeType == EPropertyChangeType::ArrayRemove)
		{
			if (UText3DComponent* Text3DComponent = GetText3DComponent())
			{
				Text3DComponent->RequestUpdate(EText3DRendererFlags::All, /** Immediate */false);
			}
		}
	}
}
#endif

TSharedPtr<FTextBlockStyle> UText3DDefaultFormatStyleExtension::GetDefaultStyle() const
{
	return DefaultFontStyle;
}

TSharedPtr<FSlateStyleSet> UText3DDefaultFormatStyleExtension::GetCustomStyles() const
{
	return TextStyleSet;
}

EText3DExtensionResult UText3DDefaultFormatStyleExtension::PreRendererUpdate(const UE::Text3D::Renderer::FUpdateParameters& InParameters)
{
	if (!DefaultFontStyle.IsValid()
		|| !TextStyleSet.IsValid()
		|| EnumHasAnyFlags(InParameters.UpdateFlags, EText3DRendererFlags::Geometry))
	{
		const UText3DComponent* Text3DComponent = GetText3DComponent();
		const UFont* Font = Text3DComponent->GetFont();

		if (!DefaultFontStyle.IsValid())
		{
			DefaultFontStyle = MakeShared<FTextBlockStyle>();
		}

		FSlateFontInfo FontInfo(Font, UE::Text3D::Metrics::SlateFontSize);
		FontInfo.CompositeFont = Font && Font->GetCompositeFont() ? MakeShared<FCompositeFont>(*Font->GetCompositeFont()) : FStyleDefaults::GetFontInfo().CompositeFont;
		FontInfo.TypefaceFontName = Text3DComponent->GetTypeface();
		FontInfo.FontFallback = EFontFallback::FF_NoFallback;
		DefaultFontStyle->SetFont(FontInfo);

		TextStyleSet = MakeShared<FSlateStyleSet>(TEXT("Text3DRichTextStyle"));
		TextStyleSet->Set(FName(TEXT("default")), *DefaultFontStyle);
		for (const UText3DFormatStyleBase* FormatStyle : FormatStyles)
		{
			if (FormatStyle && !FormatStyle->GetStyleName().IsNone())
			{
				TextStyleSet->Set(FormatStyle->GetStyleName(), FormatStyle->GetTextStyle());
			}
		}
	}

	return EText3DExtensionResult::Finished;
}

EText3DExtensionResult UText3DDefaultFormatStyleExtension::PostRendererUpdate(const UE::Text3D::Renderer::FUpdateParameters& InParameters)
{
	return EText3DExtensionResult::Active;
}
