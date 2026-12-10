// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "uLang/Syntax/VstNode.h" // for sref<>, sptr<>, etc.
#include "VplModel.h" // for FVstNode
#include "VplTheme.h"

#include "uLang/Semantics/SemanticTypes.h"

#include "VplStyle.h"

namespace Verse
{

// Forward declarations
class FTile;
class FTileGroup;
class FTextTile;
class FScopeClose;
class FInterline;
class FImageTile;

enum class ETileTextType : uint8
{
	FONT_BODY,
	FONT_HEADER,
	FONT_LARGEHEADER,
};

#define DECL_TILE(TileIdentifier, AssetName, Margin, IsoOffset, VAlign, Font) TileIdentifier,
#define DECL_TILE_LAYERED(TileIdentifier, AssetName, Margin, IsoOffset, VAlign, Font) TileIdentifier,
#define DECL_TILE_TEXTCOLOR(TileIdentifier, AssetName, Margin, IsoOffset, VAlignFloat, Font, TextColor) TileIdentifier,
enum class ETileSkin : uint8_t
{
#include "TileDecls.inl"
	NumTileTypes
};
#undef DECL_TILE
#undef DECL_TILE_LAYERED
#undef DECL_TILE_TEXTCOLOR

class FTile
{
private:
	static const uint8_t NumTileTypes = static_cast<uint8_t>(ETileSkin::NumTileTypes);

#define DECL_TILE(TileIdentifier, AssetName, Margin, IsoOffset, VAlignFloat, Font)						{VplStyle().AssetName, Margin, IsoOffset, VAlignFloat, ETileTextType::Font, FLinearColor::Black, nullptr, nullptr},
#define DECL_TILE_LAYERED(TileIdentifier, AssetName, Margin, IsoOffset, VAlignFloat, Font)						{VplStyle().AssetName, Margin, IsoOffset, VAlignFloat, ETileTextType::Font, FLinearColor::Black, VplStyle().AssetName##_T, VplStyle().AssetName##_B},
#define DECL_TILE_TEXTCOLOR(TileIdentifier, AssetName, Margin, IsoOffset, VAlignFloat, Font, TextColor) {VplStyle().AssetName, Margin, IsoOffset, VAlignFloat, ETileTextType::Font, TextColor, nullptr, nullptr},
	struct FTileData
	{
		//const ChType* FormalName;
		FSlateBrush* TileBrush;
		FMargin Margin;
		float IsometricOffset;
		float VAlign;
		ETileTextType TextType;
		FLinearColor TextColor;
		FSlateBrush* TileBrush_T;
		FSlateBrush* TileBrush_B;
	};

	FTileData TileSkinDataCollection[NumTileTypes] =
	{
		#include "TileDecls.inl"		
	};
#undef DECL_TILE
#undef DECL_TILE_LAYERED
#undef DECL_TILE_TEXTCOLOR

	/** Fundamental UI element of the Tiles Vpl */
protected:
	enum class ETileType : uint8
	{
		Text,
		Group,
		ScopeClose,
		Interline,
		Image
	};

public:
	FTile(ETileType InType, const Verse::Vst::TNodeRef<FVstNode>& VstNode, ETileSkin InTileSkin)
		: TileSkin(InTileSkin)
		, _VstNode(VstNode)
		, _Type(InType)
		, _bIsCosmeticOnly(false)
		, _bIsDivider(false)
		, _bHasDot(false)
	{
	}

	template<typename T>
	bool Is() const { return T::MyType == _Type; }

	template<typename T>
	const T& As() const { check(T::MyType == _Type); return *(const T*)(this); }

	template<typename T>
	T& As() { check(T::MyType == _Type); return *(T*)(this); }

	const bool IsText() const { return Is<FTextTile>(); }
	const bool IsGroup() const { return Is<FTileGroup>(); }
	const bool IsScopeClose() const { return Is<FScopeClose>(); }
	const bool IsInterline() const { return Is<FInterline>(); }
	const bool IsImage() const { return Is<FImageTile>(); }

	const FTextTile& AsText() const { return As<FTextTile>(); }
	const FTileGroup& AsGroup() const { return As<FTileGroup>(); }
	FTileGroup& AsGroup() { return As<FTileGroup>(); }
	const FScopeClose& AsScopeClose() const { return As<FScopeClose>(); }
	const FInterline& AsInterline() const { return As<FInterline>(); }
	const FImageTile& AsImage() const { return As<FImageTile>(); }

	const FTileData& GetTileData() const { return TileSkinDataCollection[(int32)TileSkin]; }
	const FTileData& GetParentTileData() const { return TileSkinDataCollection[_VstNode->AccessParent()->GetElementTypeInt()]; }

	void UpdateDesiredRenderSize(const FVector2D InDesiredSize)
	{
		DesiredRenderSize_Cached = InDesiredSize;
	}

	const FVector2D& GetDesiredRenderSize() const
	{
		return DesiredRenderSize_Cached;
	}

	void UpdateDesiredLayoutSize(const FVector2D InDesiredSize)
	{
		DesiredLayoutSize_Cached = InDesiredSize;
	}

	const FVector2D& GetDesiredLayoutSize() const
	{
		return DesiredLayoutSize_Cached;
	}

	void UpdateLocalPosition(const FVector2D InLocalPosition)
	{
		LocalPosition_Cached = InLocalPosition;
	}

	const FVector2D& GetLocalPosition() const
	{
		return LocalPosition_Cached;
	}

