// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VplTheme.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "uLang/Semantics/SemanticTypes.h"
#include "uLang/Semantics/SemanticProgram.h"

//static data members
FVplThemeManager* FVplThemeManager::instance = nullptr;
/// @deprecated This should not be stored in the theme manager as it can easily desync. Do not rely on this cache in new code!
static uLang::TSPtr<uLang::CSemanticProgram> _SemanticProgram = nullptr;

VstNodeIdentity IdentifyVstNode(const Verse::Vst::Node* VstNode, const uLang::CSemanticProgram& SemanticProgram)
{
    if (VstNode == nullptr || SemanticProgram.GetDefinitions().IsEmpty())
    {
        return {Verse::Vst::NodeType::Identifier, uLang::EAstNodeType::Identifier_Unresolved, uLang::ETypeKind::Unknown, uLang::ETypeKind::Unknown};
    }
    VstNodeIdentity Identity{VstNode->GetElementType(), uLang::EAstNodeType::Error_, uLang::ETypeKind::Unknown, uLang::ETypeKind::Unknown};
    const uLang::CTypeBase* ResultType = nullptr;
    const uLang::CAstNode* SemanticAstNode = VstNode->GetMappedAstNode();
    if (SemanticAstNode)
    {
        Identity.AstType = SemanticAstNode->GetNodeType();
        if (const uLang::CExpressionBase* Expression = SemanticAstNode->AsExpression())
        {
            if (Expression->IsAnalyzed() && Identity.AstType != uLang::EAstNodeType::Invoke_PointerToReference)
            {
                ResultType = Expression->GetResultType(SemanticProgram);
                if (ResultType)
                {
                    const uLang::CNormalType& ResultNormalType = ResultType->GetNormalType();
                    if (const uLang::CTypeType* TypeType = ResultNormalType.AsNullable<uLang::CTypeType>())
                    {
	                    Identity.AstInnerTypeKind = TypeType->PositiveType()->GetNormalType().GetKind();
                    }
                    Identity.AstTypeKind = ResultNormalType.GetKind();
                }
            }
        }
    }
    return Identity;
}


