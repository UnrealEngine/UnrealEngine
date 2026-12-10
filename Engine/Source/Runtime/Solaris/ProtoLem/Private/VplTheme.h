// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
/**
 * @file   VplTheme.h
 * @brief  This file contains all data related to visual attributes of a given theme in Visual Verse.
 */
#pragma once

#include "CoreMinimal.h"
#include "Misc/ConfigCacheIni.h"
#include "uLang/Common/Containers/SharedPointer.h"
#include "uLang/Semantics/Expression.h"
#include "uLang/Syntax/VstNode.h"

// TODO: (yiliang.siew) Deprecate use of this struct; it doesn't make sense for a single VST node to have multiple
// "identities". Also, in VEAST architecture the editor AST nodes are what will be coloured by the formatters, not
// the language-specific AST nodes.
struct VstNodeIdentity
{
	Verse::Vst::NodeType VstType;
	uLang::EAstNodeType AstType;
	uLang::ETypeKind AstTypeKind;
	uLang::ETypeKind AstInnerTypeKind;
};

VstNodeIdentity IdentifyVstNode(const Verse::Vst::Node* VstNode, const uLang::CSemanticProgram& SemanticProgram);

// TODO: (YiLiangSiew) This does not need to be a managed resource; all of these should be pulled out as free functions.
// In general, this needs to be re-worked entirely.
class FVplThemeManager : public uLang::CSharedMix
{
public:
	enum EIdeElement : uint8
	{
		ActionMenu,
		SelectionBar,
		GenericWindow,
		White,
		Last
	};

	struct FTripple
	{
		static FLinearColor HighlightFromPrimary( const FLinearColor& InPrimary );
		static FLinearColor ShadowFromPrimary( const FLinearColor& InPrimary );
		FLinearColor Highlight;
		FLinearColor Primary;
		FLinearColor Shadow;
	};

	struct FTileTripple
	{
		FString AsString()
		{
			return FString(
				Foreground.ToFColor(true).ToHex()
				+ "," + Background.ToFColor(true).ToHex()
				+ "," + Border.ToFColor(true).ToHex()
				+ "," + Text.ToFColor(true).ToHex()
			);
		}

		FLinearColor Foreground;
		FLinearColor Background;
		FLinearColor Border;
		FLinearColor Text;
	};

	struct Theme
	{
		//Storage Containers
		FTileTripple VstTripples[::Verse::Vst::NumNodeTypes];
		TMap<uLang::EAstNodeType, FTileTripple> AstTripples;
		TMap<uLang::ETypeKind, FTileTripple> ETypeKindTripples;
		TMap<uLang::ETypeKind, FTileTripple> ESubtypeKindTripples;
		FTileTripple IdeTripples[EIdeElement::Last];
		
		FTileTripple DefaultColor;
		FTripple CursorColor;
		float AnimationDuration;
		int32 HighlightValue;
		int32 BackgroundValue;
	};

	//Active Theme handlers
	void SetDefaultColor(const FTileTripple Color) { AccessActiveTheme().DefaultColor = Color; }
	const FTileTripple& GetDefaultColor() const { return GetActiveTheme()->DefaultColor; }
	void SetCursorColor(const FTripple Color) { AccessActiveTheme().CursorColor = Color; }
	const FTripple& GetCursorColor() const { return GetActiveTheme()->CursorColor; }
	void SetAnimationDuration(const float Duration) { AccessActiveTheme().AnimationDuration = Duration; }
	float GetAnimationDuration() const { return GetActiveTheme()->AnimationDuration; }

	void SetColor(Verse::Vst::NodeType ColorBy, FTileTripple Color);
	void SetColor(uLang::EAstNodeType ColorBy, FTileTripple Color);
	void SetColor(uLang::ETypeKind ColorBy, FTileTripple Color);
	void SetColor(uLang::ETypeKind ColorBy, FTileTripple Color, bool bIsSubtype);
	void SetColor(EIdeElement ColorBy, FTileTripple Color);
	const FTileTripple& GetColor(Verse::Vst::NodeType ColorBy) const;
	const FTileTripple& GetColor(uLang::EAstNodeType ColorBy) const;
	const FTileTripple& GetColor(uLang::ETypeKind ColorBy) const;
	const FTileTripple& GetColor(uLang::ETypeKind ColorBy, bool bIsSubtype) const;
	const FTileTripple& GetColor(EIdeElement ColorBy) const;

	const FTileTripple MakeDarkTileTripple(FColor InColor)
	{
		return FTileTripple{ InColor, Background(InColor), Highlight(InColor), Highlight(InColor) };
	}

	const FTileTripple MakeDarkTileTripple(FColor InColor, FColor InText)
	{
		return FTileTripple{ InColor, Background(InColor), Highlight(InColor), InText };
	}

	FColor Highlight(FColor Color)
	{
		return FColor((uint8)FMath::Min((int32)Color.R + GetActiveTheme()->HighlightValue, 255), (uint8)FMath::Min((int32)Color.G + GetActiveTheme()->HighlightValue, 255), (uint8)FMath::Min((int32)Color.B + GetActiveTheme()->HighlightValue, 255));
	}

	FColor Background(FColor Color)
	{
		return FColor((uint8)FMath::Max((int32)Color.R - GetActiveTheme()->BackgroundValue, 0), (uint8)FMath::Max((int32)Color.G - GetActiveTheme()->BackgroundValue, 0), (uint8)FMath::Max((int32)Color.B - GetActiveTheme()->BackgroundValue, 0));
	}

	//VplThemeManager Methods
	static FLinearColor HueShift(const FLinearColor& InColor, float HueShiftAmount)
	{
		auto Temp = InColor.LinearRGBToHSV();
		Temp.R += HueShiftAmount;
		return Temp.HSVToLinearRGB();
	}

	FLinearColor AnimFlash{ FLinearColor::White.CopyWithNewOpacity(0.8f )};
	void SetSemanticProgram(uLang::TSRef<uLang::CSemanticProgram> SemanticProgram);
	void SaveTheme();
	void RemoveAstColor(const VstNodeIdentity RemoveBy);
	void RemoveETypeKindColor(const VstNodeIdentity RemoveBy);
	const FTileTripple& GetColorTripple(Verse::Vst::TNodeRef<Verse::Vst::Node> Node) const;
	void InitDefaultThemes();

	void ChangeActiveTheme(FString Theme)
	{
		if (Themes.Find(Theme))
		{
			ActiveTheme = Theme;
		}
	}

	const Theme* GetActiveTheme() const
	{
		return Themes.Find(ActiveTheme);
	}

	Theme& AccessActiveTheme()
	{
		return *Themes.Find(ActiveTheme);
	}

	FString GetActiveThemeName() const
	{
		return ActiveTheme;
	}

	static FVplThemeManager* Get()
	{
		if (!instance) {
			instance = new FVplThemeManager;
		}
		return instance;
	}
	FVplThemeManager(FVplThemeManager const&) = delete;
	void operator=(FVplThemeManager const&) = delete;
	FVplThemeManager() = default;
	~FVplThemeManager() = default;

private: 
	static FVplThemeManager* instance;
	TMap<FString, Theme> Themes; 
	FString ActiveTheme;
	FConfigFile ThemeConfig;
	FString ConfigFilePath;
};