	Verse::Vst::TNodeRef<const FVstNode> GetVstNode() const
	{
		return _VstNode;
	}

	Verse::Vst::TNodeRef<FVstNode> GetVstNode()
	{
		return _VstNode;
	}

	bool IsCosmeticOnly() const
	{
		return _bIsCosmeticOnly;
	}

	void SetIsCosmeticOnly(bool bInCosmeticOnly)
	{
		_bIsCosmeticOnly = bInCosmeticOnly;
	}

	bool IsDivider() const
	{
		return _bIsDivider;
	}

	void SetIsDivider(bool InIsDivider)
	{
		_bIsDivider = InIsDivider;
	}

	bool HasDot() const 
	{
		return _bHasDot; 
	}

	void SetHasDot(bool InHasDot)
	{
		_bHasDot = InHasDot; 
	}

	//@sree create VplTileRenderData?
	FVector2D RenderOffset2D{ 0.0f, 0.0f };
	FVector2D TextRenderOffset2D{ 0.0f, 0.0f };
	FVector2D RenderScale2D{ 1.0f, 1.0f };
	FVector2D LayoutScale2D{ 1.0f, 1.0f };
	FVector2D RenderPivot{ 0.5f, 0.5f };
	FVector2D OverrideScale{ 1.0f, 1.0f };
	FLinearColor HeatColor{ 1.0f, 1.0f, 1.0f, 1.0f };
	float Heat{ 0.0f };
	float TextAlpha{ 1.0f };
	bool bRender = true; 
	ETileSkin TileSkin; 
	int32 KindViaSemanticPass = 0;
	uLang::CUTF8StringView NameViaSemanticPass; 
	
private:

	const Verse::Vst::TNodeRef<FVstNode> _VstNode;

	FVector2D DesiredRenderSize_Cached;
	FVector2D DesiredLayoutSize_Cached;

	/** Position in the Tile's space */
	FVector2D LocalPosition_Cached;

	ETileType _Type;

	bool _bIsCosmeticOnly : 1;
	bool _bIsDivider : 1;
	bool _bHasDot : 1;
};

class FTileGroup : public FTile
{
protected:
	friend class FTile;
	static const FTile::ETileType MyType = FTile::ETileType::Group;

public:
	FTileGroup(const Verse::Vst::TNodeRef<FVstNode>& VstNode, bool InIsPlaceholder, ETileSkin TileType, const FVplThemeManager::FTileTripple* InColor = nullptr)
		: FTile(MyType, VstNode, TileType)
		, ColorTripple(InColor ? InColor : &FVplThemeManager::Get()->GetColorTripple(VstNode))
		, bIsPlaceholder(InIsPlaceholder)
	{}

	TArray<TSharedRef<FTile>> Tiles;
	const FVplThemeManager::FTileTripple* ColorTripple;
	bool bIsPlaceholder;
};

class FTextTile : public FTile
{
protected:
	friend class FTile;
	static const FTile::ETileType MyType = FTile::ETileType::Text;

public:
	FTextTile(const Verse::Vst::TNodeRef<FVstNode>& VstNode, const FText& InText, bool bInBold, ETileSkin TileType, bool bIsCostmeticOnly = false, const FVplThemeManager::FTileTripple* InColor = nullptr)
		: FTile(MyType, VstNode, TileType)
		, Text(InText)
		, bBold(bInBold)
		, ColorTripple(InColor ? InColor : &FVplThemeManager::Get()->GetColorTripple(VstNode))
	{
		SetIsCosmeticOnly(bIsCostmeticOnly);
	}

	FText Text;
	bool bBold : 1;
	const FVplThemeManager::FTileTripple *ColorTripple;
};


class FImageTile : public FTile
{
protected:
	friend class FTile;
	static const FTile::ETileType MyType = FTile::ETileType::Image;

public:
	FImageTile(const Verse::Vst::TNodeRef<FVstNode>& VstNode, ETileSkin TileType, const FVplThemeManager::FTileTripple* InColor = nullptr)
		: FTile(MyType, VstNode, TileType)
		, ColorTripple(InColor ? InColor : &FVplThemeManager::Get()->GetColorTripple(VstNode))
	{}

	const FVplThemeManager::FTileTripple *ColorTripple;
};

class FScopeClose : public FTile
{
protected:
	friend class FTile;
	static const FTile::ETileType MyType = FTile::ETileType::ScopeClose;

public:
	FScopeClose(const Verse::Vst::TNodeRef<FVstNode>& VstNode, ETileSkin TileType, const FVplThemeManager::FTileTripple* InColor = nullptr)
		: FTile(MyType, VstNode, TileType)
		, ColorTripple(InColor ? InColor : &FVplThemeManager::Get()->GetColorTripple(VstNode))
	{
		SetIsCosmeticOnly(true);
	}

	const FVplThemeManager::FTileTripple* ColorTripple;
};

class FInterline : public FTile
{
protected:
	friend class FTile;
	static const FTile::ETileType MyType = FTile::ETileType::Interline;

public:
	FInterline(const Verse::Vst::TNodeRef<FVstNode>& VstNode, ETileSkin TileType, const FVplThemeManager::FTileTripple* InColor)
		: FTile(MyType, VstNode, TileType)
		, ColorTripple(InColor ? InColor : &FVplThemeManager::Get()->GetColorTripple(VstNode))
	{}

	const FVplThemeManager::FTileTripple* ColorTripple;
};

} // namespace Verse