// TODO: (YiLiangSiew) If the config file can't be loaded, we need to fallback gracefully.
//FVplThemeManager implementation
void FVplThemeManager::InitDefaultThemes()
{
	const bool bLoadedIni = FConfigCacheIni::LoadLocalIniFile(ThemeConfig, TEXT("VisualVerseSettings"), true);
	check(bLoadedIni);
	
	//initialize Default Theme
	ActiveTheme = "VV_DefaultDark";
	Theme DefaultDark;
	DefaultDark.DefaultColor = FTileTripple{ FLinearColor::Gray, FLinearColor::Gray, FLinearColor::Gray, FLinearColor::Gray };
	DefaultDark.CursorColor = FTripple{ FTripple::HighlightFromPrimary(FColor(82, 39, 165)), FColor(82, 39, 165), FTripple::ShadowFromPrimary(FColor(82, 39, 165)) };
	DefaultDark.AnimationDuration = 0.5f;
	DefaultDark.HighlightValue = 80;
	DefaultDark.BackgroundValue = 40;
	DefaultDark.IdeTripples[EIdeElement::GenericWindow] = FVplThemeManager::FTileTripple{
			FColor(0, 0, 0), // Foreground Text + ButtonColor
			FColor().FromHex("0b081a"), //BackGround + ButtonText
			FColor(25, 0, 0) // Border
	};
	DefaultDark.IdeTripples[EIdeElement::ActionMenu] = FVplThemeManager::FTileTripple{ FColor(255, 255, 255), FColor(0, 0, 0), FColor(25, 0, 0) };
	DefaultDark.IdeTripples[EIdeElement::SelectionBar] = FVplThemeManager::FTileTripple{ FColor(0, 0, 0), FColor(255, 196, 62), FColor(25, 0, 0) };
	DefaultDark.IdeTripples[EIdeElement::White] = FVplThemeManager::FTileTripple{ FColor(255, 255, 255), FColor(255, 255, 255), FColor(255, 255, 255) };

	//Load colors from BaseEngine.ini
	const FConfigSection* VstColors = ThemeConfig.FindOrAddConfigSection("VV_DefaultDark_Vst_Colors");
	for (uint8 i = 0; i * sizeof(FVplThemeManager::FTileTripple) < sizeof(DefaultDark.VstTripples); i++)
	{
		if (const FConfigValue* VstColor = VstColors->Find(FName(*LexToString(i))))
		{
			TArray<FString> SavedColors;
			VstColor->GetValue().ParseIntoArray(SavedColors, TEXT(","), true);
			DefaultDark.VstTripples[i] = FVplThemeManager::FTileTripple{ FColor::FromHex(SavedColors[0]), FColor::FromHex(SavedColors[1]), FColor::FromHex(SavedColors[2]), FColor::FromHex(SavedColors[3]) };
		}
		else
		{
			DefaultDark.VstTripples[i] = DefaultDark.DefaultColor;
		}
	}

	const FConfigSection* AstColors = ThemeConfig.FindOrAddConfigSection("VV_DefaultDark_Ast_Colors");
	for (auto AstColorsIterator = AstColors->CreateConstIterator(); AstColorsIterator; ++AstColorsIterator)
	{
		if (const FConfigValue* SemanticColor = AstColors->Find(AstColorsIterator.Key()))
		{
			TArray<FString> SavedColors;
			SemanticColor->GetValue().ParseIntoArray(SavedColors, TEXT(","), true);
			DefaultDark.AstTripples.Add(static_cast<uLang::EAstNodeType>(FCString::Atoi(*AstColorsIterator.Key().ToString())), FVplThemeManager::FTileTripple{ FColor::FromHex(SavedColors[0]), FColor::FromHex(SavedColors[1]), FColor::FromHex(SavedColors[2]), FColor::FromHex(SavedColors[3]) });
		}
	}

	const FConfigSection* ETypeKindColors = ThemeConfig.FindOrAddConfigSection("VV_DefaultDark_ETypeKind_Colors");
	for (auto ETypeKindColorsIterator = ETypeKindColors->CreateConstIterator(); ETypeKindColorsIterator; ++ETypeKindColorsIterator)
	{
		if (const FConfigValue* SemanticColor = ETypeKindColors->Find(ETypeKindColorsIterator.Key()))
		{
			TArray<FString> SavedColors;
			SemanticColor->GetValue().ParseIntoArray(SavedColors, TEXT(","), true);
			DefaultDark.ETypeKindTripples.Add(static_cast<uLang::ETypeKind>(FCString::Atoi(*ETypeKindColorsIterator.Key().ToString())), FVplThemeManager::FTileTripple{ FColor::FromHex(SavedColors[0]), FColor::FromHex(SavedColors[1]), FColor::FromHex(SavedColors[2]), FColor::FromHex(SavedColors[3]) });
		}
	}

	const FConfigSection* ESubtypeKindColors = ThemeConfig.FindOrAddConfigSection("VV_DefaultDark_ESubtypeKind_Colors");
	for (auto ESubtypeKindColorsIterator = ESubtypeKindColors->CreateConstIterator(); ESubtypeKindColorsIterator; ++ESubtypeKindColorsIterator)
	{
		if (const FConfigValue* SemanticColor = ESubtypeKindColors->Find(ESubtypeKindColorsIterator.Key()))
		{
			TArray<FString> SavedColors;
			SemanticColor->GetValue().ParseIntoArray(SavedColors, TEXT(","), true);
			DefaultDark.ESubtypeKindTripples.Add(static_cast<uLang::ETypeKind>(FCString::Atoi(*ESubtypeKindColorsIterator.Key().ToString())), FVplThemeManager::FTileTripple{ FColor::FromHex(SavedColors[0]), FColor::FromHex(SavedColors[1]), FColor::FromHex(SavedColors[2]), FColor::FromHex(SavedColors[3]) });
		}
	}
	Themes.Add("VV_DefaultDark", DefaultDark);
}

