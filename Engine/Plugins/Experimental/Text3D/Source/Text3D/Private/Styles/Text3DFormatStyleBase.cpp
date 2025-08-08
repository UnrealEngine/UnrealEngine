// Copyright Epic Games, Inc. All Rights Reserved.

#include "Styles/Text3DFormatStyleBase.h"

#include "Engine/Font.h"
#include "Text3DComponent.h"
#include "Settings/Text3DProjectSettings.h"
#include "Styling/StyleDefaults.h"

#if WITH_EDITOR
void UText3DFormatStyleBase::PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);

	const FName MemberProperty = InPropertyChangedEvent.GetMemberPropertyName();

	if (MemberProperty == GET_MEMBER_NAME_CHECKED(UText3DFormatStyleBase, Font))
	{
		OnFontChanged();
	}
	else if (MemberProperty == GET_MEMBER_NAME_CHECKED(UText3DFormatStyleBase, FontTypeface)
		|| MemberProperty == GET_MEMBER_NAME_CHECKED(UText3DFormatStyleBase, StyleName))
	{
		OnStylePropertiesChanged();
	}
}
#endif

UText3DFormatStyleBase::UText3DFormatStyleBase()
{
	if (const UText3DProjectSettings* Text3DSettings = UText3DProjectSettings::Get())
	{
		Font = Text3DSettings->GetFallbackFont();
		OnFontChanged();
	}
}

const FTextBlockStyle& UText3DFormatStyleBase::GetTextStyle() const
{
	return TextStyle;
}

void UText3DFormatStyleBase::SetStyleName(FName InName)
{
	if (InName == StyleName)
	{
		return;
	}

	StyleName = InName;
	OnStylePropertiesChanged();
}

void UText3DFormatStyleBase::SetFont(UFont* InFont)
{
	if (InFont == Font)
	{
		return;
	}

	Font = InFont;
	OnFontChanged();
}

void UText3DFormatStyleBase::SetFontTypeface(FName InTypeface)
{
	if (InTypeface == FontTypeface)
	{
		return;
	}

	if (!GetTypefaceNames().Contains(InTypeface))
	{
		return;
	}

	FontTypeface = InTypeface;
	OnStylePropertiesChanged();
}

void UText3DFormatStyleBase::PostLoad()
{
	Super::PostLoad();
	UpdateTextStyle();
}

void UText3DFormatStyleBase::OnStylePropertiesChanged()
{
	UpdateTextStyle();
	if (!StyleName.IsNone())
	{
		if (UText3DComponent* Text3DComponent = GetTypedOuter<UText3DComponent>())
		{
			Text3DComponent->RequestUpdate(EText3DRendererFlags::All, /** Immediate */false);
		}
	}
}

void UText3DFormatStyleBase::UpdateTextStyle()
{
	FSlateFontInfo FontInfo(Font, UE::Text3D::Metrics::SlateFontSize);
	FontInfo.CompositeFont = Font && Font->GetCompositeFont() ? MakeShared<FCompositeFont>(*Font->GetCompositeFont()) : FStyleDefaults::GetFontInfo().CompositeFont;
	FontInfo.TypefaceFontName = FontTypeface;
	FontInfo.FontFallback = EFontFallback::FF_NoFallback;
	TextStyle.SetFont(FontInfo);
}

void UText3DFormatStyleBase::OnFontChanged()
{
	const TArray<FName> Typefaces = GetTypefaceNames();
	if (!Typefaces.Contains(FontTypeface) && !Typefaces.IsEmpty())
	{
		FontTypeface = Typefaces[0];
	}
	OnStylePropertiesChanged();
}

TArray<FName> UText3DFormatStyleBase::GetTypefaceNames() const
{
	TArray<FName> TypefaceNames;

	if (Font)
	{
		for (const FTypefaceEntry& TypeFaceFont : GetAvailableTypefaces())
		{
			TypefaceNames.Add(TypeFaceFont.Name);
		}
	}

	return TypefaceNames;
}

TArrayView<const FTypefaceEntry> UText3DFormatStyleBase::GetAvailableTypefaces() const
{
	if (Font)
	{
		if (const FCompositeFont* CompositeFont = Font->GetCompositeFont())
		{
			return CompositeFont->DefaultTypeface.Fonts;
		}
	}

	return {};
}