void FVplThemeManager::SaveTheme()
{
	Theme* Theme = &AccessActiveTheme();

	for (uint8 i = 0; i * sizeof(FVplThemeManager::FVplThemeManager::FTileTripple) < sizeof(Theme->VstTripples); i++)
	{
		ThemeConfig.SetString(TEXT("VV_DefaultDark_Vst_Colors"), *LexToString(i), *Theme->VstTripples[i].AsString());
	}

	for (TPair<uLang::EAstNodeType, FVplThemeManager::FTileTripple>& IteratedPair : Theme->AstTripples)
	{
		ThemeConfig.SetString(TEXT("VV_DefaultDark_Ast_Colors"), *LexToString(static_cast<uint8>(IteratedPair.Key)), *IteratedPair.Value.AsString());
	}

	for (TPair<uLang::ETypeKind, FVplThemeManager::FTileTripple>& IteratedPair : Theme->ETypeKindTripples)
	{
		ThemeConfig.SetString(TEXT("VV_DefaultDark_ETypeKind_Colors"), *LexToString(static_cast<uint8>(IteratedPair.Key)), *IteratedPair.Value.AsString());
	}

	for (TPair<uLang::ETypeKind, FVplThemeManager::FTileTripple>& IteratedPair : Theme->ESubtypeKindTripples)
	{
		ThemeConfig.SetString(TEXT("VV_DefaultDark_ESubtypeKind_Colors"), *LexToString(static_cast<uint8>(IteratedPair.Key)), *IteratedPair.Value.AsString());
	}

	ThemeConfig.Dirty = true;
	ThemeConfig.Write(ConfigFilePath);
}

void FVplThemeManager::SetSemanticProgram(uLang::TSRef<uLang::CSemanticProgram> SemanticProgram)
{
	_SemanticProgram = SemanticProgram;
}

const FVplThemeManager::FTileTripple& FVplThemeManager::GetColorTripple(Verse::Vst::TNodeRef<Verse::Vst::Node> FromNode) const
{
	// TODO: (YiLiangSiew) This needs to be reworked in general, so we'll just guard against the most basic of `nullptr` dereferences for now.
	static const FVplThemeManager::FTileTripple DefaultColor = {};
	const Theme* CurActiveTheme = this->GetActiveTheme();
	if (CurActiveTheme == nullptr)
	{
		return DefaultColor;
	}
	VstNodeIdentity Identity = IdentifyVstNode(FromNode, *_SemanticProgram);

	if (Identity.AstTypeKind == uLang::ETypeKind::Type && CurActiveTheme->ESubtypeKindTripples.Find(Identity.AstInnerTypeKind))
	{
		return GetColor(Identity.AstInnerTypeKind, true);
	}
	else if (CurActiveTheme->ETypeKindTripples.Find(Identity.AstTypeKind) && Identity.VstType != Verse::Vst::NodeType::Assignment)
	{
		return GetColor(Identity.AstTypeKind);
	}
	else if (CurActiveTheme->AstTripples.Find(Identity.AstType))
	{
		return GetColor(Identity.AstType);
	}
		
	if (Identity.VstType == Verse::Vst::NodeType::Clause && FromNode->GetParent() && FromNode->GetParent()->IsA<Verse::Vst::FlowIf>())
	{
		Identity.VstType = Verse::Vst::NodeType::FlowIf;
	}
	return GetColor(Identity.VstType);
}

void FVplThemeManager::RemoveAstColor(const VstNodeIdentity RemoveBy)
{
	ThemeConfig.RemoveKeyFromSection(TEXT("VV_DefaultDark_Ast_Colors"), FName(*LexToString(static_cast<uint8>(RemoveBy.AstType))));
	AccessActiveTheme().AstTripples.Remove(RemoveBy.AstType);
}

void FVplThemeManager::RemoveETypeKindColor(const VstNodeIdentity RemoveBy)
{
	if (RemoveBy.AstTypeKind == uLang::ETypeKind::Type)
	{
		ThemeConfig.RemoveKeyFromSection(TEXT("VV_DefaultDark_ESubtypeKind_Colors"), FName(*LexToString(static_cast<uint8>(RemoveBy.AstInnerTypeKind))));
		AccessActiveTheme().ESubtypeKindTripples.Remove(RemoveBy.AstInnerTypeKind);
	}
	else
	{
		ThemeConfig.RemoveKeyFromSection(TEXT("VV_DefaultDark_ETypeKind_Colors"), FName(*LexToString(static_cast<uint8>(RemoveBy.AstTypeKind))));
		AccessActiveTheme().ETypeKindTripples.Remove(RemoveBy.AstTypeKind);
	}
}

void FVplThemeManager::SetColor(Verse::Vst::NodeType ColorBy, FVplThemeManager::FTileTripple Color)
{
	check((uint8)ColorBy * sizeof(FTileTripple) < sizeof(GetActiveTheme()->VstTripples));
	AccessActiveTheme().VstTripples[(uint8)ColorBy] = Color;
}

void FVplThemeManager::SetColor(uLang::EAstNodeType ColorBy, FTileTripple Color)
{
	AccessActiveTheme().AstTripples.Add(ColorBy, Color);
}

void FVplThemeManager::SetColor(uLang::ETypeKind ColorBy, FTileTripple Color)
{
	AccessActiveTheme().ETypeKindTripples.Add(ColorBy, Color);
}

void FVplThemeManager::SetColor(uLang::ETypeKind ColorBy, FTileTripple Color, bool bIsSubtype)
{
	AccessActiveTheme().ESubtypeKindTripples.Add(ColorBy, Color);
}

void FVplThemeManager::SetColor(EIdeElement ColorBy, FTileTripple Color)
{
	check((uint8)ColorBy * sizeof(FTileTripple) < sizeof(GetActiveTheme()->IdeTripples));
	AccessActiveTheme().IdeTripples[(uint8)ColorBy] = Color;
}

const FVplThemeManager::FTileTripple& FVplThemeManager::GetColor(Verse::Vst::NodeType ColorBy) const
{
	check((uint8)ColorBy * sizeof(FTileTripple) < sizeof(GetActiveTheme()->VstTripples));
	return GetActiveTheme()->VstTripples[(uint8)ColorBy];
}

const FVplThemeManager::FTileTripple& FVplThemeManager::GetColor(uLang::EAstNodeType ColorBy) const
{
	return *GetActiveTheme()->AstTripples.Find(ColorBy);;
}

const FVplThemeManager::FTileTripple& FVplThemeManager::GetColor(uLang::ETypeKind ColorBy) const
{
	return *GetActiveTheme()->ETypeKindTripples.Find(ColorBy);
}

const FVplThemeManager::FTileTripple& FVplThemeManager::GetColor(uLang::ETypeKind ColorBy, bool IsSubtype) const
{
	return *GetActiveTheme()->ESubtypeKindTripples.Find(ColorBy);
}

const FVplThemeManager::FTileTripple& FVplThemeManager::GetColor(EIdeElement ColorBy) const
{
	check((uint8)ColorBy * sizeof(FTileTripple) < sizeof(GetActiveTheme()->IdeTripples));
	return GetActiveTheme()->IdeTripples[(uint8)ColorBy];
}

//FTripple Implementation 
FLinearColor FVplThemeManager::FTripple::HighlightFromPrimary(const FLinearColor& InPrimary)
{
	FLinearColor AsHSV = InPrimary.LinearRGBToHSV();
	AsHSV.R -= 12.5f; // H
	AsHSV.G += 0.0f;  // S
	AsHSV.B += 25.0f; // V

	return AsHSV.HSVToLinearRGB();
}

FLinearColor FVplThemeManager::FTripple::ShadowFromPrimary(const FLinearColor& InPrimary)
{
	FLinearColor AsHSV = InPrimary.LinearRGBToHSV();
	AsHSV.R += 5.0f; // H
	AsHSV.G += 6.0f; // S
	AsHSV.B -= 0.8f; // V

	return AsHSV.HSVToLinearRGB();
}
